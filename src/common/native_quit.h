#pragma once

#include <cstdint>

namespace input { struct Pad; }

// The retail menu owns the cursor and animates the highlight. The port supplies the translated
// label and consumes input while the confirmation is up.
namespace native_quit {
// The title takes a copy of its row before handling input. Keep Quit on that
// same schedule for drawing, even though input already targets the next row.
// The game itself always sees a valid one-based index (1 while on Quit).
struct TitleCursor {
    bool selected = false;
    bool highlight = false;

    uint32_t Move(uint32_t previous, uint32_t next) {
        highlight = selected;
        if (previous == next) return next;
        if (selected) {
            selected = false;
            return next == 2 ? 1 : next;  // Down to New Game, Up to Options or Sound Select
        }
        if ((previous == 1 && next >= 3) || (previous >= 3 && next == 1)) {
            selected = true;
            return 1;
        }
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

void Row(bool title, int y, bool selected);
void Ask(bool title);
void Cancel();
bool Active();
bool Pad(const input::Pad& pad);
}  // namespace native_quit
