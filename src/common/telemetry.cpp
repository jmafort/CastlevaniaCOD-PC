// Game state for tests: the frame, map and room, where Hector is and which way he faces, his HP, MP, EXP and gold,
// where the camera is and looks, and whether a menu is up, as one line of JSON. Every read checks its pages first,
// so a pointer that is not there leaves its fields out instead of faulting.
//
// Addresses in the USA default.xbe (common/release.h has each release's), found by Neguchads (Castlevania-COD-Recomp: camera.cpp, minimap.cpp, hooks.cpp,
// game_cheat_rules.h) and checked in play: stick up with the camera heading 0 moves Hector along +z with yaw 0,
// the pause menu shows the same HP, EXP and gold:
//   map, room            int8 0xB234F4, 0xB234F5 (the game's getter at 0x2F6970 returns 0xB234F4)
//   player               handle u32 0xB41394; in play when int16 [h+0x144] is an index i under 128, int16
//                        [h+0x146+i*2] is 2 and u8 [h+0xEE] has both bits of 0x18
//   position, facing     record 0xB4129C + u32 [h] * 0x1210: float3 at +0x10 and the yaw in radians at +0x2C, what
//                        the game's getters sub_00334640 and sub_00334510 return
//   Hector               int32 attributes at 0xB2CCC0 + n * 4: 2 level, 3 EXP, 5 max HP, 6 HP, 31 max MP, 32 MP; gold 0xB35204
//   camera               view u32 0xC36B74: angles float3 +0x20, target +0x30, position +0x40. The title, the map
//                        screen and debug views run callback 0x345020 or 0x4E7D0, at [u32 0xC36B70] + 0x1D0 (USA)
//   menus                u32 0xB25518 is not 0 while the pause or inventory menu is up; a modal box sets bit 16 of the
//                        word at u32 [0x548C10]
//   scene                u32 0xB23410 (found here, by comparing memory in play and in a story scene)
//   lock                 the actor locked on, u32 at Hector's record + 0xB4 (found here; 0xB41350 in the USA release)
//   game                 0xB23700, what sub_002F7180 returns: the mode u32 at +0 (0 Hector, 1 Crazy, 2 Trevor), the
//                        play time at +8 (1/300 s, the pause menu's Time: sub_002F7250 adds 5 a frame played) and the
//                        save's name at +0x10, which sub_002F7240 returns
//
// Beside the game's own, for the regression suite (tools/cvtest/SUITE.md): "pad", the buttons and sticks as the game
// last got them; "audio", the sound output's frames, those with sound, its energy; "window_size", the game window's
// pixels; "view", the field of view, far plane and fog as the game set them and as drawn (game/view.cpp); "wide",
// widescreen's moves of the lock-on marker and the HUD and the sky's fogged draws (widescreen.cpp); "texpack", the HD
// texture pack on, indexed, and the textures that asked it and got a picture (texpack.cpp); "aa", "fg" and "hdr", the
// renderer's anti-aliasing, frame generation and HDR as they run; "settings_menu"; "vpad", the virtual controller
// (XBE_VIRTUAL_PAD); "title_hold", Back + Start's hold (keyboard.cpp TitleHoldJson); "devil_out", the Innocent Devil
// summoned (its ID, 0 none, and its hearts).
//
// CV_TELEMETRY=<file.jsonl> appends the state every CV_TELEMETRY_EVERY frames (30 by default) while the game reads
// the pad, with "pad": the buttons held as the game got them; a button pressed or let go also writes the state right
// then, with "pressed" or "released". Recorded play becomes a route this way (tools/cvtest). Turn by turn play
// (keyboard.cpp) writes the state beside each done file.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#include "app/app.h"
#include "audio/audio.h"
#include "common/new_game_plus.h"
#include "common/presence_rules.h"
#include "common/release.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "kernel/memory.h"
#include "xdk/d3d8.h"

namespace {

template <class T>
bool Read(uint32_t va, T& out) {
    if (va < 0x10000 || va > 0xFFFFFFFFu - sizeof(T)) return false;
    if (!mem::IsCommitted(va) || !mem::IsCommitted(va + uint32_t(sizeof(T)) - 1)) return false;
    std::memcpy(&out, mem::Base() + va, sizeof(T));
    return true;
}

struct Vec3 {
    float x, y, z;
};

bool Finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// names of the maps seen in play. A new game starts on map 5, the Abandoned Castle; the names Neguchads read from the
// teleporter table (0x4E91F0) call map 5 the Boss Rush, so they wait to be seen before they go here
const char* AreaName(int map) {
    switch (map) {
        case 5: return "Abandoned Castle";
        default: return nullptr;
    }
}

class Json {
public:
    Json() { s_ = "{"; }
    void Key(const char* k) {
        if (s_.size() > 1 && s_.back() != '{' && s_.back() != '[') s_ += ',';
        s_ += '"';
        s_ += k;
        s_ += "\":";
    }
    void Int(const char* k, long long v) {
        Key(k);
        s_ += std::to_string(v);
    }
    void Num(const char* k, float v) {
        Key(k);
        char b[32];
        snprintf(b, sizeof(b), "%.3f", v);
        s_ += b;
    }
    void Bool(const char* k, bool v) {
        Key(k);
        s_ += v ? "true" : "false";
    }
    void Str(const char* k, const char* v) {
        Key(k);
        s_ += '"';
        s_ += v;
        s_ += '"';
    }
    void Vec(const char* k, const Vec3& v) {
        Key(k);
        char b[96];
        snprintf(b, sizeof(b), "[%.3f,%.3f,%.3f]", v.x, v.y, v.z);
        s_ += b;
    }
    void Open(const char* k) {
        Key(k);
        s_ += '{';
    }
    void Raw(const char* k, const std::string& json) {
        Key(k);
        s_ += json;
    }
    void Close() { s_ += '}'; }
    std::string Done() { return s_ + '}'; }

private:
    std::string s_;
};

bool IsPlayerActive(uint32_t& h) {
    int16_t index = -1, state = 0;
    uint8_t flags = 0;
    return Read(cv::kPlayer, h) && h && Read(h + 0x144, index) && index >= 0 && index < 128 &&
           Read(h + 0x146 + uint32_t(index) * 2, state) && state == 2 && Read(h + 0xEE, flags) &&
           (flags & 0x18) == 0x18;
}

void Player(Json& j) {
    uint32_t h = 0;
    bool active = IsPlayerActive(h);
    j.Open("player");
    j.Bool("active", active);
    uint32_t record = 0;
    Vec3 pos;
    float yaw = 0;
    if (h && Read(h, record) && record < 128 && Read(cv::kRecords + record * 0x1210 + 0x10, pos) && Finite(pos) &&
        Read(cv::kRecords + record * 0x1210 + 0x2C, yaw) && std::isfinite(yaw)) {
        j.Vec("pos", pos);
        j.Num("yaw", yaw);
        float speed = 0;  // a frame, as his move set it (game/hooks.cpp)
        if (Read(cv::kRecords + record * 0x1210 + 0x4C, speed) && std::isfinite(speed)) j.Num("speed", speed);
    }
    // his motion controller's three slots: each one's pace, 256 a motion's own (game/hooks.cpp, the sprint); 0 for a
    // slot that is not his
    uint32_t ctrl = 0;
    if (h && Read(h + 0x104, ctrl) && ctrl) {
        for (int i = 0; i < 3; i++) {
            uint32_t slot = ctrl + 0x28 + uint32_t(i) * 0x4C, owner = 0, pace = 0;
            bool his = Read(slot + 0x0C, owner) && owner == h + 0x80 && Read(slot + 0x30, pace);
            j.Int(i == 0 ? "pace0" : i == 1 ? "pace1" : "pace2", his ? int32_t(pace) : 0);
        }
    }
    struct Stat {
        const char* name;
        uint32_t va;
    };
    constexpr uint32_t a = cv::kAttributes;
    static const Stat kStats[] = {{"hp", a + 6 * 4},     {"hp_max", a + 5 * 4}, {"mp", a + 32 * 4},
                                  {"mp_max", a + 31 * 4}, {"exp", a + 3 * 4},   {"gold", cv::kGold},
                                  {"level", a + 2 * 4}};
    for (const Stat& s : kStats) {
        int32_t v;
        if (Read(s.va, v)) j.Int(s.name, v);
    }
    j.Close();
}

void Camera(Json& j) {
    uint32_t view = 0, descriptor = 0, callback = 0;
    Vec3 angles, target, pos;
    if (!Read(cv::kCameraView, view) || !view || !Read(view + 0x20, angles) || !Read(view + 0x30, target) ||
        !Read(view + 0x40, pos) || !Finite(angles) || !Finite(target) || !Finite(pos))
        return;
    j.Open("camera");
    j.Vec("pos", pos);
    j.Vec("target", target);
    j.Vec("angles", angles);
    // the direction the camera looks across the floor, as Hector's yaw: atan2 of x over z
    j.Num("heading", std::atan2(target.x - pos.x, target.z - pos.z));
    if (Read(cv::kCameraDescriptor, descriptor) && descriptor && Read(descriptor + 0x1D0, callback))
        j.Bool("special", callback == cv::kTitleCallback || callback == cv::kDebugCallback);  // title, map screen or a debug view
    // the play camera's heading and pitch, as the right stick and the mouse turn them (TurnPlayCamera), while it is
    // the camera in use; the lock-on camera has other fields there
    float heading = 0, pitch = 0;
    if (descriptor == view && callback == cv::kPlayCallback && Read(view + 0x1E4, heading) && Read(view + 0x1E0, pitch) &&
        std::isfinite(heading) && std::isfinite(pitch)) {
        j.Num("play_heading", heading);
        j.Num("play_pitch", pitch);
    }
    j.Close();
}

}  // namespace

struct EnemyInfo {  // game/enemies.cpp
    uint32_t actor;
    uint16_t type;
    float hp;
    float pos[3];
};
std::vector<EnemyInfo> Enemies();
std::string BotJson();   // bot.cpp
std::string WideJson();  // widescreen.cpp
std::string TitleHoldJson();  // keyboard.cpp: Back + Start's hold (tests)
std::string ViewJson();  // game/view.cpp
std::string BoomJson();  // game/camera.cpp
std::string TexturePackJson();  // texpack.cpp
std::string MoviesJson();       // movies.cpp
std::string PcTextJson();       // pc_text.cpp
std::string PresenceJson();     // presence.cpp
std::string TranslationJson();  // translation.cpp
bool SprintOn();                // keyboard.cpp
extern uint32_t g_sprint;       // keyboard.cpp
extern bool g_sprint_stays;     // keyboard.cpp
extern uint32_t g_speed_up;     // keyboard.cpp
extern uint32_t g_evo_crystals;  // menu.cpp
extern std::atomic<uint32_t> g_evo_taken, g_evo_added, g_evo_refused;  // game/hooks.cpp
extern std::atomic<uint32_t> g_glows, g_last_glow_frame, g_glow_effects, g_glow_skipped, g_glow_attacks;  // game/hooks.cpp
bool Testing();   // keyboard.cpp: a test drives this game
bool Observed();  // keyboard.cpp: that, or the state recorded (CV_TELEMETRY)
// tests: what the observations did, each counted only where it runs (a player's game never gets there, so they stay 0
// there): their locks taken (game/hooks.cpp's glow, pc_text.cpp's reads, translation.cpp's looked-up texts) and the
// movie frames' pixels read (movies.cpp). "tests" in the state
std::atomic<uint32_t> g_observer_locks{0}, g_movie_samples{0};
bool MenuOpen();         // menu.cpp
float MenuScroll();      // menu.cpp
unsigned MenuTextOverflow();  // menu.cpp

namespace minimap { unsigned VisibleCells(); }

// for the bot (bot.cpp), each frame: Hector's position and facing, the camera's heading (the direction stick up
// walks), the scene word and the pause menu
bool PlayerPose(float pos[3], float& yaw) {
    uint32_t h = 0, record = 0;
    Vec3 p;
    if (!Read(cv::kPlayer, h) || !h || !Read(h, record) || record >= 128) return false;
    uint32_t at = cv::kRecords + record * 0x1210;
    if (!Read(at + 0x10, p) || !Finite(p) || !Read(at + 0x2C, yaw) || !std::isfinite(yaw)) return false;
    pos[0] = p.x, pos[1] = p.y, pos[2] = p.z;
    return true;
}

bool CameraHeading(float& heading) {
    uint32_t view = 0;
    Vec3 target, pos;
    if (!Read(cv::kCameraView, view) || !view || !Read(view + 0x30, target) || !Read(view + 0x40, pos) || !Finite(target) ||
        !Finite(pos))
        return false;
    heading = std::atan2(target.x - pos.x, target.z - pos.z);
    return true;
}

uint32_t SceneWord() {
    uint32_t v = 0;
    return Read(cv::kScene, v) ? v : 0;
}

// a test's "heal": Hector's HP set to his max HP (attributes 6 and 5)
void HealPlayer() {
    int32_t max = 0;
    constexpr uint32_t hp_max = cv::kAttributes + 5 * 4, hp = cv::kAttributes + 6 * 4;
    if (Read(hp_max, max) && max > 0 && mem::IsCommitted(hp)) std::memcpy(mem::Base() + hp, &max, 4);
}

// a test's "poke" and "memcopy": guest memory written, where it is committed
void PokeGuest(uint32_t va, uint32_t value) {
    if (va >= 0x10000 && va <= 0xFFFFFFFBu && mem::IsCommitted(va) && mem::IsCommitted(va + 3))
        std::memcpy(mem::Base() + va, &value, 4);
}

// a test's "devil=<id>/<offset>/<value>": an int32 of an Innocent Devil's record written, the record found by the
// devil's ID in this release's (the records after Hector's, 0x238 bytes each from cv::kAttributes - 4, their count
// after the gold, as "evo" reads them), never by a fixed address; an error (the step fails) when no record has that
// ID, the count is not a count, or the offset lies outside the record
void PokeDevil(uint32_t id, uint32_t offset, int32_t value) {
    uint32_t count = 0;
    if (!Read(cv::kGold + 4, count) || count < 2 || count > 60) {
        LOGE("devil: no devil records (count %u)", count);
        return;
    }
    if (offset < 4 || offset == 8 || offset > 0x238 - 4 || offset % 4) {  // +4 its kind (form); +8 its ID stays
        LOGE("devil: +0x%X is not a field of a devil's record", offset);
        return;
    }
    for (uint32_t i = 1; i < count; i++) {
        uint32_t at = cv::kAttributes - 4 + i * 0x238, kind = 0, rid = 0;
        int32_t was = 0;
        if (!Read(at + 4, kind) || !Read(at + 8, rid) || !Read(at + offset, was)) break;
        if (rid != id) continue;
        std::memcpy(mem::Base() + at + offset, &value, 4);
        LOGR("devil: %u (record %u at 0x%X, kind %u): +0x%X %d -> %d", id, i, at, kind, offset, was, value);
        return;
    }
    LOGE("devil: no devil %u in the %u records", id, count - 1);
}

void CopyGuest(uint32_t to, uint32_t from, uint32_t bytes) {
    auto ok = [&](uint32_t va) {
        return bytes && va >= 0x10000 && va <= 0xFFFFFFFFu - bytes && mem::IsCommitted(va) && mem::IsCommitted(va + bytes - 1);
    };
    if (bytes <= 0x100000 && ok(to) && ok(from)) std::memmove(mem::Base() + to, mem::Base() + from, bytes);
}

// a test's "playtime=<seconds>": the pause menu's play time set (game/hooks.cpp), in its 1/300 of a second
void SetPlayTime(uint32_t seconds) {
    uint32_t t = seconds * 300;
    if (mem::IsCommitted(cv::kGameInfo + 8)) std::memcpy(mem::Base() + cv::kGameInfo + 8, &t, 4);
}

bool PauseMenuUp() {
    uint32_t v = 0;
    return Read(cv::kMenu, v) && v;
}

// the active camera is the title's, the map screen's or a debug view's rather than the play camera (view.cpp: the
// field of view is the play camera's alone)
bool CameraSpecial() {
    uint32_t descriptor = 0, callback = 0;
    return Read(cv::kCameraDescriptor, descriptor) && descriptor && Read(descriptor + 0x1D0, callback) &&
           (callback == cv::kTitleCallback || callback == cv::kDebugCallback);
}

// a message box is up: the save point's, an item's, a hint
bool ModalUp() {
    uint32_t at = 0, flags = 0;
    return Read(cv::kModalFlags, at) && at && Read(at, flags) && ((flags >> 16) & 1);
}

// The mouse turning the camera (keyboard.cpp MouseCamera): the play camera's object (the view, kPlayCallback at its
// +0x1D0) holds the heading and pitch it is turning to, the ones the right stick moves, as floats at +0x1E4 (pi less
// the view's yaw, at +0x24) and +0x1E0 (less the view's pitch, at +0x20); the camera eases its own toward them, most
// of the way in a frame. The stick moves them at most 1.9 degrees a frame; written here they move as far as the mouse
// did. The game keeps the pitch within its bounds (about level to 45 degrees down on Hector) itself. Found here: the stick
// held moved them, and either written turned the camera there and kept it (2026-11-17). Not while a menu, a message
// box, a story scene or a room change is up, nor with another camera (the title's, the map's): 0 or false then.
//
// Nor locked on. The play camera is its own view: the camera in use (kCameraDescriptor) and the view drawn from
// (kCameraView) are the one object. Locked on, the game uses its lock-on camera (the USA release's at 0xC719A0) with a
// view apart (0xC36990), which has no such fields: 0x1D0 past that view is a word that holds kPlayCallback all the
// same, and 0x1E0 and 0x1E4 past it are kCameraDescriptor and kCameraView themselves. 1.14.0's first build took the
// view alone for the play camera, so the mouse moved while locked on wrote its turn over those two pointers and the
// game crashed at its next use of them (the user, 2026-11-18). So both must be the one object, and what is there must
// read as the angles they are (TurnPlayCamera).
uint32_t PlayCamera() {
    uint32_t cam = 0, view = 0, callback = 0, menu = 0, scene = 0;
    if (!Read(cv::kCameraDescriptor, cam) || !cam || !Read(cv::kCameraView, view) || view != cam ||
        !Read(cam + 0x1D0, callback) || callback != cv::kPlayCallback)
        return 0;
    if (!Read(cv::kMenu, menu) || menu || !Read(cv::kScene, scene) || (scene & (0x20000 | 0x8000)) || ModalUp())
        return 0;
    return cam;
}

bool PlayCameraFree() { return PlayCamera() != 0; }

// Hector's record holds the current lock-on actor at +0x90 + 0x24.
static bool ReadLockTarget(uint32_t& target) {
    uint32_t player, record;
    return Read(cv::kPlayer, player) && player && Read(player, record) && record < 128 &&
           Read(cv::kRecords + record * 0x1210 + 0xB4, target);
}

uint32_t CameraLockTarget() {
    uint32_t target;
    return ReadLockTarget(target) ? target : 0;
}

// an angle as the play camera keeps one: 0 or a normal number, of some turns at most. A pointer or a count read as a
// float is a denormal one (its exponent 0), and is never written over. Not held to one turn: the game does not keep
// the heading within one
static bool Angle(float v) {
    int kind = std::fpclassify(v);
    return (kind == FP_ZERO || kind == FP_NORMAL) && std::fabs(v) < 1000.0f;
}

bool BoomOwnsMouse();
void BoomMouse(float turn, float rise);  // game/camera.cpp: the mouse's part of the turn, eased apart from the stick's

// written in the camera update (warp.cpp's hook, on the game's thread, just before the camera reads them): from the
// pad's thread the camera's own turn of the frame, read before and written after, took the place of the mouse's
bool TurnPlayCamera(float heading, float pitch) {
    uint32_t cam = PlayCamera();
    if (!cam || !std::isfinite(heading) || !std::isfinite(pitch)) return false;
    constexpr float kPi = 3.14159265f;
    float w = 0, p = 0;
    if (!Read(cam + 0x1E4, w) || !Read(cam + 0x1E0, p) || !Angle(w) || !Angle(p)) return false;
    w = std::remainder(w + heading, 2 * kPi);
    float next = p + pitch;
    if (BoomOwnsMouse()) {
        float low, high;
        if (!Read(cam + 0x248, low) || !Read(cam + 0x244, high) ||
            !std::isfinite(low) || !std::isfinite(high) || low > high) return false;
        next = std::clamp(next, low, high);
        pitch = next - p;
    }
    p = next;
    std::memcpy(mem::Base() + cam + 0x1E4, &w, 4);
    std::memcpy(mem::Base() + cam + 0x1E0, &p, 4);
    BoomMouse(heading, pitch);
    return true;
}

// map * 256 + room, -1 before the game has one
int RoomId() {
    int8_t map = 0, room = 0;
    if (!Read(cv::kMapRoom, map) || !Read(cv::kMapRoom + 1, room)) return -1;
    return map * 256 + room;
}

// the state now, one JSON object on one line
// The title's pages and the save and load screens a new game and Continue go through, for tests that wait for each
// before the one press that leaves it (tools/cvtest: load-save.json, movies-hd.json): "ui" in the state. Read from
// the game's own UI state, found by dumping the game's data at each page of the USA and European releases and
// keeping the words that stay the same on a page and tell the pages apart (2026-11-20, scratch-glyphs/audit-opus-5):
//   kind    0 the title (its logos too), 1 a page under a message or the name entry, 4 a slot list, 5 a Yes/No
//           question, 6 none of these (the logos before the title, a game started or loaded)
//   box     0 none, 1 a message or a question, 2 the name entry's letters, 3 its "Is this correct?"
//   msg     the message last put up (each a descriptor in the game's message table: one pointer per message, the
//           European table 0x3E40 further on), named below, else its descriptor's address
//   yes_no  the question's cursor: 0 Yes, 1 No
//   title   the title's menu: live (1 while it takes input), cursor (0 New Game, 1 Continue, 2 Options) and its
//           seconds since it came up
// The message's words as drawn (text, the European release's in its language) are there to look at, not to key on.
namespace ui_state {
constexpr uint32_t kKind = CV_PICK(0x00AA5118, 0x00AAC528);
constexpr uint32_t kBox = CV_PICK(0x00C31A84, 0x00C393F4);
constexpr uint32_t kYesNo = CV_PICK(0x00C756FC, 0x00C7D06C);
constexpr uint32_t kMessage = CV_PICK(0x00B4CDE0, 0x00B54740);
constexpr uint32_t kMessageText = CV_PICK(0x00BC5380, 0x00BCCCE0);
constexpr uint32_t kTitleRoot = CV_PICK(0xB29260, 0xB30BC4);

// The guest's object-work lookup (0x359600 / EU 0x35B580). The title can
// allocate its cursor object in a different slot on every visit.
uint32_t ObjectWork(uint32_t object) {
    uint32_t flags = 0, work = 0;
    if (!object || object > UINT32_MAX - 0x134 || !Read(object + 0x130, flags) || !(flags & 0x10)) return 0;
    if (!(flags & 0x20)) return object;
    return Read(object + 0x128, work) ? work : 0;
}
constexpr uint32_t kTable = CV_PICK(0, 0x3E40);  // the European message table's offset from the USA one's
struct Named {
    uint32_t usa;
    const char* name;
};
constexpr Named kMessages[] = {
    {0x55B2A4, "no_data"},        // "No game data present on your PC." (the start, no save)
    {0x55B358, "loading_data"},   // "Loading data from your PC." (the start)
    {0x55B364, "data_loaded"},    // "Data loaded from your PC." (the start, a save there)
    {0x55AAD4, "create_prompt"},  // "There is no save data on your PC. Create new save data?"
    {0x55AD54, "creating"},       // "Creating new save data..."
    {0x55AD60, "created"},        // "Created new save data."
    {0x55AEE4, "saving"},         // "Saving..."
    {0x55AEF0, "saved"},          // "Save completed." (a new game's first save)
    {0x55B038, "loading"},        // "Loading..." (Continue: the hard disk read)
    {0x55B044, "listed"},         // put after it, the slot list up (its words "Loading..." still)
    {0x55AF84, "load_none"},      // "No game data present on your PC." (Continue with no save on the hard disk)
};
}  // namespace ui_state

// The save and load pages use the same layout. Their confirmation keeps the list underneath.
bool SlotListUp(bool was_up) {
    uint32_t kind = 0;
    return Read(ui_state::kKind, kind) && (kind == 4 || (was_up && kind == 5));
}

// Both the minimap and the roster notice belong on the gameplay HUD.
// A fixed room camera or lock-on can still leave the player in control.
bool GameplayHudVisible() {
    uint32_t h = 0;
    return mem::Base() && !(SceneWord() & 0x28000) && !PauseMenuUp() && !CameraSpecial() &&
           !ModalUp() && !SlotListUp(true) && IsPlayerActive(h);
}

static std::string UiJson() {
    using namespace ui_state;
    uint32_t kind = 0, box = 0, yes_no = 0, msg = 0, cursor = 0, live = 0;
    float since = 0;
    if (!Read(kKind, kind) || !Read(kBox, box)) return "null";
    Read(kYesNo, yes_no);
    Read(kMessage, msg);
    uint32_t root = 0, child = 0;
    if (kind == 0 && Read(kTitleRoot, root)) {
        uint32_t parent = ObjectWork(root);
        if (parent && Read(parent + 4, child)) {
            if (uint32_t work = ObjectWork(child)) {
                Read(work + 4, cursor);
                Read(work + 8, live);
                Read(work + 12, since);
            }
        }
    }
    const char* name = nullptr;
    for (const Named& m : kMessages)
        if (msg && msg == m.usa + kTable) name = m.name;
    char text[48] = {};
    if (mem::IsCommitted(kMessageText) && mem::IsCommitted(kMessageText + sizeof(text) - 1)) {
        std::memcpy(text, mem::Base() + kMessageText, sizeof(text) - 1);
        for (char& c : text)
            if (c && (c < ' ' || c > '~' || c == '"' || c == '\\')) c = c == '\n' ? '|' : '?';
    }
    auto is = [&](const char* n) { return name && std::strcmp(name, n) == 0; };
    // the page: a new game's title, name, its question, the save's question, its messages and slot list; Continue's
    // read, slot list and question
    std::string screen;
    if (kind == 0) screen = live == 1 ? "title" : "startup";
    else if (kind == 1 && box == 2) screen = "name";
    else if (kind == 5 && box == 3) screen = "name_confirm";
    else if (kind == 5 && box == 1) screen = is("create_prompt") ? "create_prompt" : "load_confirm";
    else if (kind == 4) screen = is("listed") || is("loading") ? "load_slots" : "save_slots";
    else if (kind == 1 && box == 1)
        screen = is("loading_data") || is("data_loaded") || is("no_data") ? "startup"
                 : is("loading")                                         ? "load_check"
                 : name                                                  ? name
                                                                         : "message";
    else if (kind == 6) screen = "away";
    else screen = "other";
    char b[256];
    char hex[16];
    std::snprintf(hex, sizeof(hex), "0x%X", msg);
    std::snprintf(b, sizeof(b),
                  "{\"screen\":\"%s\",\"kind\":%u,\"box\":%u,\"msg\":\"%s\",\"yes_no\":%u,\"title\":{\"live\":%u,"
                  "\"cursor\":%u,\"since\":%.2f},\"text\":\"",
                  screen.c_str(), kind, box, name ? name : hex, yes_no, live, cursor,
                  std::isfinite(since) ? double(since) : -1.0);
    return std::string(b) + text + "\"}";
}

// for Discord (presence.cpp): the title, else Hector or Trevor in play; nothing while a story scene or a room loads, as
// the map changes before he is there
presence::State PresenceState() {
    presence::State s;
    uint32_t kind = 0, h = 0, menu = 0;
    int8_t map = 0;
    int32_t level = 0;
    if (!mem::Base()) return s;
    if (Read(ui_state::kKind, kind) && kind == 0) {
        s.kind = presence::State::kTitle;
        return s;
    }
    if ((SceneWord() & 0x28000) || !IsPlayerActive(h) || !Read(cv::kMapRoom, map) || !Read(cv::kGameInfo, s.mode) ||
        !Read(cv::kAttributes + 2 * 4, level) || !Read(cv::kMenu, menu))
        return s;
    s.kind = presence::State::kPlay;
    s.map = map;
    s.level = level;
    s.paused = menu != 0;
    return s;
}

std::string PadJson();  // the pad as the game last got it, below

std::string GameStateJson() {
    Json j;
    j.Int("frame", d3d::Swaps());
    int8_t map = 0, room = 0;
    if (Read(cv::kMapRoom, map) && Read(cv::kMapRoom + 1, room)) {
        j.Int("map", map);
        j.Int("room", room);
        if (const char* name = AreaName(map)) j.Str("area", name);
    }
    Player(j);
    j.Int("minimap_cells", minimap::VisibleCells());
    auto plus = ngplus::Current();
    j.Int("plus_source", plus.source);
    j.Int("plus_target", plus.target);
    j.Int("plus_tier", plus.tier);
    uint32_t cursor = 0;
    const bool onSlot = SlotListUp(false) && Read(cv::kSavePage + 16, cursor) && cursor < ngplus::kSlots;
    j.Int("save_cursor", onSlot ? cursor + 1 : 0);
    j.Int("save_cycle", onSlot ? ngplus::DrawnCycle(cursor) : 0);
    uint32_t cycle = 0;
    if (Read(cv::kGameInfo + 4, cycle)) j.Int("cycle", cycle);
    // the enemy locked on, its actor as in "enemies"; 0 none. Hector's record has his lock-on at +0x90 (the game's
    // getters at sub_00333AE0 on) and its target at +0x24 there (sub_0032D320), found here: it took a knight of room
    // 5.12 at Lock-On ON/OFF, the other at Change Lock-On, 0 at Lock-On ON/OFF again
    uint32_t lock;
    if (ReadLockTarget(lock)) j.Int("lock", lock);
    Camera(j);
    // the play camera's boom (game/camera.cpp): its length wanted and as tested, the angles shown and wanted
    j.Raw("boom", BoomJson());
    // u32 0xB23410, seen in play: 0x20000 for a story scene (the room 5.11 tombstone, from its start until Start skips
    // it), 0x8000 while a room change loads, 0 in play, menus and the title
    uint32_t scene = 0;
    if (Read(cv::kScene, scene)) {
        j.Int("scene", scene);
        j.Bool("cutscene", scene & 0x20000);
        j.Bool("loading", scene & 0x8000);
    }
    // the game's mode and the save's name (hooks.cpp: the name codes)
    uint32_t mode = 0;
    std::array<char, 16> raw{};
    if (Read(cv::kGameInfo, mode)) j.Int("mode", mode);
    uint32_t play_time = 0;  // the pause menu's Time, 1/300 s (game/hooks.cpp)
    if (Read(cv::kGameInfo + 8, play_time)) j.Int("play_time", play_time);
    if (Read(cv::kGameInfo + 0x10, raw)) {
        std::string name(raw.data(), strnlen(raw.data(), raw.size()));
        for (char& c : name)
            if (c < ' ' || c > '~' || c == '"' || c == '\\') c = '?';
        j.Str("name", name.c_str());
    }
    uint32_t menu = 0, flags_at = 0, flags = 0;
    if (Read(cv::kMenu, menu)) j.Bool("menu", menu != 0);
    if (Read(cv::kModalFlags, flags_at) && flags_at && Read(flags_at, flags)) j.Bool("modal", (flags >> 16) & 1);
    // the enemies with HP left in this room, nearest first: actor, type, HP, position, distance across the floor
    float me[3], yaw;
    bool posed = PlayerPose(me, yaw);
    std::vector<EnemyInfo> list = Enemies();
    auto dist = [&](const EnemyInfo& e) { return posed ? std::hypot(e.pos[0] - me[0], e.pos[2] - me[2]) : 0.0f; };
    std::sort(list.begin(), list.end(), [&](const EnemyInfo& a, const EnemyInfo& b) { return dist(a) < dist(b); });
    std::string enemies = "[";
    for (size_t i = 0; i < list.size() && i < 16; i++) {
        char b[160];
        snprintf(b, sizeof(b), "%s{\"actor\":%u,\"type\":%u,\"hp\":%.1f,\"pos\":[%.1f,%.1f,%.1f],\"dist\":%.1f}",
                 i ? "," : "", list[i].actor, list[i].type, list[i].hp, list[i].pos[0], list[i].pos[1], list[i].pos[2],
                 dist(list[i]));
        enemies += b;
    }
    std::string out = j.Done();
    out.pop_back();  // the closing brace: the lists go before it
    out += ",\"enemies\":" + enemies + "]";
    std::string bot = BotJson();
    if (!bot.empty()) out += ",\"bot\":" + bot;
    // widescreen's moves: the lock-on marker's and the HUD's, as last drawn
    std::string wide = WideJson();
    if (!wide.empty()) out += ",\"wide\":" + wide;
    out += ",\"pad\":" + PadJson();
    // Back + Start's hold as the pad last saw it and the last one claimed (keyboard.cpp TitleHoldJson)
    out += ",\"title_hold\":" + TitleHoldJson();
    // the game window's size in pixels, as drawn into (fullscreen and borderless: the display's)
    app::Mode px = app::WindowPixels();
    out += ",\"window_size\":[" + std::to_string(px.width) + "," + std::to_string(px.height) + "]";
    // what the sound output played: frames, those with sound in them, their samples' squares summed (a millionth a unit)
    audio::Played played = audio::PlayedSoFar();
    out += ",\"audio\":{\"frames\":" + std::to_string(played.frames) + ",\"energy\":" + std::to_string(played.energy) +
           ",\"loud\":" + std::to_string(played.loud) +
           "}";
    // the field of view, far plane and fog, the game's and as drawn; the in-game settings menu
    std::string view = ViewJson();
    if (!view.empty()) out += ",\"view\":" + view;
    // the HD texture pack: on, indexed, the textures that asked it for a picture and got one
    out += ",\"texpack\":" + TexturePackJson();
    // the movie playing, and its frames drawn from a movie pack's HD video
    out += ",\"movies\":" + MoviesJson();
    // the title's and the save and load screens' page (UiJson above)
    out += ",\"ui\":" + UiJson();
    // the PC messages as read and the message box shown (pc_text.cpp); a translation's text looked up by a pinned ID
    // (translation.cpp, CV_TEXT_PIN)
    out += ",\"pctext\":" + PcTextJson();
    out += ",\"translation\":" + TranslationJson();
    out += ",\"presence\":" + PresenceJson();
    // what the renderer runs: anti-aliasing's kind (0 none) and the 3D's size drawn and output; frame generation's
    // kind, whether it generates, the frames reaching the screen and the game's own a second; HDR
    {
        uint32_t drawn = gpu::g_antialias_drawn.load(), output = gpu::g_antialias_output.load();
        app::FrameGenState fg = app::FrameGen();
        app::HdrState hdr = app::Hdr();
        char b[320];
        std::snprintf(b, sizeof(b),
                      ",\"aa\":{\"kind\":%u,\"drawn\":[%u,%u],\"output\":[%u,%u],\"rr_available\":%s,\"rr_active\":%s},"
                      "\"fg\":{\"kind\":%u,\"active\":%s,"
                      "\"shown_fps\":%.1f,\"game_fps\":%.1f},\"hdr\":{\"display\":%s,\"on\":%s}",
                      gpu::g_antialias_running.load(), drawn >> 16, drawn & 0xFFFF, output >> 16, output & 0xFFFF,
                      gpu::g_dlss_rr_available.load() ? "true" : "false", gpu::g_dlss_rr_active.load() ? "true" : "false",
                      fg.kind, fg.active ? "true" : "false", fg.shown_fps, fg.game_fps, hdr.display ? "true" : "false",
                      hdr.on ? "true" : "false");
        out += b;
    }
    out += MenuOpen() ? ",\"settings_menu\":true" : ",\"settings_menu\":false";
    out += ",\"menu_scroll\":" + std::to_string(int(MenuScroll()));
    out += ",\"menu_text_overflow\":" + std::to_string(MenuTextOverflow());
    // Hector's sprint: the setting (percent of his walk, 0 off), whether it stays on through his stops and whether he
    // sprints (keyboard.cpp)
    out += ",\"sprint\":{\"setting\":" + std::to_string(g_sprint) + ",\"stays\":" + (g_sprint_stays ? "true" : "false") +
           ",\"active\":" + (SprintOn() ? "true" : "false") + "}";
    // Evo Crystals (game/hooks.cpp): the setting, the crystals devils have taken and what they added, those a test's
    // CV_TEST_EVO_ONE_PICKUP refused, and each devil's
    // kind (its form: a new one when it evolves) and five counts: the records after Hector's (cv::kAttributes is his
    // +4), 0x238 bytes each, their count after the gold; a devil's kind at +4, its ID at +8, its counts at +0xA8
    out += ",\"evo\":{\"setting\":" + std::to_string(g_evo_crystals) + ",\"taken\":" +
           std::to_string(g_evo_taken.load(std::memory_order_relaxed)) + ",\"added\":" +
           std::to_string(g_evo_added.load(std::memory_order_relaxed)) + ",\"refused\":" +
           std::to_string(g_evo_refused.load(std::memory_order_relaxed)) + ",\"devils\":[";
    if (uint32_t count = 0; Read(cv::kGold + 4, count) && count <= 60) {
        for (uint32_t i = 1; i < count; i++) {
            uint32_t at = cv::kAttributes - 4 + i * 0x238, kind = 0, id = 0;
            int32_t c[5] = {};
            if (!Read(at + 4, kind) || !Read(at + 8, id) || !Read(at + 0xA8, c)) break;
            // and its fields the Innocent Devil tests write and read (chain-punch.json, invincible-vase.json; mapped by
            // dumping the records through a cast on both releases, 2026-11-20, scratch-glyphs/audit-opus-7): +0x1C the
            // hearts its abilities spend (a Chain Punch 11), +0x18 their most, +0x14 written with it (its meaning not
            // known), +0xA4 a count that goes up as it acts, +0xBC and +0xC0 the abilities it has learned, +0xEC the one
            // selected (Y casts it); +0x10 its EXP (attribute 3, as Hector's: game/hooks.cpp, skeleton_no_exp)
            int32_t f14 = 0, most = 0, hearts = 0, a4 = 0, first = 0, second = 0, selected = 0, exp = 0;
            Read(at + 0x14, f14), Read(at + 0x18, most), Read(at + 0x1C, hearts), Read(at + 0xA4, a4), Read(at + 0x10, exp);
            Read(at + 0xBC, first), Read(at + 0xC0, second), Read(at + 0xEC, selected);
            char b[320];
            std::snprintf(b, sizeof(b),
                          "%s{\"id\":%u,\"kind\":%u,\"crystals\":[%d,%d,%d,%d,%d],\"hearts\":%d,\"hearts_max\":%d,"
                          "\"f14\":%d,\"a4\":%d,\"abilities\":[%d,%d],\"selected\":%d,\"record\":%u,\"exp\":%d}",
                          i > 1 ? "," : "", id, kind, c[0], c[1], c[2], c[3], c[4], hearts, most, f14, a4, first, second,
                          selected, at, exp);
            out += b;
        }
    }
    out += "]}";
    // the Innocent Devil out (summoned): its ID in the u32 before the gold, 0 none (found here, 2026-11-28: the
    // summoned one's ID in the five fixtures with devils (by the HUD's devil bar), 0 in the three without; zeroed, the
    // next room loads with no devil and no bar, set again, with both: the game summons by it at each room's load),
    // and the hearts of the record with that ID (the HUD bar's number)
    if (uint32_t id = 0; Read(cv::kGold - 4, id)) {
        int32_t hearts = -1;
        uint32_t count = 0;
        std::string chart;
        static const bool chart_trace = std::getenv("CV_CHART_TRACE") != nullptr;
        if (chart_trace) {
            uint32_t form = 0;
            Read(CV_PICK(0x54DC30, 0x5519B8), form);
            chart = ",\"chart_form\":" + std::to_string(form) +
                    ",\"chart_widescreen\":" + (app::Widescreen() ? "true" : "false");
        }
        if (id && Read(cv::kGold + 4, count) && count <= 60)
            for (uint32_t i = 1; i < count && hearts < 0; i++) {
                uint32_t at = cv::kAttributes - 4 + i * 0x238, rid = 0;
                if (!Read(at + 8, rid) || rid != id) continue;
                Read(at + 0x1C, hearts);
                uint8_t record[0x238];
                if (chart_trace && Read(at, record)) {
                    int special;
                    std::memcpy(&special, record + 0x130, sizeof(special));
                    chart += ",\"special\":" + std::to_string(special) + ",\"record_hex\":\"";
                    constexpr char hex[] = "0123456789abcdef";
                    for (auto byte : record) {
                        chart += hex[byte >> 4];
                        chart += hex[byte & 15];
                    }
                    chart += '"';
                }
            }
        out += ",\"devil_out\":{\"id\":" + std::to_string(id) + ",\"hearts\":" + std::to_string(hearts) + chart + "}";
    }
    // the Dullahan's sword glow (game/hooks.cpp): glows drawn in its room, the frame of the latest, the effects made
    // there, those CV_TEST_SKIP_DULLAHAN_GLOW kept from being drawn, and the attacks whose first glow was drawn
    {
        uint32_t glows = g_glows.load(std::memory_order_acquire);
        out += ",\"boss\":{\"glows\":" + std::to_string(glows) + ",\"last_glow_frame\":" +
               std::to_string(g_last_glow_frame.load(std::memory_order_relaxed)) + ",\"glow_effects\":" +
               std::to_string(g_glow_effects.load(std::memory_order_relaxed)) + ",\"glow_skipped\":" +
               std::to_string(g_glow_skipped.load(std::memory_order_relaxed)) + ",\"glow_attacks\":" +
               std::to_string(g_glow_attacks.load(std::memory_order_relaxed)) + "}";
    }
    // the tests' gate (keyboard.cpp): a test drives this game, its state is observed; and what the observations did
    out += std::string(",\"tests\":{\"driven\":") + (Testing() ? "true" : "false") + ",\"observed\":" +
           (Observed() ? "true" : "false") + ",\"observer_locks\":" +
           std::to_string(g_observer_locks.load(std::memory_order_relaxed)) + ",\"movie_samples\":" +
           std::to_string(g_movie_samples.load(std::memory_order_relaxed)) + "}";
    // the speed-up: the setting (0 off, 2, 4) and the game's speed now (keyboard.cpp, the SDK's app::Speed)
    out += ",\"speed\":{\"setting\":" + std::to_string(g_speed_up) + ",\"times\":" + std::to_string(app::Speed()) +
           ",\"shown\":" + std::to_string(gpu::g_frames_shown.load(std::memory_order_relaxed)) + "}";
    // the virtual controller (XBE_VIRTUAL_PAD): plugged in, taken by a port, the motors the game drove it with
    if (input::VirtualOn()) {
        input::VirtualReport v = input::VirtualState();
        char b[192];
        snprintf(b, sizeof(b),
                 ",\"vpad\":{\"attached\":%s,\"open\":%s,\"rumble\":[%u,%u],\"peak\":[%u,%u],\"rumbles\":%u}",
                 v.attached ? "true" : "false", v.open ? "true" : "false", v.low, v.high, v.peak_low, v.peak_high,
                 v.rumbles);
        out += b;
    }
    return out + "}";
}

// every map's rooms from the table the map screen draws from (header 0x55BA00, after Neguchads' minimap.cpp): flags
// +4 (bit 0: absolute pointers, else from the header), group count int16 +10, groups +12; a group is int8 map, int8
// room count, pointer +4 to 24 byte room records, the room ID at +8. [{"map": m, "rooms": [r, ...]}, ...], or "" when
// the table is not there yet
std::string RoomListJson() {
    constexpr uint32_t kHeader = cv::kRoomTable;
    uint32_t flags = 0, groups = 0;
    int16_t count = 0;
    if (!Read(kHeader + 4, flags) || !Read(kHeader + 10, count) || count < 1 || count > 32 || !Read(kHeader + 12, groups))
        return "";
    auto pointer = [&](uint32_t v) { return flags & 1 ? v : kHeader + v; };
    groups = pointer(groups);
    std::string out = "[";
    for (int i = 0; i < count; i++) {
        int8_t map = 0, n = 0;
        uint32_t records = 0;
        if (!Read(groups + i * 8, map) || !Read(groups + i * 8 + 1, n) || n < 1 || !Read(groups + i * 8 + 4, records))
            continue;
        records = pointer(records);
        if (out.size() > 1) out += ',';
        out += "{\"map\":" + std::to_string(map) + ",\"rooms\":[";
        for (int j = 0; j < n; j++) {
            uint8_t room = 0;
            if (!Read(records + j * 24 + 8, room)) continue;
            out += (out.back() == '[' ? "" : ",") + std::to_string(room);
        }
        out += "]}";
    }
    return out.size() > 1 ? out + "]" : "";
}

namespace {

// the pad as a bit per button: the analog slots A B X Y black white LT RT pressed past half, the digital buttons,
// then the left stick past half each way (menus are moved through with it)
uint32_t PadBits(const input::Pad& p) {
    uint32_t bits = 0;
    for (int i = 0; i < 8; i++)
        if (p.analog[i] > 0x80) bits |= 1u << i;
    bits |= uint32_t(p.buttons) << 8;
    if (p.ly > 16384) bits |= 1u << 16;
    if (p.ly < -16384) bits |= 1u << 17;
    if (p.lx < -16384) bits |= 1u << 18;
    if (p.lx > 16384) bits |= 1u << 19;
    return bits;
}

// "a+x", in keyboard.cpp's names
std::string PadNames(uint32_t bits) {
    static const char* names[] = {"a",  "b",    "x",    "y",     "black", "white", "lt", "rt",  "up",  "down",
                                  "left", "right", "start", "back", "ls",   "rs",    "lsu", "lsd", "lsl", "lsr"};
    std::string out;
    for (int i = 0; i < 20; i++)
        if (bits >> i & 1) out += (out.empty() ? "" : "+") + std::string(names[i]);
    return out;
}

// the pad as the game last got it (TelemetryFrame)
struct LastPad {
    uint32_t bits = 0;
    int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};
std::mutex g_pad_m;
LastPad g_pad;

}  // namespace

// "pad" of the state: the buttons held as names (a+white) and the sticks
std::string PadJson() {
    LastPad p;
    {
        std::lock_guard lock(g_pad_m);
        p = g_pad;
    }
    char sticks[64];
    snprintf(sticks, sizeof(sticks), ",\"lx\":%d,\"ly\":%d,\"rx\":%d,\"ry\":%d}", p.lx, p.ly, p.rx, p.ry);
    return "{\"held\":\"" + PadNames(p.bits) + "\"" + sticks;
}

// CV_TELEMETRY: at a pad read, the state once every CV_TELEMETRY_EVERY frames, and when a button goes down or up
void TelemetryFrame(const input::Pad& p) {
    {
        std::lock_guard lock(g_pad_m);
        g_pad = {PadBits(p), p.lx, p.ly, p.rx, p.ry};
    }
    static const std::string path = [] {
        const char* v = std::getenv("CV_TELEMETRY");
        return std::string(v ? v : "");
    }();
    if (path.empty()) return;
    static const uint32_t every = [] {
        const char* v = std::getenv("CV_TELEMETRY_EVERY");
        long n = v ? std::atol(v) : 30;
        return uint32_t(n > 0 ? n : 30);
    }();
    static std::mutex m;
    static uint32_t last = ~0u, held = 0;
    uint32_t frame = d3d::Swaps(), bits = PadBits(p);
    std::lock_guard lock(m);  // the game reads the pad on more than one thread
    uint32_t down = bits & ~held, up = held & ~bits;
    held = bits;
    if (!down && !up && last != ~0u && frame - last < every) return;
    last = frame;
    std::string out = GameStateJson();  // with this read's pad
    out.pop_back();
    if (down) out += ",\"pressed\":\"" + PadNames(down) + "\"";
    if (up) out += ",\"released\":\"" + PadNames(up) + "\"";
    std::ofstream(path, std::ios::app) << out << "}\n";
}
