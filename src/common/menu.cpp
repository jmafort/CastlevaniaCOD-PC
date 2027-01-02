// The in-game settings menu (F10) and the FPS counter, drawn with ImGui over the game.
//
// Every change applies at once and is saved to the settings file. While the menu is open the game gets no input:
// the keyboard and controller drive the menu instead. It stands at the screen's right, so the picture beside it shows
// each change as it is made; the setting in focus says what it does at its foot. Its title bar drags it anywhere
// within the game's picture (MenuPlace).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#ifndef _WIN32
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_video.h>
#endif

#include "app/app.h"
#include "common/keys.h"
#include "common/marks.h"
#include "common/native_quit.h"
#include "common/player_options.h"
#include "common/new_game_plus.h"
#include "common/picture.h"
#include "common/quit_art.h"
#include "common/release.h"
#include "xdk/d3d8.h"
#include "common/translation_packs.h"
#include "common/words.h"
#include "core/log.h"
#include "core/input.h"
#include "audio/audio.h"
#include "gpu/backend.h"
#include "gpu/raytrace.h"
#include "kernel/memory.h"

using words::F;
using words::T;

uint32_t KeysOf(int input);  // keyboard.cpp: the keyboard's keys of an input (keys.h), first | second << 16
bool KeyBound(uint32_t vk);  // keyboard.cpp: a key some input has
void KeysLoad(const std::string& setting, const std::string& value);  // keyboard.cpp: an input's keys set, at once

// game settings beside the runtime's, in the settings file (game_info.cpp lists them)
bool g_fps_counter = false;
bool g_frame_skip = false;
bool g_pause_on_focus_loss = true;
extern bool g_discord_presence;  // presence.cpp
void PresenceFrame();            // presence.cpp: pass on the switch and sample at most once a second
bool PresenceAvailable();        // presence.cpp: there is a Discord application to show it as
uint32_t g_menu_key = VK_F10;  // virtual key that opens the menu
bool g_launcher_keep_open = false;  // the launcher's, kept when the game writes the file
bool g_lament_save = false;  // as with a Lament of Innocence save on the PS2's memory card (hooks.cpp)
extern bool g_devil_chart_progress;
uint32_t g_evo_crystals = 1;  // what an Evo Crystal a devil takes counts as: 1 (the game's), 2, 4, 8 (hooks.cpp)
extern bool g_skeleton_no_exp;  // level 1 Skeletons give no EXP (game/hooks.cpp)
bool g_ps2_stick = true;     // the sticks as the PS2 read them, without the Xbox's dead zone by axis (hooks.cpp)
bool g_invert_camera_x = false;  // the right stick turns the camera the other way across (keyboard.cpp)
bool g_invert_camera_y = false;  // and up and down
uint32_t g_fov = 100;            // percent of the game's field of view in play (game/view.cpp)
uint32_t g_draw_distance = 100;  // percent of the game's far plane (game/view.cpp)
uint32_t g_fog_distance = 100;   // percent of the game's fog distance, 0 for none (game/view.cpp)
namespace minimap { ImVec2 Draw(bool enabled); }
bool g_minimap = false;
bool g_hud_edges = true;         // widescreen: the HUD at the screen's corners rather than the 4:3 middle (widescreen.cpp)
// surfaces with an HD texture pack's material maps seen into: 0 off, 1 low, 2 high (the SDK's gpu::g_surface_depth)
uint32_t g_surface_depth = 0;
// the frame's 3D anti-aliased before its UI: 0 off, 1 AMD FSR, 2 NVIDIA DLSS (the SDK's gpu::g_antialias)
uint32_t g_antialias = 0;
// and drawn below the frame's size, made up to it: 0 native, 1 quality, 2 balanced, 3 performance (gpu::g_upscale)
uint32_t g_upscale = 0;
// AMD FSR's sharpening after it, percent (gpu::g_aa_sharpness)
uint32_t g_sharpening = 30;
// the 3D darkened where surfaces meet: 0 off, 1 low, 2 high (gpu::g_ambient_occlusion)
uint32_t g_ambient_occlusion = 0;
// ray tracing over the frame's 3D (gpu::g_ray_tracing), bits: 1 its ambient occlusion ray traced, 2 reflections, 4
// bounce lighting. The menus offer 0 off, 1 ambient occlusion and 5 lighting (with it); reflections are not offered
uint32_t g_ray_tracing = 0;
bool g_dlss_rr = true;  // keep the previous automatic denoiser unless the player opts out
bool g_dlss_performance_k = true;  // only used with DLSS Performance on GeForce RTX 20/30
// how strongly ray tracing's bounce lighting shows, percent (gpu::g_rt_lighting_strength): 100 keeps each room as bright
// as the game made it, its light from where the rays say; 0 none of it
uint32_t g_rt_lighting = 100;
// Percent of the game's own mix, 0 to 200. The SDK routes music and movie streams independently.
uint32_t g_volume = 100, g_music_volume = 100, g_movie_volume = 100, g_effects_volume = 100;
// how much ray tracing does a frame (gpu::g_rt_quality): 0 low, 1 medium, 2 high, 3 path traced (High, and the lighting
// as a path tracer's: two bounces at the frame's full size, the game's own light kept only an artists' share)
uint32_t g_rt_quality = 3;
extern bool g_menu_spread;       // widescreen.cpp: the pause menu's columns toward the screen's sides
extern std::string g_translation;  // translation.cpp: a fan translation's folder in mods, empty none
int RoomId();                     // telemetry.cpp
bool GameplayHudVisible();
bool TranslationActive();         // translation.cpp: the catalog actually loaded
extern bool g_translation_dub;     // translation.cpp: its voices too
extern bool g_hd_movies;         // movies.cpp: a movie pack's HD movies drawn
extern bool g_movie_full_brightness;  // movies.cpp: the movies twice as bright as the game drew them
extern uint32_t g_movie_view;    // movies.cpp: 0 the game's 4:3, 1 the picture whole as large as it goes, 2 filled
extern uint32_t g_button_layout;    // texpack.cpp
extern uint32_t g_sprint;           // keyboard.cpp: Hector's sprint, percent of his walk (0 off)
extern bool g_sprint_stays;         // keyboard.cpp: the sprint on through his stops, until the next click
extern uint32_t g_speed_up;         // keyboard.cpp: the speed-up's speed (0 off, 2, 4)
extern bool g_title_combo;          // keyboard.cpp: Back and Start held go back to the title
void ArmTitleReturn();              // keyboard.cpp: the settings menu's Return to title asks its question
void RequestTitleReturn();          // keyboard.cpp: and its Yes asks Back and Start's return
bool TitleReturnPossible();         // keyboard.cpp: in play, where that return does something
extern bool g_mouse_camera;         // keyboard.cpp: the mouse turns the camera, its buttons press
extern uint32_t g_mouse_sensitivity;  // keyboard.cpp: percent of its turn at first
extern uint32_t g_camera_framing;
extern bool g_lock_tilt;
extern bool g_new_camera;          // game/camera.cpp: the experimental play camera
extern uint32_t g_mouse_smoothing;  // game/camera.cpp: the mouse turn's smoothing, 0 to 100
extern bool g_texture_pack;         // texpack.cpp: an HD texture pack's pictures drawn
bool TexturePackHasMaterials();      // texpack.cpp: the active pack has usable material maps
bool ViewFov(double& game, double& drawn);  // game/view.cpp: the field of view in degrees, the game's and as drawn
extern std::atomic<bool> g_wide_trace_frame;  // widescreen.cpp: log the next frame's draws
extern std::atomic<bool> g_save_room;         // widescreen.cpp: the frame is a save room's (its ambient occlusion off)

namespace {

std::atomic<bool> g_open{false};
bool g_scaled = false;
std::atomic<bool> g_scroll_end{false};  // MenuScrollEnd
std::atomic<unsigned> g_menu_text_overflow{0};
unsigned g_text_overflow = 0;  // the render thread
float g_menu_scroll = 0;                // the page's scroll as last drawn (MenuScroll)
// CV_MENU_STATE=<file>, for tests (tools/cvtest): where the menu's controls are, by their ids without the ## (a
// drop-down's choices by their English names after it: "mode.Windowed"), a tab as tab.<its English name>, a button
// by its English words, whatever language the menu speaks
Marks g_marks("CV_MENU_STATE");
// the control just drawn, by its id
void Mark(const char* id) {
    if (!g_marks.On()) return;
    if (id[0] == '#' && id[1] == '#') id += 2;
    g_marks.Mark(id);
    if (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) g_marks.Mark(std::string(id) + ".off");
}

// where the menu stands (MenuPlace): at the screen's right until dragged, then where it was dropped, as a share of the
// room the picture leaves around it across and down (0 the left or top edge, 1 the right or bottom), so a window made
// smaller or another display mode keeps it inside and in the same part of the picture. For this run: the next start
// has it at the right again, as does Reset to defaults
bool g_menu_dragged = false;
ImVec2 g_menu_share{1, 0.5f};
// tests (MenuDrag): a drag of the title bar played as mouse input over the menu's next frames
struct Drag {
    std::atomic<bool> asked{false};
    float dx = 0, dy = 0;  // set before asked
    int frame = -1;        // its frame, -1 none
    ImVec2 from;
} g_drag;

// The keyboard's keys changed here as on the launcher's Controls page (keys.h): a key's slot chosen (a click, A or
// Enter) waits for the next key pressed (KeyCapture), which it takes; Escape stops the wait, the menu's own key is not
// taken, a key some other input had leaves it, a mouse button is taken by clicking it on the slot that waits, a click
// elsewhere stops the wait; a right-click (or a controller's X while it waits) clears a slot. A key taken applies at
// once (keyboard.cpp KeysLoad) and is saved as the launcher saves it (key_<name>, game_info.cpp). While a key is
// waited for, and while the key just taken is still held, the keyboard does not move through the menu, and the game,
// under the menu, gets no input at all (keyboard.cpp)
struct KeyWait {
    int input = -1, slot = 0;  // the slot waiting, input -1 none
    bool armed = false;        // every key and button let go since the wait began: the next one pressed is taken
    bool down[256] = {};       // as last looked at
    uint32_t held = 0;         // the key just taken, until it is let go (looked at each frame, the menu open or not)
    int took_mouse = -100;     // the frame a mouse button was taken: its click on the slot is the take's alone, not a
                               // new wait (left) nor the slot cleared (right), whichever frame ImGui sees it in
    bool fg = false;           // the game window in front at the last look: a wait ends when it goes behind
    ImVec2 a, b;               // the waiting slot's rectangle, for a mouse button clicked on it
    uint32_t refused = 0;      // a key not taken because it opens the menu: said in the menu's language as drawn
} g_wait;
std::atomic<uint32_t> g_test_key{0};  // tests (MenuKey): a key "pressed" for the slot that waits
// tests (MenuMouse): a mouse button clicked on a control as a player's hand would: the pointer to its middle, the button
// down, seen by ImGui and, in the same frame, by KeyCapture's reading of the keys (g_test_key, as GetAsyncKeyState
// would have it), then up
struct MouseClick {
    std::mutex m;
    std::string control;  // asked, under m
    int button = 0;       // ImGui's: 0 left, 1 right, 2 middle
    int frame = -1;       // its frame, -1 none
    int waited = 0;       // frames waited for the control to be scrolled into sight
    ImVec2 at;
} g_mouse;

// Quit game (issue 39: a controller alone in full screen has no other way out), at the menu's foot between Reset to
// defaults and Close, far from every page's first control and not where the menu opens: it asks first (No chosen at
// first; B, Start and Escape answer No), and Yes closes the game as closing its window does: the window asked to close
// (WM_CLOSE on Windows, SDL's close request on Linux), so the game ends through the same path, the settings as they
// were saved and the saves untouched. The question goes with the menu: the menu closed while it is up, it is not asked
// again on the next opening
std::atomic<bool> g_quit_asking{false};
bool g_quit_sent = false;
void QuitGame() {
    if (g_quit_sent) return;
    g_quit_sent = true;
    LOGR("menu: Quit game: the window asked to close");
#ifdef _WIN32
    PostMessageW(static_cast<HWND>(app::Window()), WM_CLOSE, 0, 0);
#else
    SDL_Event e{};
    e.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    e.window.windowID = SDL_GetWindowID(static_cast<SDL_Window*>(app::Window()));
    SDL_PushEvent(&e);
#endif
}

// Return to title (the owner's ask beside issue 39: what Back + Start held does, from a button), at the foot beside
// Quit game: it asks first as Quit game does (No chosen at first; B, Start and Escape answer No), and Yes closes the
// menu and asks Back + Start's own return (keyboard.cpp RequestTitleReturn): the game's own return to its title in
// play and from the pause pages it closes first, the older relaunch in a movie, a story scene, Game Over or a pause
// page's dialog, after a save being written. Where the hold does nothing (the title and its pages) the entry is
// there but disabled, and says why
std::atomic<bool> g_title_asking{false};

// every change saved at once, in one write of the settings file (the SDK's app::Save: only what the game changed, over
// the file as it is now). The last save's trouble is said at the menu's foot, in the menu's language as it is drawn,
// until a save goes through: a file that does not read as TOML is left as it is, one that could not be written keeps
// the change for this run alone
app::SaveStatus g_save_status;
void SaveSettings() { g_save_status = app::Save(); }
std::string SaveProblem() {
    if (g_save_status.result == app::SaveResult::Broken)
        return F("Not saved: the settings file has an error on line {}. It is left as it is: correct it or delete it.",
                 {std::to_string(g_save_status.line)});
    if (g_save_status.result == app::SaveResult::Failed)
        return T("Not saved: the settings file could not be written (read-only, the disk full, or in use). The change "
                 "lasts until the game closes.");
    return {};
}

// tests (MenuClick): a control to activate by its name, at the menu's next frame (Marks::Click)
std::mutex g_click_m;
std::string g_click;
int g_click_wait = -1;  // frames waited for the control, -1 none to click
app::FrameGenState g_fg_seen;  // frame generation's last state while it was generating (the menu pauses it)

std::string KeyName(uint32_t vk);  // the key as the keyboard labels it
std::string KeyText(uint32_t vk);  // and empty for a key with no name
void SetInputKeys(int input, uint32_t first, uint32_t second);  // an input's keys, at once (KeyCapture)
std::string KeysText(int input);   // an input's keys so (keys.h), "K / Space"

struct Res {
    uint32_t w, h;
};

// the window's monitor's modes, largest first, with 0x0 for the desktop's own, and 1920x1200 for a 16:10 window
// (or a 16:10 screen streamed to) on a monitor without that mode
std::vector<Res> Resolutions() {
    std::vector<Res> list{{0, 0}};
    auto add = [&](uint32_t w, uint32_t h) {
        bool seen = false;
        for (const Res& r : list) seen |= r.w == w && r.h == h;
        if (!seen) list.push_back({w, h});
    };
#ifndef _WIN32
    for (app::Mode mode : app::DisplayModes())
        if (mode.width >= 640 && mode.height >= 480) add(mode.width, mode.height);
#else
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(static_cast<HWND>(app::Window()), MONITOR_DEFAULTTOPRIMARY), &mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    for (DWORD i = 0; EnumDisplaySettingsW(mi.szDevice, i, &dm); i++)
        if (dm.dmPelsWidth >= 640 && dm.dmPelsHeight >= 480) add(dm.dmPelsWidth, dm.dmPelsHeight);
#endif
    add(1920, 1200);
    std::sort(list.begin() + 1, list.end(), [](Res a, Res b) { return a.w != b.w ? a.w > b.w : a.h > b.h; });
    return list;
}

std::string ResName(Res r) {
    if (!r.w) {
        app::Mode d = app::Desktop();
        return F("Desktop ({})", {std::to_string(d.width) + "x" + std::to_string(d.height)});
    }
    return std::to_string(r.w) + "x" + std::to_string(r.h);
}

// what the setting in focus (a controller's or the keyboard's) or under the mouse does, for the menu's foot: the
// row's help as Row set it, taken by its control (Track) or its name
const char* g_row_help = nullptr;   // the row being drawn
std::string g_focus_help;            // this frame's, including help made from the current key bindings
std::string g_shown_help;            // the last one, kept while a drop-down's list is open

// Tests check horizontal fit. Rows and their help can scroll vertically.
void CheckTextWidth(const char* text, float width, float wrap = 0) {
    if (g_marks.On() && ImGui::CalcTextSize(text, nullptr, false, wrap).x > width)
        ++g_text_overflow;
}

void MenuText(const char* text, bool wrap = false) {
    g_marks.Text(text);  // tests: the words drawn (menu_texts)
    float width = ImGui::GetContentRegionAvail().x;
    wrap |= ImGui::CalcTextSize(text).x > width;
    CheckTextWidth(text, width, wrap ? width : 0);
    if (wrap) ImGui::TextWrapped("%s", text);
    else ImGui::TextUnformatted(text);
}

void Note(const char* text, ImVec4 color = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)) {
    float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    float inline_x = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x;
    if (inline_x + ImGui::CalcTextSize(text).x <= right) ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    MenuText(text);
    ImGui::PopStyleColor();
}

// Keep the usual control width if the preview fits. Wider values get the rest of the cell, or a wrapped line below.
const char* ComboPreview(const char* text) {
    float chrome = ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x;
    float width = ImGui::CalcTextSize(text).x + chrome;
    float available = ImGui::GetContentRegionAvail().x;
    if (width > available) {
        ImGui::SetNextItemWidth(-FLT_MIN);
        return nullptr;
    }
    if (width > ImGui::CalcItemWidth()) ImGui::SetNextItemWidth(std::ceil(width));
    CheckTextWidth(text, ImGui::CalcItemWidth() - chrome);
    return text;
}

void Track() {
    if (g_row_help && (ImGui::IsItemFocused() || ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)))
        g_focus_help = g_row_help;
}

bool Foreground();  // below

// a key's slot on Controls: a button the slot's width with its words in it, on more lines where one is too narrow (a
// long language's "Press a key"), and smaller (to 60%) where one word alone is wider; the fit check (tests) measures
// the words as drawn. Pressed on the click, not the release
bool SlotButton(const std::string& text, const std::string& id) {
    const ImGuiStyle& st = ImGui::GetStyle();
    float w = ImGui::GetContentRegionAvail().x, inner = std::max(1.0f, w - 2 * st.FramePadding.x);
    ImFont* font = ImGui::GetFont();
    float fs = ImGui::GetFontSize();
    // its widest word: ImGui's wrapping would cut one wider than the slot anywhere, so the words are made smaller
    float word = 0;
    for (size_t at = 0; at < text.size();) {
        size_t space = std::min(text.find(' ', at), text.size());
        word = std::max(word, ImGui::CalcTextSize(text.c_str() + at, text.c_str() + space).x);
        at = space + 1;
    }
    if (word > inner) fs *= std::max(0.6f, inner / word);
    if (g_marks.On() && word * (fs / ImGui::GetFontSize()) > inner + 0.5f) ++g_text_overflow;
    ImVec2 size = font->CalcTextSizeA(fs, FLT_MAX, inner, text.c_str());
    float h = std::max(ImGui::GetFrameHeight(), size.y + 2 * st.FramePadding.y);
    bool clicked = ImGui::ButtonEx(("###" + id).c_str(), {w, h}, ImGuiButtonFlags_PressedOnClick);
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
    const char *s = text.c_str(), *end = s + text.size();
    float y = a.y + (h - size.y) * 0.5f, line = fs * (ImGui::GetTextLineHeight() / ImGui::GetFontSize());
    dl->PushClipRect(a, b, true);
    while (s < end) {
        const char* next = font->CalcWordWrapPositionA(fs / font->FontSize, s, end, inner);
        if (next <= s) next = end;
        ImVec2 lw = font->CalcTextSizeA(fs, FLT_MAX, 0, s, next);
        dl->AddText(font, fs, {std::floor(a.x + (w - lw.x) * 0.5f), std::floor(y)}, color, s, next);
        y += line;
        s = next;
        while (s < end && (*s == ' ' || *s == '\n')) s++;
    }
    dl->PopClipRect();
    return clicked;
}

bool Check(const char* id, bool* v) {
    bool next = *v;
    bool changed = ImGui::Checkbox(id, &next) && !(ImGui::GetItemFlags() & ImGuiItemFlags_Disabled);
    if (changed) *v = next;
    Mark(id);
    Track();
    return changed;
}

bool SliderI(const char* id, int* v, int lo, int hi, const char* fmt, ImGuiSliderFlags flags) {
    char value[96];
    std::snprintf(value, sizeof(value), fmt, *v);
    bool fits = ImGui::CalcTextSize(value).x <= ImGui::CalcItemWidth();
    if (fits) CheckTextWidth(value, ImGui::CalcItemWidth());
    if (fits) g_marks.Text(value);
    bool changed = ImGui::SliderInt(id, v, lo, hi, fits ? fmt : "", flags);
    Mark(id);
    Track();
    if (!fits) {
        std::snprintf(value, sizeof(value), fmt, *v);
        MenuText(value);
        Track();
    }
    return changed;
}

// a choice's name: shown in the menu's language (words.h), marked for the tests by its English (Mark); Raw for words
// that are none (2x, 16:9, AMD FSR, a translation's own name)
struct Name {
    std::string en, shown;
    Name(words::Key k) : en(words::kRows[k.row].text[words::kEn]), shown(T(k)) {}
    static Name Of(std::string raw) {
        Name n("Off");
        n.en = n.shown = std::move(raw);
        return n;
    }
};
Name Raw(std::string raw) { return Name::Of(std::move(raw)); }

// a combo over a list of values; true when the choice changed
template <typename V>
bool Choice(const char* label, V& value, const std::vector<V>& values, const std::vector<Name>& names) {
    size_t cur = 0;
    for (size_t i = 0; i < values.size(); i++)
        if (values[i] == value) cur = i;
    bool changed = false;
    const char* preview = ComboPreview(names[cur].shown.c_str());
    bool open = ImGui::BeginCombo(label, preview);
    if (preview) g_marks.Text(preview);
    Mark(label);
    Track();
    if (open) {
        for (size_t i = 0; i < values.size(); i++) {
            if (ImGui::Selectable(names[i].shown.c_str(), i == cur) && i != cur) {
                value = values[i];
                changed = true;
            }
            g_marks.Mark(std::string(label + 2) + "." + names[i].en);
            g_marks.Text(names[i].shown);
            if (i == cur) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    if (!preview) {
        MenuText(names[cur].shown.c_str());
        Track();
    }
    return changed;
}

void Row(const char* name, const char* help, bool wrap_name = false) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    MenuText(name, wrap_name);
    g_row_help = help;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) g_focus_help = help;
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-FLT_MIN);
}

bool BeginRows(const char* id) {
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp)) return false;
    ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch, 0.45f);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 0.55f);
    return true;
}

// a page's group of settings under its heading, as the launcher's pages have them: the rows of a table of its own,
// which the caller ends
bool Section(const char* title, const char* id) {
    ImGui::Spacing();
    ImGui::SeparatorText(title);
    g_marks.Text(title);
    return BeginRows(id);
}

// the ray tracing row's help, as the launcher's
const char* RtHelp() {
    return T("Rays through the room itself. Ambient occlusion: found from the room rather than from what the screen "
             "shows, so it holds at the screen's edges and behind things. Ray tracing lights the room as a path tracer "
             "would: each pixel's light followed through the room, lit by the torches, the braziers and the sky, "
             "water's glow on the stone beside it, a torchlit wall's on the floor. Needs a graphics card with DirectX "
             "ray tracing, and a fast one.");
}

// the keyboard's inputs by their names in words.h, as the launcher's Controls page has them (keys.h's order)
constexpr words::Key kKeyLabels[cv::kKeyInputCount] = {
    "Move up", "Move down", "Move left", "Move right", "Camera up", "Camera down", "Camera left", "Camera right",
    "Jump (A)", "Attack (X)", "Ability (Y)", "Final attack / Confirm (B)", "Guard (RT)", "Camera reset (LT)",
    "Change lock-on (LB)", "Lock-on on / off (RB)", "Start", "Back", "D-pad up", "D-pad down", "D-pad left",
    "D-pad right", "Sprint (L3)", "Speed-up (R3)"};

// HDR: the switch with the display's state beside it, then the two brightness levels, which take effect at once
void HdrRows(bool& save) {
    app::Settings& s = app::Get();
    app::HdrState h = app::Hdr();
#ifdef _WIN32
    Row("HDR", T("On a display with HDR on in Windows: fire, magic, light and the other brightest parts of the picture "
                 "shine brighter than the rest. Off sends the usual picture."));
#else
    Row("HDR", T("On a display with HDR on in the desktop: fire, magic, light and the other brightest parts of the "
                 "picture shine brighter than the rest. Off sends the usual picture."));
#endif
    save |= Check("##hdr", &s.hdr);
    if (h.on)
        Note(T("HDR output"));
    else if (!h.display)
#ifdef _WIN32
        Note(T("This display: HDR off in Windows"));
#else
        Note(T("This display: HDR off in the desktop"));
#endif
    else
        Note(T("This display is in HDR"));
    ImGui::BeginDisabled(!h.on);
    static std::string peak_help;
    peak_help = std::string(T("The brightest highlights. The display's own peak suits most; lower it if highlights "
                              "glare.")) + " " + T("Right-click for the display's own again.");
    Row(T("Peak brightness"), peak_help.c_str());
    {
        int peak = int(app::HdrPeak());
        std::string fmt = F("{} nits", {"%d"});
        if (!s.hdr_peak_nits) fmt += std::string("  -  ") + T("the display's");
        if (SliderI("##peak", &peak, 400, 4000, fmt.c_str(), ImGuiSliderFlags_AlwaysClamp)) {
            s.hdr_peak_nits = uint32_t(peak + 5) / 10 * 10;
            save = true;
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && s.hdr_peak_nits) {
            s.hdr_peak_nits = 0;
            save = true;
        }
    }
    Row(T("Scene brightness"), T("How bright the picture is apart from its highlights. 200 nits suits most rooms; more "
                                 "for a bright room, less for a dark one."));
    {
        int scene = int(s.hdr_scene_nits);
        if (SliderI("##scene", &scene, 80, 500, F("{} nits", {"%d"}).c_str(), ImGuiSliderFlags_AlwaysClamp)) {
            s.hdr_scene_nits = uint32_t(scene);
            save = true;
        }
    }
    ImGui::EndDisabled();
}

void WidescreenRows(bool& save);  // below

void DisplayTab(bool& save) {
    app::Settings& s = app::Get();
    if (!Section(T("SCREEN"), "display")) return;
    Row(T("Display mode"), T("Borderless fills the monitor without changing its mode and switches away instantly."));
    if (Choice("##mode", s.display_mode,
               {app::DisplayMode::Fullscreen, app::DisplayMode::Borderless, app::DisplayMode::Windowed},
               {Name("Fullscreen"), Name("Borderless"), Name("Windowed")})) {
        app::ApplyDisplay();
        save = true;
    }
    Row(T("Resolution"), T("The output size. Fullscreen switches the monitor to it; borderless always fills the "
                           "monitor."));
    static std::vector<Res> modes = Resolutions();
    {
        size_t cur = 0;
        for (size_t i = 0; i < modes.size(); i++)
            if (modes[i].w == s.width && modes[i].h == s.height) cur = i;
        std::string name = ResName(modes[cur]);
        const char* preview = ComboPreview(name.c_str());
        bool open = ImGui::BeginCombo("##res", preview);
        if (preview) g_marks.Text(preview);
        Track();
        if (open) {
            for (size_t i = 0; i < modes.size(); i++)
                if (ImGui::Selectable(ResName(modes[i]).c_str(), i == cur) && i != cur) {
                    s.width = modes[i].w;
                    s.height = modes[i].h;
                    app::ApplyDisplay();
                    save = true;
                }
            ImGui::EndCombo();
        }
        if (!preview) {
            MenuText(name.c_str());
            Track();
        }
    }
    // no frame rate cap here: the game's logic steps once a frame, so it is held at the 60 it was made for
    Row("V-Sync", T("Off can tear and lowers input latency a little. The game runs at 60 FPS either way."));
    save |= Check("##vsync", &s.vsync);
    Row(T("Frame skip"), T("Tries to keep gameplay at normal speed by drawing fewer frames when rendering is slow, for example with ray tracing. "
                          "On Windows, frame generation can smooth the motion between them."));
    save |= Check("##frameskip", &g_frame_skip);
    ImGui::EndTable();
    if (Section(T("WIDESCREEN"), "wide")) WidescreenRows(save);
    if (Section("HDR", "hdr")) {
        HdrRows(save);
        ImGui::EndTable();
    }
}

void GraphicsTab(bool& save) {
    app::Settings& s = app::Get();
    if (!Section(T("ANTI-ALIASING AND UPSCALING"), "aa")) return;
    // The renderer can fall back from DLSS to FSR or TAA. Only the latter two sharpen the picture.
    const uint32_t running = gpu::g_antialias_running.load(std::memory_order_relaxed);
#ifdef _WIN32
    static std::string aa_help;
    aa_help = std::string(T("Smooths the jagged, shimmering edges of the 3D world. AMD FSR works on any graphics card; "
                            "NVIDIA DLSS needs a GeForce RTX. The HUD and menus stay sharp.")) +
              " " + T("Their files come from AMD and NVIDIA: the launcher's Graphics page downloads them.");
    Row(T("Anti-aliasing"), aa_help.c_str());
    {
        static const uint32_t started = g_antialias;  // as this run started: DLSS needs it then
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        save |= Choice<uint32_t>("##aa", g_antialias, {0, 1, 2}, {Name("Off"), Raw("AMD FSR"), Raw("NVIDIA DLSS")});
        if (g_antialias == 2 && running != 2 && started != 2)
            Note(T("from the next start, AMD FSR until then"));
        else if (g_antialias && running != g_antialias)
            Note(running ? F("AMD FSR in its place ({})", {"logs\\castlevania.log"}).c_str()
                         : F("not running ({})", {"logs\\castlevania.log"}).c_str());
    }
#else
#ifdef CV_FSR_VK
    // Linux: AMD FSR 3 and NVIDIA DLSS on Vulkan (the SDK's linux/fsr_vk.cpp, linux/dlss_vk.cpp), the renderer's own TAA
    // where FSR cannot run
    Row(T("Anti-aliasing"), T("Smooths the jagged, shimmering edges of the 3D world. AMD FSR works on any graphics "
                              "card; NVIDIA DLSS needs a GeForce RTX. The HUD and menus stay sharp."));
#else
    // Linux: AMD's and NVIDIA's libraries are Windows ones; the renderer's own TAA takes AMD FSR's place (setting 1)
    Row(T("Anti-aliasing"), T("Smooths the jagged, shimmering edges of the 3D world, gathered over the frames by the "
                              "port's own TAA (AMD FSR and NVIDIA DLSS are Windows only). The HUD and menus stay sharp."));
#endif
    {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
#ifdef CV_FSR_VK
        save |= Choice<uint32_t>("##aa", g_antialias, {0, 1, 2}, {Name("Off"), Raw("AMD FSR"), Raw("NVIDIA DLSS")});
        if (g_antialias == 2 && running != 2)
            Note(running ? F("AMD FSR in its place ({})", {"logs/castlevania.log"}).c_str()
                         : F("not running ({})", {"logs/castlevania.log"}).c_str());
#else
        if (g_antialias > 1) g_antialias = 1;  // DLSS chosen on Windows: the TAA here
        save |= Choice<uint32_t>("##aa", g_antialias, {0, 1}, {Name("Off"), Raw("TAA")});
#endif
    }
#endif
    const bool aa = g_antialias && running;
    ImGui::BeginDisabled(!aa);
    Row(T("Upscaling"), T("Draws the 3D world at a lower resolution and rebuilds it to full size, for a higher frame rate "
                          "on slower graphics or a handheld. The HUD and menus stay at full resolution."));
    {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        save |= Choice<uint32_t>("##up", g_upscale, {0, 1, 2, 3},
                                 {Name("Native"), Name("Quality"), Name("Balanced"), Name("Performance")});
        ImGui::EndDisabled();
        ImGui::SameLine();
        uint32_t drawn = gpu::g_antialias_drawn.load(std::memory_order_relaxed);
        uint32_t out = gpu::g_antialias_output.load(std::memory_order_relaxed);
        if (!aa) {
            Note(T("needs anti-aliasing"));
        } else if (g_upscale && drawn && drawn != out) {
            char a[32], b[32];
            std::snprintf(a, sizeof(a), "%ux%u", drawn >> 16, drawn & 0xFFFF);
            std::snprintf(b, sizeof(b), "%ux%u", out >> 16, out & 0xFFFF);
            Note(F("3D at {} of {}", {a, b}).c_str());
        }
    }
#ifdef _WIN32
    if (g_antialias == 2 && g_upscale == 3 && gpu::g_dlss_k_card.load(std::memory_order_relaxed)) {
        ImGui::BeginDisabled(running != 2);
        Row(T("DLSS preset K"),
            T("Speeds up DLSS Performance on GeForce RTX 20 and 30 cards. Fine detail in motion can change. "
              "Turn off for NVIDIA's automatic selection. Ray Reconstruction uses its own model."));
        save |= Check("##dlssk", &g_dlss_performance_k);
        ImGui::EndDisabled();
    }
#endif
    ImGui::BeginDisabled(!aa || running != 1);
#ifdef _WIN32
    Row(T("Sharpening"), T("Brings back fine texture detail after AMD FSR smooths the picture; too much outlines the "
                           "edges. 30% suits most."));
#else
    Row(T("Sharpening"), T("Brings back fine texture detail after the TAA smooths the picture; too much outlines the "
                           "edges. 30% suits most."));
#endif
    {
        int sharp = int(g_sharpening);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        if (SliderI("##sharp", &sharp, 0, 100, sharp ? "%d%%" : T("Off"), ImGuiSliderFlags_AlwaysClamp)) {
            g_sharpening = uint32_t(sharp);
            save = true;
        }
        ImGui::EndDisabled();
        if (running == 2 && aa) {
            Note(T("not used by DLSS"));
        }
    }
    ImGui::EndTable();
    if (!Section(T("LIGHTING AND DETAIL"), "detail")) return;
    Row(T("Ambient occlusion"), T("Soft shadow where surfaces meet: in corners, between stones, under ledges and where "
                                  "feet touch the floor. Low is lighter on the graphics card."));
    {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        save |= Choice<uint32_t>("##ao", g_ambient_occlusion, {0, 1, 2}, {Name("Off"), Name("Low"), Name("High")});
    }
    const bool rays = gpu::g_ray_tracing_ready.load(std::memory_order_relaxed);
    ImGui::BeginDisabled(!aa || !rays);
    Row(T("Ray tracing"), RtHelp());
    {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        save |= Choice<uint32_t>("##rt", g_ray_tracing, {0, 1, 5},
                                 {Name("Off"), Name("Ambient occlusion"), Name("Ray tracing")});
        ImGui::EndDisabled();
        if (!rays) {
            Note(T("not on this graphics card"));
        } else if (!aa) {
            Note(T("needs anti-aliasing"));
        } else if ((g_ray_tracing & 1) && !g_ambient_occlusion) {
            Note(T("ambient occlusion is off"));
        }
    }
    const bool lighting = aa && rays && (g_ray_tracing & gpu::kRtLighting);
    ImGui::BeginDisabled(!lighting);
    Row(T("Lighting strength"), T("How strongly ray tracing's lighting shows: the light the room's surfaces throw onto "
                                  "each other, in place of the flat fill the game lit each room with. 100% keeps each "
                                  "room as bright as the game made it; more brings out the glow and the shade."));
    {
        int pct = int(g_rt_lighting);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        if (SliderI("##rtlight", &pct, 0, 200, pct ? "%d%%" : T("Off"), ImGuiSliderFlags_AlwaysClamp)) {
            g_rt_lighting = uint32_t(pct);
            save = true;
        }
        ImGui::EndDisabled();
        if (!lighting) {
            Note(T("needs Ray tracing"));
        }
    }
#ifdef _WIN32
    const bool tracing = lighting || (aa && rays && (g_ray_tracing & gpu::kRtAmbientOcclusion) && g_ambient_occlusion);
    const bool wants_rr = tracing && g_antialias == 2 && running == 2;
    const bool rr_ready = gpu::g_dlss_rr_available.load(std::memory_order_relaxed);
    ImGui::BeginDisabled(!wants_rr || !rr_ready);
    Row(T("DLSS Ray Reconstruction"),
        T("Uses NVIDIA's AI to reduce noise in ray-traced effects. Turn it off to use the built-in filters instead. "
          "This can improve performance without turning off ray tracing or DLSS."));
    save |= Check("##dlssrr", &g_dlss_rr);
    ImGui::EndDisabled();
    if (!wants_rr) Note(T("Requires DLSS and ray tracing."));
    else if (!rr_ready) Note(T("Ray Reconstruction unavailable."));
#endif
    // (ray_tracing_quality, g_rt_quality, is castlevania.toml's alone: Ray tracing is the path traced lighting, 3; a
    // handheld sets the key to 0, Low, by hand; an older release's file has it set to 3 once, settings_version.h)
    Row(T("Anisotropic filtering"), T("Keeps floors and walls sharp where they are seen at an angle. It costs little."));
    save |= Choice<uint32_t>("##aniso", s.aniso, {0, 2, 4, 8, 16},
                             {Name("Off"), Raw("2x"), Raw("4x"), Raw("8x"), Raw("16x")});
    Row(T("Render scale"), T("The whole picture drawn at more or less than the screen's resolution. Above 100% is "
                             "sharper and far slower; for speed, upscaling is the better way."));
    save |= Choice<uint32_t>("##scale", s.render_percent, {50, 75, 100, 150, 200},
                             {Raw("50%"), Raw("75%"), Raw("100%"), Raw("150%"), Raw("200%")});
    ImGui::EndTable();
    if (!Section(T("HD TEXTURE PACK"), "pack")) return;
    Row(T("HD texture pack"), T("Uses the pack in the textures folder. Off shows the game's own textures."));
    save |= Check("##pack", &g_texture_pack);
    ImGui::BeginDisabled(!g_texture_pack || !TexturePackHasMaterials());
    Row(T("Surface depth"), T("With material maps, bricks, mortar, cracks and carvings get real depth that shifts as "
                              "the camera moves (parallax), not only shading. Low is shallower and lighter on the "
                              "graphics card."));
    save |= Choice<uint32_t>("##depth", g_surface_depth, {0, 1, 2}, {Name("Off"), Name("Low"), Name("High")});
    ImGui::EndDisabled();
    // DLSS turned into multi frame generation by the NVIDIA app slows the game (FrameGenSeen): said in its help too
    static std::string fg_help;
    bool fg_slow = g_fg_seen.kind == 2 && g_fg_seen.game_fps > 1 && g_fg_seen.game_fps < 57 &&
                   g_fg_seen.shown_fps > g_fg_seen.game_fps * 2.3;
    fg_help = T("A frame made between each two the game draws, for twice the frame rate on a screen that shows it "
                "(120 Hz or more). AMD FSR 3 works on any graphics card; NVIDIA DLSS needs a GeForce RTX 40 or 50. "
                "From the next start.");
    if (fg_slow) {
        char made[16], held[16];
        std::snprintf(made, sizeof(made), "%.1f", g_fg_seen.shown_fps / g_fg_seen.game_fps);
        std::snprintf(held, sizeof(held), "%.0f", g_fg_seen.game_fps);
        fg_help += " " + F("Right now the NVIDIA app is making {} frames for each of the game's and holding the game at "
                           "{} a second, so it plays slowly: in the NVIDIA app, set Frame Generation to 2x for this "
                           "game (or use the app's setting), or use AMD FSR 3 here.", {made, held});
    }
#ifdef _WIN32  // Linux has none: AMD's and NVIDIA's libraries are Windows ones
    ImGui::EndTable();
    if (!Section(T("FRAME GENERATION"), "framegen")) return;
    Row(T("Frame generation"), fg_help.c_str());
    {
        static const uint32_t started = s.frame_generation;  // as this run started
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        save |= Choice<uint32_t>("##fg", s.frame_generation, {0, 1, 2},
                                 {Name("Off"), Raw("AMD FSR 3"), Raw("NVIDIA DLSS")});
        app::FrameGenState fg = app::FrameGen();
        if (s.frame_generation != started)
            Note(T("from the next start"));
        else if (started && fg.kind != started)
            Note(F("not running ({})", {"logs\\castlevania.log"}).c_str());
        else if (fg_slow)
            Note(T("slows the game: see below"), {1.0f, 0.65f, 0.25f, 1});
        else if (started)
            // the menu over the frame stops it: what counts is the frame rate once the menu is closed
            Note(T("on (paused in this menu)"));
    }
#endif
    ImGui::EndTable();
}

// widescreen: the screen's shape, where the HUD and the pause menu sit in it (the Display page's, after the screen)
void WidescreenRows(bool& save) {
    app::Settings& s = app::Get();
    Row(T("Widescreen"), T("More of the world at the sides, nothing stretched: 16:9 for most screens, 16:10 for 16:10 "
                           "ones such as 1920x1200, 21:9 and 32:9 for ultrawide ones; Auto takes the screen's own "
                           "shape. Off shows the game in 4:3, as on an old TV."));
    {
        // the new shapes after the old, so a choice keeps its place (the tests click by it)
        uint32_t wide = s.widescreen ? s.widescreen_aspect : 0;
        if (Choice<uint32_t>("##wide", wide, {0, 169, 1610, 219, 329, app::kWideAuto},
                             {Name("Off"), Raw("16:9"), Raw("16:10"), Raw("21:9"), Raw("32:9"), Name("Auto")})) {
            s.widescreen = wide != 0;
            if (wide) s.widescreen_aspect = wide;
            save = true;
        }
    }
    ImGui::BeginDisabled(!s.widescreen);
    Row(T("HUD at the screen edges"), T("The health bar and the rest of the HUD in the screen's corners, rather than "
                                        "around the 4:3 middle."));
    save |= Check("##hud", &g_hud_edges);
    Row(T("Pause menu across the screen"), T("The pause menu's columns spread toward the screen's sides, its page "
                                             "buttons in the middle, rather than all of it in the 4:3 middle."));
    save |= Check("##menuspread", &g_menu_spread);
    ImGui::EndDisabled();
    Row(T("Minimap"), T("Show the current floor in the upper right during play. Area maps reveal "
                        "additional rooms in gray."));
    save |= Check("##minimap", &g_minimap);
    ImGui::EndTable();
}

// what the camera shows, how it turns and the mouse that turns it, then the movies
void ViewTab(bool& save) {
    if (Section(T("CAMERA AND DISTANCE"), "camera")) {
        Row(T("Field of view"), T("How much of the world the camera takes in: 100% is the game's own, which each room's "
                                  "camera sets; more is wider. Story scenes keep the game's."));
        {
            int fov = int(g_fov);
            std::string fmt = std::string("%d%%  -  ") + T("the game's");
            double game = 0, drawn = 0;
            if (fov != 100 && ViewFov(game, drawn)) {
                char a[16], b[16];
                std::snprintf(a, sizeof(a), "%.0f", drawn);
                std::snprintf(b, sizeof(b), "%.0f", game);
                fmt = "%d%%  -  " + F("{}° up and down here, the game's {}°", {a, b});
            } else if (fov != 100) {
                fmt = "%d%%";
            }
            if (SliderI("##fov", &fov, 100, 200, fmt.c_str(), ImGuiSliderFlags_AlwaysClamp)) {
                g_fov = uint32_t(fov);
                save = true;
            }
        }
        Row(T("Far view"), T("The fog and the draw distance both 4x as far out. Off puts both back to the game's."));
        {
            bool on = g_draw_distance == 400 && g_fog_distance == 400;
            if (Check("##farview", &on)) {
                g_draw_distance = g_fog_distance = on ? 400 : 100;
                save = true;
            }
        }
        Row(T("Draw distance"), T("How far the world is drawn. Farther shows more once there is less fog, and may show "
                                  "where a room's scenery ends."));
        save |= Choice<uint32_t>("##far", g_draw_distance, {100, 150, 200, 400},
                                 {Name("Original"), Raw("1.5x"), Raw("2x"), Raw("4x")});
        Row(T("Fog"), T("The fog and darkness that hide the distance in most rooms: as far out as the game puts it, "
                        "farther, or none."));
        save |= Choice<uint32_t>("##fog", g_fog_distance, {100, 150, 200, 400, 0},
                                 {Name("Original"), Raw("1.5x"), Raw("2x"), Raw("4x"), Name("None")});
        ImGui::EndTable();
    }
    if (Section(T("CAMERA"), "camstick")) {
        Row(T("Invert camera left / right"), T("The right stick and the camera's keys turn the camera the other way."));
        save |= Check("##invx", &g_invert_camera_x);
        Row(T("Invert camera up / down"), T("The right stick and the camera's keys move the camera the other way up and "
                                            "down."));
        save |= Check("##invy", &g_invert_camera_y);
        Row(T("Lower Hector in frame"), T("Show more of the room above Hector. At 0% the framing stays unchanged. Try 10% with a wider field of view."));
        int framing = int(std::min(g_camera_framing, 20u));
        if (SliderI("##framing", &framing, 0, 20, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            g_camera_framing = uint32_t(framing);
            save = true;
        }
        Row(T("New camera (experimental)"), T("Near walls, the camera moves closer and Hector fades if he blocks the view. This also works during lock-on. Turn it off to restore the original camera."), true);
        save |= Check("##newcam", &g_new_camera);
        Note(T("Experimental"), {1.0f, 0.65f, 0.25f, 1});
        Track();
        ImGui::BeginDisabled(!g_new_camera);
        Row(T("Lock-on tilt"), T("Use the right stick or mouse to look higher or lower while locked on. Unlock to reset the angle. Requires New camera."));
        save |= Check("##locktilt", &g_lock_tilt);
        ImGui::EndDisabled();
        ImGui::EndTable();
    }
    if (Section(T("MOUSE"), "mouse")) {
        Row(T("Mouse camera"), T("The mouse turns the camera, held in the game's window and hidden while you play, and "
                                 "its buttons press what the keyboard's list on the Controls page gives them: at first "
                                 "the left attacks, the right guards and the middle locks on; the wheel changes the "
                                 "enemy locked on. The settings menu has the pointer back."));
        save |= Check("##mousecam", &g_mouse_camera);
        Row(T("Mouse sensitivity"), T("How far the camera turns for a move of the mouse, from 10% to 500% of its turn at "
                                      "first."));
        int sens = int(std::clamp<uint32_t>(g_mouse_sensitivity, 10, 500));
        if (SliderI("##mousesens", &sens, 10, 500, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            g_mouse_sensitivity = uint32_t(sens);
            save = true;
        }
        Row(T("Mouse smoothing"), T("At 0%, mouse turns apply immediately to the play camera. Higher values make the "
                                    "view catch up more gradually. This setting applies when New camera is on."));
        int smooth = int(std::min<uint32_t>(g_mouse_smoothing, 100));
        if (SliderI("##mousesmooth", &smooth, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            g_mouse_smoothing = uint32_t(smooth);
            save = true;
        }
        ImGui::EndTable();
    }
    if (!Section(T("MOVIES"), "movies")) return;
    Row(T("HD movies"), T("The story's movies from an HD movie pack in the movies folder. Off plays the game's own."));
    save |= Check("##hdmovies", &g_hd_movies);
    Row(T("Movie size"), T("Fit: the picture as large as the screen shows it whole, without the black bars. Fill: the "
                           "whole screen, a little of the picture's top and bottom cut off. Original: the game's own "
                           "4:3 frame."));
    save |= Choice<uint32_t>("##movieview", g_movie_view, {1, 2, 0}, {Name("Fit"), Name("Fill"), Name("Original")});
    ImGui::EndTable();
}

void CheatRows() {
    using namespace player_options;
    if (!enabled || !Section(T("CHEATS"), "cheats")) return;
    auto toggle = [](const char* label, const char* id, const char* help, std::atomic<bool>& option) {
        Row(label, help);
        bool value = option;
        if (Check(id, &value)) option = value;
    };
    toggle(T("Infinite HP"), "##infinite_hp", T("Keeps the player's HP full."), health);
    toggle(T("Infinite hearts"), "##infinite_hearts", T("Keeps the player's hearts full for subweapons."), hearts);
    toggle(T("Infinite I.D. hearts"), "##infinite_devil", T("Keeps the summoned Innocent Devil's hearts full."), devil);
    toggle(T("Luck 999"), "##luck_999", T("Sets player Luck to 999 without changing the saved stat."), luck);
    auto scale = [](const char* label, const char* id, const char* help, std::atomic<unsigned>& option) {
        Row(label, help);
        unsigned times = option;
        if (Choice<unsigned>(id, times, {1, 2, 5, 10}, {Raw("1x"), Raw("2x"), Raw("5x"), Raw("10x")}))
            option = times;
    };
    scale(T("EXP multiplier"), "##exp_multiplier",
          T("Multiplies EXP from defeated enemies for the player and the summoned Devil."), multiplier);
    scale(T("Gold multiplier"), "##gold_multiplier",
          T("Multiplies gold pickups. Shop transactions and Add gold stay the same."), gold_multiplier);

    bool playing = GameplayHudVisible() && maximum != 0;
    auto give = [playing](const char* label, const char* button, const char* id, Grant what, unsigned total, unsigned cap) {
        ImGui::BeginDisabled(!playing || total >= cap || pending != Grant::None);
        Row(label, T("Applies once per press during gameplay. Save to keep the increase."));
        if (ImGui::Button(button)) pending = what;
        Mark(id);
        Track();
        ImGui::EndDisabled();
        if (playing) {
            ImGui::SameLine();
            ImGui::Text("%u", total);
        }
    };
    give(T("Add gold"), "+10 000", "add_gold", Grant::Gold, gold, kMaxGold);
    give(T("Increase max HP"), "+50", "add_hp", Grant::Health, maximum, kMaxHP);
    ImGui::EndTable();
    MenuText(T("Gold, EXP and max HP gains stay when you save."), true);
}

void GameTab(bool& save) {
    if (!Section(T("GENERAL"), "game")) return;
    Row(T("FPS counter"), T("Shows the frame rate in the corner."));
    save |= Check("##fpsc", &g_fps_counter);
    Row(T("Pause on focus loss"), T("Stops the game while another window is in front."));
    save |= Check("##pause", &g_pause_on_focus_loss);
    if (PresenceAvailable()) {
        Row(T("Discord status"), T("Shows the area you are in, your level and your time played on your Discord "
                                   "profile, while the Discord app runs on this PC."));
        save |= Check("##discord", &g_discord_presence);
    }
    Row(T("Cheat mode"), T("Turns on extra controls for this session. Turning it off resets the cheats."));
    bool cheats = player_options::enabled;
    if (Check("##cheats", &cheats)) {
        if (cheats) player_options::enabled = true;
        else player_options::Reset();
    }
    ImGui::EndTable();
    CheatRows();
    if (Section(T("SOUND"), "sound")) {
        auto percent = [](const char* id, uint32_t& v) {
            int pct = int(std::min<uint32_t>(v, 200));
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
            if (!SliderI(id, &pct, 0, 200, pct ? "%d%%" : T("Off"), ImGuiSliderFlags_AlwaysClamp)) return false;
            v = uint32_t(pct);
            return true;
        };
        Row(T("Volume"), T("All of the game's sound. 100% is the game's own mix; up to 200% louder."));
        save |= percent("##volume", g_volume);
        Row(T("Music"), T("Background music during gameplay and in menus."));
        save |= percent("##music", g_music_volume);
        Row(T("Movie volume"), T("All sound in pre-rendered movies, including dialogue and music."));
        save |= percent("##movievolume", g_movie_volume);
        Row(T("Sound effects"), T("Everything else: the sounds and the voices of the story scenes."));
        save |= percent("##effects", g_effects_volume);
        ImGui::EndTable();
    }
    // a fan translation in mods (translation.cpp), the folders there looked at when the menu first draws this
    if (Section(T("TRANSLATION"), "translation")) {
        static const std::vector<cv::TranslationPack> packs = cv::TranslationPacks(cv::ModsFolder(app::ExeDir()));
        std::vector<std::string> values{""};
        std::vector<Name> names{Name("Off")};
        bool listed = g_translation.empty();
        for (const cv::TranslationPack& p : packs) {
            values.push_back(p.folder);
            names.push_back(Raw(p.english));
            listed |= p.folder == g_translation;
        }
        if (!listed) {
            values.push_back(g_translation);
            names.push_back(Raw(F("{} (not in the mods folder)", {g_translation})));
        }
        Row(T("Translation"), T("A fan translation from the mods folder beside the game, for the USA release, from its "
                                "next start. The README says where to get one."));
        save |= Choice<std::string>("##translation", g_translation, values, names);
        Row(T("Dubbed voices"), T("The translation's voices in the movies and story scenes. Off keeps the game's own "
                                  "voices, with the translated text."));
        save |= Check("##dub", &g_translation_dub);
        ImGui::EndTable();
    }
    if (!Section(T("BONUS"), "bonus")) return;
    Row(T("Lament of Innocence save"), T("As the PS2 game with a Lament of Innocence save on the memory card: a Moai at "
                                         "the far end of the room behind the first courtyard, beside the potion, for "
                                         "the item list."));
    save |= Check("##lament", &g_lament_save);
    Row(T("Devil chart progress"), T("Reveals the summoned Devil's hidden counts, with stronger enemies giving more points toward ordinary skills."));
    save |= Check("##devil_chart_progress", &g_devil_chart_progress);
    Row(T("Evo Crystal Multiplier"), T("Each Evo Crystal an Innocent Devil takes counts this many times toward its "
                                       "evolution, for the late forms that want 70 to 100 crystals of a kind. 1x: "
                                       "one, as in the game."));
    save |= Choice<uint32_t>("##evo", g_evo_crystals, {1, 2, 4, 8}, {Raw("1x"), Raw("2x"), Raw("4x"), Raw("8x")});
    Row(T("Level 1 Skeletons give no EXP"), T("As in the first PS2 release: Evo Crystals and Devil ability "
                                              "progress can be gathered from them without Hector or the Devil "
                                              "levelling up."));
    save |= Check("##skeleton_no_exp", &g_skeleton_no_exp);
    ImGui::EndTable();
}

void ControlsTab(bool& save) {
    if (Section(T("CONTROLLER"), "layout")) {
        Row(T("Button layout"), T("PS2 shows the PS2's button icons and gives a controller the PS2's shoulders: L1 "
                                  "resets the camera, R1 guards, L2 and R2 lock on. The keyboard keeps its keys."));
        save |= Choice<uint32_t>("##layout", g_button_layout, {0, 1}, {Raw("Xbox"), Raw("PS2")});
        Row(T("Stick response"), T("PS2: Hector walks any way the stick points, from a slow walk up, as on the PS2. "
                                   "Xbox: the Xbox release's, where a stick near up, down, left or right walks "
                                   "straight along it."));
        save |= Choice<bool>("##stick", g_ps2_stick, {true, false}, {Raw("PS2"), Raw("Xbox")});
        ImGui::EndTable();
    }
    // the keyboard's keys as they are set (keys.h), "-" for none
    auto keys = [](int input) {
        std::string k = KeysText(input);
        return k.empty() ? std::string("-") : k;
    };
    if (Section(T("MOVEMENT"), "move")) {
        static std::string sprint, stays, speed, title;
        sprint = F("Click the left stick in (L3), or press {}, while Hector walks: he sprints at this speed until you "
                   "let go of the stick. Only his walk is faster: enemies, his dodge, jumps and attacks keep their "
                   "speed.", {keys(cv::kKeySprint)});
        Row(T("Sprint"), sprint.c_str());
        save |= Choice<uint32_t>("##sprint", g_sprint, {0, 125, 150, 200},
                                 {Name("Off"), Raw("1.25x"), Raw("1.5x"), Raw("2x")});
        stays = F("On: click the left stick in (L3), or press {}, once to sprint and again to walk: Hector sprints each "
                  "time he walks, even after he stops. Off: the sprint ends once you let go of the stick.",
                  {keys(cv::kKeySprint)});
        Row(T("Sprint stays on"), stays.c_str());
        save |= Check("##sprintstays", &g_sprint_stays);
        speed = F("Click the right stick in (R3), or press {}: the whole game runs at this speed until you click it "
                  "again. A sign at the screen's top right shows it is on.", {keys(cv::kKeySpeedUp)});
        Row(T("Speed-up"), speed.c_str());
        save |= Choice<uint32_t>("##speedup", g_speed_up, {0, 2, 4}, {Name("Off"), Raw("2x"), Raw("4x")});
        title = F("Hold both for a second ({} and {} on the keyboard) to return to the title screen. Unsaved "
                  "progress is lost.", {keys(cv::kKeyStart), keys(cv::kKeyBack)});
        Row(g_button_layout == 1 ? T("Select + Start: back to the title") : T("Back + Start: back to the title"),
            title.c_str());
        save |= Check("##title", &g_title_combo);
        ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::SeparatorText(T("KEYBOARD"));
    g_marks.Text(T("KEYBOARD"));
    MenuText(T("Xbox, PlayStation and Switch controllers play as player 1, with rumble. The keyboard plays alongside."),
             true);
    MenuText(T("Click a key, then press the one to use instead. Escape cancels, a right-click clears it, and a key given "
               "to one action leaves the one that had it. The buttons are named by what the game's own controller "
               "settings (in its Options) have them do at first: change those there, and each key keeps its button."),
             true);
    MenuText(T("With a controller: A on a key waits for the key to press, X clears it, B stops the wait."), true);
    MenuText(T("For a mouse button, click it on the key that waits. The mouse's buttons press only with Mouse camera "
               "on."),
             true);
    if (g_wait.refused)
        Note(F("{} opens the settings menu: choose another key.", {KeyName(g_wait.refused)}).c_str(), {1.0f, 0.65f, 0.25f, 1});
    ImGui::Spacing();
    if (ImGui::BeginTable("keys", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("input", ImGuiTableColumnFlags_WidthStretch, 0.46f);
        ImGui::TableSetupColumn("first", ImGuiTableColumnFlags_WidthStretch, 0.27f);
        ImGui::TableSetupColumn("second", ImGuiTableColumnFlags_WidthStretch, 0.27f);
        // one of an input's two keys: its name, "-" for none, the words of the wait while it waits
        auto slot = [&](int input, int which, uint32_t vk) {
            ImGui::TableNextColumn();
            bool waiting = g_wait.input == input && g_wait.slot == which;
            std::string name = waiting ? T("Press a key") : vk ? KeyText(vk) : "-";
            if (!waiting && vk && name.empty()) name = F("Key {}", {std::to_string(vk)});
            std::string id = std::string("key.") + cv::kKeyInputs[input].name + "." + std::to_string(which);
            if (waiting) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            // on its press, not its release: a mouse button pressed on the slot that waits is the one to take, its
            // release no new wait
            bool clicked = SlotButton(name, id);
            if (waiting) ImGui::PopStyleColor();
            g_marks.Mark(id);
            g_marks.Text(name);
            if (waiting) {
                g_wait.a = ImGui::GetItemRectMin();
                g_wait.b = ImGui::GetItemRectMax();
            }
            // a mouse button just taken by the slot that waited: its click is that, once (the launcher's took)
            bool took = ImGui::GetFrameCount() - g_wait.took_mouse <= 2;
            if (clicked && !waiting && g_wait.held == 0 && !took) {
                g_wait.input = input;
                g_wait.slot = which;
                g_wait.a = ImGui::GetItemRectMin();  // its rectangle from now: a mouse button clicked on it is taken
                g_wait.b = ImGui::GetItemRectMax();
                g_wait.armed = false;
                g_wait.fg = Foreground();
                g_wait.refused = 0;
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !waiting && vk &&
                g_wait.held == 0 && !took) {
                uint32_t k = KeysOf(input);
                SetInputKeys(input, which == 0 ? 0 : k & 0xFFFF, which == 1 ? 0 : k >> 16);
                save = true;
            }
        };
        for (const auto& column : cv::kKeyColumns)
            for (cv::KeyInput i : column) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                MenuText(i == cv::kKeyBack && g_button_layout == 1 ? "Select" : T(kKeyLabels[i]), true);
                std::string k = KeysText(i);
                g_marks.Mark("key." + std::string(cv::kKeyInputs[i].name) + "=" + k);  // tests: the keys shown
                uint32_t keys = KeysOf(i);
                slot(i, 0, keys & 0xFFFF);
                slot(i, 1, keys >> 16);
            }
        // the menu's own key, the launcher's Game page's
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        MenuText(T("Settings menu"), true);
        ImGui::TableNextColumn();
        MenuText(KeyName(g_menu_key).c_str());
        ImGui::TableNextColumn();
        MenuText("L3 + R3");
        ImGui::EndTable();
    }
    std::string defaults = std::string(T("Default keys")) + "###defaultkeys";
    if (ImGui::Button(defaults.c_str())) {
        for (int i = 0; i < cv::kKeyInputCount; i++)
            SetInputKeys(i, cv::kKeyInputs[i].keys[0], cv::kKeyInputs[i].keys[1]);
        g_wait.input = -1;
        save = true;
    }
    g_marks.Mark("Default keys");
    g_marks.Text(T("Default keys"));
}

// for looking into how a screen is drawn: a capture of the frame behind the menu
void ToolsTab(bool&) {
    if (!BeginRows("tools")) return;
    Row(T("Frame capture"), T("Saves the game's next frame, the one behind this menu: how each part of it was drawn and "
                              "the pictures it used, in the captures folder in the game's folder. Open the menu over "
                              "the screen to look into, then press this."));
    {
        static bool asked = false;
        static uint32_t asked_at = 0;  // captures saved when it was asked for
        uint32_t saved = gpu::g_captures_saved.load();
        bool pressed = ImGui::Button(T("Capture this frame"));
        Mark("capture");
        g_marks.Text(T("Capture this frame"));
        Track();
        if (pressed) {
            asked = true;
            asked_at = saved;
            gpu::g_capture_asked = true;
            gpu::g_capture = true;
            g_wide_trace_frame = true;
        }
        if (asked) {
            if (saved > asked_at)
                Note(F("saved ({} this run) to the captures folder", {std::to_string(saved)}).c_str());
            else
                Note(T("saving..."));
        }
    }
    ImGui::EndTable();
}

void Defaults() {
    app::Settings d;
    app::Settings& s = app::Get();
    d.join_ip = s.join_ip;
    d.release = s.release;  // the release the launcher plays: a choice of game files, not a setting
    s = d;
    g_fps_counter = false;
    g_frame_skip = false;
    g_pause_on_focus_loss = true;
    g_discord_presence = true;
    g_button_layout = 0;
    g_lament_save = false;
    g_devil_chart_progress = false;
    g_evo_crystals = 1;
    g_skeleton_no_exp = false;
    player_options::Reset();
    g_ps2_stick = true;
    g_invert_camera_x = g_invert_camera_y = false;
    g_fov = 100;
    g_draw_distance = g_fog_distance = 100;
    g_hud_edges = true;
    g_minimap = false;
    g_sprint = 0;
    g_sprint_stays = false;
    g_speed_up = 2;
    g_title_combo = false;
    g_mouse_camera = false;
    g_mouse_sensitivity = 100;
    g_camera_framing = 0;
    g_new_camera = false;
    g_lock_tilt = false;
    g_mouse_smoothing = 0;
    g_menu_spread = true;
    g_hd_movies = true;
    g_movie_full_brightness = true;
    g_texture_pack = true;
    g_movie_view = 1;
    g_surface_depth = 0;
    g_antialias = 0;
    g_upscale = 0;
    g_sharpening = 30;
    g_ambient_occlusion = 0;
    g_ray_tracing = 0;
    g_dlss_rr = true;
    g_dlss_performance_k = true;
    g_rt_lighting = 100;
    g_volume = g_music_volume = g_movie_volume = g_effects_volume = 100;
    g_rt_quality = 3;
    g_translation_dub = true;  // the translation itself kept, a language as the game's
    g_menu_dragged = false;   // the menu at the screen's right again
    // the keyboard's keys their defaults, as the launcher's Reset to defaults puts them
    for (int i = 0; i < cv::kKeyInputCount; i++) SetInputKeys(i, cv::kKeyInputs[i].keys[0], cv::kKeyInputs[i].keys[1]);
    g_wait.input = -1;
    app::ApplyDisplay();
}

// a key as the keyboard labels it, empty when it has no name; looked up once (the menu draws them each frame). A mouse
// button by keys.h's name
std::string KeyText(uint32_t vk) {
    switch (vk) {  // the mouse's buttons (keys.h's MouseButtonName), in the menu's language as drawn, as the launcher's
        case VK_LBUTTON: return T("Left click");
        case VK_RBUTTON: return T("Right click");
        case VK_MBUTTON: return T("Middle click");
        case VK_XBUTTON1: return T("Mouse 4");
        case VK_XBUTTON2: return T("Mouse 5");
        default: break;
    }
    static std::string names[256];
    static bool asked[256] = {};
    vk &= 0xFF;
    if (asked[vk]) return names[vk];
    asked[vk] = true;
    wchar_t name[64] = {};
    LONG scan = LONG(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) << 16;
    // keys of the navigation block share scan codes with the numpad, the right Ctrl and Alt with the left ones: the
    // extended bit tells them apart
    if (cv::KeyExtended(vk)) scan |= 1 << 24;
    if (!GetKeyNameTextW(scan, name, 64)) return "";
    char out[64];
    WideCharToMultiByte(CP_UTF8, 0, name, -1, out, sizeof(out), nullptr, nullptr);
    return names[vk] = out;
}

std::string KeyName(uint32_t vk) {
    std::string name = KeyText(vk);
    if (name.empty()) return vk && vk != VK_F10 ? F("Key {}", {std::to_string(vk)}) : std::string("F10");
    return name;
}

std::string KeysText(int input) {
    uint32_t k = KeysOf(input);
    std::string out;
    for (uint32_t vk : {k & 0xFFFF, k >> 16}) {
        if (!vk) continue;
        std::string name = KeyText(vk);
        out += (out.empty() ? "" : " / ") + (name.empty() ? F("Key {}", {std::to_string(vk)}) : name);
    }
    return out;
}

bool Foreground() {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return fg && pid == GetCurrentProcessId();
}

bool Down(uint32_t vk) { return (GetAsyncKeyState(int(vk)) & 0x8000) != 0; }

// Only the window thread owns these edges. On Windows its low-priority timer also samples
// foreground shortcuts that an overlay consumed. SDL keyboard state comes from its event queue.
bool menu_key_down[256]{};
uint32_t MenuVk() { return g_menu_key ? g_menu_key : uint32_t(VK_F10); }

void MenuKeyState(uint32_t vk, bool down) {
    if (vk >= 256) return;
    bool& was = menu_key_down[vk];
    bool pressed = down && !was;
    was = down;
    if (!pressed || (vk != MenuVk() && vk != VK_ESCAPE)) return;
    if (vk == VK_ESCAPE && g_wait.input >= 0) {
        g_wait.input = -1;
        g_wait.refused = 0;
        g_wait.held = VK_ESCAPE;
        return;
    }
    if (g_wait.input >= 0 || g_wait.held) return;
    if (vk == VK_ESCAPE && ImGui::GetCurrentContext() && ImGui::GetInputTextState(ImGui::GetActiveID())) return;
    if (native_quit::Active()) {
        if (vk == VK_ESCAPE) native_quit::Cancel();
        return;
    }
    if (vk == MenuVk()) g_open = !g_open;
    else if (g_quit_asking) g_quit_asking = false;
    else if (g_title_asking) g_title_asking = false;
    else g_open = false;
}

#ifdef _WIN32
constexpr UINT_PTR kMenuKeyTimer = 0x434D;
void PollMenuShortcuts(HWND window) {
    if (!Foreground()) return;
    const bool menu = Down(MenuVk()), escape = Down(VK_ESCAPE);
    // Take the snapshot first, then check the queue. A press or release awaiting dispatch
    // owns its edge, even if several UI frames passed while the window thread was busy.
    MSG queued;
    if (PeekMessageW(&queued, window, WM_KEYFIRST, WM_KEYLAST, PM_NOREMOVE)) return;
    // When both shortcuts were intercepted between polls, a held Escape belongs to the
    // closed menu. Record it before opening settings with the other key.
    if (menu && escape && !g_open && MenuVk() != VK_ESCAPE) menu_key_down[VK_ESCAPE] = true;
    MenuKeyState(MenuVk(), menu);
    if (MenuVk() != VK_ESCAPE) MenuKeyState(VK_ESCAPE, escape);
}
#endif

// an input's keys set, its two slots (keys.h), applied at once
void SetInputKeys(int input, uint32_t first, uint32_t second) {
    KeysLoad(std::string("key_") + cv::kKeyInputs[input].name, std::to_string(first) + "/" + std::to_string(second));
}

// the key taken for the slot that waits: off every other slot that had it, then on that one; true: saved
bool TakeKey(uint32_t vk) {
    for (int i = 0; i < cv::kKeyInputCount; i++) {
        uint32_t k = KeysOf(i), first = k & 0xFFFF, second = k >> 16;
        if (i == g_wait.input) continue;
        if (first == vk || second == vk) SetInputKeys(i, first == vk ? 0 : first, second == vk ? 0 : second);
    }
    uint32_t k = KeysOf(g_wait.input), first = k & 0xFFFF, second = k >> 16;
    if (g_wait.slot == 0) first = vk;
    else second = vk;
    if (g_wait.slot == 0 && second == vk) second = 0;
    if (g_wait.slot == 1 && first == vk) first = 0;
    SetInputKeys(g_wait.input, first, second);
    LOGR("menu: %s's key %d taken: %u", cv::kKeyInputs[g_wait.input].name, g_wait.slot + 1, vk);
    g_wait.input = -1;
    g_wait.held = vk;
    g_wait.refused = 0;
    if (cv::MouseButton(vk)) g_wait.took_mouse = ImGui::GetFrameCount();
    return true;
}

// the slot that waits, each frame (render thread): the next key or mouse button pressed down; true when a key was
// taken (the settings to save). Keys read as the game reads them (GetAsyncKeyState, the SDK's on Linux: SDL's keys by
// the same codes), only while the game window is in front
bool KeyCapture() {
    // a test's key (MenuKey, MenuMouse): pressed now, as a real one is, and taken only by a slot that waits now
    uint32_t test = g_test_key.exchange(0);
    if (g_wait.input < 0) return false;
    if (!g_open) {
        g_wait.input = -1;
        return false;
    }
    // the window gone behind another: the wait is over (a key pressed there is not the game's); while it is behind
    // the keys are not looked at, so a wait then takes no key held as it comes back, only one pressed after all were
    // let go
    bool fg = Foreground();
    if (g_wait.fg && !fg) {
        g_wait.input = -1;
        g_wait.fg = false;
        return false;
    }
    g_wait.fg = fg;
    if (!fg) g_wait.armed = false;
    uint32_t vk = test;
    if (!vk && fg) {
        bool any = false, alt_gr = false;
        for (uint32_t k = 1; k < 255; k++) {
            bool d = Down(k);
            if (d && !g_wait.down[k] && g_wait.armed && cv::KeyBindable(k) && (!vk || k == VK_RMENU)) vk = k;
            alt_gr |= d && !g_wait.down[k] && k == VK_RMENU;
            any |= d && k != VK_SHIFT && k != VK_CONTROL && k != VK_MENU;
            g_wait.down[k] = d;
        }
        if (!g_wait.armed) {
            g_wait.armed = !any;  // the key or click that chose the slot let go first
            return false;
        }
        if (alt_gr) vk = VK_RMENU;  // AltGr: Windows presses the left Ctrl with it
    }
    if (!vk) return false;
    if (vk == VK_ESCAPE) {
        g_wait.input = -1;
        g_wait.held = VK_ESCAPE;
        g_wait.refused = 0;
        return false;
    }
    if (cv::MouseButton(vk)) {
        ImVec2 m = ImGui::GetIO().MousePos;
        bool on = m.x >= g_wait.a.x && m.x < g_wait.b.x && m.y >= g_wait.a.y && m.y < g_wait.b.y;
        if (!on) {  // a click elsewhere stops the wait
            g_wait.input = -1;
            return false;
        }
        return TakeKey(vk);
    }
    if (vk == (g_menu_key ? g_menu_key : uint32_t(VK_F10))) {  // the menu's own key (F10 is free when it has another)
        g_wait.refused = vk;
        return false;
    }
    if (!cv::KeyBindable(vk)) return false;
    return TakeKey(vk);
}

void Style(float scale) {
    ImGuiStyle& st = ImGui::GetStyle();
    ImGui::StyleColorsDark(&st);
    st.WindowRounding = 6;
    st.FrameRounding = 4;
    st.TabRounding = 4;
    st.WindowPadding = {14, 12};
    st.FramePadding = {8, 5};
    st.ItemSpacing = {10, 8};
    ImVec4* c = st.Colors;
    // Castlevania red over near black
    ImVec4 red{0.55f, 0.08f, 0.10f, 1}, red_hi{0.72f, 0.12f, 0.14f, 1}, red_lo{0.40f, 0.06f, 0.08f, 1};
    c[ImGuiCol_WindowBg] = {0.06f, 0.05f, 0.06f, 0.94f};
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = red_lo;
    c[ImGuiCol_Tab] = red_lo;
    c[ImGuiCol_TabHovered] = red_hi;
    c[ImGuiCol_TabSelected] = red;
    c[ImGuiCol_Button] = red_lo;
    c[ImGuiCol_ButtonHovered] = red_hi;
    c[ImGuiCol_ButtonActive] = red;
    c[ImGuiCol_FrameBg] = {0.16f, 0.13f, 0.14f, 1};
    c[ImGuiCol_FrameBgHovered] = {0.26f, 0.16f, 0.18f, 1};
    c[ImGuiCol_FrameBgActive] = {0.32f, 0.18f, 0.20f, 1};
    c[ImGuiCol_Header] = red_lo;
    c[ImGuiCol_HeaderHovered] = red_hi;
    c[ImGuiCol_HeaderActive] = red;
    c[ImGuiCol_CheckMark] = {0.95f, 0.80f, 0.45f, 1};
    c[ImGuiCol_NavHighlight] = {0.95f, 0.80f, 0.45f, 1};
    st.ScaleAllSizes(scale);
}

// tests (MenuDrag): the drag asked for played as a mouse would: to the title bar's middle, pressed, moved there in
// eight steps a frame apart, let go; ImGui moves the menu as it does for the mouse's own
void PlayDrag(ImGuiWindow* w) {
    ImGuiIO& io = ImGui::GetIO();
    if (g_drag.frame < 0) {
        if (!g_drag.asked || !w || !g_open) return;
        g_drag.from = {w->Pos.x + w->Size.x * 0.5f, w->Pos.y + w->TitleBarHeight * 0.5f};
        g_drag.frame = 0;
    }
    constexpr int kSteps = 8;
    int f = g_drag.frame++;
    if (f == 0) {
        io.AddMousePosEvent(g_drag.from.x, g_drag.from.y);
    } else if (f == 1) {
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    } else if (f < 2 + kSteps) {
        float t = float(f - 1) / kSteps;
        io.AddMousePosEvent(g_drag.from.x + g_drag.dx * t, g_drag.from.y + g_drag.dy * t);
    } else {
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        g_drag.frame = -1;
        g_drag.asked = false;
    }
}

// tests (MenuMouse): the click asked for, a frame at a time; before KeyCapture, so the button's down reaches ImGui's
// frame and KeyCapture's together
void PlayMouse() {
    std::lock_guard lock(g_mouse.m);
    ImGuiIO& io = ImGui::GetIO();
    if (g_mouse.frame < 0) {
        if (g_mouse.control.empty() || !g_open) return;
        ImVec2 a, b;
        if (!g_marks.Where(g_mouse.control, a, b)) {
            // out of sight: scrolled to first, as click= does (a page's later rows at a small size)
            if (++g_mouse.waited <= 60) {
                g_marks.Reveal(g_mouse.control);
                return;
            }
            LOGE("menu: no %s to click with the mouse", g_mouse.control.c_str());
            g_mouse.control.clear();
            g_mouse.waited = 0;
            return;
        }
        g_mouse.waited = 0;
        g_mouse.at = {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
        g_mouse.frame = 0;
    }
    static const uint32_t kVk[] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON};
    int f = g_mouse.frame++;
    if (f == 0) {
        io.AddMousePosEvent(g_mouse.at.x, g_mouse.at.y);
    } else if (f == 1) {
        io.AddMouseButtonEvent(g_mouse.button, true);  // ImGui's next frame has it down
    } else if (f == 2) {
        g_test_key = kVk[g_mouse.button];  // and this frame's KeyCapture
    } else if (f == 5) {
        io.AddMouseButtonEvent(g_mouse.button, false);
        g_mouse.frame = -1;
        g_mouse.control.clear();
    }
}

}  // namespace

bool MenuOpen() { return g_open; }

// The cursor and backdrop are retail sprites. Match the running game's text, even
// when the launcher and the F10 settings menu use a different language.
namespace {
int GameLanguage() {
    if (cv::kEurope) {
        switch (app::kGame.language()) {
            case 3: return words::kDe;
            case 4: return words::kFr;
            case 5: return words::kEs;
            case 6: return words::kIt;
        }
    }
    if (TranslationActive() && g_translation == "PTBR-PS2") return words::kPt;
    return words::kEn;
}

void NativeText(ImFont* font, float fs, const char* str, float x, float y, float limit, ImU32 color,
                const char* mark, ImU32 bottom = 0) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 dim = font->CalcTextSizeA(fs, FLT_MAX, 0, str);
    if (dim.x > limit) {
        fs *= limit / dim.x;
        dim = font->CalcTextSizeA(fs, FLT_MAX, 0, str);
    }
    ImVec2 pos{std::round(x - dim.x / 2), std::round(y - fs * 0.5f)};
    float edge = std::max(1.f, std::round(fs * 0.034f));
    for (float dx : {-edge, edge})
        for (float dy : {-edge, edge})
            dl->AddText(font, fs, {pos.x + dx, pos.y + dy}, IM_COL32(0, 3, 14, 245), str);
    int first = dl->VtxBuffer.Size;
    dl->AddText(font, fs, pos, color, str);
    if (bottom && first < dl->VtxBuffer.Size) {
        // Only shade the letters. The dark outline stays the same on every background.
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size,
            {x, y - fs * 0.40f}, {x, y + fs * 0.31f}, color, bottom);
    }
    if (g_marks.On()) {
        g_marks.Text(str);
        g_marks.Rect(mark, pos, {pos.x + dim.x, pos.y + fs});
    }
}

void DrawNewGamePlus() {
    auto p = ngplus::Current();
    static int deferred = 0;
    static double expires = 0;
    if (int room = ngplus::TakeFullNotice()) {
        deferred = room;
        expires = ImGui::GetTime() + 7.0;
    }
    if (deferred && (RoomId() != deferred || ImGui::GetTime() >= expires)) deferred = 0;
    if (!p.page && !p.source && !p.empty && !(deferred && GameplayHudVisible())) return;
    const int lang = GameLanguage();
    auto word = [lang](words::Key k) { return words::kRows[k.row].text[lang]; };
    auto binding = [&](int control, const char* xbox, words::Key ps2) {
        std::string label = g_button_layout == 1 ? word(ps2) : xbox;
        uint32_t k = KeysOf(control);
        if (k) label += " / " + KeyName((k & 0xFFFF) ? k & 0xFFFF : k >> 16);
        return label;
    };

    ImVec2 size = ImGui::GetIO().DisplaySize;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    float u = std::min(size.x / 640.f, size.y / 448.f), cx = size.x / 2, cy = size.y / 2;
    constexpr ImU32 gold = IM_COL32(255, 224, 143, 255), pale = IM_COL32(210, 227, 255, 255);
    auto line = [&](float y, float height, const std::string& label, ImU32 ink, const char* mark) {
        NativeText(ImGui::GetFont(), height * u, label.c_str(), cx, y, 456 * u, ink, mark);
    };
    if (!p.page && !p.source && !p.empty) {
        dl->AddRectFilled({cx - 232 * u, cy + 100 * u}, {cx + 232 * u, cy + 131 * u}, IM_COL32(3, 13, 48, 206));
        line(cy + 115 * u, 17, word("I.D. roster full. Make room at Julia's shop and return."), gold, "ngplus.full");
        return;
    }
    if (p.page == ngplus::Source || p.page == ngplus::Destination) {
        const auto accept = binding(cv::kKeyA, "A", "Cross");
        std::string hint;
        if (p.page == ngplus::Source) {
            hint = p.source ? accept + "    " + word("Choose a completed save")
                            : word("Highlight a completed save for New Game+.");
        } else if (p.source == p.target) {
            hint = word("Choose a different slot. This save is protected.");
        } else {
            hint = accept + "    " + word("Choose a destination") + "    /    " +
                   (p.occupied ? word("Overwrite slot") : word("Empty slot")) + " " + std::to_string(p.target);
        }
        dl->AddRectFilled({cx - 264 * u, 4 * u}, {cx + 264 * u, 48 * u}, IM_COL32(3, 13, 48, 226));
        std::string caption = word("New Game+");
        if (p.page == ngplus::Destination) caption += std::string("    /    ") + word("Source slot") + " " + std::to_string(p.source);
        line(15 * u, 16, caption, gold, "ngplus.title");
        line(35 * u, 18, hint, IM_COL32_WHITE, "ngplus.hint");
        return;
    }
    if (!p.target) {
        std::string hint;
        if (!p.empty) hint = word("To replace a save, choose New Game+ on the title screen.");
        else if (!p.source) hint = word("Highlight a completed save for New Game+.");
        else hint = binding(cv::kKeyY, "Y", "Triangle") + "    " + word("New Game+");
        dl->AddRectFilled({cx - 232 * u, 10 * u}, {cx + 232 * u, 41 * u}, IM_COL32(3, 13, 48, 206));
        line(25 * u, 18, hint, gold, "ngplus.hint");
        return;
    }
    dl->AddRectFilled({0, 0}, size, IM_COL32(0, 0, 12, 140));
    dl->AddRectFilled({cx - 244 * u, cy - 89 * u}, {cx + 244 * u, cy + 89 * u}, IM_COL32(3, 13, 48, 248));
    dl->AddRect({cx - 244 * u, cy - 89 * u}, {cx + 244 * u, cy + 89 * u}, IM_COL32(129, 189, 240, 255), 0, 0, u);
    dl->AddRect({cx - 240 * u, cy - 85 * u}, {cx + 240 * u, cy + 85 * u}, IM_COL32(36, 85, 133, 255));
    const char* mode = p.mode == 2 ? "Trevor" : p.mode == 1 ? "Crazy" : "Hector";
    line(cy - 64 * u, 22, std::string(word("New Game+")) + "   /   " + mode + "   /   " +
                         word("Difficulty") + " " + std::to_string(p.tier) + "/" + std::to_string(ngplus::kLastTier),
         gold, "ngplus.title");
    line(cy - 35 * u, 16, std::string(word("Source slot")) + " " + std::to_string(p.source), pale, "ngplus.from");
    std::string target = std::string(p.occupied ? word("Overwrite slot") : word("Empty slot")) + " " + std::to_string(p.target);
    if (p.empty > 1) target = "<    " + target + "    >";
    dl->AddRectFilled({cx - 152 * u, cy - 18 * u}, {cx + 152 * u, cy + 15 * u}, IM_COL32(111, 41, 127, 255), 3 * u);
    line(cy - 2 * u, 20, target, IM_COL32_WHITE, "ngplus.to");
    if (p.page == ngplus::Confirm) {
        line(cy + 32 * u, 16, p.occupied ? word("Replace this save permanently?") : word("Start New Game+?"),
             p.occupied ? gold : pale, "ngplus.keep");
        for (bool yes : {true, false}) {
            float x = cx + (yes ? -68 : 68) * u;
            bool focus = yes == p.yes;
            if (focus) dl->AddRectFilled({x - 60*u, cy + 48*u}, {x + 60*u, cy + 79*u}, IM_COL32(111, 41, 127, 255));
            NativeText(ImGui::GetFont(), 18*u, yes ? word("Yes") : word("No"), x, cy + 63*u, 110*u,
                       focus ? gold : pale, yes ? "ngplus.yes" : "ngplus.no");
            if (focus) g_marks.Text(yes ? "ngplus.focus.yes" : "ngplus.focus.no");
        }
        return;
    }
    line(cy + 32 * u, 16, word("Your original save will stay unchanged."), pale, "ngplus.keep");
    line(cy + 63 * u, 16, binding(cv::kKeyA, "A", "Cross") + "  " + word("Start game") + "       " +
                         binding(cv::kKeyB, "B", "Circle") + "  " + word("Cancel"), gold, "ngplus.actions");
}
}  // namespace

namespace native_quit {
namespace {
enum class Question { Off, No, Yes, Drain, Close };
std::atomic<Question> question{Question::Off};
std::mutex pad_lock;
bool held = false;
std::atomic<bool> from_title{false};
ImFont* label_font = nullptr;
struct RowState {
    uint32_t frame;
    int16_t center;
    uint8_t plusCenter; // title Y relative to the screen centre
    bool title : 1, selected : 1, plusSelected : 1;
};
std::atomic<RowState> drawn{};

bool DrawWord(bool title, const char* text, float x, float y, float sy, uint8_t light, bool plus = false) {
    const auto& label = plus ? art::plus_label : art::Current(title);
    const auto& word = label.At(sy * app::Get().render_percent / 100.f);
    if ((!plus && word.text != text) || word.triangles.empty()) return false;
    auto* dl = ImGui::GetForegroundDrawList();
    float dx = sy * (7.f / 6.f) / word.scale, dy = sy / word.scale;
    // The original sprites line up with pixel centres on a 512 x 448 grid.
    const float aspect = app::Widescreen() ? app::WideAspect() : 4.f / 3.f;
    const ImVec2 origin{x - (word.width * dx + 448.f * sy * aspect / 512.f) * .5f,
                        y - (word.height * dy + sy) * .5f};
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    // Use the atlas's white pixel for the sampled vertex colors. The draw
    // list handles offsets the same way as the rest of the overlay.
    dl->PrimReserve(int(word.triangles.size()), int(word.vertices.size()));
    unsigned first = dl->_VtxCurrentIdx;
    for (auto index : word.triangles) dl->PrimWriteIdx(ImDrawIdx(first + index));
    for (const auto& v : word.vertices)
        dl->PrimWriteVtx({origin.x + (v.x + .5f) * dx, origin.y + (v.y + .5f) * dy}, uv, Shade(v.color, light));
    if (g_marks.On()) {
        g_marks.Text(text);
        g_marks.Rect(plus ? "native.plus" : title ? "native.title" : "native.pause", origin,
                     {origin.x + word.width * dx, origin.y + word.height * dy});
        g_marks.Text(plus ? "art.plus" : title ? "art.title" : "art.pause");
        if (word.scale > 1) g_marks.Text("art.hd");
    }
    return true;
}

}  // namespace

void Row(bool title, int y, bool selected, int plusY, bool plusSelected) {
    drawn.store({d3d::Swaps(), int16_t(title ? y + 224 : y), uint8_t(plusY), title, selected, plusSelected});
}

bool Active() { return question != Question::Off; }

void Ask(bool title) {
    std::lock_guard lock(pad_lock);
    if (Active() || g_open) return;
    held = true;  // wait for the press that chose Quit to be released
    from_title = title;
    question = Question::No;
    LOGR("quit: asked on the %s", title ? "title" : "pause menu");
}

void Cancel() {
    std::lock_guard lock(pad_lock);
    if (question == Question::No || question == Question::Yes) question = Question::Drain;
}

// Keyboard bindings and controllers have already been combined. Discard the entire closing
// press, including repeats, so a cancellation cannot also choose the row or leave the menu.
bool Pad(const input::Pad& p) {
    if (!Active()) return false;
    std::lock_guard lock(pad_lock);
    bool a = p.analog[0] > 0x40, cancel = p.analog[1] > 0x40 || (p.buttons & 0x30);
    bool left = (p.buttons & 4) || p.lx < -16000, right = (p.buttons & 8) || p.lx > 16000;
    bool down = a || cancel || left || right;
    auto q = question.load();
    if (q == Question::Drain) {
        if (!down && !(p.buttons & 0xCF)) question = Question::Off;
    } else if ((q == Question::Yes || q == Question::No) && !held) {
        if (cancel) question = Question::Drain;
        else if (a) question = q == Question::Yes ? Question::Close : Question::Drain;
        else if (left != right) question = left ? Question::Yes : Question::No;
    }
    held = down && (held || a || cancel);  // allow A while still holding a direction
    return true;
}

void Draw() {
    auto q = question.load();
    if (q == Question::Close) {
        QuitGame();
        return;
    }
    bool asking = q == Question::No || q == Question::Yes;
    const RowState row = drawn.load();
    bool visible = row.center && d3d::Swaps() - row.frame <= 1;
    if (!visible && !asking) return;
    ImVec2 size = ImGui::GetIO().DisplaySize;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    int lang = GameLanguage();
    auto word = [lang](words::Key k) { return words::kRows[k.row].text[lang]; };
    if (visible) {
        bool title = row.title;
        // The game updates the screen fade after submitting the sprites.
        // Read it at presentation, when the overlay joins the same frame.
        float fade = 128.f;
        if (title && mem::Base()) std::memcpy(&fade, mem::Base() + CV_PICK(0x99E648, 0x9A5A58), sizeof(fade));
        uint8_t light = Brightness(fade);
        auto picture = cv::Picture(size.x, size.y, app::Widescreen() ? app::WideAspect() : 4.f / 3.f);
        float sy = picture.height / 448.f;
        float x = size.x * 0.5f + (title ? 0 : 12.f * picture.height / 384.f);
        ImFont* font = label_font;
        if (!font || (lang == words::kRu && !font->FindGlyphNoFallback(0x0412))) font = ImGui::GetFont();
        // Both sprite sheets shade white to silver. The pause labels have a lighter base.
        if (light && sy > 0 && !DrawWord(title, word("Quit"), x, picture.top + row.center * sy, sy, light))
            NativeText(font, sy * (title ? 24 : 22), word("Quit"), x, picture.top + (row.center + 1) * sy,
                       sy * (title ? 188 : 92), Shade(IM_COL32_WHITE, light), title ? "native.title" : "native.pause",
                       Shade(title ? IM_COL32(192, 190, 192, 255) : IM_COL32(208, 206, 208, 255), light));
        if (light && sy > 0 && row.plusCenter) {
            auto caption = word("New Game+");
            float y = picture.top + (224 + row.plusCenter) * sy;
            if (!DrawWord(true, caption, x, y, sy, light, true))
                NativeText(font, sy * 24, caption, x, y, sy * 208, Shade(IM_COL32_WHITE, light),
                           "native.plus", Shade(IM_COL32(192, 190, 192, 255), light));
            if (row.plusSelected) g_marks.Text("ngplus.focus");
        }
        if (row.selected) g_marks.Text("native.focus");
    }
    if (!asking) return;
    float u = std::min(size.x / 640.f, size.y / 448.f), cx = size.x / 2, cy = size.y / 2;
    dl->AddRectFilled({0, 0}, size, IM_COL32(0, 0, 12, 126));
    dl->AddRectFilled({cx - 264*u, cy - 49*u}, {cx + 264*u, cy + 49*u}, IM_COL32(3, 13, 48, 246));
    dl->AddRect({cx - 264*u, cy - 49*u}, {cx + 264*u, cy + 49*u}, IM_COL32(129, 189, 240, 255), 0, 0, u);
    dl->AddRect({cx - 260*u, cy - 45*u}, {cx + 260*u, cy + 45*u}, IM_COL32(36, 85, 133, 255));
    const char* prompt = from_title ? word("Quit the game?") :
                                      word("Quit the game and lose any progress since the last save?");
    NativeText(ImGui::GetFont(), 19*u, prompt, cx, cy - 18*u, 490*u, IM_COL32_WHITE, "native.ask");
    for (bool yes : {true, false}) {
        bool selected = (q == Question::Yes) == yes;
        float x = cx + (yes ? -70 : 70)*u;
        if (selected) dl->AddRectFilled({x-60*u, cy+4*u}, {x+60*u, cy+34*u}, IM_COL32(111, 41, 127, 255), 3*u);
        NativeText(ImGui::GetFont(), 20*u, yes ? word("Yes") : word("No"), x, cy + 19*u, 110*u,
             selected ? IM_COL32_WHITE : IM_COL32(175, 190, 220, 255), yes ? "native.yes" : "native.no");
    }
    g_marks.Text(q == Question::Yes ? "native.focus.yes" : "native.focus.no");
}
}  // namespace native_quit

namespace {

// the menu's window: its id after ###, the same in every language (its title, MenuTitle, is the language's)
constexpr const char* kMenuTitle = "###settings";

// the title, or the menu's name alone where the window is too narrow for it (a long language at a small size)
std::string MenuTitle(float width) {
    const char* title = T("Castlevania: Curse of Darkness - Settings");
    const ImGuiStyle& st = ImGui::GetStyle();
    float room = width - 2 * st.WindowPadding.x - ImGui::GetFrameHeight() - st.ItemInnerSpacing.x;
    if (ImGui::CalcTextSize(title).x > room) title = T("Settings menu");
    return std::string(title) + kMenuTitle;
}

// where the menu's top left stands this frame, its size given: at the screen's right, centred down, until its title
// bar is dragged (ImGui moves it, by the mouse, before the menu is drawn); then wherever it was dropped, kept wholly
// inside the picture, which a smaller window or another display mode moves it back into
ImVec2 MenuPlace(ImVec2 size, float margin, const char* title) {
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 room{std::max(0.0f, io.DisplaySize.x - size.x), std::max(0.0f, io.DisplaySize.y - size.y)};
    ImGuiWindow* w = ImGui::FindWindowByName(title);
    if (w && ImGui::GetCurrentContext()->MovingWindow == w) {
        g_menu_dragged = true;
        g_menu_share = {room.x > 0 ? std::clamp(w->Pos.x / room.x, 0.0f, 1.0f) : 0.0f,
                        room.y > 0 ? std::clamp(w->Pos.y / room.y, 0.0f, 1.0f) : 0.0f};
    }
    PlayDrag(w);
    if (!g_menu_dragged) return {std::max(0.0f, io.DisplaySize.x - margin - size.x), room.y * 0.5f};
    return {std::round(g_menu_share.x * room.x), std::round(g_menu_share.y * room.y)};
}

}  // namespace
// tests: the page shown scrolled to its end at the menu's next frame (keyboard.cpp's live entry menuscroll), and how
// far down it is (telemetry's menu_scroll)
void MenuScrollEnd() { g_scroll_end = true; }
// keyboard.cpp's live entry menukey=<vk>: that key pressed for the slot that waits, as KeyCapture reads one (on Windows
// the keyboard's state is a real key's alone)
void MenuKey(uint32_t vk) { g_test_key = vk; }
// keyboard.cpp's live entry menumouse=<control>/<button>: that mouse button clicked on the control (PlayMouse)
void MenuMouse(const std::string& control, int button) {
    std::lock_guard lock(g_mouse.m);
    if (g_mouse.frame >= 0) return;
    g_mouse.control = control;
    g_mouse.button = button;
}
// keyboard.cpp's live entry menudrag=<dx>/<dy>: the menu's title bar dragged that far (PlayDrag)
void MenuDrag(float dx, float dy) {
    if (g_drag.asked) return;
    g_drag.dx = dx;
    g_drag.dy = dy;
    g_drag.asked = true;
}
float MenuScroll() { return g_menu_scroll; }
unsigned MenuTextOverflow() { return g_menu_text_overflow.load(std::memory_order_relaxed); }
void MenuToggle() { g_open = !g_open; }

// keyboard.cpp's live entry click=<control>: the menu's control of that name (CV_MENU_STATE's) clicked
void MenuClick(const std::string& name) {
    std::lock_guard lock(g_click_m);
    g_click = name;
    g_click_wait = 0;
}

// the menu's language, the launcher's (launcher_language, words.h's codes; English for one not known): from the
// settings file at the start (game_info.cpp) and as the launcher kept open changes it (keyboard.cpp SettingsWatch)
void MenuLanguage(const std::string& code) {
    int was = words::Current();
    words::Set(code);
    if (words::Current() != was) LOGR("menu: in %s", words::kLanguages[words::Current()].name);
}

namespace {

// every language's letters (words.h): Latin with its accents, Cyrillic, the dashes, quotes and ellipsis
const ImWchar kMenuGlyphs[] = {0x0020, 0x017F, 0x0400, 0x045F, 0x2013, 0x2026, 0};

// a font with all of them: Segoe UI on Windows; on Linux the system's DejaVu Sans, Noto Sans or Liberation Sans,
// else the P052 a release's fonts folder has for the launcher; empty for none (ImGui's own then: Latin letters only)
std::string MenuFont() {
#ifdef _WIN32
    return "C:\\Windows\\Fonts\\segoeui.ttf";
#else
    static const char* kFonts[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf", "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/google-noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf"};
    std::error_code ec;
    for (const char* f : kFonts)
        if (std::filesystem::exists(f, ec)) return f;
    std::filesystem::path own = app::ExeDir() / "fonts" / "P052-Roman.otf";
    return std::filesystem::exists(own, ec) ? own.string() : std::string();
#endif
}

}  // namespace

// the game window is up, before the first frame: the font, sized for the monitor
void MenuWindow() {
#ifdef _WIN32
    SetTimer(static_cast<HWND>(app::Window()), kMenuKeyTimer, 16, nullptr);
#endif
    std::lock_guard lock(app::UiLock());
    float scale = std::max(1.0f, app::Desktop().height / 1080.0f);
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    io.ConfigWindowsMoveFromTitleBarOnly = true;  // the menu moves by its title bar, its rows and lists keep the mouse
    std::string font = MenuFont();
    if (font.empty() || !io.Fonts->AddFontFromFileTTF(font.c_str(), 20.0f * scale, nullptr, kMenuGlyphs)) {
        LOGE("menu: no font with every language's letters (%s): ImGui's own", font.empty() ? "none found" : font.c_str());
        ImFontConfig cfg;
        cfg.SizePixels = 13.0f * scale;
        io.Fonts->AddFontDefault(&cfg);
    }
    // The same bold italic Palatino face as the launcher's, with the regular menu font as a fallback.
    native_quit::label_font = nullptr;
    std::error_code ec;
#ifdef _WIN32
    const std::filesystem::path labels[] = {L"C:\\Windows\\Fonts\\palabi.ttf", L"C:\\Windows\\Fonts\\georgiaz.ttf"};
#else
    const std::filesystem::path labels[] = {app::ExeDir() / "fonts" / "P052-BoldItalic.otf",
                                            "/usr/share/fonts/opentype/urw-base35/P052-BoldItalic.otf",
                                            "/usr/share/fonts/truetype/dejavu/DejaVuSerif-BoldItalic.ttf"};
#endif
    for (const auto& path : labels) {
        if (!std::filesystem::exists(path, ec)) continue;
        native_quit::label_font = io.Fonts->AddFontFromFileTTF(path.string().c_str(), 52.f * scale, nullptr, kMenuGlyphs);
        if (native_quit::label_font) break;
    }
    Style(scale);
    g_scaled = true;
}

// window thread: the menu key and Escape are taken here so the host does nothing with them (F10 alone would put
// the window in menu mode). Process the edge even if the next picture is several steps away
extern std::atomic<bool> g_closing;  // keyboard.cpp

bool MenuMessage(void* window, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result) {
    if (msg == WM_CLOSE) g_closing = true;
    if (msg == WM_ACTIVATE) {
        std::lock_guard lock(app::UiLock());
        const bool active = (wp & 0xffff) != WA_INACTIVE;
        std::fill(std::begin(menu_key_down), std::end(menu_key_down), false);
        if (MenuVk() < 256) menu_key_down[MenuVk()] = active && Down(MenuVk());
        menu_key_down[VK_ESCAPE] = active && Down(VK_ESCAPE);
        if (!active) {
            g_wait.input = -1;
            g_wait.held = 0;
        }
    }
#ifdef _WIN32
    if (msg == WM_TIMER && wp == kMenuKeyTimer) {
        std::lock_guard lock(app::UiLock());
        PollMenuShortcuts(static_cast<HWND>(window));
        *result = 0;
        return true;
    }
#endif
    bool key = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYUP;
    if (key) {
        std::lock_guard lock(app::UiLock());
        bool own = wp == MenuVk() || (wp == VK_ESCAPE && (g_open || menu_key_down[VK_ESCAPE]));
        bool down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
        if (wp < 256 && !(down && (lp & (1u << 30)))) {
            MenuKeyState(uint32_t(wp), down);
            if (!down && g_wait.held == wp) g_wait.held = 0;
        }
        if (own || wp == VK_F10) {
            *result = 0;
            return true;
        }
    }
    // Alt as a key of the keyboard's (keys.h): not Windows' too, whose menu bar would take the keys after it
    if ((msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP) && wp == VK_MENU && (KeyBound(VK_LMENU) || KeyBound(VK_RMENU))) {
        *result = 0;
        return true;
    }
    return false;
}

void SettingsWatch();  // keyboard.cpp

// the settings the SDK's renderer reads: each frame, and before it starts (GameInit), as DLSS is chosen then
void MenuToRenderer() {
    app::g_frame_skip.store(g_frame_skip, std::memory_order_relaxed);
    // reflections are not offered: an older build's lighting and reflections (7) is lighting
    if (g_ray_tracing & 6) g_ray_tracing = 5;
    gpu::g_surface_depth.store(std::min<uint32_t>(g_surface_depth, 2), std::memory_order_relaxed);
    gpu::g_antialias.store(std::min<uint32_t>(g_antialias, 2), std::memory_order_relaxed);
    gpu::g_upscale.store(std::min<uint32_t>(g_upscale, 3), std::memory_order_relaxed);
    gpu::g_aa_sharpness.store(std::min<uint32_t>(g_sharpening, 100), std::memory_order_relaxed);
    // (off in a save room whatever the setting: widescreen.cpp's g_save_room)
    gpu::g_ambient_occlusion.store(g_save_room.load(std::memory_order_relaxed) ? 0u : std::min<uint32_t>(g_ambient_occlusion, 2),
                                   std::memory_order_relaxed);
    gpu::g_ray_tracing.store(g_ray_tracing & (gpu::kRtAmbientOcclusion | gpu::kRtLighting), std::memory_order_relaxed);
    gpu::g_dlss_rr.store(g_dlss_rr, std::memory_order_relaxed);
    gpu::g_dlss_performance_k.store(g_dlss_performance_k, std::memory_order_relaxed);
    gpu::g_rt_lighting_strength.store(float(std::min<uint32_t>(g_rt_lighting, 200)) / 100.0f, std::memory_order_relaxed);
    gpu::g_rt_quality.store(std::min<uint32_t>(g_rt_quality, 3), std::memory_order_relaxed);
    // and the SDK's mixer
    audio::g_volume.store(float(std::min<uint32_t>(g_volume, 200)) / 100.0f, std::memory_order_relaxed);
    audio::g_stream_volume.store(float(std::min<uint32_t>(g_music_volume, 200)) / 100.0f, std::memory_order_relaxed);
    audio::g_movie_volume.store(float(std::min<uint32_t>(g_movie_volume, 200)) / 100.0f, std::memory_order_relaxed);
    audio::g_buffer_volume.store(float(std::min<uint32_t>(g_effects_volume, 200)) / 100.0f, std::memory_order_relaxed);
}

void MenuUi(double fps) {
    SettingsWatch();
    PresenceFrame();
    MenuToRenderer();
    if (!g_scaled) return;
    if (g_wait.held && !Down(g_wait.held)) g_wait.held = 0;
    ImGuiIO& io = ImGui::GetIO();
    {
        std::lock_guard lock(g_click_m);
        if (g_click_wait >= 0 && g_marks.Click(g_click)) {
            g_click_wait = -1;
        } else if (g_click_wait >= 0 && ++g_click_wait > 60) {
            LOGE("menu: no %s to click", g_click.c_str());
            g_click_wait = -1;
        }
    }
    if (g_fps_counter) {
        // with frame generation, the frames reaching the screen, and the game's own beside them
        char text[128];
        app::FrameGenState fg = app::FrameGen();
        if (g_frame_skip) {
            double drawn = gpu::g_drawn_fps.load(std::memory_order_relaxed);
            if (fg.active && fg.shown_fps > drawn + 1)
                std::snprintf(text, sizeof(text), "%.0f FPS (%.0f %s)  %s %.0f%%", fg.shown_fps, drawn,
                              T("drawn FPS"), T("Game speed"), fps * 100 / 60);
            else
                std::snprintf(text, sizeof(text), "%.0f %s  %s %.0f%%", drawn, T("drawn FPS"), T("Game speed"), fps * 100 / 60);
        } else if (fg.active && fg.shown_fps > fps + 1)
            std::snprintf(text, sizeof(text), "%.0f FPS (game %.0f)", fg.shown_fps, fps);
        else if (uint32_t times = app::Speed(); times > 1)  // sped up: one of each so many frames shown
            std::snprintf(text, sizeof(text), "%.0f FPS (game %.0f)", fps / times, fps);
        else
            std::snprintf(text, sizeof(text), "%.0f FPS", fps);
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        ImVec2 at{io.DisplaySize.x * 0.01f, io.DisplaySize.y * 0.01f};
        dl->AddText({at.x + 2, at.y + 2}, IM_COL32(0, 0, 0, 200), text);
        dl->AddText(at, IM_COL32(255, 230, 140, 255), text);
    }
    ImVec2 corner = minimap::Draw(g_minimap && !g_open && !native_quit::Active());
    if (uint32_t times = app::Speed(); times > 1) {
        // the speed-up on (keyboard.cpp): a fast-forward sign and the speed at the screen's top right, where the
        // game draws nothing in play, its size the screen's (as the HUD's), whatever the menu's font size
        char text[8];
        std::snprintf(text, sizeof(text), "%ux", times);
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        ImFont* font = ImGui::GetFont();
        float h = std::max(18.0f, io.DisplaySize.y * 0.03f), margin = io.DisplaySize.y * 0.025f, w = h * 0.45f;
        float shade = std::max(1.0f, std::round(h / 9));
        ImVec2 size = font->CalcTextSizeA(h, FLT_MAX, 0, text);
        float x = (corner.x > 0 ? corner.x : io.DisplaySize.x - margin) - size.x;
        float y = std::max(margin, corner.y);
        const ImU32 kShade = IM_COL32(0, 0, 0, 200), kGold = IM_COL32(255, 230, 140, 255);
        for (int i = 0; i < 2; i++) {
            float a = x - h * 0.35f - (2 - i) * w;
            for (float d : {shade, 0.0f})
                dl->AddTriangleFilled({a + d, y + h * 0.18f + d}, {a + w + d, y + h * 0.5f + d}, {a + d, y + h * 0.82f + d},
                                      d > 0 ? kShade : kGold);
        }
        dl->AddText(font, h, {x + shade, y + shade}, kShade, text);
        dl->AddText(font, h, {x, y}, kGold, text);
    }
    io.MouseDrawCursor = false;
    {
        // the last frame generation state while it generated: the menu pauses it, and its row speaks of that
        app::FrameGenState fg = app::FrameGen();
        if (fg.active) g_fg_seen = fg;
    }
    // the first controller, for what ImGui's navigation leaves to the menu (the renderer gives it the D-pad, the
    // sticks, A and B): the shoulders turn the pages, Start closes, and B closes when it has nothing else to back out
    // of (a list open or a slider held the frame before)
    input::Pad pad = input::Raw(0);
    static bool lb_was = false, rb_was = false, start_was = false, b_was = false, busy_was = false;
    bool lb = pad.analog[5] > 0x40, rb = pad.analog[4] > 0x40, start = (pad.buttons & 0x10) != 0,
         b = pad.analog[1] > 0x40;
    bool lb_hit = lb && !lb_was, rb_hit = rb && !rb_was, start_hit = start && !start_was, b_hit = b && !b_was;
    lb_was = lb;
    rb_was = rb;
    start_was = start;
    b_was = b;
    static bool shown = false;  // the menu drawn the frame before
    if (!g_open) {
        native_quit::Draw();
        DrawNewGamePlus();
        busy_was = shown = false;
        g_quit_asking = false;  // Quit game's question goes with the menu
        g_title_asking = false;  // and Return to title's
        g_wait.input = -1;  // a key waited for: the wait is over with the menu
        g_marks.Write(0);
        return;
    }
    PlayMouse();
    bool keys_saved = KeyCapture();
    if (g_wait.input >= 0 && (start_hit || b_hit)) {  // a controller's B or Start: the wait is over, the menu stays
        g_wait.input = -1;
        start_hit = b_hit = false;
    }
    if (g_wait.input >= 0 && (pad.analog[2] > 0x40)) {  // X: the slot that waits cleared
        uint32_t k = KeysOf(g_wait.input);
        SetInputKeys(g_wait.input, g_wait.slot == 0 ? 0 : k & 0xFFFF, g_wait.slot == 1 ? 0 : k >> 16);
        g_wait.input = -1;
        keys_saved = true;
    }
    if ((g_quit_asking || g_title_asking) && (start_hit || b_hit)) {  // a question's B or Start is No, the menu stays
        g_quit_asking = g_title_asking = false;
        start_hit = b_hit = false;
    }
    if (start_hit || (b_hit && !busy_was)) {
        g_open = shown = false;
        g_marks.Write(0);
        if (keys_saved) SaveSettings();
        return;
    }
    // the keyboard is the wait's while a key is waited for and while the one taken is held (Space, Enter and the
    // arrows would press the slot again or move off it)
    if (g_wait.input >= 0 || g_wait.held) io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
    else io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    // at the screen's right, nearly its height: the game's picture stays in view beside it; dragged elsewhere, wholly
    // inside the picture (MenuPlace)
    float margin = io.DisplaySize.y * 0.03f;
    ImVec2 size{std::min(io.DisplaySize.y * 0.8f, io.DisplaySize.x * 0.45f), io.DisplaySize.y - 2 * margin};
    ImGui::SetNextWindowPos(MenuPlace(size, margin, kMenuTitle), ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    // the menu takes the focus as it opens (keys and pads drive it). Taking it every frame put the D-pad's and arrow
    // keys' place back to the window itself each frame, so they moved through nothing and A chose nothing
    if (!shown) ImGui::SetNextWindowFocus();
    shown = true;
    bool open = true;
    g_focus_help.clear();
    g_text_overflow = 0;
    if (ImGui::Begin(MenuTitle(size.x).c_str(), &open,
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        // tests: where the menu stands, in the window's pixels (menu_places.menu)
        if (g_marks.On()) {
            ImVec2 at = ImGui::GetWindowPos(), wh = ImGui::GetWindowSize();
            g_marks.Rect("menu", at, {at.x + wh.x, at.y + wh.y});
        }
        // the menu keeps the keyboard and controller: focused when it has lost the focus, not each frame, which put
        // the D-pad's and arrow keys' place back to the window itself every frame (its pages are a child window), so
        // they moved nothing; nor while a drop-down's list is open, which focusing the menu would close
        if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
            !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup))
            ImGui::SetWindowFocus();
        bool save = keys_saved;
        const ImGuiStyle& st = ImGui::GetStyle();
        const char* controller_hint =
            g_button_layout == 1 ? T("Controller: D-pad move, Cross choose, Circle back, L1 / R1 page, Options close")
                                 : T("Controller: D-pad move, A choose, B back, LB / RB page, Start close");
        float width = ImGui::GetContentRegionAvail().x;
        float hint_wrap = ImGui::CalcTextSize(controller_hint).x > width ? width : 0.0f;
        float hint_h = ImGui::CalcTextSize(controller_hint, nullptr, false, hint_wrap).y + st.ItemSpacing.y;
        float line = ImGui::GetTextLineHeightWithSpacing();
        float help_h = line * 3 + st.WindowPadding.y * 2;
        // a save that failed: why, above the controller's buttons
        std::string problem = SaveProblem();
        float problem_h =
            problem.empty() ? 0.0f : ImGui::CalcTextSize(problem.c_str(), nullptr, false, width).y + st.ItemSpacing.y;
        // the foot's buttons: Reset to defaults, Return to title, Quit game and Close on one row. Where the middle two's
        // words do not fit between the other two (a small window, longer words) Return to title is a house, its words
        // in a tooltip and the help box, and where Quit game's do not fit beside it either (960x540 in most languages)
        // Quit game is a power sign too, close beside the house, so that the pages keep their room; where even the
        // signs leave too little room (960x540 in English, German and Russian), Reset to defaults' and Close's words
        // smaller, as the tabs' are, on a row of the same height; the two on a row of their own below the others only
        // where not even that fits
        std::string close = F("Close ({})", {KeyName(g_menu_key)});
        const float home_words = ImGui::CalcTextSize(T("Return to title")).x + st.FramePadding.x * 2,
                    quit_words = ImGui::CalcTextSize(T("Quit game")).x + st.FramePadding.x * 2,
                    sign_w = ImGui::GetFrameHeight(), reset_text = ImGui::CalcTextSize(T("Reset to defaults")).x,
                    close_text = ImGui::CalcTextSize(close.c_str()).x;
        float foot_scale = 1, pair_gap = st.ItemSpacing.x;
        float reset_w = reset_text + st.FramePadding.x * 2, home_w = home_words, quit_w = quit_words,
              close_w = close_text + st.FramePadding.x * 2;
        auto foot_fits = [&] { return reset_w + home_w + pair_gap + quit_w + close_w + st.ItemSpacing.x * 3 <= width; };
        bool home_sign = !foot_fits();
        if (home_sign) home_w = sign_w;
        bool quit_sign = !foot_fits();
        if (quit_sign) {
            quit_w = sign_w;
            pair_gap = st.ItemInnerSpacing.x;
        }
        auto foot_scaled = [&](float scale) {
            foot_scale = scale;
            reset_w = reset_text * scale + st.FramePadding.x * 2;
            close_w = close_text * scale + st.FramePadding.x * 2;
        };
        if (!foot_fits()) {
            float room = width - home_w - pair_gap - quit_w - st.ItemSpacing.x * 3 - st.FramePadding.x * 4 - 1;
            foot_scaled(std::clamp(room / (reset_text + close_text), 0.7f, 1.0f));
        }
        bool quit_row = !foot_fits();
        if (quit_row) {
            home_sign = quit_sign = false;
            home_w = home_words;
            quit_w = quit_words;
            pair_gap = st.ItemSpacing.x;
            foot_scaled(1);
        }
        float footer = help_h + st.ItemSpacing.y + problem_h + hint_h + st.ItemSpacing.y * 2 +
                       ImGui::GetFrameHeightWithSpacing() * (quit_row ? 2 : 1);
        // the pages; the shoulders turn them as a tab bar's arrows would
        // by their words in the menu's language, marked by their English (tab.Display)
        static constexpr struct {
            words::Key name;
            void (*draw)(bool&);
        } pages[] = {{"Display", DisplayTab}, {"Graphics", GraphicsTab}, {"View", ViewTab},
                     {"Game", GameTab}, {"Controls", ControlsTab}, {"Tools", ToolsTab}};
        constexpr int kPages = int(std::size(pages));
        static int page = 0;
        int want = -1;
        if (lb_hit) want = (page + kPages - 1) % kPages;
        if (rb_hit) want = (page + 1) % kPages;
        // its items one list with the buttons below for the D-pad (NavFlattened)
        if (ImGui::BeginChild("tabs", {0, -footer}, ImGuiChildFlags_NavFlattened)) {
            // Keep every tab label in view when its text fits. ImGui adds one pixel to each tab's text and padding.
            float tabs_text = 0.0f;
            for (const auto& tab : pages) tabs_text += ImGui::CalcTextSize(T(tab.name)).x + 1.0f;
            float spare = ImGui::GetContentRegionAvail().x - tabs_text;
            ImVec2 pad = st.FramePadding, gap = st.ItemInnerSpacing;
            bool compact = spare >= 0 && spare < pad.x * (2 * kPages) + gap.x * (kPages - 1);
            if (compact) {
                pad.x = std::min(pad.x, std::floor(spare / (3 * kPages)));
                gap.x = std::min(gap.x, std::floor((spare - pad.x * (2 * kPages)) / (kPages - 1)));
            }
            // words wider than the bar itself (German, Russian, Portuguese at a small size): the tabs' words smaller,
            // their padding the least, so every tab stays in view rather than behind the bar's arrows
            float tab_scale = 1.0f;
            if (spare < 0) {
                compact = true;
                pad.x = 2;
                gap.x = 1;
                float room = ImGui::GetContentRegionAvail().x - pad.x * (2 * kPages) - gap.x * (kPages - 1) - kPages;
                tab_scale = std::clamp(room / tabs_text, 0.6f, 1.0f);
            }
            auto tab_style = [&](auto draw_tab) {
                if (compact) {
                    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, pad);
                    ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, gap);
                }
                if (tab_scale < 1) ImGui::SetWindowFontScale(tab_scale);
                bool visible = draw_tab();
                if (tab_scale < 1) ImGui::SetWindowFontScale(1);
                if (compact) ImGui::PopStyleVar(2);
                return visible;
            };
            if (tab_style([] { return ImGui::BeginTabBar("tabbar", ImGuiTabBarFlags_FittingPolicyScroll); })) {
                for (int i = 0; i < kPages; i++) {
                    auto flags = want == i ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
                    // the tab's id its English (###), so a language changed while it is open keeps the page
                    std::string tab = std::string(T(pages[i].name)) + "###" + words::kRows[pages[i].name.row].text[0];
                    bool visible = tab_style([&] { return ImGui::BeginTabItem(tab.c_str(), nullptr, flags); });
                    if (g_marks.On()) g_marks.Mark(std::string("tab.") + words::kRows[pages[i].name.row].text[0]);
                    g_marks.Text(T(pages[i].name));
                    if (visible) {
                        page = i;
                        pages[i].draw(save);
                        ImGui::EndTabItem();
                    }
                }
                ImGui::EndTabBar();
            }
            // a key waited for on Controls: the wait ends with the page (the shoulders, a tab clicked), as the
            // launcher's does
            static int wait_page = 0;
            if (page != wait_page) g_wait.input = -1;
            wait_page = page;
            // another page opens at its top, not as far down as the page before was scrolled
            static int scrolled_page = 0;
            if (page != scrolled_page) ImGui::SetScrollY(0);
            scrolled_page = page;
            if (g_scroll_end.exchange(false)) ImGui::SetScrollY(ImGui::GetScrollMaxY());  // a test's (MenuScrollEnd)
            g_menu_scroll = ImGui::GetScrollY();
        }
        ImGui::EndChild();
        // what the setting in focus does; another page's is not kept. Quit game's power sign and Return to title's
        // house, at the foot below, say their words here (the frame before's focus or hover), and Return to title
        // disabled why
        static bool quit_help = false;
        static std::string home_help;
        if (quit_help && g_focus_help.empty()) g_focus_help = T("Quit game");
        if (!home_help.empty() && g_focus_help.empty()) g_focus_help = home_help;
        static int help_page = -1;
        static int help_language = -1;  // a language changed by the launcher kept open: the help kept is redrawn in it
        if (words::Current() != help_language) g_shown_help.clear();
        help_language = words::Current();
        bool new_help = page != help_page || (!g_focus_help.empty() && g_focus_help != g_shown_help);
        if (page != help_page) g_shown_help.clear();
        help_page = page;
        if (!g_focus_help.empty()) g_shown_help = g_focus_help;
        if (new_help) ImGui::SetNextWindowScroll({-1, 0});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0.11f, 0.09f, 0.10f, 1});
        if (ImGui::BeginChild("help", {0, help_h}, ImGuiChildFlags_AlwaysUseWindowPadding)) {
            if (g_shown_help.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                MenuText(T("Move to a setting to see what it does here."));
                ImGui::PopStyleColor();
            } else {
                MenuText(g_shown_help.c_str(), true);
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        if (!problem.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.65f, 0.25f, 1});
            MenuText(problem.c_str(), true);
            ImGui::PopStyleColor();
        }
        // the controller's buttons, by the layout's names
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        MenuText(controller_hint);
        ImGui::PopStyleColor();
        ImGui::Separator();
        std::string reset_words = std::string(T("Reset to defaults")) + "###reset";
        if (foot_scale < 1) ImGui::SetWindowFontScale(foot_scale);
        bool reset = ImGui::Button(reset_words.c_str(), {0, sign_w});
        if (foot_scale < 1) ImGui::SetWindowFontScale(1);
        g_marks.Mark("Reset to defaults");
        g_marks.Text(T("Reset to defaults"));
        if (reset) {
            Defaults();
            save = true;
        }
        // tests: the foot's button the keyboard or controller is on, as "focus.<its mark>"
        auto mark_focus = [](const char* name) {
            if (g_marks.On() && ImGui::IsItemFocused())
                g_marks.Rect(std::string("focus.") + name, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        };
        mark_focus("Reset to defaults");
        ImGui::SameLine();
        // Return to title and Quit game between them, in the middle of the room they leave (or below them, in the
        // middle)
        float reset_right = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
        float pair_w = home_w + pair_gap + quit_w;
        const bool home_off = !TitleReturnPossible();
        if (home_off) g_title_asking = false;  // the game left play while it asked
        auto home_button = [&](float x) {
            ImGui::SetCursorPosX(x);
            ImGui::BeginDisabled(home_off);
            if (!home_sign) {
                if (ImGui::Button((std::string(T("Return to title")) + "###totitle").c_str())) g_title_asking = true;
                g_marks.Text(T("Return to title"));
            } else {
                if (ImGui::Button("###totitle", {home_w, home_w})) g_title_asking = true;
                // the house: a roof, its walls and a door, in lines as the power sign is drawn
                ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                ImVec2 c{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
                float r = home_w * 0.3f, t = std::max(1.5f, home_w * 0.07f);
                ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
                ImDrawList* draw = ImGui::GetWindowDrawList();
                draw->PathLineTo({c.x - r * 1.05f, c.y - r * 0.05f});
                draw->PathLineTo({c.x, c.y - r * 1.0f});
                draw->PathLineTo({c.x + r * 1.05f, c.y - r * 0.05f});
                draw->PathStroke(ink, 0, t);
                draw->PathLineTo({c.x - r * 0.7f, c.y - r * 0.3f});
                draw->PathLineTo({c.x - r * 0.7f, c.y + r * 0.9f});
                draw->PathLineTo({c.x + r * 0.7f, c.y + r * 0.9f});
                draw->PathLineTo({c.x + r * 0.7f, c.y - r * 0.3f});
                draw->PathStroke(ink, 0, t);
                draw->PathLineTo({c.x - r * 0.22f, c.y + r * 0.9f});
                draw->PathLineTo({c.x - r * 0.22f, c.y + r * 0.3f});
                draw->PathLineTo({c.x + r * 0.22f, c.y + r * 0.3f});
                draw->PathLineTo({c.x + r * 0.22f, c.y + r * 0.9f});
                draw->PathStroke(ink, 0, t);
            }
            ImGui::EndDisabled();
            g_marks.Mark("totitle");
            if (home_off) g_marks.Mark("totitle.off");
            mark_focus("totitle");
            bool here = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || ImGui::IsItemFocused();
            const char* why = T("Already at the title screen.");
            home_help.clear();
            if (here && home_sign) home_help = T("Return to title");
            if (here && home_off) home_help += (home_help.empty() ? "" : "\n") + std::string(why);
            if (here && home_off) g_marks.Text(why);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && (home_sign || home_off))
                ImGui::SetTooltip("%s", home_help.c_str());
        };
        auto quit_button = [&](float x) {
            if (x >= 0) ImGui::SetCursorPosX(x);
            if (!quit_sign) {
                if (ImGui::Button((std::string(T("Quit game")) + "###quit").c_str())) g_quit_asking = true;
                g_marks.Text(T("Quit game"));
            } else {
                if (ImGui::Button("###quit", {quit_w, quit_w})) g_quit_asking = true;
                // the power sign: a ring open at the top, a stroke down into the gap
                ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                ImVec2 c{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f + quit_w * 0.04f};
                float r = quit_w * 0.27f, t = std::max(1.5f, quit_w * 0.07f);
                ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
                ImDrawList* draw = ImGui::GetWindowDrawList();
                draw->PathArcTo(c, r, -IM_PI * 0.5f + 0.7f, IM_PI * 1.5f - 0.7f, 24);
                draw->PathStroke(ink, 0, t);
                draw->AddLine({c.x, c.y - r * 1.3f}, {c.x, c.y - r * 0.15f}, ink, t);
            }
            g_marks.Mark("quit");
            mark_focus("quit");
            quit_help = quit_sign && (ImGui::IsItemHovered() || ImGui::IsItemFocused());
            if (quit_sign && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("Quit game"));
        };
        float right = ImGui::GetWindowContentRegionMax().x;
        if (!quit_row) {
            home_button(std::max(reset_right + st.ItemSpacing.x, (reset_right + right - close_w - pair_w) / 2));
            ImGui::SameLine(0, pair_gap);
            quit_button(-1);
            ImGui::SameLine();
        }
        ImGui::SetCursorPosX(right - close_w);
        if (foot_scale < 1) ImGui::SetWindowFontScale(foot_scale);
        bool closed = ImGui::Button((close + "###close").c_str(), {0, sign_w});
        if (foot_scale < 1) ImGui::SetWindowFontScale(1);
        if (closed) open = false;
        g_marks.Mark("Close");
        g_marks.Text(close);
        mark_focus("Close");
        if (quit_row) {
            home_button(std::max(ImGui::GetCursorPosX(), (ImGui::GetWindowContentRegionMin().x + right - pair_w) / 2));
            ImGui::SameLine();
            quit_button(-1);
        }
        // Quit game's question (QuitGame): No has the focus as it opens
        if (g_quit_asking && !ImGui::IsPopupOpen("###quitask")) ImGui::OpenPopup("###quitask");
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
        std::string ask_title = std::string(T("Quit game")) + "###quitask";
        if (ImGui::BeginPopupModal(ask_title.c_str(), nullptr,
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoSavedSettings)) {
            if (!g_quit_asking) {
                ImGui::CloseCurrentPopup();
            } else {
                const char* question = T("Quit the game and lose any progress since the last save?");
                ImGui::TextUnformatted(question);
                g_marks.Text(question);
                float button_w = std::max(ImGui::CalcTextSize(T("Yes")).x, ImGui::CalcTextSize(T("No")).x) +
                                 st.FramePadding.x * 4;
                if (ImGui::Button((std::string(T("Yes")) + "###quityes").c_str(), {button_w, 0})) QuitGame();
                g_marks.Mark("quit.yes");
                g_marks.Text(T("Yes"));
                mark_focus("quit.yes");
                ImGui::SameLine();
                if (ImGui::Button((std::string(T("No")) + "###quitno").c_str(), {button_w, 0})) {
                    g_quit_asking = false;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SetItemDefaultFocus();
                g_marks.Mark("quit.no");
                g_marks.Text(T("No"));
                mark_focus("quit.no");
            }
            ImGui::EndPopup();
        }
        // Return to title's question, as Quit game's: No has the focus as it opens; Yes closes the menu and asks
        if (g_title_asking && !ImGui::IsPopupOpen("###titleask")) {
            ArmTitleReturn();
            ImGui::OpenPopup("###titleask");
        }
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
        std::string home_title = std::string(T("Return to title")) + "###titleask";
        if (ImGui::BeginPopupModal(home_title.c_str(), nullptr,
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoSavedSettings)) {
            if (!g_title_asking) {
                ImGui::CloseCurrentPopup();
            } else {
                const char* question = T("Return to the title screen and lose any progress since the last save?");
                ImGui::TextUnformatted(question);
                g_marks.Text(question);
                float button_w = std::max(ImGui::CalcTextSize(T("Yes")).x, ImGui::CalcTextSize(T("No")).x) +
                                 st.FramePadding.x * 4;
                if (ImGui::Button((std::string(T("Yes")) + "###titleyes").c_str(), {button_w, 0})) {
                    g_title_asking = false;
                    ImGui::CloseCurrentPopup();
                    LOGR("menu: Return to title: asked");
                    RequestTitleReturn();
                    open = false;
                }
                g_marks.Mark("totitle.yes");
                g_marks.Text(T("Yes"));
                mark_focus("totitle.yes");
                ImGui::SameLine();
                if (ImGui::Button((std::string(T("No")) + "###titleno").c_str(), {button_w, 0})) {
                    g_title_asking = false;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SetItemDefaultFocus();
                g_marks.Mark("totitle.no");
                g_marks.Text(T("No"));
                mark_focus("totitle.no");
            }
            ImGui::EndPopup();
        }
        if (save) SaveSettings();
    }
    ImGui::End();
    busy_was = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup) || ImGui::IsAnyItemActive();
    if (!open) g_open = false;
    g_menu_text_overflow.store(g_text_overflow, std::memory_order_relaxed);
    g_marks.Write(1);
}
