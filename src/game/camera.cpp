// The play camera on a boom (1.15): the player's heading and pitch are always the ones shown, and near a wall the
// camera comes in along the boom toward Hector instead of being held, slid or swung by the wall. With new_camera
// off, the hooks call the originals and the game uses its own camera.
//
// The play camera (the object kPlayCallback is set on, which is its own view; telemetry.cpp PlayCamera) is updated
// once a frame by sub_00303490, which turns its heading (+0x1E4) and pitch (+0x1E0) by the stick, eases its boom's
// length (+0x260) out 5% a frame toward the length it wants, puts the camera on the boom from its target (+0x220,
// Hector's point) and then tests that against the room in two passes, sub_00301FE0 and sub_00302220. Those tests
// move the camera along the walls' normals, swing it sideways and up about Hector, and on some results make the
// heading and pitch over from where the camera ended up (sub_00302360, sub_00302430): the turn the player made is
// undone, and the camera stays stuck where the wall left it. The position it shows (+0x1F0) is eased 20% a frame
// toward the tested one and never tested itself, which is how it ends up inside walls while it catches up.
// (scratch-glyphs/camera: update-303490.md maps the update block by block.)
//
// MOVE solves and tests the pose before bypassing either collision pass. SIGHT returns the same eye.
// The view hook restores that eye after retail smoothing and can refine it with freshly consumed mouse input.
// The game still owns follow, recentring, scripted cameras and the distance spring.
#include <algorithm>
#include <bit>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <string>

#include "app/app.h"
#include "common/release.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "kernel/memory.h"
#include "xdk/d3d8.h"

bool PlayerPose(float pos[3], float& yaw);  // telemetry.cpp: Hector's position and facing

// the settings (game_info.cpp; the in-game menu, menu.cpp)
std::atomic<bool> g_test_boom_fade{true}, g_test_weapon_fade{true};
std::atomic<uint32_t> g_mouse_input_frame{0};
bool g_new_camera = false;        // opt in to the experimental play camera
uint32_t g_camera_framing = 0;  // downward shift as a percentage of picture height
bool g_lock_tilt = false;
uint32_t g_mouse_smoothing = 0;   // mouse easing (0 raw, 50 = 75 ms, 100 = 200 ms)

uint32_t CameraLockTarget();
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CAMERA_UPDATE));
int RoomId();
bool PauseMenuUp();
bool ModalUp();
bool MenuOpen();
bool ViewFov(double& game, double& drawn);
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CAMERA_DISPATCH));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CAMERA_REQUEST));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CAMERA_SPHERE));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CAMERA_MOVE));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CAMERA_SIGHT));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_SEGMENT));
#define CV_PLAYER_ATTACHMENT CV_PICK(00334440, 00335FF0)
#define CV_ATTACHMENT_POSITION CV_PICK(0035ABD0, 0035CB50)
X86_EXTERN_FUNC(CV_ORIGINAL(CV_PLAYER_ATTACHMENT));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_ATTACHMENT_POSITION));

namespace {

constexpr float kPi = 3.14159265f;

// the play camera's fields (update-303490.md)
constexpr uint32_t kViewLook = 0x30, kViewEye = 0x40, kViewLook2 = 0x80;  // the view's, the play camera's own
constexpr uint32_t kCallback = 0x1D0;
constexpr uint32_t kPitch = 0x1E0, kHeading = 0x1E4;
constexpr uint32_t kShown = 0x1F0, kShownLook = 0x200, kPlaced = 0x210, kTarget = 0x220;
constexpr uint32_t kPitchMost = 0x244, kPitchLeast = 0x248;  // about 0.044 (level) and -0.785 (45 degrees down)
constexpr uint32_t kLength = 0x260, kCloseTargetHeight = 0x274;
constexpr float kShoulderRideHeight = -600.f;
constexpr uint32_t kCrammed = 0x2B0;
constexpr uint32_t kSceneBits = 0x20000 | 0x8000;  // a story scene, a room change loading (telemetry.cpp)
constexpr uint32_t kWalls = 0xF000000;              // the segment test's mask, the camera's own
constexpr uint32_t kFloor = 0x01000000;

// The stick's turn eased with a time constant of 75 ms, the game's 20% a frame (1 - exp(-1/60 / 0.075)
// is 0.199): a sixtieth of a second each frame the game plays
constexpr float kFrame = 1.0f / 60.0f, kStickTime = 0.075f;
constexpr float kGap = 24.0f;
// the camera's point further off Hector than this across the floor (a scripted point, a bone of his in some states):
// the boom is tested from the point itself
constexpr float kOffHector = 200.0f;
// the look-at at least this far ahead of the camera, along the boom: right on Hector, a camera at his point still
// looks the way the angles say
constexpr float kLookAhead = 100.0f;
struct Vec {
    float x = 0, y = 0, z = 0;
    Vec operator+(const Vec& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec operator-(const Vec& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec operator*(float k) const { return {x * k, y * k, z * k}; }
};
float Dot(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Length(const Vec& v) { return std::sqrt(Dot(v, v)); }
bool Finite(const Vec& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
float Wrap(float a) { return std::remainder(a, 2 * kPi); }

template <typename T>
T Get(const uint8_t* base, uint32_t va) {
    T v;
    std::memcpy(&v, base + va, sizeof(v));
    return v;
}
template <typename T>
void Put(uint8_t* base, uint32_t va, T v) {
    std::memcpy(base + va, &v, sizeof(v));
}
Vec GetVec(const uint8_t* base, uint32_t va) { return Get<Vec>(base, va); }
void PutVec(uint8_t* base, uint32_t va, const Vec& v) { Put(base, va, v); }  // x, y, z: the w after them kept

// an angle as the camera keeps one: 0 or a normal number (a pointer read as a float is a denormal one: telemetry.cpp)
bool Angle(float v) {
    int kind = std::fpclassify(v);
    return (kind == FP_ZERO || kind == FP_NORMAL) && std::fabs(v) < 1000.0f;
}

// the play camera, by the pointers kPlayCallback marks it by (telemetry.cpp PlayCamera); not the lock-on camera, the
// title's or the map's. InPlay also checks the gameplay state.
uint32_t PlayCameraObject(const uint8_t* base) {
    auto ok = [](uint32_t va, uint32_t bytes) {
        return va >= 0x10000 && mem::IsCommitted(va) && mem::IsCommitted(va + bytes - 1);
    };
    if (!ok(cv::kCameraDescriptor, 4) || !ok(cv::kCameraView, 4)) return 0;
    uint32_t cam = Get<uint32_t>(base, cv::kCameraDescriptor);
    if (!cam || Get<uint32_t>(base, cv::kCameraView) != cam || !ok(cam, 0x2C0)) return 0;
    if (Get<uint32_t>(base, cam + kCallback) != cv::kPlayCallback) return 0;
    if (!Angle(Get<float>(base, cam + kHeading)) || !Angle(Get<float>(base, cam + kPitch))) return 0;
    return cam;
}

bool Story(const uint8_t* base) {
    // The retail scene request can already be queued before the loading bit rises.
    return !mem::IsCommitted(cv::kScene) || (Get<uint32_t>(base, cv::kScene) & kSceneBits) ||
           Get<uint32_t>(base, cv::kChangeWait) != 0;
}

std::atomic<bool> g_capture_tilt{false};
std::atomic<int16_t> g_tilt_stick{0};
std::atomic<float> g_tilt_mouse{0};

struct Tilt {
    float angle = 0;
    int room = -1;
    uint32_t target = 0;
} g_tilt;

struct Boom {
    bool placed = false;    // the last camera update's hook put the camera on the boom
    bool allowed = false, busy = false;
    unsigned smoothing = 0, hold = 0;
    uint32_t frame_casts = 0;
    double query_us = 0;
    int room = -1;
    Vec look;
    Vec ramp_point{}, ramp_normal{};  // last validated sloping floor below Hector
    float tested = 0;
    bool updated = false;   // the game's update ran since that hook
    bool skipped = false;   // and ran under the boom: its collision passes skipped

    uint32_t cam = 0;
    float wanted = 0;       // the boom's length the game wants, at the update's first collision pass
    Vec at;                 // the position put at +0x210 by the hook

    float heading = 0, pitch = 0;          // the wanted angles as last taken
    float lag_h = 0, lag_p = 0;            // the angles shown behind them: the stick's, the follow's, the recentring's
    float mouse_h = 0, mouse_p = 0;        // and the mouse's
    std::chrono::steady_clock::time_point clock{};
    float mouse_elapsed = 0;  // integrated wall time since the last mouse impulse
    float mouse_turn = 0, mouse_rise = 0;  // the mouse's turn given the camera since the hook (BoomMouse)
} g_boom;

// Telemetry reads a copy under the report lock.
struct Report {
    bool on = false, hit = false, fade = false;
    bool locked = false;
    float framing = 0, tilt = 0;
    float wanted = 0, length = 0, heading = 0, pitch = 0, want_heading = 0, want_pitch = 0;
    Vec anchor, eye;
    float mouse_ms = 0;
    uint32_t frames = 0, hits = 0, snaps = 0, casts = 0;
    uint32_t input_view = 0, view = 0, input_frame = 0, placed_frame = 0;
    uint32_t frame_casts = 0;
    double query_us = 0;
    float tested = 0;
    uint32_t frame = 0;  // the frame it was placed in (d3d::Swaps)
};
std::mutex g_report_m;
Report g_report;
uint32_t g_view_id = 0, g_input_view = 0;

// a cdecl game function, its arguments and a return address put below the caller's stack; its eax (warp.cpp's Call)
uint32_t Call(X86Context& ctx, uint8_t* base, void (*f)(X86Context&, uint8_t*), std::initializer_list<uint32_t> args) {
    X86Context call = ctx;
    call.esp = ctx.esp - 256;
    uint32_t at = call.esp, zero = 0;
    std::memcpy(base + at, &zero, 4);
    for (uint32_t a : args) std::memcpy(base + (at += 4), &a, 4);
    f(call, base);
    return call.eax;
}

// The game's segment test, sub_002FEFC0(out, from, to, mask): 0 when nothing of the room lies between from and to.
// On a hit, out is the move that takes to back onto the wall's plane along its normal, 2 units out from it (a second
// ray along the wall can shorten it at a corner). The vectors go on the guest stack above the call's own frame.
struct Segment {
    X86Context& ctx;
    uint8_t* base;
    uint32_t casts = 0;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    ~Segment() {
        g_boom.frame_casts += casts;
        g_boom.query_us += std::chrono::duration<double, std::micro>(
            std::chrono::steady_clock::now() - start).count();
    }
    bool Overlap(const Vec& center, float radius, uint32_t mask) {
        uint32_t at = (ctx.esp - 176) & ~15u;
        PutVec(base, at + 16, center);
        Put(base, at + 28, 1.0f);
        ++casts;
        return Call(ctx, base, CV_ORIGINAL(CV_CAMERA_SPHERE),
                    {at, at + 16, std::bit_cast<uint32_t>(radius), mask}) != 0;
    }
    bool Hit(const Vec& from, const Vec& to, Vec& out, uint32_t mask = kWalls) {
        uint32_t at = (ctx.esp - 176) & ~15u;  // out, from, to: 16 bytes each, w 1
        const float one = 1.0f, zero[4] = {};
        std::memcpy(base + at, zero, 16);
        PutVec(base, at + 16, from);
        Put(base, at + 28, one);
        PutVec(base, at + 32, to);
        Put(base, at + 44, one);
        casts++;
        bool hit = Call(ctx, base, CV_ORIGINAL(CV_SEGMENT), {at, at + 16, at + 32, mask}) != 0;
        out = GetVec(base, at);
        return hit;
    }
};

// The camera collision mesh can contain a floor running through the standing
// player. On ramps only accept the actual floor face, not a nearby wall or lintel.
bool PlayerFloor(Segment& seg, const Vec& feet, const Vec& head, float near_z, Vec& correction, bool& ramp) {
    if (head.y >= feet.y || !seg.Hit(feet, head, correction) || correction.y < 2.f) return false;
    float grade = std::hypot(correction.x, correction.z) / correction.y;
    ramp = near_z * grade > 2.f;
    if (!ramp) return true;
    Vec floor_hit;
    return grade <= 0.5f && seg.Hit(feet, head, floor_hit, kFloor) && Length(floor_hit - correction) < 1.f;
}

// Test the complete footprint at this candidate distance. The sphere supplies normal
// clearance even at grazing incidence. The sight lines catch walls between endpoints.
struct Lens {
    Vec near_center, right, up;
    float eye_radius;
    Lens Facing(const Vec& back) const {
        Vec side = right * (1.f / Length(right));
        Vec vertical{back.y * side.z, back.z * side.x - back.x * side.z, -back.y * side.x};
        return {back * -Length(near_center), right, vertical * Length(up), eye_radius};
    }
    bool Clear(Segment& seg, const Vec& from, const Vec& eye, uint32_t mask = kWalls) const {
        Vec correction;
        if (seg.Hit(from, eye, correction, mask) || seg.Overlap(eye, eye_radius, mask)) return false;
        Vec center = eye + near_center;
        for (float x : {-1.f, 1.f})
            for (float y : {-1.f, 1.f}) {
                Vec corner = center + right*x + up*y;
                if (seg.Hit(from, corner, correction, mask) || seg.Overlap(corner, 6.f, mask)) return false;
            }
        return true;
    }
};

enum class FloorContact { Flat, Ramp, PreviousRamp };

bool LiftLens(Segment& seg, const Vec& from, Vec& goal, Lens& lens, const Vec& target, float wanted, float heading,
              float feet_y, float highest_y, bool keep_distance) {
    if (wanted <= kLookAhead) return false;
    Vec desired = goal - target;
    float tan_half_fov = Length(lens.up) / Length(lens.near_center);
    auto candidate = [&](float y) {
        float dy = std::clamp(y - target.y, -wanted, wanted);
        float reach = std::sqrt(std::max(0.f, wanted * wanted - dy * dy));
        Vec radius{std::sin(heading) * reach, dy, std::cos(heading) * reach};
        // Once Hector is on the landing the stairs can still support the eye.
        // Keep the spring radius as he turns out over their open side.
        if (keep_distance) return target + radius;
        Vec back = radius * (1.f / wanted);
        // The closest point to the requested eye on this floor-clear direction.
        // A grazing contact costs almost no length. Lowering the requested eye
        // farther into the slope draws the boom in against the retail spring.
        // Keep the same two-unit tolerance as the floor search.
        return target + back * std::clamp(Dot(desired, back) + 2.f, kLookAhead, wanted);
    };
    auto aimed = [&](const Vec& eye) {
        Vec radius = eye - target;
        // The native target rises as the boom comes in. Keep the feet inside
        // the lower half of the picture without backing the eye out again.
        // Blending with the lift also keeps the aim continuous at the landing.
        float below = feet_y - target.y - 0.85f * Length(radius) * tan_half_fov;
        radius.y -= std::clamp(below, 0.f, std::max(0.f, desired.y - radius.y));
        return lens.Facing(radius * (1.f / Length(radius)));
    };
    float blocked = goal.y, safe = highest_y;
    Vec clear = candidate(safe);
    // The next stair can be steeper than the face under Hector. If the
    // estimate just misses, the distance spring used to retract to the lip
    // and extend into that same miss every few frames. Bracket the actual
    // clearance before falling back to a shorter boom.
    // Always try the last allowable angle. A fixed number of lens widths
    // can fall short by one step as Hector moves or the aspect ratio changes.
    float limit = target.y - wanted * std::sin(kPi / 4);
    for (float step = lens.eye_radius; !aimed(clear).Clear(seg, from, clear, kFloor); step *= 2.f) {
        if (safe <= limit) return false;
        blocked = safe;
        safe = std::max(safe - step, limit);
        clear = candidate(safe);
    }
    for (int i = 0; i < 7 && blocked - safe > 2.f; ++i) {
        float y = (blocked + safe) * 0.5f;
        Vec trial = candidate(y);
        if (aimed(trial).Clear(seg, from, trial, kFloor)) {
            safe = y;
            clear = trial;
        } else {
            blocked = y;
        }
    }
    goal = clear;
    lens = aimed(goal);
    return Length(goal - target) + 2.f < wanted;
}

bool ClearFloor(Segment& seg, const Vec& from, Vec& goal, const Vec& point, const Vec& plane, Lens& lens, const Vec& target,
                float wanted, float heading, float feet_y, FloorContact contact) {
    float scale = Length(plane);
    float plane_at_eye = point.y - plane.x * (goal.x - point.x) - plane.z * (goal.z - point.z);
    float clearance = std::max(lens.eye_radius * scale, Dot(lens.near_center, plane) +
        std::fabs(Dot(lens.right, plane)) + std::fabs(Dot(lens.up, plane)) + 6.f * scale);
    float highest_y = plane_at_eye - clearance - 2.f * scale;
    if (goal.y <= highest_y) return false;
    if (contact == FloorContact::Flat) {
        goal.y = highest_y;
        return false;
    }
    // The ramp's plane extends past its edges. Check the actual floor along
    // the complete lens and sight lines before changing the view.
    if (lens.Clear(seg, from, goal, kFloor)) return false;
    return LiftLens(seg, from, goal, lens, target, wanted, heading, feet_y, highest_y,
                    contact == FloorContact::PreviousRamp);
}

bool StackReady(const X86Context& ctx, const uint8_t* base) {
    if (!ctx.fs_base || !mem::IsCommitted(ctx.fs_base + 8)) return false;
    uint32_t low = Get<uint32_t>(base, ctx.fs_base + 8);
    uint32_t high = Get<uint32_t>(base, ctx.fs_base + 4);
    return ctx.esp <= high && ctx.esp >= low && ctx.esp - low >= 32768;
}

bool InPlay(const uint8_t* base, uint32_t cam) {
    // Shoulder Ride keeps the play callback. Its enter/leave pair (USA 19CEC4/19CED2,
    // EU 19D904/19D912) sets this native close-target height and restores the default.
    return cam && cam == PlayCameraObject(base) && Get<float>(base, cam + kCloseTargetHeight) != kShoulderRideHeight &&
           !Story(base) && !PauseMenuUp() &&
           !ModalUp() && !MenuOpen() && Get<int32_t>(base, cv::kAttributes + 24) > 0;
}
}  // namespace

// TurnPlayCamera (telemetry.cpp): the mouse's turn, as given the wanted angles in the camera update's hook
void BoomMouse(float turn, float rise) {
    g_input_view = g_view_id + 1;
    g_boom.mouse_turn += turn;
    g_boom.mouse_rise += rise;
}

// MOVE solves before bypassing either native pass. A mouse impulse arriving at
// view build may refine that pose, but a complete placement already exists.
static bool Place(X86Context& ctx, uint8_t* base, uint32_t cam, bool tick) {
    Boom& b = g_boom;
    if (b.busy || !StackReady(ctx, base)) return false;
    // During a locked final attack the matrix builder adds the impact shake
    // (+0x60) after placing the camera. Keep solving the arm underneath it.
    // Yielding placement to retail even for one hit can turn the heading into
    // a wall's normal, leaving the camera side-on after the shake ends.
    if (Length(GetVec(base, cam + 0x50)) != 0 ||
        (Length(GetVec(base, cam + 0x60)) != 0 && !CameraLockTarget())) return false;
    b.busy = true;
    struct Unlock { ~Unlock() { g_boom.busy = false; } } unlock;
    float mouse_turn = b.mouse_turn, mouse_rise = b.mouse_rise;
    b.mouse_turn = b.mouse_rise = 0;
    auto now = std::chrono::steady_clock::now();
    float dt = std::clamp(std::chrono::duration<float>(now - b.clock).count(), 0.f, 0.05f);
    b.clock = now;
    Vec target = GetVec(base, cam + kTarget);
    float heading = Get<float>(base, cam + kHeading), pitch = Get<float>(base, cam + kPitch);
    float least = Get<float>(base, cam + kPitchLeast), most = Get<float>(base, cam + kPitchMost);
    if (!Finite(target) || !std::isfinite(least) || !std::isfinite(most) || least > most) return false;
    float wanted = tick ? Get<float>(base, cam + kLength) : b.wanted;
    if (!std::isfinite(wanted) || wanted < 0) return false;
    bool snap = !b.placed || cam != b.cam;

    b.cam = cam;
    b.wanted = wanted;

    // the angles: what the game wants (its pitch held within its bounds, as its update holds it), and those shown
    float rise_before = std::clamp(pitch - mouse_rise, least, most), rise_now = std::clamp(pitch, least, most);
    float stick_keep = tick ? std::exp(-kFrame / kStickTime) : 1.f;
    // Preserve the original slope through 50%. Add up to 50 ms gradually
    // above it, with no step in response or slope at the midpoint.
    float upper = std::max(0.f, (float(b.smoothing) - 50.f) / 50.f);
    float mouse_time = b.smoothing * 0.0015f + 0.05f * upper * upper;
    b.mouse_elapsed = std::min(1.f, (mouse_turn || mouse_rise ? 0.f : b.mouse_elapsed) + dt);
    float mouse_keep = mouse_time > 0 ? std::exp(-dt / mouse_time) : 0.0f;
    if (snap) {
        b.lag_h = b.lag_p = b.mouse_h = b.mouse_p = 0;
    } else {
        b.lag_h = (b.lag_h + Wrap(heading - mouse_turn - b.heading)) * stick_keep;
        b.lag_p = (b.lag_p + rise_before - b.pitch) * stick_keep;
        b.mouse_h = (b.mouse_h + mouse_turn) * mouse_keep;
        b.mouse_p = (b.mouse_p + rise_now - rise_before) * mouse_keep;
    }
    // a turn the shown angles would take a long while to catch (a script's, a recentring at its start): at once
    if (std::fabs(b.lag_h) > kPi / 2 || std::fabs(b.lag_p) > kPi / 2) {
        b.lag_h = b.lag_p = b.mouse_h = b.mouse_p = 0;
        snap = true;
    }
    b.heading = heading;
    b.pitch = rise_now;
    float h = Wrap(heading - b.lag_h - b.mouse_h), p = std::clamp(rise_now - b.lag_p - b.mouse_p, least, most);

    // The native target can drift horizontally into a wall. Start the sight
    // tests over Hector at the target height, within the ordinary follow range.
    float pose[3], facing;
    if (!PlayerPose(pose, facing) || std::hypot(pose[0] - target.x, pose[2] - target.z) >= kOffHector)
        return false;
    Vec from{pose[0], target.y, pose[2]};
    Vec dir{std::sin(h) * std::cos(p), std::sin(p), std::cos(h) * std::cos(p)};
    double game, fov;
    float near_z = float(Get<int32_t>(base, cv::kFarZ - 4));
    if (!ViewFov(game, fov) || !(near_z > 0)) return false;
    float height = near_z * float(std::tan(fov * kPi / 360));
    float width = height * (app::Widescreen() ? app::WideAspect() : 4.f/3);
    Lens lens{dir * -near_z, Vec{std::cos(h),0,-std::sin(h)} * width,
              Vec{-std::sin(h)*std::sin(p),std::cos(p),-std::cos(h)*std::sin(p)} * height,
              std::max(kGap, std::hypot(width, height))};
    Segment seg{ctx, base};
    // Retail measures the placed eye from this frame's target and feeds that
    // distance into the next tick's spring. A lagged pivot adds Hector's
    // displacement to the spring every tick, even in an empty room.
    Vec goal = target + dir * wanted;
    // Probe Hector's occupied column. Retail eases the look-at between two
    // heights as the boom shortens, so include its close target even while
    // the current target is lower. Y increases toward the floor.
    Vec feet{from.x, pose[1] - 2.f, from.z};
    Vec head{from.x, std::min(from.y, pose[1] + Get<float>(base, cam + kCloseTargetHeight)) - 2.f, from.z};
    // Native 00302500 also targets attachment slot zero on the player. Its
    // world position can sit above both play-camera target heights.
    uint32_t actor = Get<uint32_t>(base, cv::kPlayer);
    uint32_t at = (ctx.esp - 144) & ~15u;
    uint32_t bone = Call(ctx, base, CV_ORIGINAL(CV_PLAYER_ATTACHMENT), {actor, 0});
    if (Call(ctx, base, CV_ORIGINAL(CV_ATTACHMENT_POSITION), {actor, at, bone})) {
        Vec point = GetVec(base, at);
        if (Finite(point) && std::hypot(point.x - from.x, point.z - from.z) < kOffHector)
            head.y = std::min(head.y, point.y - 2.f);
    }
    if (snap) b.ramp_normal = {};
    Vec correction;
    bool ramp = false, floor_hit = false;
    if (PlayerFloor(seg, feet, head, near_z, correction, ramp)) {
        // Project the correction onto the upright cast to recover the surface height.
        Vec plane = correction * (1.f / correction.y);
        float scale = Length(plane);
        float face_y = head.y + (Length(correction) - 2.f) * scale;
        float rise = pose[1] - face_y - 100.f;
        Vec above{from.x, from.y - rise, from.z}, top{from.x, face_y - 2.f * scale, from.z};
        if (rise > 0.f && above.y < top.y && !seg.Hit(top, above, correction) &&
            lens.Clear(seg, above, above)) {
            from = above;
            Vec point{from.x, face_y, from.z};
            floor_hit = ClearFloor(seg, from, goal, point, plane, lens, target, wanted, h, feet.y,
                                   ramp ? FloorContact::Ramp : FloorContact::Flat);
            if (ramp) {
                b.ramp_point = point;
                b.ramp_normal = plane;
            }
        }
    }
    if (b.ramp_normal.y != 0.f) {
        // Hector can reach the landing a full boom length before the lens.
        // Only carry the last face while it is between Hector and the eye.
        Vec foot = from - b.ramp_point, eye = goal - b.ramp_point;
        if (std::hypot(foot.x, foot.z) > wanted) {
            b.ramp_normal = {};
        } else if (foot.x * eye.x + foot.z * eye.z < 0.f) {
            floor_hit |= ClearFloor(seg, from, goal, b.ramp_point, b.ramp_normal, lens, target, wanted, h, feet.y,
                                    FloorContact::PreviousRamp);
        }
    }
    // ClearFloor can pitch the lens down from the uphill eye to the target.
    dir = lens.near_center * (-1.f / near_z);
    Vec span = goal - from;
    float distance = Length(span);
    if (!std::isfinite(distance)) return false;
    Vec unit = distance > 0 ? span * (1.f/distance) : dir;
    float tested = distance;
    if (!snap && b.hold && tested > b.tested && tested - b.tested < 3.f)
        tested = b.tested;
    Vec eye = from + unit * tested;
    bool hit = !lens.Clear(seg, from, eye);
    // At the foot of stairs a fresh camera may have no previous ramp to
    // carry. If the lens actually hits floor, try lifting it at the current
    // radius. Test all wall and ceiling layers again before accepting it.
    if (hit && ramp && !b.ramp_normal.y && !floor_hit && !lens.Clear(seg, from, eye, kFloor)) {
        Lens lifted = lens;
        Vec trial = goal;
        LiftLens(seg, from, trial, lifted, target, wanted, h, feet.y, goal.y - lens.eye_radius, true);
        if (trial.y < goal.y && lifted.Clear(seg, from, trial)) {
            dir = lifted.near_center * (-1.f / near_z);
            eye = trial;
            tested = Length(eye - from);
            hit = false;
            b.hold = 0;
        }
    }
    if (hit) {
        // A low ceiling can admit the standing target but not the higher target
        // retail requests after a retraction. Keep the sight line on Hector:
        // try his torso when even a near-plane length won't fit at head height.
        float probe = std::min(near_z, tested);
        Vec torso{from.x, (pose[1] + from.y) * 0.5f, from.z};
        if (torso.y > from.y && !lens.Clear(seg, from, from + unit * probe) &&
            lens.Clear(seg, torso, torso + unit * probe)) {
            from = torso;
            eye = from + unit * tested;
            hit = !lens.Clear(seg, from, eye);
        }
    }
    if (hit) {
        float lo = 0, hi = tested;
        // Near a lintel the lens at the pivot may be obstructed even when a
        // short playable boom fits. Keep only candidates actually checked.
        lo = std::min(30.f, hi);
        if (!lens.Clear(seg, from, from + unit * lo)) {
            lo = 0;
            if (!lens.Clear(seg, from, from)) return false;
        }
        for (int i = 0; i < 9 && hi-lo > 1; ++i) {
            float mid = (lo+hi)*0.5f;
            if (lens.Clear(seg, from, from + unit*mid)) lo = mid;
            else hi = mid;
        }
        tested = lo;
        eye = from + unit * tested;
        b.hold = 4;
    } else if (!snap && b.hold) {
        tested = std::min(tested, b.tested);
        eye = from + unit * tested;
        if (tested < distance && !lens.Clear(seg, from, eye)) return false;
        if (tick) --b.hold;
    }
    static const bool lift = std::getenv("CV_BOOM_LIFT") && std::atoi(std::getenv("CV_BOOM_LIFT"));
    if (lift && tested < 500) {
        Vec raised = eye;
        raised.y -= 36.f * (1.f - tested/500.f);
        if (lens.Clear(seg, from, raised)) eye = raised;
    }
    float length = Length(eye - target);
    Vec look = eye - dir * std::max(length, kLookAhead);
    b.tested = tested;
    b.look = look;
    PutVec(base, cam + kPlaced, eye);
    PutVec(base, cam + kShown, eye);
    PutVec(base, cam + kViewEye, eye);
    PutVec(base, cam + kShownLook, look);
    PutVec(base, cam + kViewLook, look);
    PutVec(base, cam + kViewLook2, look);
    Put(base, cam + kLength, length);
    Put(base, cam + kCrammed, 0.0f);
    b.at = eye;
    b.placed = true;

    std::lock_guard lock(g_report_m);
    Report& r = g_report;

    r.hit = floor_hit || hit || tested + 1 < distance;
    r.tested = tested;

    r.wanted = wanted;
    r.length = Length(eye - target);
    r.mouse_ms = 1000 * b.mouse_elapsed;
    r.heading = h;
    r.pitch = p;
    r.want_heading = heading;
    r.want_pitch = rise_now;
    r.anchor = target;
    r.eye = eye;
    r.frames++;
    r.frame = d3d::Swaps();
    r.hits += floor_hit || hit;
    r.snaps += snap;
    r.casts += seg.casts;
    return true;
}

// "boom" of the game state (telemetry.cpp): on (the camera on the boom this frame), the boom's length the game wants
// and the camera's distance from Hector's point, whether a wall shortened it this frame, the angles shown and wanted
// (heading, pitch, radians: the game's +0x1E4 and +0x1E0), the anchor and the camera's position, and counts since the
// start: frames placed, those a wall shortened, those begun again (snaps), segment tests; "at", the frame it was last
// placed in
std::string BoomJson() {
    Report r;
    {
        std::lock_guard lock(g_report_m);
        r = g_report;
    }
    char b[1024];
    std::snprintf(b, sizeof(b),
                  "{\"locked\":%s,\"framing\":%.4f,\"tilt\":%.4f,\"on\":%s,\"hit\":%s,\"wanted\":%.1f,\"length\":%.1f,\"heading\":%.4f,\"pitch\":%.4f,"
                  "\"want_heading\":%.4f,\"want_pitch\":%.4f,\"anchor\":[%.1f,%.1f,%.1f],\"eye\":[%.1f,%.1f,%.1f],"
                  "\"frames\":%u,\"hits\":%u,\"snaps\":%u,\"casts\":%u,\"fade\":%s,\"at\":%u,\"tested\":%.1f,\"frame_casts\":%u,\"view\":%u,\"input_view\":%u,\"input_frame\":%u,\"placed_frame\":%u,\"query_us\":%.1f,\"mouse_ms\":%.2f}",
                  r.locked ? "true" : "false", r.framing, r.tilt,
                  r.on ? "true" : "false", r.hit ? "true" : "false", r.wanted, r.length, r.heading, r.pitch,
                  r.want_heading, r.want_pitch, r.anchor.x, r.anchor.y, r.anchor.z, r.eye.x, r.eye.y, r.eye.z,
                  r.frames, r.hits, r.snaps, r.casts, r.fade ? "true" : "false", r.frame, r.tested, r.frame_casts, r.view, r.input_view, r.input_frame, r.placed_frame, r.query_us, r.mouse_ms);
    return b;
}

// This dispatcher can return without building a view. In that case retire the
// previous owner before the next submissions, including on same-address reuse.
X86_FUNC(CV_HOOK(CV_CAMERA_DISPATCH)) {
    uint32_t before = g_view_id;
    d3d::State().view_tag = 0;
    CV_ORIGINAL(CV_CAMERA_DISPATCH)(ctx, base);
    if (before == g_view_id) {
        g_capture_tilt = false;
        g_boom.allowed = g_boom.placed = g_boom.updated = false;
        g_boom.hold = 0;
        std::lock_guard lock(g_report_m);
        g_report.on = g_report.fade = g_report.locked = false;
        g_report.tilt = g_report.framing = 0;
    }
}

// Each consumer runs once per active play update, even if the same camera
// address has been recycled for a new room.
X86_FUNC(CV_HOOK(CV_CAMERA_REQUEST)) {
    Boom& b = g_boom;
    uint32_t cam = ctx.eax && mem::IsCommitted(ctx.eax + 0x128)
                     ? Get<uint32_t>(base, ctx.eax + 0x128) : 0;
    int room = RoomId();
    b.smoothing = std::min(g_mouse_smoothing, 100u);
    b.allowed = g_new_camera && InPlay(base, cam) && room >= 0 &&
                !(Get<uint8_t>(base, cam + 0x1c0) & 3) && !Get<uint32_t>(base, cam + 0x1cc);
    if (!b.allowed || room != b.room || cam != b.cam) {
        b.placed = false;
        b.hold = 0;
    }
    b.cam = cam;
    b.room = room;
    b.updated = false;
    b.skipped = false;
    CV_ORIGINAL(CV_CAMERA_REQUEST)(ctx, base);
}

void ResetBoomCamera() {
    g_boom = {};
    g_capture_tilt = false;
    g_tilt_stick = 0;
    g_tilt_mouse = 0;
    g_tilt = {};
    g_view_id = g_input_view = 0;
    g_mouse_input_frame = 0;
    std::lock_guard lock(g_report_m);
    g_report = {};
}

bool BoomOwnsMouse() { return g_boom.allowed && g_boom.placed; }

X86_FUNC(CV_HOOK(CV_CAMERA_MOVE)) {
    Boom& b = g_boom;
    uint32_t cam = Get<uint32_t>(base, ctx.esp + 4);
    b.frame_casts = 0;
    b.query_us = 0;
    b.skipped = b.allowed && cam == b.cam && InPlay(base, cam) && RoomId() == b.room &&
                Place(ctx, base, cam, true);
    if (!b.skipped) {
        b.placed = false;
        CV_ORIGINAL(CV_CAMERA_MOVE)(ctx, base);
        return;
    }
    PutVec(base, Get<uint32_t>(base, ctx.esp + 8), b.at);
    ctx.eax = 0;
    ctx.esp += 4;
}

X86_FUNC(CV_HOOK(CV_CAMERA_SIGHT)) {
    Boom& b = g_boom;
    if (!b.skipped || ctx.esi != b.cam) {
        CV_ORIGINAL(CV_CAMERA_SIGHT)(ctx, base);
        return;
    }
    b.skipped = false;
    b.updated = true;
    PutVec(base, Get<uint32_t>(base, ctx.esp + 4), b.at);
    ctx.eax = 0;
    ctx.esp += 4;
}

void BoomCameraFrame(X86Context& ctx, uint8_t* base, bool warping) {
    Boom& b = g_boom;
    uint64_t tag = uint64_t(++g_view_id) << 3;
    bool ready = b.updated;
    b.updated = false;
    if (warping || !ready || !b.placed || Get<uint32_t>(base, ctx.esp + 4) != b.cam ||
        RoomId() != b.room || !InPlay(base, b.cam)) {
        b.allowed = b.placed = false;
        b.hold = 0;
        b.mouse_turn = b.mouse_rise = 0;
        d3d::State().view_tag = tag;
        std::lock_guard lock(g_report_m);
        g_report.on = g_report.fade = g_report.hit = false;
        g_report.frame_casts = 0;
        g_report.tested = g_report.wanted = g_report.length = 0;
        return;
    }
    if (b.mouse_turn || b.mouse_rise) Place(ctx, base, b.cam, false);
    for (auto offset : {kPlaced,kShown,kViewEye}) PutVec(base, b.cam + offset, b.at);
    for (auto offset : {kShownLook,kViewLook,kViewLook2}) PutVec(base, b.cam + offset, b.look);
    d3d::State().view_tag = tag | uint64_t(g_test_boom_fade.load()) |
                           (g_input_view == g_view_id ? 2u : 0u) | (g_test_weapon_fade.load() ? 4u : 0u);
    std::lock_guard lock(g_report_m);
    g_report.on = true;
    g_report.frame_casts = b.frame_casts;
    g_report.query_us = b.query_us;
    g_report.fade = (d3d::State().view_tag & 1) != 0;
    g_report.view = g_view_id;
    g_report.input_view = g_input_view;
    if (g_input_view == g_view_id) {
        g_report.input_frame = g_mouse_input_frame.load();
        g_report.placed_frame = d3d::Swaps();
    }
}

bool CaptureLockTilt() { return g_capture_tilt.load(); }
void LockMousePitch(float rise) { g_tilt_mouse.fetch_add(rise); }
void LockStickPitch(int16_t vertical) { g_tilt_stick = vertical; }

namespace {
float ReadTilt(bool enabled, uint32_t target, int room) {
    const float mouse = g_tilt_mouse.exchange(0);
    const bool active = enabled && g_lock_tilt && target && room >= 0;
    const bool fresh = !g_capture_tilt.exchange(active) || g_tilt.room != room || g_tilt.target != target;
    if (!active || fresh) {
        g_tilt = {0, room, target};
        return 0;
    }
    float stick = g_tilt_stick.load() / 32768.f;
    float speed = std::copysign(std::max(0.f, std::abs(stick) - .18f) / .82f, stick);
    // Same signs as the play camera. A full stick moves 75 degrees per second.
    g_tilt.angle = std::clamp(g_tilt.angle + mouse - speed * (75.f * kPi / 180.f) * kFrame,
                              -20.f * kPi / 180.f, 25.f * kPi / 180.f);
    return g_tilt.angle;
}

// The lock camera has its own controller. A blend can also draw from a different
// object than the current controller. Only touch the common view's eye and look.
struct Framing {
    Vec eye, look;
    float shift = 0, tilt = 0;
    bool locked = false;
};

bool FrameView(X86Context& ctx, uint8_t* base, uint32_t view, Framing& out) {
    if (!view || !mem::IsCommitted(view) || !mem::IsCommitted(view + 0x15c) ||
        !mem::IsCommitted(cv::kCameraView) || !mem::IsCommitted(cv::kCameraDescriptor) ||
        view != Get<uint32_t>(base, cv::kCameraView) || Story(base) || PauseMenuUp() ||
        ModalUp() || MenuOpen() || Get<int32_t>(base, cv::kAttributes + 24) <= 0) return false;
    const uint32_t desc = Get<uint32_t>(base, cv::kCameraDescriptor);
    if (!desc || !mem::IsCommitted(desc + kCallback)) return false;
    const uint32_t callback = Get<uint32_t>(base, desc + kCallback);
    const bool dedicated = callback == cv::kLockCallback;
    if (!dedicated && callback != cv::kPlayCallback) return false;
    if (!dedicated && (!mem::IsCommitted(desc + kCloseTargetHeight) ||
        Get<float>(base, desc + kCloseTargetHeight) == kShoulderRideHeight)) return false;
    const uint32_t target = CameraLockTarget();
    if (!target && (dedicated || !g_camera_framing)) return false;

    float player[3], yaw;
    double game, fov;
    if (!PlayerPose(player, yaw) || !ViewFov(game, fov)) return false;
    Vec eye = GetVec(base, view + kViewEye), look = GetVec(base, view + kViewLook);
    Vec back = eye - look;
    float distance = Length(back), flat = std::hypot(back.x, back.z);
    if (!Finite(back) || !std::isfinite(distance) || distance < 1.f || flat < 1.f) return false;
    float half = float(std::tan(fov * kPi / 360));
    float heading = std::atan2(back.x, back.z);
    float pitch = std::atan2(back.y, flat);
    float tilt = ReadTilt(g_new_camera, target, RoomId());
    float shift = std::atan(2.f * half * (.01f * std::min(g_camera_framing, 20u)));
    out.locked = g_new_camera && target;
    out.shift = shift;
    out.tilt = tilt;
    auto direction = [heading](float p) {
        return Vec{std::sin(heading) * std::cos(p), std::sin(p), std::cos(heading) * std::cos(p)};
    };
    // Orbit about Hector's depth until the camera approaches the floor. Keep
    // looking up from there. Pushing the orbit into the floor would collapse
    // a long arm in just a few frames and fill the screen with Hector.
    Vec pivot{player[0], player[1] - 280.f, player[2]};
    Vec original = back * (1.f / distance);
    float radius = Dot(eye - pivot, original);
    if (tilt && radius > 0) {
        float clearance = std::max(0.f, player[1] - eye.y - 100.f);
        float limit = std::asin(std::clamp(original.y + clearance / radius, -1.f, 1.f));
        float orbit = std::clamp(pitch + tilt, -1.5f, std::max(limit, pitch));
        eye = eye + (direction(orbit) - original) * radius;
    }
    const float drawn = std::clamp(pitch + tilt + shift, -1.5f, 1.5f);
    Vec axis = direction(drawn);

    // A close enemy can keep the normal play camera, which has already
    // checked its own pose. Test again if the tilt has moved the eye.
    if (out.locked && (dedicated || tilt || !g_boom.placed)) {
        if (!StackReady(ctx, base)) return false;
        float near_z = float(Get<int32_t>(base, cv::kFarZ - 4));
        if (!(near_z > 0)) return false;
        float height = near_z * half;
        float width = height * (app::Widescreen() ? app::WideAspect() : 4.f/3);
        Lens lens{axis * -near_z, Vec{std::cos(heading),0,-std::sin(heading)} * width,
                  Vec{-std::sin(heading)*axis.y,std::cos(drawn),-std::cos(heading)*axis.y} * height,
                  std::max(kGap, std::hypot(width, height))};
        g_boom.frame_casts = 0;
        g_boom.query_us = 0;
        Vec delta = eye - pivot;
        float wanted = Length(delta);
        bool hit = false;
        {
            Segment seg{ctx, base};
            if (!lens.Clear(seg, pivot, eye)) {
                // Shorten the arm without swinging the camera parallel to the
                // wall. Check the final eye and the entire near plane together.
                if (!lens.Clear(seg, pivot, pivot)) return false;
                float lo = 0, hi = 1;
                for (int i = 0; i < 10; ++i) {
                    float mid = (lo + hi) * .5f;
                    if (lens.Clear(seg, pivot, pivot + delta * mid)) lo = mid;
                    else hi = mid;
                }
                eye = pivot + delta * lo;
                hit = true;
            }
        }
        d3d::State().view_tag |= uint64_t(g_test_boom_fade.load()) | (g_test_weapon_fade.load() ? 4u : 0u);
        std::lock_guard lock(g_report_m);
        auto& r = g_report;
        r.on = true;
        r.fade = (d3d::State().view_tag & 1) != 0;
        r.hit = hit;
        r.eye = eye;
        r.anchor = pivot;
        r.length = r.tested = Length(eye - pivot);
        r.wanted = wanted;
        r.heading = r.want_heading = heading;
        r.pitch = r.want_pitch = drawn;
        r.view = g_view_id;
        r.frame = d3d::Swaps();
        r.frame_casts = g_boom.frame_casts;
        r.query_us = g_boom.query_us;
        r.casts += r.frame_casts;
        r.frames++;
        r.hits += hit;
    }
    out.eye = eye;
    out.look = tilt || shift ? eye - axis * distance : look + (eye - GetVec(base, view + kViewEye));
    return true;
}
}  // namespace

void BuildCameraView(X86Context& ctx, uint8_t* base, bool warping) {
    BoomCameraFrame(ctx, base, warping);
    uint32_t view = Get<uint32_t>(base, ctx.esp + 4);
    Framing frame{};
    if (warping || (!g_new_camera && !g_camera_framing) || !FrameView(ctx, base, view, frame)) {
        ReadTilt(false, 0, -1);
        frame = {};
    }
    {
        std::lock_guard lock(g_report_m);
        g_report.locked = frame.locked;
        g_report.framing = frame.shift;
        g_report.tilt = frame.tilt;
    }
    if (!frame.locked && !frame.shift) {
        CV_ORIGINAL(CV_CAMERA_UPDATE)(ctx, base);
        return;
    }
    // Only the rendered matrices change. Restore the native pose before it
    // feeds the next frame's tracking, camera blend or gameplay calculations.
    Vec eye = GetVec(base, view + kViewEye), look = GetVec(base, view + kViewLook);
    PutVec(base, view + kViewEye, frame.eye);
    PutVec(base, view + kViewLook, frame.look);
    CV_ORIGINAL(CV_CAMERA_UPDATE)(ctx, base);
    PutVec(base, view + kViewEye, eye);
    PutVec(base, view + kViewLook, look);
}

// Optional per-view record for cvtest. Read the completed retail world-to-view
// matrix. Its columns are the lens axes and its translation is -eye in that basis.
void TraceCameraView(uint32_t cam, const uint8_t* base) {
    static FILE* out = std::getenv("CV_BOOM_TRACE") ? std::fopen("boom-views.txt", "w") : nullptr;
    if (!out || !cam || !mem::IsCommitted(cam + 0xcc)) return;
    Vec x = GetVec(base, cam + 0x90), y = GetVec(base, cam + 0xa0), z = GetVec(base, cam + 0xb0);
    Vec t = GetVec(base, cam + 0xc0);
    Vec eye{-Dot(x,t), -Dot(y,t), -Dot(z,t)};
    Vec forward{x.z,y.z,z.z};
    Vec look = eye + forward * 1000.f;
    double game = 0, fov = 0;
    ViewFov(game, fov);
    std::fprintf(out, "%u %d %d %a %a %a %a %a %a %d %a %a %a %a %a %a\n", g_view_id, RoomId(),
                 int(g_boom.placed), eye.x, eye.y, eye.z, look.x, look.y, look.z,
                 Get<int32_t>(base, cv::kFarZ - 4), fov, app::Widescreen() ? app::WideAspect() : 4.f/3,
                 x.x, z.x, x.y, z.y);
    std::fflush(out);
}
