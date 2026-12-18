// Rules for New Game+. Work on the slot the game has already loaded and on
// a fresh run in RAM. The normal New Game path owns the save and its signature.
#pragma once

#include <cstdint>
#include <cstring>

namespace ngplus {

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

// The destination must be empty both when the question is asked and on
// confirmation. Stop after one trip around a full list, including on cancel.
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
    uint32_t cycle = Get(slot, kInfo + 4);
    Put(info, 4, cycle < 0x7FFFFFFF ? cycle + 1 : 1);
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

// One-based slot numbers, zero when the control is not being offered.
struct Prompt {
    uint32_t frame;
    uint8_t source, target, mode, empty;
};
Prompt Current();
int TakeFullNotice();  // room with a deferred award, zero if none

}  // namespace ngplus
