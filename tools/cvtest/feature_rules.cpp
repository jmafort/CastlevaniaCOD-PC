// Standalone C++20 tests. No disc, guest code or save files needed.
// clang++ -std=c++20 -Isrc tools/cvtest/feature_rules.cpp -o feature_rules
#include <array>
#include <cassert>
#include <cstdio>
#include <limits>
#include <vector>

#include "common/minimap_model.h"
#include "common/movie_clock.h"
#include "common/native_quit.h"
#include "common/new_game_plus.h"
#include "common/picture.h"
#include "common/player_options.h"
#include "common/presence_rules.h"
#include "common/quit_art.h"

namespace {

void MovieClockRules() {
    cv::MovieClock clock;
    // No audio device, including a pause entirely between decoder polls.
    assert(clock.Field(900, 0, false) == 900);
    assert(clock.Field(904, 0, false) == 904);
    clock.Pause();
    clock.Pause();  // more than one pad reader may observe the same focus loss
    assert(clock.Field(1144, 0, false) == 904);
    assert(clock.Field(1146, 0, false) == 906);

    // A new film takes its own origin. 10 ms mixer blocks must not jitter a
    // steady display, even when the 32-bit hardware count wraps.
    clock = {};
    constexpr uint32_t start = UINT32_MAX - 3;
    constexpr uint64_t base = 12345678901ull;
    for (unsigned i = 0; i <= 60; ++i)
        assert(clock.Field(start + i, base + (i * 5 / 3) * 480, false) == start + i);
    clock.Pause();
    assert(clock.Field(start + 75, base + 48000, true) == start + 60);
    assert(clock.Field(start + 295, base + 48000, true) == start + 60);
    assert(clock.Field(start + 302, base + 49600, false) == start + 62);
    clock.Pause();
    assert(clock.Field(start + 542, base + 49600, false) == start + 62);
    assert(clock.Field(start + 543, base + 50400, false) == start + 63);

    // Either device can lag. Bound the error without going backwards.
    for (uint32_t step : {760u, 840u}) {
        clock = {};
        uint32_t previous = 0;
        for (uint32_t i = 0; i <= 3600; ++i) {
            uint32_t field = clock.Field(i, i * step, false);
            uint32_t target = (i * step + 400) / 800;
            assert(field >= previous && field <= target + 2 && field + 2 >= target);
            previous = field;
        }
    }
    clock = {};
    clock.Field(0, 0, false);
    clock.Field(2, 1600, false);
    for (unsigned i = 3; i <= 12; ++i) assert(clock.Field(i, 1600, false) <= 4);
    assert(clock.Field(13, 1760, false) == 4);
    for (unsigned i = 14; i <= 40; ++i) clock.Field(i, 1760, false);
    auto tail = clock.Field(41, 1760, false);
    assert(tail > 4 && clock.Field(43, 1760, false) == tail + 2);
    assert(clock.Field(45, 3360, false) == tail + 4);
}

void PlayerRules() {
    using namespace player_options;
    assert(AddHP(998, 1) == 999 && AddHP(999, 50) == 1049);
    assert(AddHP(1049, -50) == 999 && AddHP(9990, 50) == 9999);
    assert(AddHP(100, -120) == 0 && AddHP(1, INT32_MAX) == kMaxHP);
    assert(Room(9990, kMaxHP, kHpGrant) == 9 && Room(kMaxHP, kMaxHP, kHpGrant) == 0);
    assert(Room(100, kMaxGold, kGoldGrant) == 10000 && Room(9999996, kMaxGold, kGoldGrant) == 3);
    assert(Room(UINT32_MAX, kMaxGold, kGoldGrant) == 0);
    for (unsigned factor : {1u, 2u, 5u, 10u}) {
        assert(Reward(0, factor) == 0);
        assert(Reward(23, factor) == 23 * factor);
        assert(GoldChange(23, 100, factor, true) == 23 * int(factor));
        assert(GoldChange(23, 100, factor, false) == 23);
        assert(GoldChange(-10, 100, factor, true) == -10);
        assert(GoldChange(0, 100, factor, true) == 0);
    }
    assert(Reward(1000000, 10) == 9999999);
    assert(GoldChange(INT32_MAX, 0, 10, true) == kMaxGold);
    assert(GoldChange(2, kMaxGold - 3, 10, true) == 3);
    assert(GoldChange(2, kMaxGold, 5, true) == 0);
    assert(GoldChange(2, UINT32_MAX, 2, true) == 0);
    assert(GoldChange(2, kMaxGold, 1, true) == 2); // leave the original clamp to the game
    assert(PlayerLuck(0, kLuck, false) && PlayerLuck(0, kBaseLuck, true));
    assert(!PlayerLuck(0, kBaseLuck, false) && !PlayerLuck(0, kHealth, true));
    assert(!PlayerLuck(5, kLuck, true) && !PlayerLuck(5, kBaseLuck, true));
    assert(Protected(0, 6, 5, true, false, false));
    assert(Protected(0, 32, 5, false, true, false));
    assert(Protected(5, 6, 5, false, false, true));
    assert(!Protected(0, 6, 0, false, false, true));
    assert(!Protected(3, 6, 5, true, true, true));
    assert(!Protected(5, 6, 5, true, true, false));
    assert(!Protected(0, 5, 5, true, true, true));
    enabled = true;
    health = hearts = devil = luck = true;
    gold_multiplier = 5;
    multiplier = 10;
    pending = Grant::Gold;
    Reset();
    assert(!enabled && !health && !hearts && !devil && multiplier == 1 && pending == Grant::None);
    assert(!luck && gold_multiplier == 1);
}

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
    // A cycle is visible before the next clear, independently of
    // difficulty. Ignore stale data in empty slots and signed garbage.
    assert(SlotCycle(slot) == 0);
    for (uint32_t n : {1u, 5u, 6u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu}) {
        Put(slot, kInfo + 4, n);
        Put(slot, 0, 0);
        assert(SlotCycle(slot) == 0);
        Put(slot, 0, 1);
        assert(SlotCycle(slot) == (n <= 0x7FFFFFFFu ? n : 0u));
    }
    Put(slot, kInfo + 4, 0);
    for (unsigned width : {0u, 1u, 42u, 43u, 44u, 86u, 87u, 88u, 150u}) {
        for (unsigned limit : {43u, 87u}) {
            const float scale = FitSlotText(0.8f, width, limit);
            assert(scale > 0 && scale <= 0.8f);
            assert(scale * width <= 0.8f * limit + 0.001f);
            if (width <= limit) assert(scale == 0.8f);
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


void BalanceRules() {
    using namespace ngplus;
    static_assert(Tier(0) == 0 && Tier(5) == 5 && Tier(6) == 5 && Tier(0x7FFFFFFF) == 5);
    static_assert(NextCycle(5) == 6 && NextCycle(0x7FFFFFFF) == 0x7FFFFFFF);
    static_assert(Tier(~0u) == 0 && NextCycle(~0u) == 1);
    assert(!ScaleEnemy(7, false) && ScaleEnemy(7, true) && ScaleEnemy(52, false));
    for (unsigned id : {18, 46, 50, 51, 94, 189, 192, 194, 197, 227}) assert(!ScaleEnemy(id, true));
    for (unsigned level = 1; level <= 99; ++level) {
        assert(HealthRow(level) >= level && HealthRow(level) <= 99);
        if (level >= 45) assert(HealthRow(level) == level);
    }
    assert(HealthRow(1) == 23 && HealthRow(11) == 28 && HealthRow(44) == 44);
    constexpr unsigned normalHP[] = {0, 108, 123, 142, 152, 157};
    constexpr unsigned crazyHP[] = {0, 133, 162, 191, 208, 219};
    for (unsigned cycle = 1; cycle <= 7; ++cycle) {
        auto n = Scale(0, cycle), c = Scale(1, cycle), t = Scale(2, cycle);
        assert(n.hp == t.hp && n.attack == t.attack);
        assert(c.hp > n.hp && c.attack > n.attack);
        assert(Health(35, 280, n) == normalHP[Tier(cycle)]);
        assert(Health(35, 330, c) == crazyHP[Tier(cycle)]);
        for (unsigned power : {80, 90, 100, 125}) {
            for (unsigned factor = 1; factor <= 218; ++factor) {
                assert(Attack(2, power, factor, t) <= Attack(0, power, factor, n));
                if (factor >= 97) assert(Attack(2, power, factor, t) == Attack(0, power, factor, n));
                for (unsigned mode = 0; mode < 3; ++mode) {
                    auto now = Attack(mode, power, factor, Scale(mode, cycle));
                    auto next = Attack(mode, power, factor, Scale(mode, cycle + 1));
                    assert(now <= next && (cycle < 5 || now == next));
                }
            }
        }
    }
    assert(Attack(0, 100, 7, Scale(0, 1)) == 55 && Attack(0, 100, 7, Scale(0, 5)) == 70);
    assert(Attack(1, 100, 18, Scale(1, 1)) == 95 && Attack(1, 100, 18, Scale(1, 5)) == 134);
    assert(Attack(2, 100, 7, Scale(2, 1)) == 27 && Attack(2, 100, 7, Scale(2, 5)) == 35);
    // Crazy Armor is the sum of its two separately rounded phases. Dracula
    // is above the adjustment threshold, even in the first cycle.
    auto n = Scale(0, 1), c = Scale(1, 5);
    assert(Health(550, 320, n) + Health(400, 320, n) == 3344);
    assert(Health(1000, 750, n) == 8250 && Health(1000, 1150, c) == 21850);
}

void TitleRules() {
    using namespace native_quit;
    for (unsigned last : {3u, 4u}) {
        for (bool unlocked : {false, true}) {
            struct Row { unsigned index; Extra extra; };
            std::vector<Row> rows;
            if (unlocked) rows.push_back({1, Extra::Plus});
            for (unsigned i = 1; i <= last; ++i) rows.push_back({i, Extra::None});
            rows.push_back({1, Extra::Quit});
            for (int i = 0; i < int(rows.size()); ++i) {
                for (int step : {-1, 0, 1}) {
                    auto [previous, extra] = rows[i];
                    TitleCursor cursor{extra};
                    auto [target, selected] = rows[(i + step + rows.size()) % rows.size()];
                    unsigned next = (previous - 1 + last + step) % last + 1;
                    assert(cursor.Move(previous, next, unlocked) == target);
                    assert(cursor.selected == selected && cursor.highlight == extra);
                    assert(cursor.Move(target, target, unlocked) == target && cursor.highlight == selected);
                }
            }
        }
    }
}

void PickerRules() {
    using namespace ngplus;
    for (int from = 0; from < int(kSlots); ++from) {
        std::vector<uint8_t> data(kSlots * kSlotSize);
        auto* slots = data.data();
        auto* source = slots + from * kSlotSize;
        Put(source, 0, 1);
        Put(source, kInventory + kCount, 1);
        Selection pick;
        int i = from;
        assert(FirstClear(slots) == -1 && !pick.Choose(slots, i));
        Put(source, kFlags, 0x2000);
        assert(FirstClear(slots) == from);
        for (unsigned mask = 0; mask < 1 << kSlots; ++mask) {
            for (int j = 0; j < int(kSlots); ++j)
                if (j != from) Put(slots, j * kSlotSize, (mask >> j) & 1);
            assert(pick.Choose(slots, i) && i != from && pick.source == from);
            int free = Empty(slots, from, 1);
            assert(i == (free < 0 ? (from + 1) % int(kSlots) : free));
            for (i = 0; i < int(kSlots); ++i) {
                if (i == from) assert(!pick.Choose(slots, i));
                else {
                    assert(pick.Choose(slots, i) && pick.page == Confirm);
                    assert(pick.yes == !(mask & (1 << i)));
                    assert(pick.Back(i) && pick.page == Destination && !pick.yes);
                }
            }
            assert(pick.Back(i) && i == from && pick.page == Source && !pick.Back(i));
        }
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
    for (int scale : {1, 2, 4}) {
        auto plus = Compose(kPlus, scale, [](float u, float v, bool extra) {
            assert(u >= 0 && u < 110 && v >= 0 && v < 24 && !extra);
            return 0xffffffffu;
        });
        assert(!plus.triangles.empty() && plus.width * plus.height < UINT16_MAX);
        for (auto i : plus.triangles) assert(i < plus.vertices.size());
        assert(PlusInk(118, 12) && PlusInk(113, 12) && !PlusInk(113, 4));
    }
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

void PresenceRules() {
    using namespace presence;
    // what a state reads as; a map without a name still reads as play
    auto play = [](int map, int level, uint32_t mode, bool paused) {
        return Describe({State::kPlay, map, level, mode, paused});
    };
    assert((Describe({State::kTitle}) == Activity{"Title screen", ""}));
    assert(Describe({}).details.empty());
    assert((play(5, 3, 0, false) == Activity{"Abandoned Castle", "Lv 3"}));
    assert((play(6, 99, 1, true) == Activity{"Dracula's Castle (Crazy)", "Lv 99 | Paused"}));
    assert((play(13, 1, 2, true) == Activity{"Baljhet Mountains (Trevor)", "Paused"}));
    assert((play(2, 0, 0, false) == Activity{"Garibaldi Temple", ""}));
    assert(play(5, 100, 0, false).state.empty() && play(5, -1, 0, false).state.empty());
    for (int map = -128; map < 128; ++map) {
        const bool named = (map >= 2 && map <= 6) || (map >= 8 && map <= 11) || map == 13;
        assert(!!AreaName(map) == named);
        assert(play(map, 1, 0, false).details == (named ? AreaName(map) : "Exploring"));
    }

    assert(!ValidAppId(AppId("", "")));
    assert(ValidAppId(AppId("", "12345678901234567")));
    assert(ValidAppId(AppId("12345678901234567", "")));
    assert(!ValidAppId(AppId("invalid", "12345678901234567")));
    assert(HasEvent(R"({"evt":"READY"})", "READY"));
    assert(HasEvent("{\"evt\" :\n \"READY\"}", "READY"));
    assert(!HasEvent(R"({"evt":null})", "READY"));
    assert(!HasEvent(R"({"evt":"READY_AGAIN"})", "READY"));
    assert(!HasEvent(R"({"evt":"READY)", "READY"));
    assert(ValidAppId("12345678901234567") && ValidAppId("12345678901234567890"));
    for (const char* bad : {"", "1234567890123456", "123456789012345678901", "1234567890123456x", "12345678901234567 "})
        assert(!ValidAppId(bad));
    assert(Quote("a\"b\\c\n") == "\"a\\\"b\\\\c \"");

    // messages, as they may arrive: in pieces, several at once, or none of Discord's
    int32_t op = 0;
    std::string body, in, two = Message(kFrame, "{}") + Message(kPing, "");
    for (size_t i = 0; i < 10; ++i) {
        assert(Take(in, op, body) == Took::kNone);
        in += two[i];
    }
    assert(Take(in, op, body) == Took::kOne && op == kFrame && body == "{}" && in.empty());
    in = two;
    assert(Take(in, op, body) == Took::kOne && op == kFrame);
    assert(Take(in, op, body) == Took::kOne && op == kPing && body.empty() && in.empty());
    for (int32_t size : {-1, kMaxBody + 1, std::numeric_limits<int32_t>::max()}) {
        in = Message(kFrame, "{}");
        std::memcpy(&in[4], &size, 4);
        assert(Take(in, op, body) == Took::kBad);
    }
    in = Hello("12345678901234567");
    assert(Take(in, op, body) == Took::kOne && op == kHandshake && body == "{\"v\":1,\"client_id\":\"12345678901234567\"}");
    in = Set({"Aiolon Ruins", ""}, "icon", 1700000000, 42, 7);
    assert(Take(in, op, body) == Took::kOne && op == kFrame);
    assert(body == "{\"cmd\":\"SET_ACTIVITY\",\"nonce\":\"7\",\"args\":{\"pid\":42,\"activity\":{\"details\":"
                   "\"Aiolon Ruins\",\"timestamps\":{\"start\":1700000000},\"assets\":{\"large_image\":\"icon\","
                   "\"large_text\":\"Unofficial fan-made PC port\"}}}}");

    // at most one update in 15 seconds, the last of quick changes always sent, a new connection told again
    Schedule s;
    const Activity a{"Aiolon Ruins", "Lv 9"}, b{"Aiolon Ruins", "Lv 9 | Paused"};
    assert(!s.Due({}, 0) && s.Due(a, 0));
    s.Sent(a, 0);
    assert(!s.Due(a, 60000) && !s.Due(b, 14999) && s.Due(b, 15000));
    s.Reset();
    assert(s.Due(a, 1));

    // Linux: the first folder set, then the Flatpak's and the Snap's in it
    auto paths = SocketPaths([](const char* n) -> const char* {
        return std::strcmp(n, "XDG_RUNTIME_DIR") == 0 ? "/run/user/1000/" : "/elsewhere";
    });
    assert(paths.size() == 30 && paths[0] == "/run/user/1000/discord-ipc-0" && paths[9] == "/run/user/1000/discord-ipc-9");
    assert(paths[10] == "/run/user/1000/app/com.discordapp.Discord/discord-ipc-0");
    assert(paths[20] == "/run/user/1000/snap.discord/discord-ipc-0");
    assert(SocketPaths([](const char*) -> const char* { return nullptr; })[0] == "/tmp/discord-ipc-0");
}

}  // namespace

int main() {
    MovieClockRules();
    PlayerRules();
    SaveRules();
    BalanceRules();
    TitleRules();
    PickerRules();
    QuitArtRules();
    PictureRules();
    MapRules();
    PresenceRules();
    std::puts("Movie clock, player options, New Game+, title cursor, Quit artwork, picture, minimap and Discord status rules passed");
}
