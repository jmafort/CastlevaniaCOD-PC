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

void Row(bool title, int y, bool selected);
void Ask(bool title);
void Cancel();
bool Active();
bool Pad(const input::Pad& pad);
}  // namespace native_quit
