// Rules for New Game+. Work on the slot the game has already loaded and on
// a fresh run in RAM. The normal New Game path owns the save and its signature.
#pragma once

#include <cstdint>
#include <cstring>

namespace ngplus {

// Keep counting clears after the difficulty curve ends. Game info is a signed
// counter in the original code. Ignore malformed negative values.
constexpr unsigned kLastTier = 5;
constexpr uint32_t NextCycle(uint32_t cycle) {
    return cycle == 0x7FFFFFFF ? cycle : cycle < 0x7FFFFFFF ? cycle + 1 : 1;
}
constexpr unsigned Tier(uint32_t cycle) {
    return cycle > 0x7FFFFFFF ? 0 : cycle > kLastTier ? kLastTier : cycle;
}

// Percentages of the same starting stats on every run, never compounded.
struct Scaling {
    unsigned hp, attack;
};
constexpr Scaling Scale(unsigned mode, uint32_t cycle) {
    constexpr Scaling normal[] = {{100, 100}, {110, 105}, {125, 115}, {145, 125}, {155, 130}, {160, 135}};
    constexpr Scaling crazy[] = {{100, 100}, {115, 110}, {140, 125}, {165, 140}, {180, 150}, {190, 155}};
    return (mode == 1 ? crazy : normal)[Tier(cycle)];
}

constexpr bool ScaleEnemy(unsigned type, bool listed) {
    // Crazy Armor's first part contributes to the second part's Bestiary entry.
    if (type == 52) return true;
    // The three zero-HP entries, Golden Bones and the 1/2 base-HP variants
    // have special rules. Leave them and actors outside the Bestiary alone.
    return listed && type != 18 && type != 227 && type != 46 && type != 94 &&
           type != 50 && type != 51 && type != 192 && type != 197 && type != 189 && type != 194;
}

// Use a higher HP factor for early encounters without changing the level
// used for rewards, Devil progression or the Bestiary's level field.
constexpr unsigned HealthRow(unsigned level) {
    return level < 45 ? (level + 45) / 2 : level;
}
constexpr unsigned Health(double baseHP, double factor, Scaling scale) {
    return unsigned(baseHP * factor * scale.hp / 10000 + 0.5);
}
constexpr unsigned Attack(unsigned mode, unsigned power, unsigned factor, Scaling scale) {
    // Trevor has less defense. Use the same progression with a lower starting
    // point. As in the game, Crazy's multiplier follows the rounding bias.
    unsigned reference = mode == 2 ? 45 : 97;
    double adjusted = factor < reference ? (factor + reference) * 0.5 : factor;
    return unsigned((power * adjusted * scale.attack / 10000 + 0.5) * (mode == 1 ? 1.5 : 1.0));
}

constexpr unsigned kSlots = 5, kSlotSize = 0x13EB0;
constexpr unsigned kInfo = 0x90, kInventory = 0x79C, kChart = 0xC2CC, kFlags = 0xC400;
constexpr unsigned kPlayer = 0x2970, kActorSize = 0x238, kParty = 0xAE90;
constexpr unsigned kCapacity = 0xAEAC, kSummon = 0xAEB0, kGold = 0xAEB4, kCount = 0xAEB8;
constexpr unsigned kPockets = 7, kActors = 60;
static_assert(kPlayer + kActorSize * kActors == kParty && kParty + 4 * kPockets == kCapacity);

inline uint32_t Get(const uint8_t* p, unsigned offset = 0) {
    uint32_t v;
    std::memcpy(&v, p + offset, 4);
    return v;
}
inline void Put(uint8_t* p, unsigned offset, uint32_t v) { std::memcpy(p + offset, &v, 4); }

// The replay count belongs to the slot even before its next ending.
inline uint32_t SlotCycle(const uint8_t* slot) {
    const auto cycle = Get(slot, kInfo + 4);
    return Get(slot) && cycle <= 0x7FFFFFFF ? cycle : 0;
}
// Measure with the game's current font and preserve the original height.
constexpr float FitSlotText(float scale, unsigned width, unsigned limit) {
    return width > limit ? scale * limit / width : scale;
}
uint32_t DrawnCycle(unsigned row);

// The clear emblem is per slot (sub_0033DCB0, flag 0x4000000D). Unlocked
// modes, a mode name and the system record of a win do not imply a clear.
// Validate the identifiers before the game's sub_00336310 indexes by them.
inline bool Eligible(const uint8_t* slot) {
    if (!Get(slot) || !(Get(slot, kFlags) & 0x2000)) return false;
    uint32_t mode = Get(slot, kInfo);
    const auto* inv = slot + kInventory;
    if (mode > 2 || Get(inv, kPlayer) != (mode == 2 ? 1u : 0u) || Get(inv, kPlayer + 4)) return false;
    uint32_t count = Get(inv, kCount), capacity = Get(inv, kCapacity);
    if (!count || count > kActors || capacity > kPockets || (mode == 2 && (count != 1 || capacity))) return false;
    uint64_t ids = 1;
    for (unsigned i = 1; i < count; ++i) {
        auto id = Get(inv, kPlayer + i * kActorSize + 4);
        if (!id || id >= kActors || (ids & (1ull << id))) return false;
        ids |= 1ull << id;
    }
    uint64_t party = 1;
    for (unsigned i = 0; i < capacity; ++i) {
        uint32_t id = Get(inv, kParty + i * 4);
        if (!id) continue;  // an empty pocket
        if (id >= kActors || !(ids & (1ull << id)) || (party & (1ull << id))) return false;
        party |= 1ull << id;
    }
    uint32_t active = Get(inv, kSummon);
    return active < kActors && (party & (1ull << active));
}

// The story award assumes its allocator succeeds. In a later cycle even
// the first grant can encounter a full roster, including stored Devils.
inline bool FullRoster(const uint8_t* info, const uint8_t* inv) {
    return Get(info, 4) && Get(inv, kCount) >= kActors;
}

inline int FirstClear(const uint8_t* slots) {
    for (unsigned i = 0; i < kSlots; ++i)
        if (Eligible(slots + i * kSlotSize)) return int(i);
    return -1;
}

// The original name-entry shortcut only uses empty slots, both on
// entry and at confirmation.
inline int Empty(const uint8_t* slots, int from, int step) {
    for (unsigned n = 0; n < kSlots; ++n) {
        from = (from + step + int(kSlots)) % int(kSlots);
        if (!Get(slots + from * kSlotSize)) return from;
    }
    return -1;
}

// Start from the game's own initialization for the source mode. Keep the
// new name, location, clock, story, keys, abilities and discovery flags.
// Only bring back the I.D. abilities already learned, in both representations
// (the ability list and its corresponding player attributes).
inline void Inherit(const uint8_t* slot, uint8_t* info, uint8_t* inv, uint8_t* chart) {
    const uint8_t* old = slot + kInventory;
    Put(info, 4, NextCycle(Get(slot, kInfo + 4)));
    // Equipment, consumables and materials, up to the skill list (sub_00336270).
    std::memcpy(inv, old, 0x430);
    auto attrs = [&](unsigned first, unsigned last) {
        auto offset = kPlayer + first * 4;
        std::memcpy(inv + offset, old + offset, (last - first + 1) * 4);
    };
    attrs(2, 6);     // level, EXP and HP
    attrs(30, 45);   // hearts, permanent stats, weapon, armor, helmet and both accessories
    Put(inv, kGold, Get(old, kGold));
    if (Get(info) == 2) {
        // Trevor cycles through five subweapons (sub_00331670). His choice
        // sits apart from the whip and armor. He has no Innocent Devils.
        uint32_t subweapon = Get(old, kPlayer + 87 * 4);
        if (subweapon >= 364 && subweapon <= 368) attrs(87, 87);
        return;
    }
    // The shard bank, all Devil records (including the store), their party
    // positions and selection, and the chart. The native serializer rebuilds
    // the chart's first two fields from the selected Devil.
    std::memcpy(inv + 0x504, old + 0x504, kPlayer - 0x504);
    constexpr auto firstDevil = kPlayer + kActorSize;
    std::memcpy(inv + firstDevil, old + firstDevil, kCount + 4 - firstDevil);
    std::memcpy(chart + 8, slot + kChart + 8, kFlags - kChart - 8);
    for (unsigned i = 0x430; i < 0x484; i += 4) {
        uint32_t entry = Get(old, i), id = entry & 0xFFFF;
        if (id != 276 && id != 277) continue;  // I.D. Chart and I.D. Evo Crystal
        for (unsigned j = 0x430; j < 0x484; j += 4) {
            if ((Get(inv, j) & 0xFFFF) == id) break;
            if (Get(inv, j)) continue;
            Put(inv, j, entry);
            unsigned attribute = id == 276 ? 71 : 73;
            attrs(attribute, attribute);
            break;
        }
    }
}

// The title route selects both slots on the native Load list. Keep the
// selected source separate from the moving cursor and from the render snapshot.
enum Page : uint8_t { Shortcut, Source, Destination, Confirm };
struct Selection {
    Page page = Page::Source;
    int source = -1;
    bool yes = false;

    bool Choose(const uint8_t* slots, int& cursor) {
        if (cursor < 0 || cursor >= int(kSlots)) return false;
        if (page == Page::Source) {
            if (!Eligible(slots + cursor * kSlotSize)) return false;
            source = cursor;
            cursor = Empty(slots, source, 1);
            if (cursor < 0) cursor = (source + 1) % kSlots;
            page = Page::Destination;
        } else if (page == Page::Destination && cursor != source) {
            yes = !Get(slots + cursor * kSlotSize);  // overwrites start on No
            page = Page::Confirm;
        } else return false;
        return true;
    }

    bool Back(int& cursor) {
        if (page == Page::Confirm) page = Page::Destination;
        else if (page == Page::Destination) {
            cursor = source;
            source = -1;
            page = Page::Source;
        } else return false;
        yes = false;
        return true;
    }
};

bool Unlocked(const uint8_t* base);
void Title(bool plus);

// One-based slot numbers, zero when the control is not being offered.
struct Prompt {
    uint32_t frame;
    uint8_t source, target, mode : 2, tier : 3, empty : 3;
    uint8_t page : 2, occupied : 1, yes : 1;
};
static_assert(sizeof(Prompt) == 8);
Prompt Current();
int TakeFullNotice();  // room with a deferred award, zero if none

}  // namespace ngplus
