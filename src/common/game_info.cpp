#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>  // keys.h's VK_ names

#include <algorithm>

#include <toml++/toml.hpp>

#include "app/app.h"
#include "common/release.h"
#include "common/settings_version.h"
#include "common/keys.h"
#include "core/input.h"
#include "core/log.h"

void KeyboardWindow(void* hwnd);              // keyboard.cpp
void KeyboardPad(int port, input::Pad& pad);  // keyboard.cpp
void KeyboardRumble(int port, uint16_t& left, uint16_t& right);  // keyboard.cpp
void KeysLoad(const std::string& setting, const std::string& value);  // keyboard.cpp: a keyboard key (common/keys.h)
uint32_t KeysOf(int input);                   // keyboard.cpp: an input's two keys, first | second << 16
bool MenuMessage(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result);  // menu.cpp
void MenuUi(double fps);                      // menu.cpp
void MenuLanguage(const std::string& code);   // menu.cpp: the menu's words in the launcher's language
extern bool g_frame_skip;                     // menu.cpp
extern bool g_fps_counter;                    // menu.cpp
extern bool g_pause_on_focus_loss;            // menu.cpp
extern bool g_discord_presence;               // presence.cpp
extern std::string g_discord_application_id;  // presence.cpp: in place of the build's, empty for that
extern std::string g_discord_image;           // presence.cpp: the picture, empty for the application's "icon"
extern uint32_t g_menu_key;                   // menu.cpp
extern bool g_launcher_keep_open;             // menu.cpp
extern bool g_texture_pack;                   // texpack.cpp
extern uint32_t g_texture_pack_size;          // texpack.cpp
extern bool g_texture_pack_materials;         // texpack.cpp
extern uint32_t g_button_layout;              // texpack.cpp
extern bool g_lament_save;                    // menu.cpp, read by hooks.cpp
extern bool g_devil_chart_progress;
extern bool g_ps2_stick;                      // menu.cpp, read by hooks.cpp and keyboard.cpp
extern bool g_invert_camera_x;                // menu.cpp, read by keyboard.cpp
extern bool g_invert_camera_y;                // menu.cpp, read by keyboard.cpp
extern uint32_t g_fov;                        // menu.cpp, read by game/view.cpp: percent of the game's
extern uint32_t g_draw_distance;              // menu.cpp, read by game/view.cpp
extern uint32_t g_fog_distance;               // menu.cpp, read by game/view.cpp
extern bool g_minimap;                        // menu.cpp
extern bool g_hud_edges;                      // menu.cpp, read by widescreen.cpp
extern bool g_menu_spread;                    // widescreen.cpp
extern uint32_t g_sprint;                     // keyboard.cpp, read by game/hooks.cpp
extern bool g_sprint_stays;                   // keyboard.cpp
extern uint32_t g_evo_crystals;               // menu.cpp, read by game/hooks.cpp
extern bool g_skeleton_no_exp;                // game/hooks.cpp: level 1 Skeletons give no EXP
extern uint32_t g_speed_up;                   // keyboard.cpp
extern bool g_title_combo;                    // keyboard.cpp
extern bool g_mouse_camera;                   // keyboard.cpp
extern uint32_t g_mouse_sensitivity;          // keyboard.cpp
extern uint32_t g_camera_framing;
extern bool g_lock_tilt;
extern bool g_new_camera;                     // game/camera.cpp: the experimental play camera
extern uint32_t g_mouse_smoothing;            // game/camera.cpp: the mouse's turn eased, 0 to 100
extern bool g_hd_movies;                      // movies.cpp
extern bool g_movie_full_brightness;          // movies.cpp
extern uint32_t g_movie_view;                 // movies.cpp
extern uint32_t g_surface_depth;              // menu.cpp, read by the SDK's renderer (gpu::g_surface_depth)
extern uint32_t g_antialias;                  // menu.cpp, read by the SDK's renderer (gpu::g_antialias)
extern uint32_t g_upscale;                    // menu.cpp, read by the SDK's renderer (gpu::g_upscale)
extern uint32_t g_sharpening;                 // menu.cpp, read by the SDK's renderer (gpu::g_aa_sharpness)
extern uint32_t g_ambient_occlusion;          // menu.cpp, read by the SDK's renderer (gpu::g_ambient_occlusion)
extern uint32_t g_ray_tracing;                // menu.cpp, read by the SDK's renderer (gpu::g_ray_tracing)
extern bool g_dlss_rr;                        // menu.cpp, DLSS Ray Reconstruction when available
extern bool g_dlss_performance_k;             // menu.cpp, DLSS Performance on GeForce RTX 20/30
extern uint32_t g_rt_lighting;                // menu.cpp, read by the SDK's renderer (gpu::g_rt_lighting_strength)
extern uint32_t g_volume, g_music_volume, g_movie_volume, g_effects_volume;  // menu.cpp, read by the SDK's mixer (audio::g_volume...)
extern uint32_t g_rt_quality;                 // menu.cpp, read by the SDK's renderer (gpu::g_rt_quality)
extern std::string g_translation;             // translation.cpp: the translation's folder in mods, empty none
extern bool g_translation_dub;                // translation.cpp: its voices too
void GameInit();                              // setup.cpp
void PrepareVertexShaders();                  // shader_warmup.cpp, from the loaded game
bool GameIcon(const std::vector<uint8_t>& xbe, std::vector<uint8_t>& bgra, int& size);  // icon.cpp
extern const app::GameInfo::Release kReleases[];  // each release's xbe and executable, written by CMake
extern const unsigned kReleaseCount;

namespace {

// The European release's language, as the console's (XGetLanguage): 1 English, 3 German, 4 French, 5 Spanish,
// 6 Italian, which it loads its text and pictures by; the launcher's Game page sets it. The USA release has only
// English (its disc's other language files are empty), so it plays English whatever the setting.
uint32_t g_game_language = 1;
uint32_t Language() { return cv::kEurope ? g_game_language : 1; }

// castlevania.toml's settings_version (common/settings_version.h): a file an older release saved is brought to this
// one's and saved at once, as the launcher does with it (the game may be started without the launcher). The runtime
// calls this after the options above are read, and only with a file there.
uint32_t g_settings_version = 0;

void SettingsLoad(const void* table) {
    const toml::table& t = *static_cast<const toml::table*>(table);
    g_translation = t["translation"].value_or(std::string());
    g_discord_application_id = t["discord_application_id"].value_or(std::string());
    g_discord_image = t["discord_image"].value_or(std::string());
    MenuLanguage(t["launcher_language"].value_or(std::string("en")));
    // the keyboard's keys the launcher changed: key_<name> = [first, second] (common/keys.h)
    for (auto&& [key, value] : t)
        if (const toml::array* keys = value.as_array(); keys && key.str().substr(0, 4) == "key_") {
            std::string text;
            for (const toml::node& k : *keys) text += std::to_string(std::max<int64_t>(0, k.value_or(int64_t(0)))) + "/";
            KeysLoad(std::string(key.str()), text);
        }
    g_settings_version = t["settings_version"].value_or(0u);
    if (g_settings_version >= cv::kSettingsVersion) return;
    uint32_t quality = g_rt_quality;
    cv::MigrateSettings(g_settings_version, g_rt_quality);
    LOGR("settings: castlevania.toml from an older release (settings_version %u), saved as %u's: ray_tracing_quality "
         "%u to %u", g_settings_version, cv::kSettingsVersion, quality, g_rt_quality);
    app::Save();  // through SettingsSave, the version with it
}

// a newer release's number kept, so going back to this one does not have it migrate the file again; the keyboard's
// keys as the launcher writes them (the settings menu changes them too): one at its defaults not in the file, which
// the SDK's save takes out of the file when it was there before (a key put back to its defaults)
void SettingsSave(void* table) {
    toml::table& t = *static_cast<toml::table*>(table);
    t.insert_or_assign("settings_version", int64_t(std::max(g_settings_version, cv::kSettingsVersion)));
    t.insert_or_assign("translation", g_translation);
    for (int i = 0; i < cv::kKeyInputCount; i++) {
        uint32_t k = KeysOf(i), first = k & 0xFFFF, second = k >> 16;
        std::string key = std::string("key_") + cv::kKeyInputs[i].name;
        if (first == cv::kKeyInputs[i].keys[0] && second == cv::kKeyInputs[i].keys[1]) t.erase(key);
        else t.insert_or_assign(key, toml::array{int64_t(first), int64_t(second)});
    }
}

}  // namespace

// what the runtime asks of the game; strings must be set, hooks may stay null
const app::GameInfo app::kGame = {
    .title = L"Castlevania: Curse of Darkness",  // window and splash
    .short_title = L"Castlevania",        // message boxes
    .name = L"Castlevania",               // window classes, crash dumps, handover event
    .log = "castlevania",                 // log file prefix
    .settings = "castlevania.toml",       // settings file beside the exe
    .splash = L"splash",                  // optional splash.png or splash.bmp beside the exe
    .missing = L"Put the game in the assets folder: its disc image (.iso), or default.xbe with its folders beside it.",
    .images = {{"default.xbe", CV_PICK("Castlevania", "CastlevaniaEU")}},  // each recompiled xbe and its exe
    .releases = {kReleases, kReleases + kReleaseCount},  // the other region's xbe starts its executable instead
    .options = {{"fps_counter", &g_fps_counter, nullptr},  // game settings kept in the settings file
                {"frame_skip", &::g_frame_skip, nullptr},
                {"pause_on_focus_loss", &g_pause_on_focus_loss, nullptr},
                {"discord_presence", &g_discord_presence, nullptr},
                {"volume", nullptr, &g_volume},
                {"music_volume", nullptr, &g_music_volume},
                {"movie_volume", nullptr, &g_movie_volume},
                {"effects_volume", nullptr, &g_effects_volume},
                {"menu_key", nullptr, &g_menu_key},
                {"launcher_keep_open", &g_launcher_keep_open, nullptr},
                {"texture_pack", &g_texture_pack, nullptr},
                {"texture_pack_size", nullptr, &g_texture_pack_size},
                {"texture_pack_materials", &g_texture_pack_materials, nullptr},
                {"button_layout", nullptr, &g_button_layout},
                {"lament_save", &g_lament_save, nullptr},
                {"devil_chart_progress", &g_devil_chart_progress, nullptr},
                {"evo_crystals", nullptr, &g_evo_crystals},
                {"skeleton_no_exp", &g_skeleton_no_exp, nullptr},
                {"game_language", nullptr, &g_game_language},
                {"ps2_stick", &g_ps2_stick, nullptr},
                {"invert_camera_x", &g_invert_camera_x, nullptr},
                {"invert_camera_y", &g_invert_camera_y, nullptr},
                {"fov", nullptr, &g_fov},
                {"draw_distance", nullptr, &g_draw_distance},
                {"fog_distance", nullptr, &g_fog_distance},
                {"hud_edges", &g_hud_edges, nullptr},
                {"minimap", &g_minimap, nullptr},
                {"menu_spread", &g_menu_spread, nullptr},
                {"sprint", nullptr, &g_sprint},
                {"sprint_stays", &g_sprint_stays, nullptr},
                {"speed_up", nullptr, &g_speed_up},
                {"title_combo", &g_title_combo, nullptr},
                {"mouse_camera", &g_mouse_camera, nullptr},
                {"mouse_sensitivity", nullptr, &g_mouse_sensitivity},
                {"new_camera", &g_new_camera, nullptr},
                {"lock_tilt", &g_lock_tilt, nullptr},
                {"camera_framing", nullptr, &g_camera_framing},
                {"mouse_smoothing", nullptr, &g_mouse_smoothing},
                {"hd_movies", &g_hd_movies, nullptr},
                {"movie_full_brightness", &g_movie_full_brightness, nullptr},
                {"movie_view", nullptr, &g_movie_view},
                {"surface_depth", nullptr, &g_surface_depth},
                {"antialiasing", nullptr, &g_antialias},
                {"upscaling", nullptr, &g_upscale},
                {"sharpening", nullptr, &g_sharpening},
                {"ambient_occlusion", nullptr, &g_ambient_occlusion},
                {"ray_tracing", nullptr, &g_ray_tracing},
                {"dlss_ray_reconstruction", &g_dlss_rr, nullptr},
                {"dlss_performance_preset_k", &g_dlss_performance_k, nullptr},
                {"ray_tracing_lighting", nullptr, &g_rt_lighting},
                {"ray_tracing_quality", nullptr, &g_rt_quality},
                {"translation_dub", &g_translation_dub, nullptr}},
    .load = SettingsLoad,                 // reads more from the settings file's toml::table: its version, migrated
    .save = SettingsSave,                 // writes more into it: the version
    .init = GameInit,                     // after the settings load, before the window and boot: game files, game code, renderer extension
    .loaded = PrepareVertexShaders,
    .window = KeyboardWindow,             // the game window is up: keyboard focus and the menu's font
    .message = MenuMessage,               // window messages first; true takes one: F10 for the menu
    .ui = MenuUi,                         // ImGui drawing each frame: the settings menu and FPS counter
    .pad = KeyboardPad,                   // changes a polled pad: keyboard play, CV_PAD_SCRIPT, pause, menu
    .rumble = KeyboardRumble,             // changes a rumble before it is set: CV_RUMBLE_TRACE
    .language = Language,                 // the console's language the game reads
    .icon = GameIcon,                     // the windows' icon without the exe's own (a release): the crest (icon.cpp)
};
