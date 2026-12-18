// Optional fixed minimap. Retain only the current area's static geometry. Read
// discovery, doors, the selected floor and the player's position afresh, including
// when a different save is loaded in the same area. No writes to guest memory.
#include "minimap_model.h"

#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

#include <imgui.h>

#include "app/app.h"
#include "common/picture.h"
#include "common/release.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"

bool PlayerPose(float pos[3], float& yaw);  // telemetry.cpp
bool GameplayHudVisible();

namespace minimap {
namespace {

constexpr uint32_t kMapItems = CV_PICK(0x5622A8, 0x5660E8);
constexpr uint32_t kMapLists = CV_PICK(0x562260, 0x5660A0);
constexpr uint32_t kAreas = CV_PICK(0xB24640, 0xB2BFA0);
constexpr uint32_t kFirstFloor = CV_PICK(0x562900, 0x566740);
constexpr const char* kArchive[] = {"chra", "clka", "gara", "kepa", "kepb", "kepc",
                                    "mora", "muga", "roma", "twna", "wala", "yama"};

template <class T>
T Read(uint64_t at) {
    T v{};
    if (at >= 0x10000 && at <= 0x100000000ull - sizeof(v) && mem::IsCommitted(uint32_t(at)) &&
        mem::IsCommitted(uint32_t(at + sizeof(v) - 1)))
        std::memcpy(&v, mem::Base() + at, sizeof(v));
    return v;
}

struct Rule {
    uint8_t type, node, local, show;
};
struct CellData {
    uint32_t index;
    int8_t x, z, floor, pad, number, root, fill, border, extra, wall, unused[2];
};
static_assert(sizeof(CellData) == 16);
struct Cell : CellData {
    bool mapped;
};
struct Piece {
    uint64_t nodes;
    size_t cell;
    bool border;
    Point lo, hi;
    std::vector<Point> triangles;
};
struct Room {
    Placement origin;
    uint8_t id;
    uint32_t model;
    std::vector<Rule> rules;
    std::vector<Cell> cells;
    std::vector<Piece> pieces;

    int Floor(int x, int z, int fallback) const {
        for (const Cell& c : cells)
            if (x == c.x && z == c.z) return c.floor;
        for (const Cell& c : cells)
            if (c.floor != cells.front().floor) return fallback;
        return cells.front().floor;
    }
    bool Add(uint64_t nodes, const Point* p, std::span<const uint16_t> strip) {
        auto has = [nodes](int n) { return n >= 0 && n < 64 && (nodes & (1ull << n)); };
        for (size_t i = 0; i < cells.size(); ++i) {
            const Cell& c = cells[i];
            if (!has(c.fill) && !has(c.border) && !has(c.wall)) continue;
            Piece& part = pieces.emplace_back(Piece{nodes, i, !has(c.fill), p[strip[0]], p[strip[0]], {}});
            for (size_t j = 2; j < strip.size(); ++j) {
                Point a = p[strip[j - 2]], b = p[strip[j - 1]], d = p[strip[j]];
                if (std::abs((b.x - a.x) * (d.z - a.z) - (d.x - a.x) * (b.z - a.z)) < 0.001f) continue;
                for (Point v : {a, b, d}) {
                    part.lo.x = std::min(part.lo.x, v.x);
                    part.lo.z = std::min(part.lo.z, v.z);
                    part.hi.x = std::max(part.hi.x, v.x);
                    part.hi.z = std::max(part.hi.z, v.z);
                    part.triangles.push_back(v);
                }
            }
            return true;
        }
        return false;
    }
};

// sub_00345450 and sub_003454A0. Even with an area map (automatic in
// Trevor mode), some rooms and parts of rooms are found only by visiting.
bool HasMap(int area) {
    int32_t item = Read<int32_t>(kMapItems + 4 * area);
    if (!item) return false;
    if (Read<int32_t>(cv::kGameInfo) == 2) return true;
    for (int i = 0; i < 32; ++i) {
        uint32_t at = cv::kInventory + 0x484 + 4 * i;
        if (Read<int16_t>(at) == item && Read<int16_t>(at + 2) > 0) return true;
    }
    return false;
}
bool OnMap(int area, int room, const Cell& c) {
    uint64_t list = Read<uint32_t>(kMapLists + 4 * area);
    if (!list) return false;
    int count = Read<int32_t>(list + room * 8 + 4);
    if (count < 0) return true;
    uint64_t cells = Read<uint32_t>(list + room * 8);
    for (int i = 0; i < count && i < 16; ++i)
        if (Read<int16_t>(cells + i * 4) == c.z && Read<int16_t>(cells + i * 4 + 2) == c.x) return true;
    return false;
}

// The fixed map's switched geometry (sub_00345820) tests the room's
// flag 0x60002800 or the story flag 0x4000400A. Hide the entire branch.
uint64_t Hidden(int area, const Room& room) {
    if (room.rules.empty()) return 0;
    uint64_t registry = Read<uint32_t>(kAreas), areas = Read<uint32_t>(registry + 12);
    uint64_t rooms = Read<uint32_t>(areas + area * 12 + 8);
    int index = Read<int16_t>(rooms + room.id * 20 + 12);
    bool local = rooms && index >= 0 && index < 600 && (Read<uint32_t>(cv::kProgress + 0x60 + index * 4) & (1 << 27));
    bool story = Read<uint32_t>(cv::kProgress + 4) & 0x400;
    uint64_t hide = 0;
    for (const Rule& r : room.rules)
        if (r.type == 0 && r.node < 64 && r.show != (r.local ? local : story)) hide |= 1ull << r.node;
    return hide;
}

// The retail room table is at one stable address, but the full map relocates
// its pointers on entry and restores the offsets on exit (sub_00345760).
bool Load(int area, std::vector<Room>& out) {
    constexpr uint32_t base = cv::kRoomTable;
    auto table = [](uint32_t at, size_t bytes) -> uint32_t {
        uint32_t p = Read<uint32_t>(at);
        if (p >= base) p -= base;
        if (p < 16 || p >= 0x6000 || bytes > 0x6000 - p) return 0;
        return base + p;
    };
    int count = Read<int16_t>(base + 10);
    if (area < 2 || area > 13 || count != 12) return false;
    uint32_t groups = table(base + 12, count * 8);
    if (!groups) return false;
    for (int i = 0; i < count; ++i) {
        uint32_t group = groups + 8 * i;
        if (Read<int8_t>(group) != area) continue;
        int n = Read<int8_t>(group + 1);
        uint32_t rooms = table(group + 4, n * 24);
        if (!rooms || n < 1 || n > 64) return false;
        std::vector<uint8_t> dar;
        if (!kernel::ReadGameFile(std::string("D:\\data\\stmap_") + kArchive[area - 2] + ".dar", dar)) return false;
        for (int j = 0; j < n; ++j) {
            uint32_t at = rooms + 24 * j;
            Room& r = out.emplace_back();
            r.origin = Read<Placement>(at);
            r.id = Read<uint8_t>(at + 8);
            r.model = Read<uint32_t>(at + 12);
            int nc = Read<uint8_t>(at + 9), nr = Read<uint8_t>(at + 10);
            uint32_t cells = table(at + 16, nc * 16), rules = table(at + 20, nr * 4);
            if (r.id >= 64 || nc < 1 || nc > 16 || !cells || nr > 16 || (nr && !rules)) return false;
            for (int k = 0; k < nr; ++k) r.rules.push_back(Read<Rule>(rules + k * 4));
            for (int k = 0; k < nc; ++k) {
                Cell c{Read<CellData>(cells + k * 16), false};
                if (c.index >= 1056) return false;
                c.mapped = OnMap(area, r.id, c);
                r.cells.push_back(c);
            }
            if (!Decode(Model(dar, r.model), r.origin,
                        [&](auto mask, auto p, auto strip) { return r.Add(mask, p, strip); }))
                return false;
        }
        return true;
    }
    return false;
}

std::atomic<unsigned> g_cells{0};

// All coordinates below are in display pixels. Disable triangle edge AA for
// the contiguous strips so no hairline cracks appear between the triangles.
ImVec2 DrawArea(const std::vector<Room>& rooms, int area, int floor, Point center, Point direction,
               unsigned& visible) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    auto frame = cv::Picture(display.x, display.y, app::Widescreen() ? app::WideAspect() : 4.f / 3.f);
    float u = frame.height / 1080.f;
    if (!(u > 0)) return {};
    float margin = std::round(27 * u), scale = 0.10f * u;
    ImVec2 br{frame.right - margin, frame.top + margin + std::round(174 * u)};
    ImVec2 tl{br.x - std::round(282 * u), frame.top + margin};
    ImVec2 middle{(tl.x + br.x) / 2, (tl.y + br.y) / 2};
    auto screen = [&](Point p) {
        return ImVec2{middle.x - (p.x - center.x) * scale, middle.y + (p.z - center.z) * scale};
    };
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(tl, br, IM_COL32(5, 10, 26, 155));
    dl->PushClipRect(tl, br, true);
    auto flags = dl->Flags;
    dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    bool map = HasMap(area);
    for (const Room& r : rooms) {
        uint64_t hide = Hidden(area, r);
        ImU32 fill = r.model == 0x1505 ? IM_COL32(210, 40, 46, 240) :
                     r.model == 0x1506 ? IM_COL32(24, 154, 87, 240) : IM_COL32(43, 87, 206, 235);
        ImU32 color[16]{};
        for (size_t i = 0; i < r.cells.size(); ++i) {
            const Cell& c = r.cells[i];
            if (c.floor != floor) continue;
            bool seen = Read<uint8_t>(cv::kProgress + 0x54C0 + c.index) & 1;
            if (!seen && !(map && c.mapped)) continue;
            color[i] = seen ? fill : IM_COL32(78, 91, 124, 220);
            ++visible;
        }
        for (const Piece& part : r.pieces) {
            if (!color[part.cell] || (part.nodes & hide)) continue;
            ImVec2 lo = screen(part.lo), hi = screen(part.hi);
            if (lo.x < tl.x || hi.x > br.x || hi.y < tl.y || lo.y > br.y) continue;
            ImU32 ink = part.border ? IM_COL32(222, 234, 255, 235) : color[part.cell];
            const auto& v = part.triangles;
            for (size_t i = 0; i < v.size(); i += 3)
                dl->AddTriangleFilled(screen(v[i]), screen(v[i + 1]), screen(v[i + 2]), ink);
        }
    }
    dl->Flags = flags;
    dl->PopClipRect();
    dl->AddRect(tl, br, IM_COL32(160, 185, 218, 172), 0, 0, std::max(1.f, u));
    // The arrow, like the full map's, points where the character faces even
    // with the camera turned or locked on. The fixed map looks down the -X axis.
    auto arrow = [&](float size, ImU32 ink) {
        auto at = [&](float f, float side) {
            return ImVec2{middle.x - size * (f * direction.x + side * direction.z),
                          middle.y + size * (f * direction.z - side * direction.x)};
        };
        dl->AddTriangleFilled(at(1.3f, 0), at(-0.75f, 0.72f), at(-0.75f, -0.72f), ink);
    };
    float radius = std::max(3.25f, 8.5f * u);
    arrow(radius + std::max(1.75f, 2.5f * u), IM_COL32(16, 15, 18, 255));
    arrow(radius, IM_COL32(255, 231, 57, 255));
    return {br.x, br.y + 10 * u};
}

ImVec2 DrawVisible(unsigned& visible) {
    if (!GameplayHudVisible()) return {};
    float pos[3], yaw;
    if (!PlayerPose(pos, yaw)) return {};
    int area = Read<int8_t>(cv::kMapRoom), room = Read<int8_t>(cv::kMapRoom + 1);
    if (area < 2 || area > 13) return {};
    static int loaded = -1;
    static std::vector<Room> rooms;
    if (loaded != area) {
        loaded = area;
        rooms.clear();
        if (!Load(area, rooms)) {
            rooms.clear();
            LOGW("minimap: cannot read area %d", area);
        }
    }
    for (const Room& r : rooms) {
        if (r.id != room) continue;
        int floor = r.Floor(Read<int16_t>(cv::kMapRoom + 0x2E), Read<int16_t>(cv::kMapRoom + 0x2C),
                            Read<int32_t>(kFirstFloor + 4 * area));
        Point center = r.origin.Place({pos[0] * 0.08f, pos[2] * 0.08f});
        return DrawArea(rooms, area, floor, center, r.origin.Rotate({std::sin(yaw), std::cos(yaw)}), visible);
    }
    return {};
}

}  // namespace

unsigned VisibleCells() { return g_cells.load(std::memory_order_relaxed); }  // telemetry.cpp

ImVec2 Draw(bool enabled) {
    unsigned visible = 0;
    ImVec2 corner = enabled ? DrawVisible(visible) : ImVec2{};
    g_cells.store(visible, std::memory_order_relaxed);
    return corner;
}

}  // namespace minimap
