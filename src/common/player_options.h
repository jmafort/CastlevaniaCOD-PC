#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>

namespace player_options {

constexpr unsigned kMaxHP = 9999, kMaxGold = 9999999;
constexpr unsigned kHealth = 6, kHearts = 32, kBaseLuck = 37, kLuck = 38, kGold = 111;
constexpr unsigned kHpGrant = 50, kGoldGrant = 10000;
enum class Grant { None, Gold, Health };

// Only the in-game menu writes these. Continuous effects are read by the
// game thread. A button press is consumed by a single update of the live game.
inline std::atomic<bool> health{}, hearts{}, devil{}, luck{};
inline std::atomic<unsigned> multiplier{1}, gold_multiplier{1};
inline std::atomic<Grant> pending{Grant::None};
inline std::atomic<bool> enabled{};
inline std::atomic<unsigned> gold{}, maximum{}; // feedback for the two grant buttons

inline void Reset() {
    enabled = false;
    health = hearts = devil = luck = false;
    multiplier = gold_multiplier = 1;
    pending = Grant::None;
    gold = maximum = 0;
}

constexpr uint32_t AddHP(uint32_t value, int32_t delta) {
    return uint32_t(std::clamp<int64_t>(int64_t(value) + delta, 0, kMaxHP));
}

constexpr unsigned Room(unsigned value, unsigned limit, unsigned amount) {
    return value < limit ? std::min(amount, limit - value) : 0;
}

constexpr uint32_t Reward(uint32_t exp, uint32_t times) {
    return uint32_t(std::min<uint64_t>(uint64_t(exp) * times, 9999999));
}

constexpr int32_t GoldChange(int32_t amount, unsigned balance, unsigned times, bool pickup) {
    if (!pickup || amount <= 0 || times <= 1) return amount;
    if (balance >= kMaxGold) return 0;
    return int32_t(std::min<uint64_t>(uint64_t(amount) * times, kMaxGold - balance));
}

constexpr bool PlayerLuck(unsigned actor, unsigned stat, bool dropOrStatus) {
    return actor == 0 && (stat == kLuck || (dropOrStatus && stat == kBaseLuck));
}

constexpr bool Protected(unsigned actor, unsigned stat, unsigned summon, bool hp, bool mp, bool id) {
    if (actor == 0) return (hp && stat == kHealth) || (mp && stat == kHearts);
    return id && actor == summon && stat == kHealth;
}

} // namespace player_options
