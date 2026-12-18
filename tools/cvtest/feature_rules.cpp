// Standalone C++20 tests. No disc, guest code or save files needed.
// clang++ -std=c++20 -Isrc tools/cvtest/feature_rules.cpp -o feature_rules
#include <array>
#include <cassert>
#include <cstdio>
#include <limits>
#include <vector>

#include "common/minimap_model.h"
#include "common/native_quit.h"
#include "common/new_game_plus.h"
#include "common/picture.h"
#include "common/quit_art.h"

namespace {

void SaveRules() {
    using namespace ngplus;
    std::vector<uint8_t> data(kSlots * kSlotSize);
    auto* slot = data.data();
    for (unsigned mask = 0; mask < 1 << kSlots; ++mask) {
        for (int i = 0; i < int(kSlots); ++i) Put(slot, i * kSlotSize, (mask >> i) & 1);
        for (int from = 0; from < int(kSlots); ++from) {
            for (int step : {-1, 1}) {
                int dest = Empty(slot, from, step);
                assert(dest >= -1 && dest < int(kSlots));
                if (mask == (1 << kSlots) - 1) assert(dest == -1);
                else {
                    assert(dest >= 0 && !(mask & (1 << dest)));
                    int i = from;
                    do {
                        i = (i + step + int(kSlots)) % int(kSlots);
                        assert(i == dest || (mask & (1 << i)));
                    } while (i != dest);
                }
            }
        }
    }
    auto* old = slot + kInventory;
    Put(old, kCount, 1);
    assert(!Eligible(slot));
    Put(slot, kFlags, 0x2000);
    assert(Eligible(slot));
    Put(slot, 0, 0);
    assert(!Eligible(slot));
    Put(slot, 0, 1);
    Put(slot, kInfo, 3);
    assert(!Eligible(slot));
    Put(slot, kInfo, 2);
    assert(!Eligible(slot));
    Put(old, kPlayer, 1);
    assert(Eligible(slot));
    Put(old, kCapacity, 1);
    assert(!Eligible(slot));
    Put(slot, kInfo, 1);
    Put(old, kPlayer, 0);
    Put(old, kCount, kActors + 1);
    assert(!Eligible(slot));
    Put(old, kCount, kActors);
    for (unsigned i = 1; i < kActors; ++i) {
        Put(old, kPlayer + i * kActorSize, 2);
        Put(old, kPlayer + i * kActorSize + 4, kActors - i);
    }
    Put(old, kCapacity, kPockets + 1);
    assert(!Eligible(slot));
    Put(old, kCapacity, kPockets);
    Put(old, kParty + 24, 59);
    Put(old, kSummon, 59);
    assert(Eligible(slot));
    Put(old, kParty, 59);
    assert(!Eligible(slot));
    Put(old, kParty, 0);
    Put(old, kSummon, 58);
    assert(!Eligible(slot));
    Put(old, kSummon, 59);
    for (uint32_t invalid : {0u, 4u, 60u, 65u, ~0u}) {
        Put(old, kPlayer + kActorSize + 4, invalid);
        assert(!Eligible(slot));
    }
    Put(old, kPlayer + kActorSize + 4, 59);
    assert(Eligible(slot));

    Put(slot, kInfo + 4, 1);
    Put(slot, kInfo + 8, 987);
    Put(slot, kChart + 4, 57);
    Put(slot, kChart + 8, 11);
    Put(old, 0x430, 0x10000 + 271);
    Put(old, 0x434, 0x10000 + 276);
    Put(old, 0x438, 0x10000 + 277);
    Put(old, 0x484, 0x10000 + 322);
    Put(old, 0x504, 700);
    Put(old, kPlayer + 2 * 4, 42);
    Put(old, kPlayer + 41 * 4, 18);
    for (unsigned a : {66, 71, 73}) Put(old, kPlayer + a * 4, 1);
    Put(old, kGold, 900);
    const auto before = data;
    std::array<uint8_t, 0x20> info{};
    std::array<uint8_t, kFlags - kChart> chart{};
    std::array<uint8_t, 0xAF20> inv{};
    assert(!FullRoster(info.data(), old));
    Put(info.data(), 4, 1);
    assert(FullRoster(info.data(), old));
    Put(old, kCount, kActors - 1);
    assert(!FullRoster(info.data(), old));
    Put(old, kCount, kActors);
    Put(info.data(), 0, 1);
    Put(info.data(), 0x10, 'B');
    Put(inv.data(), 0x430, 0x10000 + 269);
    Inherit(slot, info.data(), inv.data(), chart.data());
    assert(data == before);
    assert(Get(info.data()) == 1 && Get(info.data(), 4) == 2 && !Get(info.data(), 8) && info[16] == 'B');
    assert(Get(inv.data(), kGold) == 900 && Get(inv.data(), kCount) == kActors);
    assert(Get(inv.data(), kPlayer + 2 * 4) == 42 && Get(inv.data(), kPlayer + 41 * 4) == 18);
    assert(Get(inv.data(), 0x430) == 0x10000 + 269 && Get(inv.data(), 0x438) == 0x10000 + 277);
    assert(!Get(inv.data(), kPlayer + 66 * 4) && Get(inv.data(), kPlayer + 71 * 4));
    assert(!Get(inv.data(), 0x484) && Get(inv.data(), 0x504) == 700);
    assert(!Get(chart.data(), 4) && Get(chart.data(), 8) == 11);
    assert(!std::memcmp(inv.data() + kPlayer + kActorSize, old + kPlayer + kActorSize,
                        kCount + 4 - kPlayer - kActorSize));

    Put(old, kPlayer + 87 * 4, 366);
    Put(info.data(), 0, 2);
    inv.fill(0);
    chart.fill(0);
    Put(inv.data(), kPlayer, 1);
    Put(inv.data(), kCount, 1);
    Inherit(slot, info.data(), inv.data(), chart.data());
    assert(Get(inv.data(), kPlayer) == 1 && Get(inv.data(), kCount) == 1 && !Get(inv.data(), kSummon));
    assert(Get(inv.data(), kPlayer + 2 * 4) == 42 && !Get(inv.data(), 0x504) && !Get(chart.data(), 8));
    assert(Get(inv.data(), kPlayer + 87 * 4) == 366);
    Put(old, kPlayer + 87 * 4, 369);
    Put(inv.data(), kPlayer + 87 * 4, 0);
    Inherit(slot, info.data(), inv.data(), chart.data());
    assert(!Get(inv.data(), kPlayer + 87 * 4));
}


void TitleRules() {
    // Both title layouts, with and without Sound Select. The original menu
    // draws the old choice for one tick, then highlights the new choice.
    for (unsigned last : {3u, 4u}) {
        for (unsigned row = 1; row <= last + 1; ++row) {
            for (int step : {-1, 0, 1}) {
                const bool quit = row > last;
                native_quit::TitleCursor cursor{quit, !quit};
                unsigned previous = quit ? 1 : row;
                unsigned next = (previous - 1 + last + step) % last + 1;
                unsigned target = (row - 1 + last + 1 + step) % (last + 1) + 1;
                unsigned choice = cursor.Move(previous, next);
                assert(choice == (target > last ? 1 : target));
                assert(cursor.selected == (target > last));
                assert(cursor.highlight == quit);
                assert(cursor.Move(choice, choice) == choice);
                assert(cursor.highlight == cursor.selected);
            }
        }
        native_quit::TitleCursor cursor{};
        assert(cursor.Move(last, 1) == 1 && cursor.selected && !cursor.highlight);
        assert(cursor.Move(1, last) == last && !cursor.selected && cursor.highlight);
        assert(cursor.Move(last, last) == last && !cursor.highlight);
    }
}

void QuitArtRules() {
    using namespace native_quit::art;
    using native_quit::Brightness;
    using native_quit::Shade;
    assert(Brightness(0) == 0 && Brightness(128) == 128 && Brightness(300) == 128);
    assert(Brightness(0.49f) == 0 && Brightness(0.50f) == 1 && Brightness(-4) == 0);
    assert(Brightness(std::numeric_limits<float>::quiet_NaN()) == 0);
    constexpr uint32_t ink = 0x9ffcb854u;
    assert(Shade(ink, 128) == ink);
    assert(Shade(ink, 64) == 0x9f7e5c2au);
    assert(Shade(ink, 0) == 0x9f000000u);
    Label label;
    assert(&label.At(4.f) == &label.normal);
    label.large.vertices.push_back({0, 0, ink});
    assert(&label.At(1.5f) == &label.normal && &label.At(4.f) == &label.large);
    assert(!Find(0, kTitleInk));
    // A pack with an empty Continue strip cannot supply the u in Quit.
    assert(Compose(kWords[0], 1, [](float, float v, bool) { return v >= 72 ? 0xffffffffu : 0u; }).vertices.empty());
    for (const auto& word : kWords) {
        assert(Find(word.sheet, word.title ? kTitleInk : kPauseInk) == &word);
        assert(!Find(word.sheet, word.title ? kPauseInk : kTitleInk));
        assert(Compose(word, 1, [](float, float, bool) { return 0u; }).vertices.empty());
        assert(Compose(word, 1, [](float, float, bool extra) { return extra ? 0xffffffffu : 0u; }).vertices.empty());
        for (int detail : {0, 1, 2, 3, 4, 8}) {
            bool heading = false;
            auto stamp = Compose(word, detail, [&](float u, float v, bool extra) {
                assert(u >= 0 && u < 256 && v >= 0 && v < 256);
                heading |= extra;
                return 0xff000000u | (uint32_t(v) << 8) | uint32_t(u);
            });
            assert(heading == (word.heading.archive != nullptr));
            assert(stamp.text == word.text && stamp.scale == std::clamp(detail, 1, 4));
            assert(stamp.width * stamp.height < UINT16_MAX);
            assert(!stamp.triangles.empty() && stamp.triangles.size() % 6 == 0);
            for (auto i : stamp.triangles) assert(i < stamp.vertices.size());
            for (auto p : stamp.vertices) assert(p.x < stamp.width && p.y < stamp.height);
        }
    }
    // The first part of both English words comes from the O in Options.
    // The tail belongs below it, never over a bright existing stroke.
    for (bool title : {false, true}) {
        float baseline = title ? 20.f : 18.f;
        assert(Tail(5, baseline, title, 0) >> 24);
        assert(Tail(5, baseline, title, 0xffffffffu) == 0xffffffffu);
        assert(!Tail(5, baseline - 4, title, 0));
        assert(!Tail(20, baseline + 2, title, 0));
    }

    // A missing, short or malformed heading must leave the fallback available.
    std::vector<uint8_t> dar(64 + 256 + 256 * 256);
    auto put = [&](size_t pos, uint32_t n) { std::memcpy(dar.data() + pos, &n, 4); };
    put(16, 2);
    put(48, 23);
    put(52, 2);
    put(56, 16);
    put(60, 256 + 256 * 256);
    assert(HeadingPixels(dar, 23) == dar.data() + 64 + 256);
    assert(!HeadingPixels(dar, 24));
    put(52, 1);
    assert(!HeadingPixels(dar, 23));
    put(52, 2);
    put(56, UINT32_MAX);
    assert(!HeadingPixels(dar, 23));
    put(56, 16);
    dar.pop_back();
    assert(!HeadingPixels(dar, 23));
    put(16, UINT32_MAX);
    assert(!HeadingPixels(dar, 23));
    assert(!HeadingPixels({}, 23));
}

void PictureRules() {
    using cv::Picture;
    auto wide = Picture(3440, 1440, 3440.f / 1440.f);
    assert(wide.right == 3440 && wide.height == 1440 && wide.top == 0);
    auto classic = Picture(960, 540, 4.f / 3.f);
    assert(classic.right == 840 && classic.height == 540 && classic.top == 0);
    auto bars = Picture(1280, 1024, 16.f / 9.f);
    assert(bars.right == 1280 && bars.height == 720 && bars.top == 152);
    auto ultra = Picture(1920, 1080, 64.f / 27.f);
    assert(ultra.right == 1920 && ultra.height == 810 && ultra.top == 135);
    auto odd = Picture(1001, 481, 16.f / 9.f);
    assert(odd.right == 927 && odd.height == 481 && odd.top == 0);
    assert(Picture(0, 720, 16.f / 9.f).height == 0);
}

void MapRules() {
    using namespace minimap;
    constexpr Point directions[] = {{2, 3}, {3, -2}, {-2, -3}, {-3, 2}};
    for (int16_t k = 0; k < 4; ++k) {
        Placement p{1, -1, k};
        auto v = p.Rotate({2, 3});
        assert(v.x == directions[k].x && v.z == directions[k].z);
        auto a = p.Place({0, 0}), b = p.Place({2, 3});
        assert(b.x - a.x == v.x && b.z - a.z == v.z);
    }

    // An in-memory DAR with one model. A single triangle belongs to a child
    // node. Its visibility must also depend on the parent.
    constexpr size_t mesh = 0xA0, vertices = mesh + 0x44 + 48, indices = vertices + 3 * 36;
    constexpr size_t size = indices + 6;
    std::array<uint8_t, 48 + size> dar{};
    auto* m = dar.data() + 48;
    auto write = [](uint8_t* bytes, size_t at, auto v) { std::memcpy(bytes + at, &v, sizeof(v)); };
    write(dar.data(), 0, 0x82734927u);
    write(dar.data(), 16, 1u);
    write(dar.data(), 32, 17u);
    write(dar.data(), 40, 16u);
    write(dar.data(), 44, uint32_t(size));
    assert(Model(dar, 57).empty());
    for (size_t n = 0; n < dar.size(); ++n) assert(Model(Bytes(dar).first(n), 17).empty());
    write(m, 0, 0xFFFF0003u);
    write(m, 8, 0x48u);
    write(m, 0x2C, uint32_t(size));
    write(m, 0x34, 0x88u);
    write(m, 0x88, 0x8Cu);
    write(m, 0x8C, int16_t(-1));
    write(m, 0x40, 2u);
    write(m, 0x20, 1u);
    write(m, 0x24, uint32_t(mesh));
    write(m, 0x48, 1.f);
    write(m, 0x48 + 40, 1.f);
    write(m, mesh, uint32_t(size - mesh));
    write(m, mesh + 0x43, uint8_t(1));
    write(m, mesh + 8, 0x44u);
    write(m, mesh + 0x44 + 12, 3u);
    write(m, mesh + 0x44 + 28, 3u);
    write(m, mesh + 0x44 + 44, 48u);
    write(m, vertices + 36, 1.f);
    write(m, vertices + 72 + 8, 1.f);
    write(m, indices + 2, uint16_t(1));
    write(m, indices + 4, uint16_t(2));
    auto emit = [](uint64_t mask, const Point* p, std::span<const uint16_t> strip) {
        return mask == 3 && strip.size() == 3 && p[strip[1]].x == 1 && p[strip[2]].z == 1;
    };
    auto b = Model(dar, 17);
    assert(Decode(b, {}, emit));
    for (size_t n = 0; n < size; ++n) assert(!Decode(b.first(n), {}, emit));
    const auto good = dar;
    for (auto at : {8u, 0x20u, 0x24u, 0x34u, 0x40u, 0x88u, unsigned(mesh), unsigned(mesh + 8),
                    unsigned(mesh + 0x44 + 12), unsigned(mesh + 0x44 + 28), unsigned(mesh + 0x44 + 44)}) {
        write(m, at, ~0u);
        assert(!Decode(b, {}, emit));
        dar = good;
    }
    write(m, 0x8C, int16_t(1));  // parent cycle
    assert(!Decode(b, {}, emit));
    dar = good;
    write(m, indices, uint16_t(3));
    assert(!Decode(b, {}, emit));
    dar = good;
    write(m, vertices, std::numeric_limits<float>::quiet_NaN());
    assert(!Decode(b, {}, emit));
    dar = good;
    write(dar.data(), 40, 0xFFFFFFF0u);
    assert(Model(dar, 17).empty());
}

}  // namespace

int main() {
    SaveRules();
    TitleRules();
    QuitArtRules();
    PictureRules();
    MapRules();
    std::puts("New Game+, title cursor, Quit artwork, picture and minimap rules passed");
}
