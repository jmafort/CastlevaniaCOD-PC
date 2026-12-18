// Room meshes for the HUD map, read only from the player's stmap_*.dar. No paths, room
// shapes or discovery data are supplied by the port. All offsets are little-endian.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>

namespace minimap {

// Match the renderer's centred, whole-pixel viewport. The HUD must stay
// inside the picture even with a 4:3 game on a wide display or vice versa.
struct Frame {
    float right, top, height;
};

inline Frame Picture(float w, float h, float aspect) {
    if (!(w > 0 && h > 0 && aspect > 0)) return {};
    float width = std::min(w, h * aspect), height = std::min(h, w / aspect);
    return {std::floor((w - width) / 2) + std::round(width),
            std::floor((h - height) / 2), std::round(height)};
}

struct Point {
    float x, z;
};

// Room space to the coordinate system of the game's fixed map (sub_003464B0).
struct Placement {
    int16_t x, z, turn;

    Point Rotate(Point p) const {
        switch (turn) {
        case 1: return {p.z, -p.x};
        case 2: return {-p.x, -p.z};
        case 3: return {-p.z, p.x};
        default: return p;
        }
    }
    Point Place(Point p) const {
        Point q = Rotate(p);
        return {q.x - 16 * x - (turn == 2 ? 320 : 0), q.z + 16 * z - (turn == 1 || turn == 2 ? 320 : 0)};
    }
};

using Bytes = std::span<const uint8_t>;

// Check a whole record or array before indexing into it. Offset arithmetic stays
// in size_t (64-bit on both hosts), even with an invalid 32-bit file offset.
inline bool Fits(Bytes bytes, size_t at, size_t size) {
    return at <= bytes.size() && size <= bytes.size() - at;
}
template <class T>
T Get(Bytes bytes, size_t at) {
    T value;
    std::memcpy(&value, bytes.data() + at, sizeof(T));
    return value;
}

inline Bytes Model(Bytes dar, uint32_t id) {
    if (dar.size() < 32 || Get<uint32_t>(dar, 0) != 0x82734927) return {};
    size_t count = Get<uint32_t>(dar, 16);
    if (count > 128 || !Fits(dar, 32, count * 16)) return {};
    for (size_t entry = 32; entry < 32 + count * 16; entry += 16) {
        if (Get<uint32_t>(dar, entry) != id) continue;
        size_t at = entry + Get<uint32_t>(dar, entry + 8), len = Get<uint32_t>(dar, entry + 12);
        if (at < 32 + count * 16 || !Fits(dar, at, len)) return {};
        return dar.subspan(at, len);
    }
    return {};
}

// A cell or a door can control a whole subtree. Resolve each strip to its node
// and all its ancestors once, while loading the area. The largest retail model
// uses 57 nodes, 25 strips and 88 vertices in a strip.
template <class Emit>
bool Decode(Bytes b, Placement room, Emit emit) {
    if (b.size() < 0x44 || Get<uint32_t>(b, 0) != 0xFFFF0003 || Get<uint32_t>(b, 0x2C) != b.size()) return false;
    size_t mat = Get<uint32_t>(b, 8), parents = Get<uint32_t>(b, 0x34);
    if (!Fits(b, mat, 64) || !Fits(b, parents, 4)) return false;
    float m[16];
    std::memcpy(m, b.data() + mat, sizeof(m));
    parents = Get<uint32_t>(b, parents);
    size_t nodes = Get<uint32_t>(b, 0x40), count = Get<uint32_t>(b, 0x20), at = Get<uint32_t>(b, 0x24);
    if (!nodes || nodes > 64 || !Fits(b, parents, nodes * 2) || !count || count > 64) return false;
    for (size_t i = 0; i < count; ++i) {
        if (!Fits(b, at, 0x44)) return false;
        size_t len = Get<uint32_t>(b, at);
        if (len < 0x44 || !Fits(b, at, len)) return false;
        Bytes mesh = b.subspan(at, len);
        at += len;
        uint64_t mask = 0;
        for (int n = mesh[0x43]; n != -1; n = Get<int16_t>(b, parents + n * 2)) {
            if (n < 0 || size_t(n) >= nodes || (mask & (1ull << n))) return false;
            mask |= 1ull << n;
        }
        size_t packet = Get<uint32_t>(mesh, 8);
        if (!Fits(mesh, packet, 48)) return false;
        size_t nv = Get<uint32_t>(mesh, packet + 12), ni = Get<uint32_t>(mesh, packet + 28);
        size_t verts = packet + Get<uint32_t>(mesh, packet + 44), indices = verts + nv * 36;
        Point points[128];
        if (nv < 3 || nv > 128 || ni < 3 || ni > 256 || !Fits(mesh, indices, ni * 2)) return false;
        for (size_t j = 0; j < nv; ++j) {
            size_t v = verts + j * 36;
            float x = Get<float>(mesh, v), y = Get<float>(mesh, v + 4), z = Get<float>(mesh, v + 8);
            Point p{x * m[0] + y * m[4] + z * m[8] + m[12], x * m[2] + y * m[6] + z * m[10] + m[14]};
            if (!(std::abs(p.x) <= 65536 && std::abs(p.z) <= 65536)) return false;
            points[j] = room.Place(p);
        }
        uint16_t strip[256];
        std::memcpy(strip, mesh.data() + indices, ni * 2);
        for (size_t j = 0; j < ni; ++j)
            if (strip[j] >= nv) return false;
        if (!emit(mask, points, std::span<const uint16_t>(strip, ni))) return false;
    }
    return true;
}

}  // namespace minimap
