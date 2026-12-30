// Warps for tests: Hector sent to a map and room the way doors and teleporters send him (0x75875, 0x142FC4,
// 0x892DD), so a test can start anywhere. RequestWarp (keyboard.cpp: a live entry "warp=<map>.<room>[.<entry>]")
// leaves the destination; the camera update, which runs every frame on the game's thread, sends it once the game
// takes room changes:
//   sub_002F6AB0(6)                  1 when no scene change is locked or waiting ([0xB23528], [0xB2352C])
//   sub_002F6950(map, room, entry)   the destination, kept at 0xB234F8 until the change copies it to 0xB234F4
//   sub_002F62E0(0x100000A4, 8)      the flag doors set before a change (teleporters set it to 1)
//   sub_002F6AD0(6)                  the room change
// (the USA release's addresses; common/release.h has each release's)
#include <atomic>
#include <cstring>
#include <initializer_list>

#include "common/release.h"
#include "common/new_game_plus.h"
#include "common/player_options.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "kernel/memory.h"

X86_EXTERN_FUNC(CV_ORIGINAL(CV_SCENE_FREE));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_SET_ROOM));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_SET_FLAG));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CHANGE_ROOM));

void ViewFrame(uint8_t* base);  // view.cpp: the field of view, draw distance and fog settings
bool GameplayHudVisible();
X86_EXTERN_FUNC(CV_ORIGINAL(CV_ADD_LIVE));
void SprintFrame(uint8_t* base);  // hooks.cpp: Hector's motions at their own pace when he is not sprinting
void MouseCameraFrame();          // keyboard.cpp: the mouse's turn of the play camera
void TraceCameraView(uint32_t cam, const uint8_t* base);
void BuildCameraView(X86Context& ctx, uint8_t* base, bool warping);  // camera.cpp

namespace {

std::atomic<uint32_t> g_warp{0};  // bit 31 set: map in bits 16-23, room 8-15, entry 0-7

constexpr uint32_t kRoomChange = 6;
constexpr uint32_t kFlagBeforeChange = 0x100000A4;

// a cdecl game function, its arguments and a return address put below the caller's stack; its eax
uint32_t Call(X86Context& ctx, uint8_t* base, void (*f)(X86Context&, uint8_t*), std::initializer_list<uint32_t> args) {
    X86Context call = ctx;
    call.esp = ctx.esp - 256;
    uint32_t at = call.esp, zero = 0;
    std::memcpy(base + at, &zero, 4);
    for (uint32_t a : args) std::memcpy(base + (at += 4), &a, 4);
    f(call, base);
    return call.eax;
}

// Apply menu requests on the game's thread. Never queue a grant across a
// title, load or cutscene, and never revive a dead player or a downed Devil.
void PlayerOptions(X86Context& ctx, uint8_t* base) {
    using namespace player_options;
    if (!enabled) return;
    auto grant = pending.exchange(Grant::None);
    if (!GameplayHudVisible() || !ngplus::Get(base, cv::kAttributes + 24)) return;
    auto add = [&](unsigned id, unsigned stat, unsigned amount) {
        if (amount) Call(ctx, base, CV_ORIGINAL(CV_ADD_LIVE), {id, stat, amount});
    };
    if (grant == Grant::Gold)
        add(0, kGold, Room(ngplus::Get(base, cv::kGold), kMaxGold, kGoldGrant));
    if (grant == Grant::Health)
        add(0, 4, Room(ngplus::Get(base, cv::kAttributes + 16), kMaxHP, kHpGrant));

    gold.store(ngplus::Get(base, cv::kGold), std::memory_order_relaxed);
    maximum.store(ngplus::Get(base, cv::kAttributes + 20), std::memory_order_relaxed);
    auto fill = [&](unsigned id, unsigned record, unsigned stat) {
        auto current = ngplus::Get(base, record + 4 * stat);
        auto limit = ngplus::Get(base, record + 4 * (stat - 1));
        if (stat == kHealth && !current) return;
        if (current < limit) add(id, stat, limit - current);
    };
    if (health) fill(0, cv::kAttributes, kHealth);
    if (hearts) fill(0, cv::kAttributes, kHearts);
    if (devil) {
        auto id = ngplus::Get(base, cv::kGold - 4);
        auto count = ngplus::Get(base, cv::kGold + 4);
        if (!id || count > ngplus::kActors) return;
        for (unsigned i = 1; i < count; ++i) {
            auto record = cv::kAttributes + i * ngplus::kActorSize;
            if (ngplus::Get(base, record + 4) == id) {
                fill(id, record, kHealth);
                break;
            }
        }
    }
}

}  // namespace

void CancelWarp() { g_warp = 0; }

void RequestWarp(int map, int room, int entry) {
    g_warp = 0x80000000u | uint32_t(map & 0xFF) << 16 | uint32_t(room & 0xFF) << 8 | uint32_t(entry & 0xFF);
    LOGR("warp: asked for map %d room %d entry %d", map, room, entry);
}

// the camera update, each frame of play: a warp asked for goes here, the view settings changed since, the mouse's turn
// of the camera and the camera put on its boom. The original makes the view's matrices from the camera, which the room
// is drawn with next: what is set before it is in the next frame drawn
X86_FUNC(CV_HOOK(CV_CAMERA_UPDATE)) {
    ViewFrame(base);
    SprintFrame(base);
    PlayerOptions(ctx, base);
    MouseCameraFrame();
    uint32_t w = g_warp.load();
    if (w && ctx.esp >= 0x10000 && mem::IsCommitted(ctx.esp - 256) &&
        Call(ctx, base, CV_ORIGINAL(CV_SCENE_FREE), {kRoomChange})) {
        uint32_t map = w >> 16 & 0xFF, room = w >> 8 & 0xFF, entry = w & 0xFF;
        Call(ctx, base, CV_ORIGINAL(CV_SET_ROOM), {map, room, entry});
        Call(ctx, base, CV_ORIGINAL(CV_SET_FLAG), {kFlagBeforeChange, 8});
        Call(ctx, base, CV_ORIGINAL(CV_CHANGE_ROOM), {kRoomChange});
        g_warp = 0;
        LOGR("warp: sent to map %u room %u entry %u", map, room, entry);
    }
    uint32_t cam;
    std::memcpy(&cam, base + ctx.esp + 4, sizeof(cam));
    BuildCameraView(ctx, base, w != 0);
    TraceCameraView(cam, base);
}
