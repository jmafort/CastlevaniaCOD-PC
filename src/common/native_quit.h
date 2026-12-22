#pragma once

#include <cstdint>

namespace input { struct Pad; }

// The retail menu owns the cursor and animates the highlight. The port supplies the translated
// label and consumes input while the confirmation is up.
namespace native_quit {
// Both extra rows use the native New Game index. Its accept action is
// intercepted for Quit and starts a fresh run with the Load picker for Plus.
// The title draws the previous choice for one frame after each move.
enum class Extra : uint8_t { None, Plus, Quit };
struct TitleCursor {
    Extra selected = Extra::None;
    Extra highlight = Extra::None;

    uint32_t Move(uint32_t previous, uint32_t next, bool unlocked) {
        highlight = selected;
        if (previous == next) return next;
        selected = Extra::None;
        // Up from the first native row and Down from the last both
        // cross the extra rows. In display order the wrap is now
        // Options (or Sound Select), Quit, [New Game+], New Game.
        if (highlight == Extra::Quit) {
            if (next != 2) return next;  // Up to the last native row
            if (unlocked) selected = Extra::Plus;
            return 1;
        }
        if (highlight == Extra::Plus) {
            if (next != 2) selected = Extra::Quit;
            return 1;
        }
        if (previous == 1 && next >= 3) {
            selected = unlocked ? Extra::Plus : Extra::Quit;
            return 1;
        }
        if (previous >= 3 && next == 1) selected = Extra::Quit;
        return next;
    }
};

// The title draws through the game's black fade even before and after input.
constexpr uint8_t Brightness(float value) {
    return !(value > 0) ? 0 : value >= 128.f ? 128 : uint8_t(value + .5f);
}

constexpr uint32_t Shade(uint32_t color, uint8_t light) {
    if (light == 128) return color;
    uint32_t rb = (color & 0x00ff00ffu) * light / 128;
    uint32_t g = (color & 0x0000ff00u) * light / 128;
    return (color & 0xff000000u) | (rb & 0x00ff00ffu) | (g & 0x0000ff00u);
}

void Row(bool title, int y, bool selected, int plusY = 0, bool plusSelected = false);
void Ask(bool title);
void Cancel();
bool Active();
bool Pad(const input::Pad& pad);
}  // namespace native_quit
