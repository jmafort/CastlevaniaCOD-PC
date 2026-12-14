#pragma once

namespace input { struct Pad; }

// The retail menu owns the cursor and animates the highlight. The port supplies the translated
// label and consumes input while the confirmation is up.
namespace native_quit {
void Row(bool title, int y, bool selected);
void Ask(bool title);
void Cancel();
bool Active();
bool Pad(const input::Pad& pad);
}  // namespace native_quit
