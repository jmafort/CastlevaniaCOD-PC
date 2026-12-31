// Keyboard play on port 1, and a scripted pad for unattended test runs.
//
// The keyboard is read only while the game window is in front, and adds to a real controller on the same port
// rather than replacing it. Port 1 always reports a controller, so the game can be played with the keyboard alone.
// Its keys at first (keys.h: the launcher's Controls page changes them, key_<name> in the settings file):
//
//   WASD left stick         arrows right stick (camera)    numpad 8 2 4 6 d-pad
//   K or Space  A (jump)    J  X (attack)                  L  B         I  Y
//   Q  left trigger         E  right trigger               Z  white     C  black
//   Enter  Start            Backspace  Back                Left Shift  sprint (L3)    Tab  speed-up (R3)
//   Start and Back (Enter and Backspace) held a second, with title_combo set: back to the title (TitleCombo)
//
// CV_PAD_SCRIPT="<ms>:<button>[+<button>...][:<hold ms>],..." presses buttons at times measured from the game's
// first read of the pad (default hold 150 ms). A time ending in f counts the game's frames instead, its hold too
// ("120f:a:10f", default hold 9 frames), so a run does not drift when frames take longer. Buttons: up down left
// right start back a b x y black white lt rt l3 r3 (the sticks clicked in: l3+r3 opens the settings menu, as on a
// controller) lsu lsd lsl lsr (left stick) rsu rsd rsl rsr (right stick). "@file"
// reads the same entries from a file, one per line or comma separated.
//
// CV_PAD_LIVE=<folder> plays turn by turn: the game waits at its pad read for <folder>\cmd-<n>.txt (n from 1, written
// whole and ended by a newline: the game reads it until it has that), presses its entries as CV_PAD_SCRIPT does,
// times from the command's start ("<ms>:wait" only waits), then writes state-<n>.json (telemetry.cpp) and
// done-<n>.txt and waits for the next, and rooms.json (every map's rooms) once the game has its room table. The window
// need not be in front. Live entries can also be
//   0:warp=<map>.<room>[.<entry>]     Hector sent to that room at the command's start (game/warp.cpp)
//   0:heal                            his HP back to full at the command's start
//   0:playtime=<seconds>              the pause menu's play time set to that (game/hooks.cpp)
//   0:poke=<va>/<value>               a 32-bit value written to guest memory (va in hex, the value as C reads it)
//   0:devil=<id>/<offset>/<value>     an int32 of the Innocent Devil with that ID written, its record found by the
//                                     ID in this release's (telemetry.cpp PokeDevil; offset in hex, the value as C
//                                     reads it): an error when no record has the ID
//   0:textfill=<id>/<name>            the text of ID <id> given with its %s filled by the text of ID <name>
//                                     (translation.cpp; a steal's words as for that item); 0/0 ends it
//   0:memcopy=<to>/<from>/<bytes>     guest memory copied (all in hex): a state a test needs that its save lacks
//   0:capture                         the frame after the command's start into XBE_CAPTURE_DIR, as F3 captures one:
//                                     each draw's state and textures (the SDK's gpu/d3d12.cpp)
//   0:unplug, 0:plug                  the virtual controller unplugged, plugged in again
//   0:click=<control>                 the settings menu's control of that name clicked (CV_MENU_STATE, menu.cpp)
//   0:menuscroll                      the settings menu's page scrolled to its end (telemetry menu_scroll)
//   0:menudrag=<dx>/<dy>              the settings menu dragged by its title bar that far, in the window's pixels, as
//                                     a mouse drags it (menu.cpp MenuDrag)
//   0:menukey=<vk>                    that key pressed for the settings menu's key that waits (menu.cpp MenuKey;
//                                     Windows' keyboard state is a real key's alone)
//   0:menumouse=<control>/<button>    a mouse button (left, right, middle) clicked on the settings menu's control,
//                                     as ImGui and the menu's own reading of the keys both see it (menu.cpp MenuMouse)
//   0:blur=<after>/<for>              with CV_TEST_FOCUS=shown: from <after> ms after the command's start, for <for>
//                                     ms, the window counted as not in front (PauseFocused): the pause on focus loss
//                                     holds the game at its pad read meanwhile, as a player's switching away does
// With XBE_VIRTUAL_PAD=1 the presses go to the SDK's virtual controller (core/input.cpp), which the game reads through
// SDL as it reads a real one: SDL's mapping, the PS2 layout and the stick response take them, a frame later, and the
// rumble the game sends reaches it (telemetry "vpad"). XBE_VIRTUAL_PAD=2 adds its twin, one controller seen twice
// (Twin).
//   0:walk=<x>/<z>[/<r>]:<hold>       the bot (bot.cpp) walks him there; fight[=<r>] fights the enemies near
//                                     him. The command ends once its goals are done, or at the hold at most
//   0:guard=<r>                       on those walks, the bot fights an enemy that comes within r first
//   0:set=<setting>=<value>           a setting changed at the command's start, as the in-game menu changes it
//                                     (display_mode, width, height, render_percent, anisotropic_filtering,
//                                     widescreen, widescreen_aspect, vsync, fps_cap, hdr, hdr_peak_nits,
//                                     hdr_scene_nits, a game option such as lament_save, or a keyboard key as
//                                     key_a=74/32, its two keys' codes, keys.h): the renderer takes it
//                                     after the frame it presents; hdr_dump=1 has the next HDR frame written to
//                                     XBE_HDR_DUMP's folder (gpu/d3d12.cpp); test_rumble_mute=left|right|off
//                                     makes that motor of the game's rumble 0 from then on (KeyboardRumble). One
//                                     read only at the start (texture_pack_size, button_layout) is an error: give
//                                     it with --set instead. texture_pack is live: every texture is asked again
//   <t>:ls=<x>/<y>, rs=<x>/<y>        a stick part way, -1 to 1
// <va>:<bytes>[,...] in <folder>\dump.txt (or CV_PAD_LIVE_DUMP) also saves those guest memory ranges at each
// command's end, as mem-<n>-<va>.bin.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "kernel/memory.h"
#include "audio/audio.h"
#include "xdk/d3d8.h"

#include "keys.h"
#include "native_quit.h"
#include "release.h"

namespace fs = std::filesystem;

namespace kernel {
[[noreturn]] void Relaunch(const char* exe);  // the SDK's kernel/kernel.h (its x86 header clashes with windows.h's min)
}

extern std::atomic<bool> g_closing;  // below: the window is closing
extern std::atomic<bool> g_wide_trace_frame;  // widescreen.cpp: log the next frame's draws
std::string GameStateJson();         // telemetry.cpp
std::string RoomListJson();          // telemetry.cpp
void TelemetryFrame(const input::Pad& p);        // telemetry.cpp
void RequestWarp(int map, int room, int entry);  // game/warp.cpp
extern std::atomic<bool> g_test_boom_fade, g_test_weapon_fade;
int RoomId();                                    // telemetry.cpp: map * 256 + room
bool Testing();                                  // below: a test drives this game
std::string TestSwitch(const char* name);        // below: a test's switch, empty unless a test drives this game

namespace {

// tests: a motor of the game's rumble made 0 (KeyboardRumble), a fight's red control. One word, so that a pad read on
// another thread sees the motor and its room together: 0 nothing muted; else the motor in its low two bits (1 the
// left, 2 the right) and either 4 (in any room) or its room's map * 256 + room shifted left by 8. CV_TEST_RUMBLE_MUTE=
// left|right from the start (TestsInit), in room 5.12 (the knights' fight) or CV_TEST_RUMBLE_MUTE_ROOM's (<map>.<room>,
// each 0 to 255, or any); the live set=test_rumble_mute=left|right|off from then on, in any room. Only in a game a test
// drives (Testing); nothing is muted without them
std::atomic<uint32_t> g_test_rumble_mute{0};
constexpr uint32_t kMuteAnyRoom = 4;
int MuteMotor(const std::string& v) { return v == "left" ? 1 : v == "right" ? 2 : 0; }
uint32_t MuteWord(int motor, int room) {  // room -1: any
    return motor ? uint32_t(motor) | (room < 0 ? kMuteAnyRoom : uint32_t(room) << 8) : 0;
}
// "<map>.<room>" (each 0 to 255) as map * 256 + room, "any" as -1; -2 when it is neither
int MuteRoom(const std::string& v) {
    if (v == "any") return -1;
    unsigned map = 0, room = 0;
    char end = 0;
    if (std::sscanf(v.c_str(), "%u.%u%c", &map, &room, &end) != 2 || map > 255 || room > 255) return -2;
    return int(map * 256 + room);
}

}  // namespace
extern std::atomic<uint32_t> g_mouse_input_frame;
void HealPlayer();                               // telemetry.cpp
void SetPlayTime(uint32_t seconds);              // telemetry.cpp
void PokeGuest(uint32_t va, uint32_t value);     // telemetry.cpp
void PokeDevil(uint32_t id, uint32_t offset, int32_t value);  // telemetry.cpp
void TextFill(uint32_t id, uint32_t name);       // translation.cpp
bool PlayCameraFree();                           // telemetry.cpp: the play camera up, nothing over it
bool CaptureLockTilt();
void LockMousePitch(float rise);
void LockStickPitch(int16_t vertical);
bool TurnPlayCamera(float heading, float pitch); // telemetry.cpp: the play camera turned by the mouse
void CopyGuest(uint32_t to, uint32_t from, uint32_t bytes);
void MenuClick(const std::string& name);         // menu.cpp
void MenuScrollEnd();                            // menu.cpp
void MenuDrag(float dx, float dy);               // menu.cpp
void MenuKey(uint32_t vk);                       // menu.cpp
void MenuMouse(const std::string& control, int button);  // menu.cpp
void MenuLanguage(const std::string& code);      // menu.cpp
struct BotGoal {                                 // bot.cpp
    bool fight;
    float x, z, radius;
};
void BotStart(const std::vector<BotGoal>& goals, float guard);
bool BotBusy();
void BotStop();
void ClearBotGoals();
void BotPad(input::Pad& p);

// Hector's sprint speed, in percent of his walk: 0 off, 125, 150, 200 (the settings file's sprint; game/hooks.cpp)
uint32_t g_sprint = 0;
// the sprint stays on through Hector's stops, until the next click (the settings file's sprint_stays)
bool g_sprint_stays = false;
// the speed-up's speed, times the game's own: 0 off, 2, 4 (the settings file's speed_up). R3 or Tab turns it on and off
uint32_t g_speed_up = 2;
// Back and Start held together go back to the title (the settings file's title_combo; TitleCombo)
bool g_title_combo = false;
// the mouse turns the camera, its buttons press what they are set to (the settings file's mouse_camera; MouseCamera),
// this many percent as fast as at first (mouse_sensitivity)
bool g_mouse_camera = false;
uint32_t g_mouse_sensitivity = 100;

namespace {

HWND g_hwnd = nullptr;

enum : uint16_t { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kStart = 0x10, kBack = 0x20, kL3 = 0x40, kR3 = 0x80 };
enum { kA, kB, kX, kY, kBlack, kWhite, kLT, kRT };

// a key held; a mouse button only while the mouse is the game's (mouse_camera: MouseCamera, below)
bool Down(int vk) {
    if (cv::MouseButton(uint32_t(vk)) && !app::MouseCaptured()) return false;
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

// each input's two keys (keys.h), first | second << 16: the defaults, then the settings file's at the start
// (SettingsLoad, game_info.cpp) and as the launcher kept open changes them (SettingsWatch)
struct Keys {
    std::atomic<uint32_t> v[cv::kKeyInputCount];
    static uint32_t Default(int i) { return cv::kKeyInputs[i].keys[0] | uint32_t(cv::kKeyInputs[i].keys[1]) << 16; }
    Keys() {
        for (int i = 0; i < cv::kKeyInputCount; i++) v[i] = Default(i);
    }
} g_keys;

// one of the input's keys held
bool KeyDown(int input) {
    uint32_t k = g_keys.v[input].load(std::memory_order_relaxed);
    uint32_t first = k & 0xFFFF, second = k >> 16;
    return (first && Down(int(first))) || (second && Down(int(second)));
}

// key_<name> = <keys> (keys.h's ParseKeys): that input's keys, logged when not its defaults or changed; false for a
// setting that is none
bool SetKeys(const std::string& setting, const std::string& value) {
    int input = cv::KeyInputOf(setting);
    if (input < 0) return false;
    uint16_t k[2];
    cv::ParseKeys(value, k);
    uint32_t keys = k[0] | uint32_t(k[1]) << 16;
    bool defaults = keys == Keys::Default(input);
    if (g_keys.v[input].exchange(keys) != keys || !defaults)
        LOGR("keyboard: %s = %u, %u%s", setting.c_str(), k[0], k[1], defaults ? " (its defaults)" : "");
    return true;
}

bool Focused() {
    HWND fg = GetForegroundWindow();
    if (!fg || !g_hwnd) return false;
    DWORD a = 0, b = 0;
    GetWindowThreadProcessId(fg, &a);
    GetWindowThreadProcessId(g_hwnd, &b);
    return a == b;
}

// tests (CV_TEST_FOCUS=shown, in a game a test drives: TestsInit): the pause on focus loss acts in that game too, its
// window counted in front while it is shown, as a player's window takes the focus when it is shown (XBE_BACKGROUND
// keeps a test's from ever having it). Only the pause asks this: the keys and the mouse go by the real focus
bool g_test_focus_shown = false;
// and the live entry blur=<after>/<for>: from <after> ms after its command's start, for <for> ms, the window counted
// as not in front (a player switching away and back), steady clock ms; only with CV_TEST_FOCUS=shown
std::atomic<int64_t> g_test_blur_from{0}, g_test_blur_to{0};

int64_t SteadyMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

// the game window in front, for the pause on focus loss (KeyboardPad)
bool PauseFocused() {
    if (!g_test_focus_shown) return Focused();
    if (int64_t now = SteadyMs(); now >= g_test_blur_from.load() && now < g_test_blur_to.load()) return false;
#ifdef _WIN32
    return g_hwnd && IsWindowVisible(g_hwnd);
#else
    return g_hwnd && IsWindow(g_hwnd);  // Linux's window is shown as it is made (no handover)
#endif
}

// a stick under 1/32 of its throw from centre is at rest: 4 of the PS2's 128, a quarter of the game's own dead zone
void Rest(int16_t& x, int16_t& y) {
    constexpr float kRest = 1024;
    if (float(x) * float(x) + float(y) * float(y) < kRest * kRest) x = y = 0;
}

// a stick axis the other way: -32768 has no positive, so it goes to 32767
int16_t Flip(int16_t v) { return int16_t(-std::max<int>(v, -32767)); }

// one stick axis from two inputs' keys, full deflection
int16_t Axis(int neg, int pos) {
    int v = (KeyDown(pos) ? 32767 : 0) - (KeyDown(neg) ? 32767 : 0);
    return int16_t(v);
}

void Keyboard(input::Pad& p) {
    if (!Focused()) return;
    using namespace cv;
    if (KeyDown(kKeyDpadUp)) p.buttons |= kUp;
    if (KeyDown(kKeyDpadDown)) p.buttons |= kDown;
    if (KeyDown(kKeyDpadLeft)) p.buttons |= kLeft;
    if (KeyDown(kKeyDpadRight)) p.buttons |= kRight;
    if (KeyDown(kKeyStart)) p.buttons |= kStart;
    if (KeyDown(kKeyBack)) p.buttons |= kBack;
    auto press = [&](int slot, bool on) { if (on) p.analog[slot] = 0xFF; };
    press(kA, KeyDown(kKeyA));
    press(kX, KeyDown(kKeyX));
    press(kB, KeyDown(kKeyB));
    press(kY, KeyDown(kKeyY));
    press(kWhite, KeyDown(kKeyWhite));
    press(kBlack, KeyDown(kKeyBlack));
    press(kLT, KeyDown(kKeyLT));
    press(kRT, KeyDown(kKeyRT));
    // the keyboard wins over a centred stick, a moved stick keeps its value
    int16_t lx = Axis(kKeyMoveLeft, kKeyMoveRight), ly = Axis(kKeyMoveDown, kKeyMoveUp);
    int16_t rx = Axis(kKeyCameraLeft, kKeyCameraRight), ry = Axis(kKeyCameraDown, kKeyCameraUp);
    if (lx) p.lx = lx;
    if (ly) p.ly = ly;
    if (rx) p.rx = rx;
    if (ry) p.ry = ry;
}

struct Step {
    int64_t at, until;  // ms, or frames
    bool frames;
    uint16_t buttons;
    uint32_t analog;  // bit per analog slot
    int16_t lx, ly, rx, ry;
    int map = -1, room = 0, entry = 0;  // warp=<map>.<room>[.<entry>]: live commands send Hector there at their start
    bool goal = false, heal = false;    // walk=, fight (bot.cpp) and heal, live commands too
    int64_t play_time = -1;             // playtime=<seconds>: the pause menu's play time set
    std::vector<uint32_t> pokes;        // poke=<va>/<value>: va, value pairs
    std::vector<uint32_t> devils;       // devil=<id>/<offset>/<value>: triples
    int64_t fill = -1, fill_name = 0;   // textfill=<id>/<name>
    std::vector<uint32_t> copies;       // memcopy=<to>/<from>/<bytes>: triples
    bool capture = false;               // capture, a live command's too
    int plug = -1;                      // unplug 0, plug 1: the virtual controller
    std::string click;                  // click=<control>: the settings menu's
    bool menu_scroll = false;           // menuscroll: the settings menu's page scrolled to its end
    bool menu_drag = false;             // menudrag=<dx>/<dy>: the settings menu dragged by its title bar
    uint32_t menu_key = 0;              // menukey=<vk>: a key for the settings menu's key that waits
    std::string menu_mouse;             // menumouse=<control>/<button>: a mouse click on the settings menu's control
    int64_t blur_after = -1, blur_for = 0;  // blur=<after>/<for>: the window not in front for a while (tests)
    int mouse_button = 0;
    float drag_x = 0, drag_y = 0;
    float mouse_x = 0, mouse_y = 0;     // mouse=<x>/<y>: the mouse moved so many counts each frame it is held
    float wheel = 0;                    // wheel=<notches>: its wheel turned so many notches each frame it is held
    BotGoal bot{};
    float guard = 0;  // guard=<r>, for the bot's walks
    std::string set;  // set=<setting>=<value>
};

// "-0.5/1" as a stick: x and y from -1 to 1
void Stick(const std::string& v, int16_t& x, int16_t& y) {
    float fx = 0, fy = 0;
    std::sscanf(v.c_str(), "%f/%f", &fx, &fy);
    auto axis = [](float f) { return int16_t(std::lround(32767 * (std::max)(-1.0f, (std::min)(1.0f, f)))); };
    x = axis(fx);
    y = axis(fy);
}

std::vector<Step> ParseScript(std::string text) {
    std::vector<Step> steps;
    for (char& c : text)
        if (c == '\n' || c == '\r') c = ',';
    std::stringstream all(text);
    std::string entry;
    while (std::getline(all, entry, ',')) {
        if (entry.empty() || entry[0] == '#') continue;
        std::stringstream e(entry);
        std::string at, names, hold;
        std::getline(e, at, ':');
        std::getline(e, names, ':');
        std::getline(e, hold, ':');
        if (at.empty() || names.empty()) continue;
        Step s{std::atoll(at.c_str()), 0, at.back() == 'f', 0, 0, 0, 0, 0, 0};
        s.until = s.at + (hold.empty() ? (s.frames ? 9 : 150) : std::atoll(hold.c_str()));  // atoll stops at the f
        std::stringstream n(names);
        std::string b;
        while (std::getline(n, b, '+')) {
            if (b == "up") s.buttons |= kUp;
            else if (b == "down") s.buttons |= kDown;
            else if (b == "left") s.buttons |= kLeft;
            else if (b == "right") s.buttons |= kRight;
            else if (b == "start") s.buttons |= kStart;
            else if (b == "back") s.buttons |= kBack;
            else if (b == "l3") s.buttons |= kL3;  // the sticks clicked in
            else if (b == "r3") s.buttons |= kR3;
            else if (b == "a") s.analog |= 1u << kA;
            else if (b == "b") s.analog |= 1u << kB;
            else if (b == "x") s.analog |= 1u << kX;
            else if (b == "y") s.analog |= 1u << kY;
            else if (b == "black") s.analog |= 1u << kBlack;
            else if (b == "white") s.analog |= 1u << kWhite;
            else if (b == "lt") s.analog |= 1u << kLT;
            else if (b == "rt") s.analog |= 1u << kRT;
            else if (b == "lsu") s.ly = 32767;
            else if (b == "lsd") s.ly = -32767;
            else if (b == "lsl") s.lx = -32767;
            else if (b == "lsr") s.lx = 32767;
            else if (b == "rsu") s.ry = 32767;
            else if (b == "rsd") s.ry = -32767;
            else if (b == "rsl") s.rx = -32767;
            else if (b == "rsr") s.rx = 32767;
            else if (b.rfind("warp=", 0) == 0) std::sscanf(b.c_str() + 5, "%d.%d.%d", &s.map, &s.room, &s.entry);
            else if (b.rfind("ls=", 0) == 0) Stick(b.substr(3), s.lx, s.ly);
            else if (b.rfind("rs=", 0) == 0) Stick(b.substr(3), s.rx, s.ry);
            else if (b.rfind("mouse=", 0) == 0) std::sscanf(b.c_str() + 6, "%f/%f", &s.mouse_x, &s.mouse_y);
            else if (b.rfind("wheel=", 0) == 0) s.wheel = std::strtof(b.c_str() + 6, nullptr);
            else if (b == "heal") s.heal = true;
            else if (b.rfind("playtime=", 0) == 0) s.play_time = std::strtoll(b.c_str() + 9, nullptr, 10);
            else if (b.rfind("poke=", 0) == 0) {
                char* end = nullptr;
                uint32_t va = std::strtoul(b.c_str() + 5, &end, 16);
                if (end && *end == '/') s.pokes.insert(s.pokes.end(), {va, uint32_t(std::strtoul(end + 1, nullptr, 0))});
            } else if (b.rfind("devil=", 0) == 0) {
                char* end = nullptr;
                uint32_t id = std::strtoul(b.c_str() + 6, &end, 10), offset = 0;
                if (end && *end == '/') offset = std::strtoul(end + 1, &end, 16);
                if (end && *end == '/')
                    s.devils.insert(s.devils.end(), {id, offset, uint32_t(std::strtol(end + 1, nullptr, 0))});
                else
                    LOGE("live: %s is not devil=<id>/<offset>/<value>", b.c_str());
            } else if (b.rfind("textfill=", 0) == 0) {
                unsigned id = 0, name = 0;
                if (std::sscanf(b.c_str() + 9, "%u/%u", &id, &name) == 2) s.fill = id, s.fill_name = name;
                else LOGE("live: %s is not textfill=<id>/<name>", b.c_str());
            } else if (b.rfind("memcopy=", 0) == 0) {
                unsigned to = 0, from = 0, n = 0;
                if (std::sscanf(b.c_str() + 8, "%x/%x/%x", &to, &from, &n) == 3) s.copies.insert(s.copies.end(), {to, from, n});
            }
            else if (b == "capture") s.capture = true;
            else if (b == "menuscroll") s.menu_scroll = true;
            else if (b.rfind("menukey=", 0) == 0)
                s.menu_key = uint32_t(std::strtoul(b.c_str() + 8, nullptr, 0));
            else if (b.rfind("menudrag=", 0) == 0)
                s.menu_drag = std::sscanf(b.c_str() + 9, "%f/%f", &s.drag_x, &s.drag_y) == 2;
            else if (b.rfind("menumouse=", 0) == 0) {
                std::string v = b.substr(10);
                size_t slash = v.rfind('/');
                std::string button = slash == std::string::npos ? "left" : v.substr(slash + 1);
                s.menu_mouse = v.substr(0, slash);
                s.mouse_button = button == "right" ? 1 : button == "middle" ? 2 : 0;
                if (button != "left" && button != "right" && button != "middle")
                    LOGE("live: %s is not menumouse=<control>/left|right|middle", b.c_str());
            }
            else if (b.rfind("click=", 0) == 0) s.click = b.substr(6);
            else if (b.rfind("blur=", 0) == 0) {
                long long after = 0, span = 0;
                if (std::sscanf(b.c_str() + 5, "%lld/%lld", &after, &span) == 2 && after >= 0 && span > 0)
                    s.blur_after = after, s.blur_for = span;
                else
                    LOGE("live: %s is not blur=<after ms>/<for ms>", b.c_str());
            }
            else if (b == "unplug") s.plug = 0;
            else if (b == "plug") s.plug = 1;
            else if (b.rfind("guard=", 0) == 0) s.guard = float(std::atof(b.c_str() + 6));
            else if (b.rfind("set=", 0) == 0) s.set = b.substr(4);
            else if (b.rfind("walk=", 0) == 0) {
                s.goal = true;
                s.bot = {false, 0, 0, 150};
                std::sscanf(b.c_str() + 5, "%f/%f/%f", &s.bot.x, &s.bot.z, &s.bot.radius);
            } else if (b == "fight" || b.rfind("fight=", 0) == 0) {
                s.goal = true;
                s.bot = {true, 0, 0, 2500};
                if (b.size() > 6) std::sscanf(b.c_str() + 6, "%f", &s.bot.radius);
            }
        }
        steps.push_back(s);
    }
    return steps;
}

// set=<setting>=<value>: the setting's field changed as menu.cpp changes it, nothing saved
void ApplySetting(const std::string& entry) {
    size_t eq = entry.find('=');
    if (eq == std::string::npos) return;
    std::string key = entry.substr(0, eq), value = entry.substr(eq + 1);
    // read once at the start (the size the pack's pictures load at): changed here it would only seem to be, so a test
    // asking for it fails (cvtest takes an error line as the step's)
    if (key == "texture_pack_size") {
        LOGE("live: %s applies from the next start, not here", key.c_str());
        return;
    }
    uint32_t n = uint32_t(std::strtoul(value.c_str(), nullptr, 10));
    bool on = value == "true" || value == "1";
    app::Settings& st = app::Get();
    if (key == "display_mode") {
        static const char* const kModes[] = {"fullscreen", "borderless", "windowed"};
        for (uint32_t i = 0; i < 3; i++)
            if (value == kModes[i]) st.display_mode = app::DisplayMode(i);
        app::ApplyDisplay();
    } else if (key == "width" || key == "height") {
        (key == "width" ? st.width : st.height) = n;
        app::ApplyDisplay();
    } else if (key == "render_percent") st.render_percent = n;
    else if (key == "anisotropic_filtering") st.aniso = n;
    else if (key == "widescreen") st.widescreen = on;
    else if (key == "widescreen_aspect") st.widescreen_aspect = app::WideAspectSetting(n);
    else if (key == "boom_weapon_fade") g_test_weapon_fade = on;
    else if (key == "boom_fade") g_test_boom_fade = on;
    else if (key == "test_rumble_mute") {  // tests: a motor muted from now on, in any room (KeyboardRumble)
        if (!Testing()) {
            LOGE("live: test_rumble_mute refused: no test drives this game (Testing)");
            return;
        }
        if (value != "left" && value != "right" && value != "off") {
            LOGE("live: test_rumble_mute=%s is not left, right or off", value.c_str());
            return;
        }
        g_test_rumble_mute.store(MuteWord(MuteMotor(value), -1), std::memory_order_relaxed);
    }
    else if (key == "vsync") st.vsync = on;
    else if (key == "fps_cap") st.fps_cap = n;
    else if (key == "hdr") st.hdr = on;
    else if (key == "hdr_peak_nits") st.hdr_peak_nits = n;
    else if (key == "hdr_scene_nits") st.hdr_scene_nits = n;
    else if (key == "hdr_dump") {  // tests: the next HDR frame written to XBE_HDR_DUMP's folder (gpu/d3d12.cpp)
        if (const char* dir = std::getenv("XBE_HDR_DUMP")) std::ofstream(std::filesystem::path(dir) / "dump") << "1";
    } else if (SetKeys(key, value)) {  // a keyboard key: key_<name>=<first>/<second> (keys.h)
    } else {
        auto it = std::find_if(app::kGame.options.begin(), app::kGame.options.end(),
                               [&](const app::Option& o) { return key == o.key; });
        if (it == app::kGame.options.end()) {
            LOGR("live: no setting %s", key.c_str());
            return;
        }
        if (it->flag) *it->flag = on;
        else *it->value = n;
    }
    LOGR("live: %s = %s", key.c_str(), value.c_str());
}

const std::vector<Step>& Script() {
    static const std::vector<Step> steps = [] {
        const char* v = std::getenv("CV_PAD_SCRIPT");
        if (!v || !*v) return std::vector<Step>{};
        std::string text = v;
        if (text[0] == '@') {
            std::ifstream f(text.substr(1));
            std::stringstream ss;
            ss << f.rdbuf();
            text = ss.str();
        }
        return ParseScript(text);
    }();
    return steps;
}

// a test's mouse moves (mouse=) and wheel turns (wheel=), taken with the mouse's own by MouseCamera, which a test's
// window behind the others does not get (the mouse is held only in front); once a frame, as the game reads the pad
// more often than that
std::atomic<float> g_test_mouse_x{0}, g_test_mouse_y{0}, g_test_wheel{0};
int64_t g_test_mouse_frame = -1;

// ms and frames since the script or command started
void Press(input::Pad& p, const std::vector<Step>& steps, int64_t ms, int64_t frames, bool buttons_only = false) {
    bool mouse_frame = !buttons_only && frames != g_test_mouse_frame;
    if (!buttons_only) g_test_mouse_frame = frames;
    for (const Step& s : steps) {
        int64_t now = s.frames ? frames : ms;
        if (now < s.at || now >= s.until) continue;
        p.buttons |= s.buttons;
        if (buttons_only) continue;
        if (s.mouse_x && mouse_frame) g_test_mouse_x.fetch_add(s.mouse_x, std::memory_order_relaxed);
        if (s.mouse_y && mouse_frame) g_test_mouse_y.fetch_add(s.mouse_y, std::memory_order_relaxed);
        if (s.wheel && mouse_frame) g_test_wheel.fetch_add(s.wheel, std::memory_order_relaxed);
        for (int i = 0; i < 8; i++)
            if (s.analog >> i & 1) p.analog[i] = 0xFF;
        if (s.lx) p.lx = s.lx;
        if (s.ly) p.ly = s.ly;
        if (s.rx) p.rx = s.rx;
        if (s.ry) p.ry = s.ry;
    }
}

using Clock = std::chrono::steady_clock;

int64_t MsSince(Clock::time_point t) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t).count();
}

void Scripted(input::Pad& p, bool buttons_only = false) {
    const auto& steps = Script();
    if (steps.empty()) return;
    static const Clock::time_point start = Clock::now();
    static const uint32_t start_frame = d3d::Swaps();
    Press(p, steps, MsSince(start), int64_t(d3d::Swaps() - start_frame), buttons_only);
}

// this start is the game started again by itself (the SDK's kernel::Relaunch adds --relaunched)
bool Relaunched() {
#ifdef _WIN32
    return std::wcsstr(GetCommandLineW(), L"--relaunched") != nullptr;
#else
    std::ifstream f("/proc/self/cmdline", std::ios::binary);
    std::string all((std::istreambuf_iterator<char>(f)), {});
    return all.find(std::string("--relaunched")) != std::string::npos;
#endif
}

// CV_PAD_LIVE: the command running, its entries and when it is over
struct Live {
    std::filesystem::path dir;
    int n = 0;
    bool running = false;
    std::vector<Step> steps;
    Clock::time_point start;
    uint32_t start_frame = 0;
    int64_t end_ms = 0, end_frames = 0;  // over when both are reached, or once the bot's goals are done
    bool goals = false;
};

Live& LiveState() {
    static Live live = [] {
        Live l;
        if (const char* v = std::getenv("CV_PAD_LIVE"); v && *v) l.dir = v;
        // the game started again in the same run (back to the title, TitleCombo; --relaunched): the commands go on
        // from the last one, and one it was in the middle of is done as this start reads the pad. Only then: a first
        // start may find its first command already there (cvtest writes it as soon as the game is up)
        std::error_code ec;
        if (Relaunched()) {
            for (int n = 1; !l.dir.empty() && fs::exists(l.dir / ("cmd-" + std::to_string(n) + ".txt"), ec); n++) l.n = n;
            if (l.n && !fs::exists(l.dir / ("done-" + std::to_string(l.n) + ".txt"), ec)) l.running = true;
        }
        return l;
    }();
    return live;
}

bool LiveOn() { return !LiveState().dir.empty(); }

// the ranges in <folder>\dump.txt (read at each command's end, so they can change while the game runs) or
// CV_PAD_LIVE_DUMP, written beside the done file
void LiveDump(const Live& l) {
    std::string spec;
    if (std::ifstream f(l.dir / "dump.txt"); f) std::getline(f, spec);
    else if (const char* v = std::getenv("CV_PAD_LIVE_DUMP")) spec = v;
    std::stringstream all(spec);
    std::string e;
    while (std::getline(all, e, ',')) {
        size_t colon = e.find(':');
        if (colon == std::string::npos) continue;
        uint32_t va = uint32_t(std::stoul(e.substr(0, colon), nullptr, 0));
        uint32_t bytes = uint32_t(std::stoul(e.substr(colon + 1), nullptr, 0));
        if (!mem::IsCommitted(va)) continue;
        char name[48];
        snprintf(name, sizeof(name), "mem-%d-%08X.bin", l.n, va);
        std::ofstream(l.dir / name, std::ios::binary).write(reinterpret_cast<const char*>(mem::Base() + va), bytes);
    }
}

// the game reads the pad on more than one thread: one at a time takes a command, the others wait with it
std::mutex g_live_m;

// at each pad read: the command over, its done file; no command, wait here for the next
void LiveWait() {
    std::lock_guard lock(g_live_m);
    Live& l = LiveState();
    bool timed_out = MsSince(l.start) >= l.end_ms && int64_t(d3d::Swaps() - l.start_frame) >= l.end_frames;
    if (l.running && (timed_out || (l.goals && !BotBusy()))) {
        if (l.goals) BotStop();  // what is left timed out
        LiveDump(l);
        std::ofstream(l.dir / ("state-" + std::to_string(l.n) + ".json")) << GameStateJson() << "\n";
        static bool rooms = false;  // the map screen's room table, once it is there
        if (!rooms) {
            std::string list = RoomListJson();
            if (!list.empty()) std::ofstream(l.dir / "rooms.json") << list << "\n";
            rooms = !list.empty();
        }
        std::ofstream(l.dir / ("done-" + std::to_string(l.n) + ".txt")) << l.n << "\n";
        l.running = false;
    }
    while (!l.running && !g_closing && !(g_hwnd && !IsWindow(g_hwnd))) {
        std::filesystem::path cmd = l.dir / ("cmd-" + std::to_string(l.n + 1) + ".txt");
        std::error_code ec;
        if (std::filesystem::exists(cmd, ec)) {
            std::string text;
            if (std::ifstream f(cmd); f) {
                std::stringstream ss;
                ss << f.rdbuf();
                text = ss.str();
            }
            // cvtest renames the command in whole, ended by a newline; a read that got less (on Windows the file can
            // be held a moment after its rename, by a scanner) is tried again rather than taken as a command of
            // nothing, which would be done at once with none of its entries
            if (text.empty() || text.back() != '\n') {
                Sleep(20);
                continue;
            }
            l.steps = ParseScript(text);
            l.end_ms = l.end_frames = 0;
            for (const Step& s : l.steps) {
                int64_t& end = s.frames ? l.end_frames : l.end_ms;
                end = (std::max)(end, s.until);  // windows.h defines max
            }
            std::vector<BotGoal> goals;
            float guard = 0;
            for (const Step& s : l.steps) {
                if (s.map >= 0) RequestWarp(s.map, s.room, s.entry);
                if (s.heal) HealPlayer();
                // the entries that write the game's memory or its play time: only in a game a test drives (Testing),
                // never in one whose live folder came after its start
                bool writes = !s.pokes.empty() || !s.devils.empty() || s.fill >= 0 || !s.copies.empty() || s.play_time >= 0;
                if (writes && !Testing()) {
                    LOGE("live: poke, devil, textfill, memcopy and playtime refused: no test drives this game (Testing)");
                } else if (writes) {
                    for (size_t i = 0; i + 1 < s.pokes.size(); i += 2) PokeGuest(s.pokes[i], s.pokes[i + 1]);
                    for (size_t i = 0; i + 2 < s.devils.size(); i += 3) PokeDevil(s.devils[i], s.devils[i + 1], int32_t(s.devils[i + 2]));
                    if (s.fill >= 0) TextFill(uint32_t(s.fill), uint32_t(s.fill_name));
                    for (size_t i = 0; i + 2 < s.copies.size(); i += 3) CopyGuest(s.copies[i], s.copies[i + 1], s.copies[i + 2]);
                    if (s.play_time >= 0) SetPlayTime(uint32_t(s.play_time));
                }
                if (s.blur_after >= 0 && !g_test_focus_shown) {
                    LOGE("live: blur refused: the pause on focus loss acts in a test's game only with CV_TEST_FOCUS=shown");
                } else if (s.blur_after >= 0) {  // tests: the window away from the front a while (PauseFocused)
                    int64_t from = SteadyMs() + s.blur_after;
                    g_test_blur_to = 0;
                    g_test_blur_from = from;
                    g_test_blur_to = from + s.blur_for;
                    LOGR("live: the window counted as not in front from %lld ms for %lld ms (blur)",
                         (long long)s.blur_after, (long long)s.blur_for);
                }
                if (s.capture) gpu::g_capture = true, g_wide_trace_frame = true;  // as the F10 menu's capture
                if (s.plug >= 0) input::VirtualPlug(s.plug == 1);
                if (!s.click.empty()) MenuClick(s.click);
                if (s.menu_scroll) MenuScrollEnd();
                if (s.menu_drag) MenuDrag(s.drag_x, s.drag_y);
                if (s.menu_key) MenuKey(s.menu_key);
                if (!s.menu_mouse.empty()) MenuMouse(s.menu_mouse, s.mouse_button);
                if (!s.set.empty()) ApplySetting(s.set);
                if (s.goal) goals.push_back(s.bot);
                guard = (std::max)(guard, s.guard);
            }
            l.goals = !goals.empty();
            if (l.goals) BotStart(goals, guard);
            l.n++;
            l.start = Clock::now();
            l.start_frame = d3d::Swaps();
            // a new count of frames: the command before may have ended on its own frame 0, which a mouse or wheel
            // entry on this one's first frame would otherwise be taken for, and dropped (Press)
            g_test_mouse_frame = -1;
            l.running = true;
            break;
        }
        Sleep(20);
    }
}

}  // namespace

// The tests' one gate, decided once, at the game's start (TestsInit, from GameInit, asks first: before the game runs).
// Testing(): a test drives this game, CV_PAD_LIVE naming a folder that is there then (tools/cvtest makes it before it
// starts the game). Only then do the tests' switches act: CV_TEST_EVO_ONE_PICKUP and CV_TEST_SKIP_DULLAHAN_GLOW
// (game/hooks.cpp), CV_TEST_BOT_NO_ATTACK (bot.cpp), CV_TEST_RUMBLE_MUTE, CV_TEST_FOCUS and CV_RUMBLE_TRACE (here),
// CV_TEXT_PIN, CV_TEXT_TRACE (translation.cpp) and the live entries that write the game's memory (poke, devil,
// textfill, memcopy, playtime, set=test_rumble_mute): a player's game started from a shell that still has one of them
// set plays as ever.
// Observed(): Testing(), or the state recorded (CV_TELEMETRY names a file): only then do the read-only observations
// run (the Dullahan's glow, game/hooks.cpp; a movie's uploads, movies.cpp; the PC messages as read, pc_text.cpp),
// otherwise each is a branch on this cached flag. A CV_PAD_LIVE whose folder is not there leaves the gate off; the
// live channel still waits for its commands there (LiveOn), so a runner can make the folder once the game has logged
// that it plays as a player's ("live": "late", tools/cvtest).
bool Testing() {
    static const bool on = [] {
        const char* v = std::getenv("CV_PAD_LIVE");
        std::error_code ec;
        return v && *v && fs::is_directory(fs::path(v), ec);
    }();
    return on;
}

bool Observed() {
    static const bool on = Testing() || [] {
        const char* v = std::getenv("CV_TELEMETRY");
        return v && *v;
    }();
    return on;
}

// a test's switch (an environment variable): its value in a game a test drives, empty otherwise (and unset). Its users
// take only the values they name ("1", "left", ...): "0", empty or anything else is off
std::string TestSwitch(const char* name) {
    const char* v = Testing() ? std::getenv(name) : nullptr;
    return v ? v : "";
}

// the game's start (setup.cpp GameInit): the gate decided and said, and the switches read at the start
void TestsInit() {
    const char* live = std::getenv("CV_PAD_LIVE");
    if (Testing()) LOGR("tests: a test drives this game (CV_PAD_LIVE %s)", live);
    else if (live && *live) LOGR("tests: no test drives this game: CV_PAD_LIVE's folder %s is not there", live);
    if (!Testing() && Observed()) LOGR("tests: the state recorded (CV_TELEMETRY), no test driving: observations only");
    if (int motor = MuteMotor(TestSwitch("CV_TEST_RUMBLE_MUTE"))) {
        std::string at = TestSwitch("CV_TEST_RUMBLE_MUTE_ROOM");
        int room = at.empty() ? 5 * 256 + 12 : MuteRoom(at);
        if (room == -2) LOGE("tests: CV_TEST_RUMBLE_MUTE_ROOM=%s is not <map>.<room> or any: nothing muted", at.c_str());
        else g_test_rumble_mute.store(MuteWord(motor, room), std::memory_order_relaxed);
    }
    if (TestSwitch("CV_TEST_FOCUS") == "shown") {
        g_test_focus_shown = true;
        LOGR("tests: the pause on focus loss acts, the window in front while it is shown (CV_TEST_FOCUS)");
    }
}

// the settings file changed by another program, the launcher kept open beside the game: what the in-game menu
// changes at once (HDR and its levels, render scale, filtering, widescreen, vsync, the game's options) changes here
// too, and the launcher's language, which the menu speaks, looked for about twice a second; a change is taken once the file has stood a look unchanged, not mid-write.
// The rest (the pack, the button sheet, the window's mode and size, the graphics card) waits for the next start
void SettingsWatch() {
    static const std::filesystem::path file = app::ExeDir() / app::kGame.settings;
    static std::filesystem::file_time_type seen{}, pending{};
    static bool started = false;
    static std::map<std::string, std::string> values;
    static uint32_t frames = 0;
    if (frames++ % 30) return;
    std::error_code ec;
    auto t = std::filesystem::last_write_time(file, ec);
    if (ec || (started && t == seen)) return;
    if (started && t != pending) {
        pending = t;
        return;
    }
    std::map<std::string, std::string> now;
    std::ifstream f(file);
    auto trim = [](std::string s) {
        size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
        return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
    };
    for (std::string line; std::getline(f, line);) {
        size_t eq = line.find('=');
        if (eq == std::string::npos || line.empty() || line[0] == '#' || line[0] == '[') continue;
        std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'')) v = v.substr(1, v.size() - 2);
        now[k] = v;
    }
    if (now.empty()) return;
    seen = pending = t;
    if (started) {
        static const char* kLive[] = {"hdr", "hdr_peak_nits", "hdr_scene_nits", "render_percent",
                                      "anisotropic_filtering", "widescreen", "widescreen_aspect", "vsync"};
        std::vector<std::string> taken;  // the settings taken from the file: the game's next save leaves them be
        // a key the launcher put back to its defaults: no longer in the file (keys.h)
        for (const auto& [k, v] : values) {
            int input = cv::KeyInputOf(k);
            if (input >= 0 && !now.count(k)) {
                SetKeys(k, std::to_string(cv::kKeyInputs[input].keys[0]) + "/" + std::to_string(cv::kKeyInputs[input].keys[1]));
                taken.push_back(k);
            }
        }
        for (const auto& [k, v] : now) {
            auto it = values.find(k);
            if (it != values.end() && it->second == v) continue;
            if (SetKeys(k, v)) {
                taken.push_back(k);
                continue;
            }
            if (k == "launcher_language") {  // the settings menu speaks the launcher's
                MenuLanguage(v);
                continue;
            }
            bool live = std::find_if(std::begin(kLive), std::end(kLive), [&](const char* s) { return k == s; }) !=
                        std::end(kLive);
            bool option = !live && k != "texture_pack" && k != "texture_pack_size" &&
                          std::find_if(app::kGame.options.begin(), app::kGame.options.end(),
                                       [&](const app::Option& o) { return k == o.key; }) != app::kGame.options.end();
            if (live || option) {
                ApplySetting(k + "=" + v);
                taken.push_back(k);
            }
        }
        app::Adopt(taken);  // what was taken is the file's: the game's next save leaves it as the file has it
    }
    values = std::move(now);
    started = true;
}

bool MenuOpen();                     // menu.cpp
void MenuToggle();                   // menu.cpp
void MenuWindow();                   // menu.cpp
extern bool g_pause_on_focus_loss;   // menu.cpp
void MoviesPause();                  // movies.cpp
extern bool g_ps2_stick;             // menu.cpp
extern bool g_invert_camera_x;       // menu.cpp
extern bool g_invert_camera_y;       // menu.cpp
extern uint32_t g_button_layout;     // texpack.cpp
std::atomic<bool> g_closing{false};  // the window is closing: a paused game lets go

// Hector's sprint (game/hooks.cpp): a click of L3, the left stick pressed in, or of its key (Left Shift at first)
// starts it; the move stick let go for a moment (10 frames, a sixth of a second, so a turn through the middle keeps
// it) ends it, as do the settings menu and the sprint set off. L3 with R3 is the settings menu's, not a sprint's. The game has no use of its own for
// either stick's click, in either button layout. With sprint_stays (issue 27) a click turns it on and the next one
// off, and it stays on through his stops, the settings menu and the rooms in between, so each walk is a sprint: L3's
// click is then its letting go, with R3 not held at any time while it was down, as the speed-up's click is R3's
std::atomic<bool> g_sprinting{false};
static std::atomic<bool> g_reset_sprint_edges{false}, g_reset_speed_edges{false};

// the move stick pushed past the game's own dead zone (16 of the PS2's 128)
bool Moving(const input::Pad& p) {
    constexpr float kMove = 4500;
    return float(p.lx) * float(p.lx) + float(p.ly) * float(p.ly) > kMove * kMove;
}

void Sprint(const input::Pad& p, bool menu) {
    static std::atomic<bool> l3_was{false}, shift_was{false}, spoiled{false};
    static std::atomic<int64_t> idle_since{-1};  // the frame the stick has been at rest since, -1 moving
    bool l3 = (p.buttons & kL3) != 0, r3 = (p.buttons & kR3) != 0;
    bool shift = Focused() && KeyDown(cv::kKeySprint);
    if (g_reset_sprint_edges.exchange(false)) {
        l3_was = l3;
        shift_was = shift;
        spoiled = l3;
        idle_since = -1;
    }
    bool l3_before = l3_was.exchange(l3), shift_clicked = !shift_was.exchange(shift) && shift;
    bool clicked = (!l3_before && l3 && !r3) | shift_clicked;
    // sprint_stays' click: L3 let go, unless R3 was down with it (or the settings menu up) at any time while it was
    bool let_go = l3_before && !l3 && !spoiled.load();
    if (l3 && (r3 || menu)) spoiled = true;
    else if (!l3) spoiled = false;
    if (g_sprint && g_sprint_stays) {
        if (!menu && (let_go || shift_clicked)) g_sprinting = !g_sprinting.load();
        idle_since = -1;
        return;
    }
    if (!g_sprint || menu || (l3 && r3)) {
        g_sprinting = false;
        return;
    }
    int64_t now = int64_t(d3d::Swaps());
    if (clicked) {
        g_sprinting = true;
        idle_since = -1;
    }
    if (Moving(p)) {
        idle_since = -1;
    } else {
        int64_t was = -1;
        idle_since.compare_exchange_strong(was, now);
        if (was >= 0 && now - was > 10) g_sprinting = false;
    }
}

// The speed-up: a click of R3, the right stick pressed in, or of its key (Tab at first) turns it on at the setting's
// speed and off again.
// The whole game then runs that many frames a second (the SDK's app::SetSpeed: its pacing, and one frame of each so
// many shown). A click is R3 let go with L3 not held at any time while it was down (L3 with R3 is the settings
// menu's) and the settings menu closed. The setting changed while it is on takes it along, set off ends it; every
// start begins at the game's own speed. The game has no use of its own for R3, in either button layout
std::atomic<bool> g_sped{false};

void SpeedUp(const input::Pad& p, bool menu) {
    static std::atomic<bool> r3_was{false}, spoiled{false}, tab_was{false};
    bool l3 = (p.buttons & kL3) != 0, r3 = (p.buttons & kR3) != 0;
    bool tab = Focused() && KeyDown(cv::kKeySpeedUp);
    if (g_reset_speed_edges.exchange(false)) {
        r3_was = r3;
        tab_was = tab;
        spoiled = r3;
    }
    bool was = r3_was.exchange(r3), clicked = false;
    if (!was && r3) spoiled = l3 || menu;
    else if (r3 && (l3 || menu)) spoiled = true;
    else if (was && !r3) clicked = !spoiled.exchange(false) && !menu;
    clicked |= !tab_was.exchange(tab) && tab && !menu;
    if (g_speed_up < 2) g_sped = false;
    else if (clicked) g_sped = !g_sped;
    uint32_t want = g_sped ? std::min<uint32_t>(g_speed_up, 4) : 1;
    if (app::Speed() != want) {
        app::SetSpeed(want);
        LOGR("speed: %ux", want);
    }
}

// The first pad sample with both down starts the hold. Releasing either cancels an
// unclaimed hold. After claiming it both buttons must be up before another starts.
namespace {
constexpr int64_t kReleased = -1, kConsumed = -2;
std::atomic<int64_t> g_title_since{kConsumed};  // also suppress the hold carried through a relaunch
std::atomic<int64_t> g_title_sample{0};

int64_t TitleMilliseconds() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

// Some guest loops suspend their pad reader. Re-sample the actual buttons at
// the guard rather than delivering the last poll when the loop eventually exits.
bool TitleButtonsDown() {
    // the first port's controller, the one whose hold TitleCombo times (KeyboardPad goes no further for the others)
    input::Pad pad = input::Raw(0);
    if (Focused()) {
        if (KeyDown(cv::kKeyStart)) pad.buttons |= kStart;
        if (KeyDown(cv::kKeyBack)) pad.buttons |= kBack;
    }
    if (!input::VirtualOn()) {
        Scripted(pad, true);
        if (LiveOn()) {
            std::unique_lock lock(g_live_m, std::try_to_lock);
            if (!lock) return false;
            const Live& l = LiveState();
            if (l.running) Press(pad, l.steps, MsSince(l.start), int64_t(d3d::Swaps() - l.start_frame), true);
        }
    }
    return (pad.buttons & (kStart | kBack)) == (kStart | kBack);
}
}  // namespace

// tests (telemetry "title_hold", TitleHoldJson): how long the hold that was last claimed had lasted at its last pad sample
std::atomic<int64_t> g_title_claimed_ms{-1};

// The settings menu's Return to title (menu.cpp): its Yes asks here (RequestTitleReturn), and the ask is what a hold of
// Back and Start is once it has lasted its second, with neither the setting nor the buttons: the same guards take it
// at the same moments (the game's own return in play, the pause pages it closes first; the relaunch where the hold's
// is, 1.5 s on as at the hold's 2.5 s), it waits as the hold does while a save is written, and it is taken once. It
// goes if the game leaves play by itself first (TitleAsked). The menu's question arms the save lock (hooks.cpp
// CardLock) as the setting does
std::atomic<int64_t> g_title_asked{kReleased};  // when the menu's Yes asked, kReleased none
std::atomic<bool> g_title_armed{false};         // the menu's question has been up in this run
std::atomic<bool> g_title_by_menu{false};       // the return last taken was the menu's
constexpr int64_t kTitleAskedHeld = 1000;       // the hold an ask counts as at once

void ArmTitleReturn() { g_title_armed = true; }
void RequestTitleReturn() {
    g_title_armed = true;
    g_title_asked = TitleMilliseconds();
}
bool TitleByMenu() { return g_title_by_menu; }

bool ReturnToTitleHeld(int milliseconds, bool claim) {
    int64_t asked = g_title_asked.load();
    if (asked >= 0 && !MenuOpen()) {
        if (TitleMilliseconds() - asked + kTitleAskedHeld < milliseconds) return false;
        if (claim && !g_title_asked.compare_exchange_strong(asked, kReleased)) return false;
        if (claim) g_title_by_menu = true;
        return true;
    }
    int64_t since = g_title_since.load();
    int64_t held = g_title_sample.load() - since;
    bool ok = since >= 0 && held >= milliseconds &&
              g_title_combo && !MenuOpen() && TitleButtonsDown() &&
              (!claim || g_title_since.compare_exchange_strong(since, kConsumed));
    if (ok && claim) {
        g_title_claimed_ms = held;
        g_title_by_menu = false;
    }
    return ok;
}

// telemetry.cpp ("title_hold"): the hold as the pad last saw it: "held_ms" its length so far (-1 none, -2 claimed or
// begun where it does nothing, until both buttons are up), "claimed_ms" the length of the last one claimed (-1 none)
std::string TitleHoldJson() {
    int64_t since = g_title_since.load();
    int64_t held = since >= 0 ? g_title_sample.load() - since : since;
    return "{\"held_ms\":" + std::to_string(held) + ",\"claimed_ms\":" + std::to_string(g_title_claimed_ms.load()) + "}";
}

// A pad read may run on a second guest thread. Hold the card owner's lock
// from the final idle check through relaunch, so a new reservation cannot
// start between that check and process exit.
std::recursive_mutex g_card_job_mutex;

// The outer sequencer is at level one. Its title pages and boot logos have
// their own states. The card reservation covers the job across its callbacks.
static bool TitleInPlay(const uint8_t* base) {
    uint32_t state;
    std::memcpy(&state, base + CV_PICK(0xA4E2E0, 0xA556F0), 4);
    return state == CV_PICK(10u, 11u);
}

bool TitleReturnInPlay(const uint8_t* base) {
    std::unique_lock card_lock(g_card_job_mutex, std::try_to_lock);
    if (!card_lock) return false;
    uint32_t occupied, pending;
    std::memcpy(&occupied, base + CV_PICK(0xBC5A54, 0xBCD3C4), 4);
    std::memcpy(&pending, base + CV_PICK(0xBC5B38, 0xBCD4A8), 4);
    return TitleInPlay(base) && !occupied && !pending;
}

void RecordTitleReturn();
void RecordTitleArmed(int64_t since);

// the settings menu (Return to title's entry): where the hold would do something (in play: not the title or its pages)
bool TitleReturnPossible() { return TitleInPlay(mem::Base()); }

// the older way back, where the game's own return has not taken the hold (a movie, a story scene, Game Over, a pause
// page's dialog): the game started again for its title, the card lock held to the end
[[noreturn]] static void RelaunchForTitle() {
    RecordTitleReturn();
    if (g_title_by_menu) LOGR("title: the menu's Return to title, the game started again for its title");
    else LOGR("title: Back and Start held, the game started again for its title");
    audio::g_paused = true;  // the mixer would play the last sounds on while the next start comes up
    std::string exe;
#ifdef _WIN32
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    exe = fs::path(self).stem().string();
#else
    std::error_code ec;
    exe = fs::read_symlink("/proc/self/exe", ec).filename().string();
#endif
    kernel::Relaunch(exe.c_str());
}

// the menu's ask, at each pad read: gone if the game has left play by itself, else relaunched as a hold is at 2.5 s
static void TitleAsked() {
    int64_t asked = g_title_asked.load();
    if (asked < 0) return;
    if (!TitleInPlay(mem::Base())) {
        if (g_title_asked.compare_exchange_strong(asked, kReleased))
            LOGR("title: the menu's Return to title dropped: the game left play by itself");
        return;
    }
    if (!ReturnToTitleHeld(2500, false)) return;
    std::unique_lock card_lock(g_card_job_mutex, std::try_to_lock);
    if (!card_lock || !TitleReturnInPlay(mem::Base()) || !ReturnToTitleHeld(2500, true)) return;
    RelaunchForTitle();
}

void TitleCombo(input::Pad& p, bool menu_input) {
    TitleAsked();
    auto buttons = p.buttons & (kStart | kBack);
    if (!g_title_combo || buttons != (kStart | kBack)) {
        auto since = g_title_since.load();
        if (!buttons || since >= 0) g_title_since.compare_exchange_strong(since, kReleased);
        return;
    }
    p.buttons &= ~(kStart | kBack);
    if (menu_input || !TitleInPlay(mem::Base())) {
        g_title_since = kConsumed;
        return;
    }
    int64_t since = kReleased;
    auto now = TitleMilliseconds();
    // the pad is read every frame, and by the SDK's own poll four times a second: a longer gap is a stretch nobody
    // watched (the pause on focus loss, a stall), in which the buttons may have been let go and pressed again, so
    // the hold starts over from this sample rather than count the gap
    constexpr int64_t kUnwatched = 600;
    int64_t before = g_title_sample.exchange(now);
    if (g_title_since.compare_exchange_strong(since, now)) return;
    if (since >= 0 && now - before > kUnwatched) {
        g_title_since.compare_exchange_strong(since, now);
        return;
    }
    if (since >= 0 && now - since >= 1000) RecordTitleArmed(since);
    if (!ReturnToTitleHeld(2500, false)) return;
    std::unique_lock card_lock(g_card_job_mutex, std::try_to_lock);
    if (!card_lock || !TitleReturnInPlay(mem::Base()) || !ReturnToTitleHeld(2500, true)) return;
    RelaunchForTitle();
}

// The mouse turning the camera (mouse_camera): while the game window is in front and the settings menu closed, the
// mouse is held in the window and hidden (the SDK's app::CaptureMouse) and its moves turn the play camera itself: the
// heading and pitch the camera turns to move as far as the mouse did (TurnPlayCamera, telemetry.cpp), kDegreesPerCount
// a count at 100%, so a slow move turns it slowly and a fast one as fast, with nothing in between to cap it (issue 10:
// through the stick, a fast move was held to the stick's top speed); the camera eases to them as it does for the stick,
// most of the way in a frame. While a menu, a message box or a story scene is up there is nothing to turn.
//
// Before 1.14.0, and still where the play camera is not the one in use (locked on, the game's lock-on camera is: it
// looks at the enemy by itself), its moves turn the camera through the right stick, as a controller's would. The game turns the camera at a speed the stick sets, measured in the first courtyard
// at 60 frames a second: none up to an eighth of its throw (kStickDead), then kStickSlope degrees a frame for each
// whole throw past that, to kTurnMax (1.9 degrees a frame) from 0.74 of it on; and it eases into each speed and out of
// it, a fifth of the way each frame (kEase), so after a push it coasts on as far as it lost at the start, and a push
// turns it in all as far as its speed times its frames. So the mouse's moves are degrees owed (kDegreesPerCount at
// 100%), and each frame the stick asks for the speed that turns what is owed less what the camera will still coast by
// its easing as this frame's push leaves it, at most kTurnMax: the camera follows the mouse with the game's own easing,
// some 80 ms behind, and stops where the mouse stopped (a steady move to within a tenth of a degree; a fling, which
// the camera takes at its fastest, to within a tenth of the turn, as the game's easing then strays from its own). Moves
// owed past kOwedMax are let go, so a fling does not turn it on for seconds. Up and down go the same way (the game's
// pitch eases and turns alike). The game's stick swings the camera around Hector, pushed right to his right, so the
// view turns left, pushed up over him, looking down: the mouse looks the way it moves, as a mouse does on a PC, so
// moved right it pushes the stick left and moved up it pulls it down. The invert settings turn it as they turn the
// stick. A controller's stick pushed, or the camera's keys held, win over it. (The camera's own turn, read back
// each frame to pay what is owed, overshot every move by a tenth: its coast at a slow speed lasts longer than its
// easing says.)
constexpr float kStickDead = 0.125f, kStickSlope = 3.09f, kTurnMax = 1.9f, kEase = 0.21f;
constexpr float kDegreesPerCount = 0.12f, kOwedMax = 60.0f;

struct MouseAxis {
    float owed = 0;  // degrees the mouse moved that the camera has yet to turn
    float turn = 0;  // the camera's turn this frame, degrees, as the game eases it (the stick's last ask)

    // this frame's stick, -32767 to 32767; owed taken down by what the camera turns with it
    int16_t Stick() {
        owed = std::clamp(owed, -kOwedMax, kOwedMax);
        float ask = std::clamp(owed - turn * (1 - kEase) / kEase, -kTurnMax, kTurnMax);
        turn += kEase * (ask - turn);
        owed -= turn;
        if (std::fabs(owed) < 0.02f && std::fabs(turn) < 0.02f) {
            owed = turn = 0;
            return 0;
        }
        if (std::fabs(ask) < 1e-4f) return 0;
        float s = (std::min)(1.0f, kStickDead + std::fabs(ask) / kStickSlope);
        return int16_t(std::lround(std::copysign(s, ask) * 32767));
    }
};

// the mouse's turn of the play camera not yet given it, radians: heading and pitch
static std::atomic<float> g_mouse_turn{0}, g_mouse_rise{0};

static void AddTurn(std::atomic<float>& a, float v) {
    float was = a.load(std::memory_order_relaxed);
    while (!a.compare_exchange_weak(was, was + v, std::memory_order_relaxed)) {
    }
}

// The mouse's wheel changes the enemy locked on (1.14.0, the user's ask): a notch, either way, is a press of Change
// lock-on (White, as the game's Controller Config has it at first: the lock-on goes to the next enemy, and with none
// locked on it does nothing). The game has the one button for it, so both ways go to the next. A press is held
// kWheelHold frames and the next waits as many, for the game to see each begin; turns past kWheelMost presses waiting
// are let go, so a spun wheel does not go on changing it. Only with the mouse turning the camera, as its buttons.
constexpr int kWheelHold = 4, kWheelMost = 3;

static void MouseWheel(input::Pad& p, float notches, bool on) {
    static std::mutex m;
    static float turned = 0;   // the part of a notch a smooth wheel has turned, either way
    static int owed = 0;       // presses yet to begin
    static int64_t held_to = 0, free_at = 0;  // the press in hand, in frames shown: held until, the next from
    static std::atomic<bool> said{false};
    std::lock_guard lock(m);
    if (!on) {
        turned = 0;
        owed = 0;
        held_to = free_at = 0;
        return;
    }
    turned += std::isfinite(notches) ? notches : 0;
    for (; std::fabs(turned) >= 1; turned -= std::copysign(1.0f, turned))
        if (owed < kWheelMost) owed++;
    int64_t frame = int64_t(d3d::Swaps());
    if (frame >= held_to && owed > 0 && frame >= free_at) {
        owed--;
        held_to = frame + kWheelHold;
        free_at = held_to + kWheelHold;
        if (!said.exchange(true)) LOGR("mouse: the wheel changes the lock-on");
    }
    if (frame < held_to) p.analog[kWhite] = 0xFF;
}

static std::atomic<bool> g_clear_mouse{false};

// tests (CV_TEST_TITLE_STATE=1): the game state at the first pad sample of a hold that has lasted a second, once a
// hold, beside the acceptance's (title-door: the room still loading then)
void RecordTitleArmed(int64_t since) {
    static const bool on = TestSwitch("CV_TEST_TITLE_STATE") == "1" && LiveOn();
    static std::atomic<int64_t> armed{-1};
    if (!on || armed.exchange(since) == since) return;
    std::ofstream(LiveState().dir / "title-armed.json") << GameStateJson() << "\n";
}

void RecordTitleReturn() {
    if (TestSwitch("CV_TEST_TITLE_STATE") == "1" && LiveOn())
        std::ofstream(LiveState().dir / "title-return.json") << GameStateJson() << "\n";
}

void ResetPlayInput() {
    g_sped = false;
    app::SetSpeed(1);
    g_sprinting = false;
    g_mouse_turn = 0;
    g_mouse_rise = 0;
    g_test_mouse_x = g_test_mouse_y = 0;
    g_test_wheel = 0;
    g_reset_sprint_edges = g_reset_speed_edges = true;
    g_clear_mouse = true;
    ClearBotGoals();
}

void MouseCamera(input::Pad& p, bool menu) {
    static MouseAxis across, up;
    const bool reset = g_clear_mouse.exchange(false);
    if (reset) {
        across = up = {};
        MouseWheel(p, 0, false);
    }
    static std::atomic<bool> said{false}, said_direct{false};
    bool on = g_mouse_camera && !menu;
    app::CaptureMouse(on && Focused());
    float dx = 0, dy = 0;
    app::TakeMouse(dx, dy);
    dx += g_test_mouse_x.exchange(0, std::memory_order_relaxed);
    dy += g_test_mouse_y.exchange(0, std::memory_order_relaxed);
    float wheel = app::TakeMouseWheel() + g_test_wheel.exchange(0, std::memory_order_relaxed);
    if (reset) dx = dy = wheel = 0;
    MouseWheel(p, wheel, on);
    if (!on) {
        across = up = {};
        return;
    }
    float k = kDegreesPerCount * float(std::clamp<uint32_t>(g_mouse_sensitivity, 10, 500)) / 100.0f;
    // the play camera turned by the mouse itself, as far as it moved (issue 10): the heading it turns to more for the
    // mouse moved right (the view turns right), the pitch less for it moved down (the camera rises, looks down)
    constexpr float kRadians = 3.14159265f / 180.0f;
    float turn = dx * k * kRadians, rise = -dy * k * kRadians;
    if (g_invert_camera_x) turn = -turn;
    if (g_invert_camera_y) rise = -rise;
    if (CaptureLockTilt()) {
        LockMousePitch(rise);
        dy = rise = 0;
        up = {};
    }
    if (PlayCameraFree()) {
        across = up = {};
        if (turn != 0 || rise != 0) {
            g_mouse_input_frame = d3d::Swaps();
            AddTurn(g_mouse_turn, turn);  // MouseCameraFrame turns it, in the camera's update
            AddTurn(g_mouse_rise, rise);
            if (!said_direct.exchange(true)) LOGR("mouse: turning the camera itself (%u%%)", g_mouse_sensitivity);
        }
        return;
    }
    across.owed -= dx * k;  // the mouse moved right (its x more) is the stick pushed left: the view turns right
    up.owed += dy * k;  // the mouse moved down (its y more) is the stick pushed up: the camera rises, looks down
    int16_t rx = across.Stick(), ry = up.Stick();
    if ((rx || ry) && !said.exchange(true)) LOGR("mouse: turning the camera (%u%%)", g_mouse_sensitivity);
    // a stick inside the game's dead zone (a controller's at rest, a little off centre) is not pushed
    constexpr int kRest = 4096;
    if (rx && std::abs(p.rx) < kRest) p.rx = rx;
    if (ry && std::abs(p.ry) < kRest) p.ry = ry;
}

// in the camera update (game/warp.cpp), on the game's thread: the mouse's turn since then given to the play camera
void MouseCameraFrame() {
    float turn = g_mouse_turn.exchange(0, std::memory_order_relaxed);
    float rise = g_mouse_rise.exchange(0, std::memory_order_relaxed);
    if (turn != 0 || rise != 0) TurnPlayCamera(turn, rise);
}

// the game's rumble, a frame at a time (KeyboardRumble)
struct Motors {
    uint16_t want[2] = {}, sent[2] = {};  // as the game asks for them, as the controller has them
    std::chrono::steady_clock::time_point read;  // the game's last read of the pad
};
std::mutex g_rumble_m;
Motors g_motors[4];
thread_local bool t_rumble_own = false;  // a rumble of RumbleFrame's going out
// CV_RUMBLE_TRACE's lines, in a game a test drives (Testing): the first 400 of each kind with 1, all with all (a test's
// fight late in a long run); 0 none (unset, empty, 0 or anything else)
uint32_t RumbleTraceMost() {
    static const uint32_t most = [] {
        std::string v = TestSwitch("CV_RUMBLE_TRACE");
        return v == "all" ? ~0u : v == "1" ? 400u : 0u;
    }();
    return most;
}

// at the game's read of a pad: the motors as the game left them in the frame before, or stopped
void RumbleFrame(int port, bool stop) {
    if (port < 0 || port >= 4) return;
    uint16_t left, right;
    {
        std::lock_guard lock(g_rumble_m);
        Motors& m = g_motors[port];
        m.read = std::chrono::steady_clock::now();
        if (stop) m.want[0] = m.want[1] = 0;
        if (m.want[0] == m.sent[0] && m.want[1] == m.sent[1]) return;
        left = m.want[0];
        right = m.want[1];
    }
    // its number taken at once: the game reads the pad on more than one thread
    static std::atomic<uint32_t> sent{0};
    if (uint32_t most = RumbleTraceMost())
        if (uint32_t n = sent.fetch_add(1, std::memory_order_relaxed) + 1; n <= most)
            LOGR("rumble sent %u: port %d, %u / %u at frame %llu", n, port + 1, left, right,
                 static_cast<unsigned long long>(d3d::Swaps()));
    t_rumble_own = true;
    input::Rumble(port, left, right);  // through KeyboardRumble, which takes it as it is
    t_rumble_own = false;
}

void KeyboardWindow(void* hwnd) {
    g_hwnd = static_cast<HWND>(hwnd);
    MenuWindow();
}

// tests: one controller seen twice, the SDK's virtual controller and its twin (XBE_VIRTUAL_PAD=2). The game reads
// the first port before a test's presses are set (Scripted, below) and the twin's after, which would see each press a
// frame early: the twin gets the report the first port got, as a controller's two copies do
const bool kTwin = [] {
    const char* v = std::getenv("XBE_VIRTUAL_PAD");
    return v && std::atoi(v) == 2;
}();

void Twin(int port, input::Pad& p) {
    static std::mutex m;
    static input::Pad first;
    if (!kTwin) return;
    std::lock_guard lock(m);
    if (port == 0) first = p;
    else if (port == 1) p = first;
}

void KeyboardPad(int port, input::Pad& p) {
    RumbleFrame(port, false);
    Twin(port, p);
    // the PS2 layout: a controller's shoulders do what the Xbox's triggers do and its triggers what white and black
    // do, as on the PS2 (L1 resets the camera, R1 guards) and as its icons say (texpack.cpp); the keyboard keeps its
    // own keys. Every controller's: the game takes the buttons of all four ports together, and one controller seen
    // twice (a PlayStation controller and the Xbox controller DS4Windows or DualSenseX makes of it) pressed both
    // layouts at once, R1 guarding and turning the lock-on off, L1 resetting the camera and changing the lock-on
    // (through 1.10.1, when only the first port's were swapped)
    if (g_button_layout == 1) {
        std::swap(p.analog[kWhite], p.analog[kLT]);
        std::swap(p.analog[kBlack], p.analog[kRT]);
    }
    if (port != 0) return;
    // pause on focus loss: the game stops at its pad read until the window is in front again; not in scripted runs,
    // which go on behind other windows (but for a test of the pause itself: CV_TEST_FOCUS). Nor while the game started
    // again (TitleCombo) is handed over (the SDK's app::HandingOver): its window is made hidden and shown at its
    // second frame, so it is never in front before, and the pause held it there for good, the old window closing after
    // 15 s and this process left running unseen (playtest 2026-11-26, 1.9.1 on). Once shown it takes the focus as the
    // old one gives it; on a system that keeps the focus elsewhere it waits at its title as any game behind another
    // window does, until clicked
    bool driven = !Script().empty() || LiveOn();
    if (g_pause_on_focus_loss && (!driven || g_test_focus_shown) && !app::HandingOver() && !PauseFocused()) {
        RumbleFrame(port, true);  // the motors run until set again: they stop with the game
        // and the sound: the mixer goes on by itself, so a looped sound (the courtyard's fountain) played on
        audio::g_paused = true;
        MoviesPause();
        LOGR("pause: the window is not in front, the game waits for it");
        auto from = Clock::now();
        while (!PauseFocused() && !g_closing && IsWindow(g_hwnd)) Sleep(50);
        LOGR("pause: in front again after %.1f s", double(MsSince(from)) / 1000.0);
        audio::g_paused = false;
    }
    if (LiveOn()) LiveWait();
    p.connected = true;
    // the PS2's sticks (hooks.cpp) reach the game as they are: a stick at rest, a few hundred off centre, is centred
    if (g_ps2_stick) {
        Rest(p.lx, p.ly);
        Rest(p.rx, p.ry);
    }
    int16_t camera_x = p.rx, camera_y = p.ry;  // a controller's right stick, the camera's under the settings menu
    Keyboard(p);
    // a test's presses: into the pad, or with the virtual controller into it, which SDL reads back the frame after
    input::Pad scripted{};
    input::Pad& to = input::VirtualOn() ? scripted : p;
    Scripted(to);
    if (LiveOn()) {
        std::lock_guard lock(g_live_m);
        const Live& l = LiveState();
        if (l.running) Press(to, l.steps, MsSince(l.start), int64_t(d3d::Swaps() - l.start_frame));
        if (l.running && l.goals && !MenuOpen()) BotPad(to);
    }
    if (input::VirtualOn()) input::VirtualSet(scripted);
    if (native_quit::Pad(p)) {
        p = input::Pad{};
        p.connected = true;
        TelemetryFrame(p);
        return;
    }
    MouseCamera(p, MenuOpen());
    Sprint(p, MenuOpen());
    SpeedUp(p, MenuOpen());
    // both sticks clicked in together: the menu, from a controller or a test's script; once a press, of the threads the
    // game reads the pad on (each sees it, one turns it)
    static std::atomic<bool> sticks{false};
    bool both = (p.buttons & (kL3 | kR3)) == (kL3 | kR3);
    if (!sticks.exchange(both) && both) MenuToggle();
    // the menu just closed from the controller (B, Start, L3 + R3): those buttons are not the game's, so it gets
    // nothing until they are let go
    static std::atomic<bool> menu_was{false}, hold{false};
    bool menu = MenuOpen();
    if (menu_was.exchange(menu) && !menu) hold = true;
    if (hold) {
        bool any = (p.buttons & 0xFF) != 0;
        for (uint8_t a : p.analog) any |= a > 0x40;
        hold = any;
    }
    TitleCombo(p, menu || hold);  // Start may just have closed F10 while Back is still held
    if (menu || hold) {
        // the menu has the keyboard and controller, but for a controller's right stick: the camera, to look around
        // at what a setting changes (the field of view, the distances, the anti-aliasing). The arrow keys move
        // through the menu, so they do not turn it
        p = input::Pad{};
        p.connected = true;
        p.rx = g_invert_camera_x ? Flip(camera_x) : camera_x;
        p.ry = g_invert_camera_y ? Flip(camera_y) : camera_y;
        TelemetryFrame(p);
        return;
    }
    // the camera turned the other way for a push of the right stick: a controller's, the keyboard's arrows and a test's
    if (g_invert_camera_x) p.rx = Flip(p.rx);
    if (g_invert_camera_y) p.ry = Flip(p.ry);
    // A vertical push would otherwise leave the two-subject camera. Horizontal input,
    // the wheel and the target buttons keep their ordinary behavior.
    if (CaptureLockTilt()) {
        LockStickPitch(p.ry);
        p.ry = 0;
    } else {
        LockStickPitch(0);
    }
    TelemetryFrame(p);  // the pad as the game gets it, for recorded routes
}

// A rumble from the game (XInputSetState) before it goes to the controller. The game's pad class stops a vibration
// whose frames have run out at its read of the pad each frame (sub_003914A0), before the game's vibrations, which last
// a frame, ask for the motors again (sub_003294A0), and those set one motor and then the other (game/hooks.cpp): a
// frame went stop, left, right. A console's request was in flight for longer than that, and the controller got one
// change a frame. Here the motors as the game leaves them each frame go to the controller at its next read of the pad
// (RumbleFrame), and at once when it has not read one for a while. CV_RUMBLE_TRACE logs the game's requests ("rumble
// <n>: port <p>, <left> / <right> at frame <d3d::Swaps>") and what goes to the controller ("rumble sent ..."); a test's
// muted motor (g_test_rumble_mute) is 0 in both.
void KeyboardRumble(int port, uint16_t& left, uint16_t& right) {
    if (port < 0 || port >= 4) return;
    if (uint32_t mute = g_test_rumble_mute.load(std::memory_order_relaxed)) {  // the motor and its room as one
        uint16_t& motor = (mute & 3) == 1 ? left : right;
        if (motor && ((mute & kMuteAnyRoom) || RoomId() == int(mute >> 8))) {
            static std::atomic<bool> said{false};
            if (!said.exchange(true))
                LOGR("rumble: the %s motor muted for a test from frame %llu (it asked %u)", (mute & 3) == 1 ? "left" : "right",
                     static_cast<unsigned long long>(d3d::Swaps()), motor);
            motor = 0;
        }
    }
    std::lock_guard lock(g_rumble_m);
    Motors& m = g_motors[port];
    if (uint32_t most = RumbleTraceMost(); most && !t_rumble_own && (m.want[0] != left || m.want[1] != right)) {
        static uint32_t n = 0;  // under g_rumble_m
        if (n++ < most) LOGR("rumble %u: port %d, %u / %u at frame %llu", n, port + 1, left, right,
                             static_cast<unsigned long long>(d3d::Swaps()));
    }
    m.want[0] = left;
    m.want[1] = right;
    if (t_rumble_own || std::chrono::steady_clock::now() - m.read > std::chrono::milliseconds(50)) {
        m.sent[0] = left;
        m.sent[1] = right;
        return;
    }
    left = m.sent[0];  // the controller's as it is: an unchanged rumble is not sent again
    right = m.sent[1];
}

// the keyboard's keys (keys.h): an input's, first | second << 16 (menu.cpp lists them); the settings file's key_<name>
// at the start (game_info.cpp's SettingsLoad, the value as ParseKeys reads it); a key some input has (menu.cpp: Alt
// kept from Windows' menu bar)
uint32_t KeysOf(int input) { return g_keys.v[input].load(std::memory_order_relaxed); }
void KeysLoad(const std::string& setting, const std::string& value) { SetKeys(setting, value); }
bool KeyBound(uint32_t vk) {
    for (const auto& k : g_keys.v) {
        uint32_t keys = k.load(std::memory_order_relaxed);
        if (vk && ((keys & 0xFFFF) == vk || (keys >> 16) == vk)) return true;
    }
    return false;
}

// Hector sprinting now (game/hooks.cpp, telemetry.cpp), and how much faster than his walk
bool SprintOn() { return g_sprint && g_sprinting.load(std::memory_order_relaxed); }
float SprintFactor() { return float(std::min<uint32_t>(g_sprint, 300)) / 100.0f; }
