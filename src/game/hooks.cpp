// Hooks for default.xbe. A strong definition replaces the recompiled function at that address, for example:
//
// #include "xdk/hle.h"
//
// X86_EXTERN_FUNC(__imp__sub_00012345);
// X86_FUNC(sub_00012345) {
//     __imp__sub_00012345(ctx, base);  // the original
// }
//
// Each release has the function at its own address: CV_HOOK and CV_ORIGINAL name it by the one this executable was
// made from (common/release.h); the European executable compiles this file too (game_eu/hooks.cpp). The addresses in
// the comments are the USA release's.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "app/app.h"
#include "common/native_quit.h"
#include "common/player_options.h"
#include "common/new_game_plus.h"
#include "common/release.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "xdk/d3d8.h"

extern bool g_lament_save;  // menu.cpp
extern bool g_ps2_stick;    // menu.cpp
extern uint32_t g_evo_crystals;  // menu.cpp: a devil's crystal counts as 1 (the game's), 2, 4 or 8
bool SprintOn();            // keyboard.cpp
float SprintFactor();       // keyboard.cpp

namespace {


void Scale(uint8_t* base, uint32_t va, float k) {
    float v;
    std::memcpy(&v, base + va, 4);
    v *= k;
    std::memcpy(base + va, &v, 4);
}

}  // namespace

// A text by its ID (sub_003681B0: the string table's address for it): a translation's in its place (translation.cpp)
uint32_t TranslatedText(uint8_t* base, uint32_t id, uint32_t original);
uint32_t DevilChartCondition(const X86Context& ctx, uint8_t* base, uint32_t id);

X86_EXTERN_FUNC(CV_ORIGINAL(CV_TEXT));
X86_FUNC(CV_HOOK(CV_TEXT)) {
    uint32_t id;
    std::memcpy(&id, base + ctx.esp + 4, 4);
    if (id == 2865) {
        id = DevilChartCondition(ctx, base, id);
        if (id != 2865) std::memcpy(base + ctx.esp + 4, &id, 4);
    }
    CV_ORIGINAL(CV_TEXT)(ctx, base);
    ctx.eax = TranslatedText(base, id, ctx.eax);
}

// The movie decoder measures elapsed time in 60 Hz fields. Change only the count
// returned to that caller. The device, its interrupts and the field type stay untouched.
uint32_t MovieField(uint32_t field);
X86_EXTERN_FUNC(CV_ORIGINAL(CV_DISPLAY_FIELD));
X86_FUNC(CV_HOOK(CV_DISPLAY_FIELD)) {
    uint32_t caller, status;
    std::memcpy(&caller, base + ctx.esp, 4);
    std::memcpy(&status, base + ctx.esp + 4, 4);
    CV_ORIGINAL(CV_DISPLAY_FIELD)(ctx, base);
    if (caller != CV_PICK(0x003FF99D, 0x00401E9D)) return;
    uint32_t field;
    std::memcpy(&field, base + status + 4, 4);
    field = MovieField(field);
    std::memcpy(base + status + 4, &field, 4);
}

// The camera's matrices, made again when the camera changed (a PS2 style libvu0 camera: sceVu0ViewScreenMatrix and
// clip matrices). Widescreen draws more at the sides (widescreen.cpp), so the clip data objects are culled against
// is made wider by the same 4:3 to 16:9 (or 16:10); the matrices the scene is drawn with are left alone.
void ViewMake(const X86Context& ctx, uint8_t* base);  // game/view.cpp: the field of view kept out of menus, CV_VIEW_TRACE

X86_EXTERN_FUNC(CV_ORIGINAL(CV_CAMERA_MATRICES));
X86_FUNC(CV_HOOK(CV_CAMERA_MATRICES)) {
    ViewMake(ctx, base);
    CV_ORIGINAL(CV_CAMERA_MATRICES)(ctx, base);
    if (!app::Widescreen()) return;
    const float kWiden = (4.0f / 3.0f) / app::WideAspect();
    Scale(base, cv::kClipScreenX, kWiden);
    Scale(base, cv::kViewClipX, kWiden);
    Scale(base, cv::kViewClipXv, kWiden);
    Scale(base, cv::kProjectionXv, kWiden);
}

// The sticks as the PS2 game read them. The Xbox release reads XInput through a pad class of its own (XInputGetState
// in sub_00391EA0, each state into the class in sub_00391990), which puts every thumbstick axis through this filter
// by itself: under 11000 of 32767, a third of its throw, the axis is made 0. The game's own code then makes each stick
// a direction and a distance (sub_00041D60: atan2 of the two axes scaled to the PS2's 128, and the distance with a
// dead zone of its own, (d - 16) / 79 held to 0..1), as the PS2 game did with its 8 bit sticks. Filtered by axis
// first, a stick within 20 degrees of up, down, left or right at full tilt (42 at half tilt) loses its other axis, so
// Hector walks only straight along those, and a walk starts at a third of his speed. With ps2_stick on, every axis
// goes through and the game's own round dead zone is the one that counts, as on the PS2.
X86_EXTERN_FUNC(CV_ORIGINAL(CV_STICK_AXIS));
X86_FUNC(CV_HOOK(CV_STICK_AXIS)) {
    uint16_t axis;
    std::memcpy(&axis, base + ctx.esp + 4, 2);  // (int16 axis), ret 4: read before the original pops it
    CV_ORIGINAL(CV_STICK_AXIS)(ctx, base);
    if (g_ps2_stick) ctx.eax = (ctx.eax & 0xFFFF0000u) | axis;
}

// The PS2's two motors. A PS2 controller has a small motor, on or off (actuator 0, given 0 or 1), and a large one of 256
// speeds (actuator 1), and this is the game's call that sets one of them (port, actuator, value, frames). Its
// vibrations ask for both every frame while they last (sub_003294A0: the large one's speed, then the small one's 1,
// each for a frame). The Xbox release made both of the controller's motors the one value / 255 here, then set them
// (sub_00391DF0: port, left, right, frames, a motor below 0 left as it is), so the small motor's 1 that follows the
// large one's speed leaves 1 / 255 on both, too weak to feel. On the console the large motor's speed went out first
// and the small one's waited behind it (XInputSetState answers ERROR_IO_PENDING, and the pad class skips a port with a
// request in flight, sub_003914A0); here a request is done at once and the last one stays. Each actuator sets its own
// motor here, as on the PS2: the large one the left, heavy motor at its speed, the small one the right at full.
X86_EXTERN_FUNC(CV_ORIGINAL(CV_PS2_MOTOR));
X86_FUNC(CV_HOOK(CV_PS2_MOTOR)) {
    int32_t actuator, value;
    std::memcpy(&actuator, base + ctx.esp + 8, 4);
    std::memcpy(&value, base + ctx.esp + 12, 4);
    if (actuator != 0 && actuator != 1) {
        CV_ORIGINAL(CV_PS2_MOTOR)(ctx, base);
        return;
    }
    float speed = actuator == 1 ? std::clamp(value, 0, 255) / 255.0f : value > 0 ? 1.0f : 0.0f, kept = -1.0f;
    float left = actuator == 1 ? speed : kept, right = actuator == 0 ? speed : kept;
    std::memcpy(base + ctx.esp + 8, &left, 4);  // the arguments made over, as the original makes them
    std::memcpy(base + ctx.esp + 12, &right, 4);
    x86_icall(ctx, base, cv::kPadRumble);  // and its jump there
}

// Hector's motions keep step with his sprint. His handle's object has his motion controller at +0x104, whose three
// slots (0x4C each from its +0x28; his own when their +0x0C is his object's +0x80) play the motions he blends between:
// +0x2C a motion's clock in 1/256 of its frames, +0x30 how far it goes a frame (256, the motion's own pace). While he
// sprint-walks, the slot playing (its clock moved since his last walking frame) goes at the sprint's pace; it is put
// back at once when he walks without sprinting, and by SprintFrame on a frame he does not walk at all, so no other
// motion of his (an attack, the dodge) plays faster
namespace {

struct SprintPace {
    uint32_t at = 0, was = 0, set = 0;  // a slot's pace changed: where, its value before, the one set
};
SprintPace g_paces[3];
uint32_t g_clocks[3] = {};
bool g_walked = false;  // Hector walked (a walk handler ran for him) since the last SprintFrame

void PaceBack(uint8_t* base, SprintPace& p) {
    if (!p.at) return;
    uint32_t now;
    std::memcpy(&now, base + p.at, 4);
    if (now == p.set) std::memcpy(base + p.at, &p.was, 4);  // else the game has set it since
    p = {};
}

void SprintMotions(uint8_t* base, uint32_t handle, bool sprint) {
    g_walked = true;
    uint32_t ctrl;
    std::memcpy(&ctrl, base + handle + 0x104, 4);
    for (int i = 0; i < 3; i++) {
        SprintPace& p = g_paces[i];
        uint32_t slot = ctrl + 0x28 + uint32_t(i) * 0x4C, owner = 0, clock = 0, pace = 0;
        if (ctrl) std::memcpy(&owner, base + slot + 0x0C, 4);
        if (!ctrl || owner != handle + 0x80 || !sprint) {
            PaceBack(base, p);
            if (ctrl && owner == handle + 0x80) std::memcpy(&g_clocks[i], base + slot + 0x2C, 4);
            continue;
        }
        std::memcpy(&clock, base + slot + 0x2C, 4);
        std::memcpy(&pace, base + slot + 0x30, 4);
        bool playing = clock != g_clocks[i];
        g_clocks[i] = clock;
        if (p.at && pace != p.set) p = {};  // the game set the slot's pace again (a motion started): taken as its own
        if (!playing) continue;
        uint32_t want = uint32_t(float(p.at ? p.was : pace) * SprintFactor() + 0.5f);
        if (p.at && p.set == want) continue;
        if (!p.at) p = {slot + 0x30, pace, 0};
        p.set = want;
        std::memcpy(base + p.at, &want, 4);
    }
}

}  // namespace

// once a frame (warp.cpp's camera update): Hector's motions at their own pace again on a frame he did not walk
void SprintFrame(uint8_t* base) {
    if (!g_walked)
        for (SprintPace& p : g_paces) PaceBack(base, p);
    g_walked = false;
}

// Hector's sprint (keyboard.cpp: sprint, L3 or Left Shift). His walk is one of the game's actor commands: its handler
// takes the command's data (its second argument), whose float at +0x14 is the speed, made a speed a frame through three
// constants (18.519 at full tilt), and sets it as the actor's (the record's +0x4C, sub_0032DD50) through the move that
// goes by the game's collision (sub_0032E770). Two handlers walk: by the stick, and on a course set. Called for
// Hector's handle (the actor's +0x2C, cv::kPlayer's) while he sprints, they take that speed times the sprint's, the
// data put back after, and his walk's motion goes at that pace too (SprintMotions). His guarded walk, the dodge, jumps
// and attacks have handlers and moves of their own, and every other actor's walk is its own: none of them changes, nor
// does the game's clock
struct SprintWalk {
    uint8_t* base;
    uint32_t at = 0;
    float was = 0;
    SprintWalk(const X86Context& ctx, uint8_t* b) : base(b) {
        uint32_t actor, data, handle, player;
        std::memcpy(&actor, base + ctx.esp + 4, 4);
        std::memcpy(&data, base + ctx.esp + 8, 4);
        std::memcpy(&player, base + cv::kPlayer, 4);
        if (!actor || !data || !player) return;
        std::memcpy(&handle, base + actor + 0x2C, 4);
        if (handle != player) return;
        bool sprint = SprintOn();
        SprintMotions(base, handle, sprint);
        if (!sprint) return;
        at = data + 0x14;
        std::memcpy(&was, base + at, 4);
        float faster = was * SprintFactor();
        std::memcpy(base + at, &faster, 4);
    }
    ~SprintWalk() {
        if (at) std::memcpy(base + at, &was, 4);
    }
};

X86_EXTERN_FUNC(CV_ORIGINAL(CV_WALK_STICK));
X86_FUNC(CV_HOOK(CV_WALK_STICK)) {
    SprintWalk sprint(ctx, base);
    CV_ORIGINAL(CV_WALK_STICK)(ctx, base);
}

X86_EXTERN_FUNC(CV_ORIGINAL(CV_WALK));
X86_FUNC(CV_HOOK(CV_WALK)) {
    SprintWalk sprint(ctx, base);
    CV_ORIGINAL(CV_WALK)(ctx, base);
}

// The Lament of Innocence bonus. The PS2 game looked on the memory card for a Lament of Innocence save (BASLUS-20733,
// its name still in the image, sub_0033D590) and, finding one, set flag 0x4002, which a game copies into its own flag
// 0x30008006 (sub_00321860). This is that flag's one reader: a room event (sub_001425E0) that puts a Moai at the far
// end of 5.0, left of the potion there. The Xbox has no PS2 memory card, so the setting answers for it.
X86_EXTERN_FUNC(CV_ORIGINAL(CV_LAMENT_FLAG));
X86_FUNC(CV_HOOK(CV_LAMENT_FLAG)) {
    CV_ORIGINAL(CV_LAMENT_FLAG)(ctx, base);
    if (g_lament_save) ctx.eax = 1;
}

// Evo Crystals (issue 18). The game adds to an attribute of Hector's or a devil's record here (sub_00151AF0: who, 0
// Hector and a devil its ID, which attribute, how much), whose case for a devil's five crystal counts, attributes 0x29
// to 0x2D (one for each kind of weapon a crystal comes from: its +0xA8 to +0xB8), holds them to 999 after the add, and
// its evolution is looked at after that (sub_00151A20). A crystal the summoned devil takes adds 1 to its kind's count;
// with evo_crystals at 2, 4 or 8 it adds that many, so an evolution that wants 70 or 100 of a kind comes sooner. What
// takes crystals away, and Hector's own attributes of those numbers, are left alone. g_evo_taken and g_evo_added count
// them for tests (telemetry.cpp). CV_TEST_EVO_ONE_PICKUP=1, a test's fixture: once a crystal has been taken, a later
// one adds 0 (the game's add and its evolution check still run, and change nothing), so a test sees exactly one pickup
// however many crystals lie about; g_evo_refused counts those. Only in a game a test drives (Testing, keyboard.cpp):
// a player's game started with it still set takes every crystal. Nothing changes without it.
std::atomic<uint32_t> g_evo_taken{0}, g_evo_added{0}, g_evo_refused{0};
bool Observed();                           // keyboard.cpp: a test drives this game, or its state is recorded
std::string TestSwitch(const char* name);  // keyboard.cpp: a test's switch, empty unless a test drives this game
extern std::atomic<uint32_t> g_observer_locks;  // telemetry.cpp: the observations' locks taken (tests)

namespace {
bool EvoOnePickup() {
    static const bool on = TestSwitch("CV_TEST_EVO_ONE_PICKUP") == "1";
    return on;
}
}  // namespace

X86_EXTERN_FUNC(CV_ORIGINAL(CV_ADD_ATTRIBUTE));
X86_FUNC(CV_HOOK(CV_ADD_ATTRIBUTE)) {
    uint32_t who, attribute;
    int32_t amount;
    std::memcpy(&who, base + ctx.esp + 4, 4);
    std::memcpy(&attribute, base + ctx.esp + 8, 4);
    std::memcpy(&amount, base + ctx.esp + 12, 4);
    if (who != 0 && attribute >= 0x29 && attribute <= 0x2D && amount > 0 && EvoOnePickup() &&
        g_evo_taken.load(std::memory_order_relaxed) >= 1) {
        uint32_t n = g_evo_refused.fetch_add(1, std::memory_order_relaxed) + 1;
        LOGR("evo: crystal %u refused (CV_TEST_EVO_ONE_PICKUP): devil %u, attribute 0x%X, %d, frame %u", n, who, attribute,
             amount, d3d::Swaps());
        amount = 0;
        std::memcpy(base + ctx.esp + 12, &amount, 4);
    } else if (who != 0 && attribute >= 0x29 && attribute <= 0x2D && amount > 0) {
        int32_t times = g_evo_crystals == 2 || g_evo_crystals == 4 || g_evo_crystals == 8 ? int32_t(g_evo_crystals) : 1;
        amount = std::min(amount * times, 999);
        std::memcpy(base + ctx.esp + 12, &amount, 4);
        g_evo_taken.fetch_add(1, std::memory_order_relaxed);
        g_evo_added.fetch_add(uint32_t(amount), std::memory_order_relaxed);
    }
    CV_ORIGINAL(CV_ADD_ATTRIBUTE)(ctx, base);
}

// Only substitute reads. The game still calculates and saves the real Luck
// after a level or equipment change. Drops also roll against base Luck, and
// the status screen draws base plus (total - base) as two separate numbers.
X86_EXTERN_FUNC(CV_ORIGINAL(CV_READ_LIVE));
X86_FUNC(CV_HOOK(CV_READ_LIVE)) {
    namespace opt = player_options;
    CV_ORIGINAL(CV_READ_LIVE)(ctx, base);
    // The cdecl return popped just the return address.
    const auto stat = ngplus::Get(base, ctx.esp + 4);
    if (stat != opt::kLuck && stat != opt::kBaseLuck) return;
    const auto back = ngplus::Get(base, ctx.esp - 4);
    if (!opt::PlayerLuck(ngplus::Get(base, ctx.esp), stat, back == cv::kDropLuck || back == cv::kStatusLuck))
        return;
    const auto actual = ctx.eax;
    if (opt::luck) ctx.eax = 999;
    static const bool trace = std::getenv("CV_REWARD_TRACE") != nullptr;
    if (trace && back == cv::kDropLuck) LOGR("rewards: drop Luck %u -> %u", actual, ctx.eax);
}

// The shop and item pickups both use the live adder. Only multiply the two
// pickup callers. Let the game update the wallet and restore the caller's args.
X86_EXTERN_FUNC(CV_ORIGINAL(CV_ADD_LIVE));
X86_FUNC(CV_HOOK(CV_ADD_LIVE)) {
    namespace opt = player_options;
    if (ngplus::Get(base, ctx.esp + 8) != opt::kGold || ngplus::Get(base, ctx.esp + 4) != 0) {
        CV_ORIGINAL(CV_ADD_LIVE)(ctx, base);
        return;
    }
    const auto back = ngplus::Get(base, ctx.esp);
    const bool pickup = back == cv::kGoldPickup || back == cv::kGoldTreasure;
    const auto at = ctx.esp + 12;
    const auto amount = int32_t(ngplus::Get(base, at));
    const auto change = opt::GoldChange(amount, ngplus::Get(base, cv::kGold), opt::gold_multiplier, pickup);
    if (change != amount) ngplus::Put(base, at, uint32_t(change));
    CV_ORIGINAL(CV_ADD_LIVE)(ctx, base);
    if (change != amount) ngplus::Put(base, at, uint32_t(amount));
    static const bool trace = std::getenv("CV_REWARD_TRACE") != nullptr;
    if (trace) LOGR("rewards: gold from 0x%X %d -> %d, balance %u", back, amount, change, ngplus::Get(base, cv::kGold));
}

// The inventory adder takes the actor ID in ebx, attribute in eax, inventory
// in edx and signed change on the stack. On the player it adds to base HP (4),
// then max HP (5), then current HP (6). Only the first two are limited to 999.
// Keep the game's own living-player check, current HP clamp and HUD update.
X86_EXTERN_FUNC(CV_ORIGINAL(CV_ADD_STAT));
X86_FUNC(CV_HOOK(CV_ADD_STAT)) {
    namespace opt = player_options;
    if (ctx.edx == cv::kInventory && (ctx.eax == 4 || ctx.eax == 5 || ctx.eax == 6 || ctx.eax == 32)) {
        int32_t delta;
        std::memcpy(&delta, base + ctx.esp + 4, 4);
        auto* player = base + cv::kAttributes;
        if (!ctx.ebx && (ctx.eax == 4 || ctx.eax == 5)) {
            uint32_t maximum = opt::AddHP(ngplus::Get(player, 20), delta);
            uint32_t permanent = opt::AddHP(ngplus::Get(player, 16), delta);
            if (maximum > 999 || (ctx.eax == 4 && permanent > 999)) {
                if (ctx.eax == 4) ngplus::Put(player, 16, permanent);
                ngplus::Put(player, 20, maximum);
                ctx.eax = opt::kHealth;
            }
        }
        if (delta < 0 && opt::Protected(ctx.ebx, ctx.eax, ngplus::Get(base, cv::kGold - 4),
                                       opt::health, opt::hearts, opt::devil)) {
            ngplus::Put(base, ctx.esp + 4, 0);
            auto at = ctx.esp + 4;
            CV_ORIGINAL(CV_ADD_STAT)(ctx, base);
            ngplus::Put(base, at, uint32_t(delta));
            return;
        }
    }
    CV_ORIGINAL(CV_ADD_STAT)(ctx, base);
}

// Level 1 Skeletons give no EXP (skeleton_no_exp, issue 40). An enemy's defeat (sub_0008F480) asks sub_000906D0 for
// its type's EXP: its row of the enemies' table (sub_000904D0: base EXP at +0x9C, level at +0x64) times the level's
// factor (the level table's +4) times 0.01, rounded. The level 1 Skeleton is type 7, level 1 (factor 1): base 35
// gives 0.85 and this release raises anything under 1 to 1; the European one has no such floor but base 100 (1.5),
// so both give 1. The first PS2 release (SLUS_211.68) has base 35 and no floor: 0. Hector gets that (sub_00336A60:
// his attribute 3) and so does the Devil out beside him (sub_00145290). With the
// setting on, the level 1 Skeleton's type gets 0 from it, read here each time, so the setting takes effect at once
// and nothing is written into the game's data or a save; its drops, Evo Crystals, the Devil's ability points and
// chart counters (sub_001452C0, by its level) and the bestiary's count are the defeat's own and stay as they are. The
// enemy list's page reads the same EXP (sub_00092240) and shows 0 for it then too. CV_EXP_TRACE=1 logs each defeat's
// and the whole table's figures once (tests).
bool g_skeleton_no_exp = false;  // menu.cpp, game_info.cpp

namespace {
constexpr uint32_t kLevel1Skeleton = 7;  // its enemy type in both releases; its row (118) is no other type's

uint32_t CallWith(const X86Context& ctx, uint8_t* base, void (*f)(X86Context&, uint8_t*), uint32_t argument) {
    X86Context call = ctx;
    call.esp -= 64;
    std::memcpy(base + call.esp + 4, &argument, 4);
    f(call, base);
    return call.eax;
}
}  // namespace

X86_EXTERN_FUNC(CV_ORIGINAL(CV_ENEMY_EXP));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_ENEMY_ROW));
X86_FUNC(CV_HOOK(CV_ENEMY_EXP)) {
    static const bool trace = std::getenv("CV_EXP_TRACE") != nullptr;
    uint32_t type = 0;
    std::memcpy(&type, base + ctx.esp + 4, 4);
    if (trace) {
        static std::once_flag once;
        std::call_once(once, [&] {
            uint32_t table = 0;
            int16_t count = 0;
            std::memcpy(&table, base + CV_PICK(0xAF75E4, 0xAFE9EC) + 8, 4);
            if (table) std::memcpy(&count, base + table + 0x0A, 2);
            for (uint32_t t = 0; table && t <= uint32_t(std::max<int16_t>(count, 0)); t++) {
                uint32_t row = CallWith(ctx, base, CV_ORIGINAL(CV_ENEMY_ROW), t);
                if (!row) continue;
                int16_t level = 0;
                int32_t exp_base = 0;
                std::memcpy(&level, base + row + 0x64, 2);
                std::memcpy(&exp_base, base + row + 0x9C, 4);
                LOGR("exp: table type %u row %u (0x%X) level %d base %d -> %u", t, base[table + 0x10 + t], row, level,
                     exp_base, CallWith(ctx, base, CV_ORIGINAL(CV_ENEMY_EXP), t));
            }
        });
    }
    CV_ORIGINAL(CV_ENEMY_EXP)(ctx, base);
    uint32_t game = ctx.eax;
    if (g_skeleton_no_exp && type == kLevel1Skeleton) ctx.eax = 0;
    uint32_t back = 0;
    std::memcpy(&back, base + ctx.esp - 4, 4);
    // Apply the multiplier to the defeat payout (player and active Devil).
    // The bestiary also asks for the base reward through this function.
    if (back == cv::kDefeatExp) {
        auto times = player_options::multiplier.load();
        if (times > 1) ctx.eax = player_options::Reward(ctx.eax, times);
    }
    if (trace) {
        LOGR("exp: type %u from 0x%X: %u%s", type, back, ctx.eax, ctx.eax != game && ctx.eax == 0 ? " (skeleton_no_exp)" : "");
    }
}

// The play time (the pause menu's Time, kept in the save): a u32 at the game block's +8 (sub_002F7180's), in 1/300 of a
// second. Its tick (sub_002F7250) runs at each frame the game plays: it added 300 over the game's frame rate (the float
// at 0x4476F8, 60: sub_00320B90 adds 5) and held the time to 99:59:59 (sub_00320B70 makes ((h * 60 + m) * 60 + s) *
// 300). So it counted frames: sped up (keyboard.cpp, the SDK's app::Speed) it ran two or four times as fast, and on a
// PC that draws fewer than 60 frames it ran slow. Here the tick adds the time passed since the one before, by the PC's
// clock, so the time is the time played at any speed and frame rate. A gap over a quarter of a second (the game held
// at a loading screen, behind other windows, its pause menu up: wherever it did not tick) counts as one frame, as the
// game counted it. The time goes up to 999:59:59 (3,599,999 seconds, 1,079,999,700 in its units: an int32 still),
// which the pause menu and the save screens draw with their three hour digits.
static std::chrono::steady_clock::time_point g_play_tick{};
static int64_t g_play_fraction = 0;
X86_FUNC(CV_HOOK(CV_PLAY_TIME)) {
    using Clock = std::chrono::steady_clock;
    constexpr int64_t kSecond = 1000000000, kFrame = kSecond / 60, kGap = kSecond / 4;
    constexpr uint32_t kMost = ((999u * 60 + 59) * 60 + 59) * 300;
    Clock::time_point now = Clock::now();
    int64_t ns = g_play_tick == Clock::time_point{} ? 0 : std::chrono::duration_cast<std::chrono::nanoseconds>(now - g_play_tick).count();
    g_play_tick = now;
    if (ns <= 0 || ns > kGap) ns = kFrame;
    g_play_fraction += ns * 300;
    uint32_t add = uint32_t(g_play_fraction / kSecond);
    g_play_fraction %= kSecond;
    uint32_t t = 0;
    std::memcpy(&t, base + cv::kGameInfo + 8, 4);
    if (t < kMost) t = std::min<uint32_t>(kMost, t + add);
    std::memcpy(base + cv::kGameInfo + 8, &t, 4);
    ctx.eax = kMost;  // as the original leaves them: the cap, and the time
    ctx.ecx = t;
    ctx.esp += 4;  // its ret: no arguments
}

// Both HUD initialization and animation store the true maximum before
// computing the frame width. Limit only that calculation to the game's
// upper reference (eax = 1000). Fill and digits still use the stored HP.
X86_EXTERN_FUNC(CV_ORIGINAL(CV_HUD_WIDTH));
X86_FUNC(CV_HOOK(CV_HUD_WIDTH)) {
    if (ctx.ecx > ctx.eax) {
        const auto caller = ngplus::Get(base, ctx.esp);
        if (caller == CV_PICK(0x30A3BA, 0x30BBEA) || caller == CV_PICK(0x309AD7, 0x30B2F7))
            ctx.ecx = ctx.eax;
    }
    CV_ORIGINAL(CV_HUD_WIDTH)(ctx, base);
}

// Four pause layouts draw current and maximum player HP. Keep the same
// 48-unit fields: a wider row would meet the cursor or the Equip panel
// at 4:3. The existing slash, font sheet, tint and shadows stay in place.
namespace {
struct HpRow { uint32_t current, maximum, slash; };
// Only the two rows with a pointing cursor need the slash and both
// numbers shifted eight units to the left.
constexpr HpRow hpRows[] = {
    {CV_PICK(0x30CE2A, 0x30E63A), CV_PICK(0x30CE5B, 0x30E66B), CV_PICK(0x30CE39, 0x30E649)},
    {CV_PICK(0x3107E9, 0x311FF9), CV_PICK(0x31080F, 0x31201F), CV_PICK(0x3109B9, 0x3121C9)},
    {CV_PICK(0x3120D6, 0x3138F6), CV_PICK(0x3120FB, 0x31391B), 0},
    {CV_PICK(0x3141C4, 0x315A54), CV_PICK(0x3141E9, 0x315A79), 0},
};
thread_local unsigned hpDigitsLeft = 0;
} // namespace

X86_EXTERN_FUNC(CV_ORIGINAL(CV_MENU_SPRITE));
X86_FUNC(CV_HOOK(CV_MENU_SPRITE)) {
    auto* args = base + ctx.esp;
    if (!hpDigitsLeft) {
        // Leave room for the pointing cursor on the unspread player page.
        const auto caller = ngplus::Get(args);
        if ((caller == hpRows[0].slash || caller == hpRows[1].slash) &&
            ngplus::Get(base, cv::kAttributes + 20) >= 1000)
            ngplus::Put(args, 8, ngplus::Get(args, 8) - 8);
        CV_ORIGINAL(CV_MENU_SPRITE)(ctx, base);
        return;
    }
    // The number routine emits units first, 16 apart. Use the sprite's
    // X scale (sub_00357BE0 via sub_003595C0), then restore it immediately.
    auto sprite = ngplus::Get(base, ngplus::Get(args, 4) + 0x128);
    float scale;
    std::memcpy(&scale, base + sprite + 8, 4);
    float narrow = scale * 0.75f;
    std::memcpy(base + sprite + 8, &narrow, 4);
    ngplus::Put(args, 8, ngplus::Get(args, 8) + 2 + 4 * (4 - hpDigitsLeft));
    --hpDigitsLeft;
    CV_ORIGINAL(CV_MENU_SPRITE)(ctx, base);
    std::memcpy(base + sprite + 8, &scale, 4);
    base[sprite + 0x59] |= 4;
}

// The play time's hours, drawn whole. The pause menu (sub_003103D0) and the save slots (sub_0033E750) unpack the time
// sub_002F70A0 packs as (hours << 16) | (minutes << 8) | seconds, the hours with a shift of 8 and the high byte of
// what is left (movzx bh): hours over 255 came out less 256 (999 as 231), though the pause menu draws three digits.
// Up to 99:59:59 that never showed; with the play time to 999:59:59 (above) the drawers get the hours whole, from the
// caller's ebx (the packed time shifted by 8), on the calls that draw them.
X86_EXTERN_FUNC(CV_ORIGINAL(CV_MENU_NUMBER));
X86_FUNC(CV_HOOK(CV_MENU_NUMBER)) {
    uint32_t back = 0;
    std::memcpy(&back, base + ctx.esp, 4);
    if (back == cv::kMenuHoursDrawn) {
        uint32_t hours = (ctx.ebx >> 8) & 0xFFFF;  // its first argument, the number
        std::memcpy(base + ctx.esp + 4, &hours, 4);
    }
    if (ngplus::Get(base, cv::kAttributes + 20) >= 1000) {
        for (const auto& row : hpRows) {
            if (back != row.current && back != row.maximum) continue;
            if (row.slash) ngplus::Put(base, ctx.esp + 8, ngplus::Get(base, ctx.esp + 8) - 8);
            ngplus::Put(base, ctx.esp + 20, 4);
            hpDigitsLeft = 4;
            break;
        }
    }
    CV_ORIGINAL(CV_MENU_NUMBER)(ctx, base);
    hpDigitsLeft = 0;
}

X86_EXTERN_FUNC(CV_ORIGINAL(CV_SAVE_NUMBER));
X86_FUNC(CV_HOOK(CV_SAVE_NUMBER)) {
    uint32_t back = 0;
    std::memcpy(&back, base + ctx.esp, 4);
    if (back == cv::kSaveHoursDrawn) ctx.eax = (ctx.ebx >> 8) & 0xFFFF;  // the number, in eax
    CV_ORIGINAL(CV_SAVE_NUMBER)(ctx, base);
}

// The name codes: a new game named @CRAZY plays Crazy mode, one named @TREVOR plays as Trevor. The game takes them
// only once it has been beaten: this looks the new game's name up in three {name, flag} pairs at 0x548D9C (none,
// @CRAZY with flag 0x30008004, @TREVOR with 0x30008003) and returns the index of the one it matches whose flag is set,
// else 0, which sub_003219A0 hands to sub_003215E0 to start the game in that mode. Here they work from the start. The
// flags are left alone, so the save records no beaten game.
X86_EXTERN_FUNC(CV_ORIGINAL(CV_NAME_CODE));
X86_FUNC(CV_HOOK(CV_NAME_CODE)) {
    uint32_t name;
    std::memcpy(&name, base + ctx.esp + 4, 4);
    CV_ORIGINAL(CV_NAME_CODE)(ctx, base);
    if (ctx.eax || !name) return;
    for (uint32_t i = 1; i < 3; i++) {
        uint32_t code;
        std::memcpy(&code, base + cv::kNameCodes + i * 8, 4);
        if (code && !std::strcmp(reinterpret_cast<const char*>(base + code), reinterpret_cast<const char*>(base + name))) {
            ctx.eax = i;
            return;
        }
    }
}

// The Dullahan's sword glow, for tests (tools/cvtest: dullahan). The glow is an effect of its own, which the fight's
// state machine (the actor type sub_000D09F0 makes, whose motion handler sub_000912C0 follows two of its bones) asks for
// at 0x2205FE, 0x2209B5 and 0x220A88, all through sub_00220510: the effect made (sub_00276140), its update set
// (sub_0021F5B0, which ends it once the state that asked passes 2) and its draw callback (sub_0021F610, rings of 8 and
// 16 pieces), which the draw list calls each frame the effect lives. The callers take nothing back from it. That
// callback is the one the European release's analysis missed through 1.10.0 (EU 0x21FE40, config/game_eu.toml): its
// first call trapped, the game closed. Here an effect made in the Dullahan's room (9.14) counts as one glow when its
// draw callback has run to its end for the first time (its guest code ran through; whether it drew is not seen here):
// the state's boss.glows (telemetry.cpp), boss.last_glow_frame
// the frame of the latest (d3d::Swaps), boss.glow_effects the effects made there. An attack asks for one from the
// motion handler's call (0x2205FE: the sword lights up) and some 60 frames later for one every other frame from
// 0x220A88 for about three seconds (seen in play, 2026-11-20): boss.glow_attacks counts the first kind drawn, one an
// attack. CV_TEST_SKIP_DULLAHAN_GLOW=1, a
// test's red control: in that room the draw callback returns at once, so the effect is made and lives its time and the
// fight goes on, but nothing of it is drawn and no glow counts (boss.glow_skipped those effects). Both hooks observe
// only where the state is read (Observed, keyboard.cpp) and the switch acts only in a game a test drives (Testing): in
// a player's game each goes straight to the game's own function, nothing read, locked, counted or logged.
std::atomic<uint32_t> g_glows{0}, g_last_glow_frame{0}, g_glow_effects{0}, g_glow_skipped{0}, g_glow_attacks{0};

namespace {

bool SkipGlow() {
    static const bool on = TestSwitch("CV_TEST_SKIP_DULLAHAN_GLOW") == "1";
    return on;
}
std::mutex g_glow_m;
struct NewGlow {
    uint32_t effect = 0;  // made and not yet drawn, by address
    bool start = false;   // asked for at an attack's start
};
// those made and not drawn yet, oldest first (an attack asks for one every other frame, each drawn in the frame after:
// a few at a time), kept to kGlowsWaiting: past that (effects made and never drawn, their room left first) the oldest
// gives its place
std::vector<NewGlow> g_glow_new;
constexpr size_t kGlowsWaiting = 256;
constexpr uint32_t kGlowStart = CV_PICK(0x2205FE, 0x220E2E);  // the motion handler's call (sub_002205E0's)

bool GlowRoom(const uint8_t* base) { return base[cv::kMapRoom] == 9 && base[cv::kMapRoom + 1] == 14; }

// the effect's entry taken out when it is waiting (under g_glow_m): whether it was, and asked at an attack's start
bool TakeGlow(uint32_t effect, bool& start) {
    auto it = std::find_if(g_glow_new.begin(), g_glow_new.end(), [&](const NewGlow& e) { return e.effect == effect; });
    if (it == g_glow_new.end()) return false;
    start = it->start;
    g_glow_new.erase(it);
    return true;
}

}  // namespace

X86_EXTERN_FUNC(CV_ORIGINAL(CV_GLOW_SPAWN));
X86_FUNC(CV_HOOK(CV_GLOW_SPAWN)) {
    if (!Observed()) {  // a player's game: the game's own, nothing else
        CV_ORIGINAL(CV_GLOW_SPAWN)(ctx, base);
        return;
    }
    uint32_t back = 0;
    std::memcpy(&back, base + ctx.esp, 4);
    CV_ORIGINAL(CV_GLOW_SPAWN)(ctx, base);
    if (!ctx.eax) return;
    if (!GlowRoom(base)) {  // never seen: the log says where
        LOGR("dullahan glow effect outside 9.14: %08X, asked at %08X, room %d.%d", ctx.eax, back - 5,
             int(int8_t(base[cv::kMapRoom])), int(int8_t(base[cv::kMapRoom + 1])));
        return;
    }
    std::lock_guard lock(g_glow_m);
    g_observer_locks.fetch_add(1, std::memory_order_relaxed);
    if (g_glow_new.size() >= kGlowsWaiting) g_glow_new.erase(g_glow_new.begin());
    g_glow_new.push_back({ctx.eax, back - 5 == kGlowStart});
    uint32_t n = g_glow_effects.fetch_add(1, std::memory_order_relaxed) + 1;
    LOGR("dullahan glow effect %u: %08X, asked at %08X, frame %u", n, ctx.eax, back - 5, d3d::Swaps());
}

X86_EXTERN_FUNC(CV_ORIGINAL(CV_GLOW_DRAW));
X86_FUNC(CV_HOOK(CV_GLOW_DRAW)) {
    if (!Observed()) {  // a player's game: the game's own, nothing else
        CV_ORIGINAL(CV_GLOW_DRAW)(ctx, base);
        return;
    }
    uint32_t effect = 0, back = 0;
    std::memcpy(&back, base + ctx.esp, 4);
    std::memcpy(&effect, base + ctx.esp + 4, 4);
    bool room = GlowRoom(base), start = false;
    if (room && SkipGlow()) {
        ctx.esp += 4;  // its ret: the caller takes its argument back
        std::lock_guard lock(g_glow_m);
        g_observer_locks.fetch_add(1, std::memory_order_relaxed);
        if (TakeGlow(effect, start)) {
            uint32_t n = g_glow_skipped.fetch_add(1, std::memory_order_relaxed) + 1;
            LOGR("dullahan glow skipped %u: %08X (CV_TEST_SKIP_DULLAHAN_GLOW), frame %u", n, effect, d3d::Swaps());
        }
        return;
    }
    CV_ORIGINAL(CV_GLOW_DRAW)(ctx, base);
    if (!room) return;
    std::lock_guard lock(g_glow_m);
    g_observer_locks.fetch_add(1, std::memory_order_relaxed);
    if (TakeGlow(effect, start)) {
        uint32_t frame = d3d::Swaps();
        g_last_glow_frame.store(frame, std::memory_order_relaxed);
        if (start) g_glow_attacks.fetch_add(1, std::memory_order_relaxed);
        uint32_t n = g_glows.fetch_add(1, std::memory_order_release) + 1;
        LOGR("dullahan glow %u: %08X drawn%s, called from %08X, frame %u", n, effect, start ? " (an attack's first)" : "",
             back, frame);
    }
}

extern std::recursive_mutex g_card_job_mutex;

// Serialize the card job reservation, callback dispatch and slot release
// with the fallback's final check on the pad thread.
#define CV_CARD_RESERVE CV_PICK(00341CF0, 00343900)
#define CV_CARD_DISPATCH CV_PICK(00341EF0, 00343B00)
#define CV_CARD_RELEASE CV_PICK(003415D0, 003431E0)

// Taken once title_combo has been on in this run, or the settings menu has asked its Return to title question, and
// from then on whatever the setting says (a change in the settings menu must not let one side lock and the other
// not): with neither, as the game ships, nothing asks for the lock and the game's save code runs as it always has
extern bool g_title_combo;  // keyboard.cpp
extern std::atomic<bool> g_title_armed;  // keyboard.cpp: the settings menu's Return to title has asked its question
static std::unique_lock<std::recursive_mutex> CardLock() {
    static std::atomic<bool> used{false};
    std::unique_lock lock(g_card_job_mutex, std::defer_lock);
    if (g_title_combo || g_title_armed) used = true;
    if (used) lock.lock();
    return lock;
}

X86_EXTERN_FUNC(CV_ORIGINAL(CV_CARD_RESERVE));
X86_FUNC(CV_HOOK(CV_CARD_RESERVE)) {
    auto lock = CardLock();
    CV_ORIGINAL(CV_CARD_RESERVE)(ctx, base);
}

X86_EXTERN_FUNC(CV_ORIGINAL(CV_CARD_DISPATCH));
X86_FUNC(CV_HOOK(CV_CARD_DISPATCH)) {
    auto lock = CardLock();
    CV_ORIGINAL(CV_CARD_DISPATCH)(ctx, base);
}

X86_EXTERN_FUNC(CV_ORIGINAL(CV_CARD_RELEASE));
X86_FUNC(CV_HOOK(CV_CARD_RELEASE)) {
    auto lock = CardLock();
    CV_ORIGINAL(CV_CARD_RELEASE)(ctx, base);
}

bool ModalUp();
bool ReturnToTitleHeld(int milliseconds, bool claim);
bool TitleReturnInPlay(const uint8_t* base);
void ResetPlayInput();
void RecordTitleReturn();
bool TitleByMenu();
void ResetBoomCamera();
void CancelWarp();
void ClearSeenEnemies();

// Only the retail soft-reset guard sees this mask. Its own branch sets
// 0x4005, fades, runs the registered destructors, and enters the title.
#define CV_PAD_HELD CV_PICK(00042900, 00042B20)
X86_EXTERN_FUNC(CV_ORIGINAL(CV_PAD_HELD));
X86_FUNC(CV_HOOK(CV_PAD_HELD)) {
    uint32_t caller;
    std::memcpy(&caller, base + ctx.esp, 4);
    CV_ORIGINAL(CV_PAD_HELD)(ctx, base);
    if (caller != CV_PICK(0x57C9B, 0x57E3B) || !ReturnToTitleHeld(1000, false)) return;
    uint32_t menu, play, scene, player;
    std::memcpy(&menu, base + cv::kMenu, 4);
    std::memcpy(&play, base + CV_PICK(0xA4E2E4, 0xA556F4), 4);
    std::memcpy(&scene, base + cv::kScene, 4);
    std::memcpy(&player, base + cv::kPlayer, 4);
    if (menu || !player || (play != 3 && play != 6 && play != 8) || (scene & 0x28000)) return;
    // The save-point question and field hint share the retail message owner.
    // Other modal owners keep their usual input until the fallback deadline.
    if (ModalUp() && (scene & 0x30C90000u) != 0x30C90000u) return;
    if (!TitleReturnInPlay(base) || !ReturnToTitleHeld(1000, true)) return;
    float elapsed = 1.5f;
    std::memcpy(base + CV_PICK(0xAE4BAC, 0xAEBFB8), &elapsed, 4);
    ctx.eax |= 0x30;
}

// The pause owner dispatches a page and a step on each side (Player / Devil).
// Other pages, transitions and nested dialogs retain the timed relaunch fallback.
bool QualifiedPausePage(const uint8_t* base) {
    const uint8_t* pages = base + CV_PICK(0xB25558, 0xB2CEB8);
    unsigned side = pages[0] != 0;
    if (pages[5]) return false;  // changing page
    unsigned step = pages[3 + side];
    switch (pages[1 + side]) {
        case 1: case 11: return step == 0;                    // Player and Devil status
        case 3: return step == 2 || step == 5;                // Item list and its confirmation
        case 4: case 6: case 9: case 12: case 13:
            return step == 1;  // Equip, Skill, Options, Devil Ability list and chart
        default: return false;
    }
}

// The native menu always sees a valid index, including during attract mode.
static std::atomic<native_quit::TitleCursor> s_title_cursor{};

namespace ngplus { void Press(X86Context& ctx, uint8_t* base); }

// Ask the pause owner to do its usual close and release its tasks first.
#define CV_PAD_PRESSED CV_PICK(000423F0, 00042600)
X86_EXTERN_FUNC(CV_ORIGINAL(CV_PAD_PRESSED));
X86_FUNC(CV_HOOK(CV_PAD_PRESSED)) {
    uint32_t caller;
    std::memcpy(&caller, base + ctx.esp, 4);
    CV_ORIGINAL(CV_PAD_PRESSED)(ctx, base);
    if (caller == CV_PICK(0x340F3B, 0x342ACB)) ngplus::Press(ctx, base);
    if (caller == CV_PICK(0x3240C9, 0x325B79)) {
        if (ctx.eax & 0x110) {
            auto selected = s_title_cursor.load().selected;
            if (selected == native_quit::Extra::Quit) native_quit::Ask(true);
            else ngplus::Title(selected == native_quit::Extra::Plus);
        }
        if (native_quit::Active()) {
            ctx.eax = 0;
            std::memset(base + CV_PICK(0xB2927C, 0xB30BE0), 0, 4);  // suspend the attract-mode timer
        }
    }
    if (caller == CV_PICK(0x30C4AA, 0x30DCCD) && ReturnToTitleHeld(1000, false) &&
        TitleReturnInPlay(base) && QualifiedPausePage(base))
        ctx.eax |= 0x10;
}

X86_EXTERN_FUNC(CV_ORIGINAL(CV_SET_FLAG));
X86_FUNC(CV_HOOK(CV_SET_FLAG)) {
    uint32_t caller;
    std::memcpy(&caller, base + ctx.esp, 4);
    uint32_t id;
    std::memcpy(&id, base + ctx.esp + 4, 4);
    if (id == 0x83E0) {
        if (caller == CV_PICK(0x324202, 0x325CB2)) {
            // Both versions keep the previous choice in EDI. The native last item is 3 or 4.
            uint32_t next;
            std::memcpy(&next, base + ctx.esp + 8, 4);
            auto cursor = s_title_cursor.load();
            uint32_t choice = cursor.Move(ctx.edi, next, ngplus::Unlocked(base));
            s_title_cursor.store(cursor);
            if (choice != next) std::memcpy(base + ctx.esp + 8, &choice, 4);
        } else {
            // Only the initial choice. Preserve returns from submenus
            // and attract mode, as well as the player's navigation.
            if (caller == CV_PICK(0x3235B7, 0x325067))
                ngplus::Put(base + ctx.esp, 8, 2);  // Continue, even without a save
            s_title_cursor.store({});
        }
    }
    CV_ORIGINAL(CV_SET_FLAG)(ctx, base);
    if (caller != CV_PICK(0x57CD2, 0x57E72)) return;
    RecordTitleReturn();
    for (auto& pace : g_paces) pace = {};
    for (auto& clock : g_clocks) clock = 0;
    g_walked = false;
    g_play_tick = {};
    g_play_fraction = 0;
    {
        std::lock_guard lock(g_glow_m);
        g_glow_new.clear();
    }
    ClearSeenEnemies();
    g_evo_taken = g_evo_added = g_evo_refused = 0;
    CancelWarp();
    ResetBoomCamera();
    ResetPlayInput();
    if (TitleByMenu()) LOGR("title: the menu's Return to title, returning to the title at frame %u", unsigned(d3d::Swaps()));
    else LOGR("title: Back and Start held, returning to the title at frame %u", unsigned(d3d::Swaps()));
}

// Reflow the labels and both glow sprites together when a completed
// save or Sound Select adds a row. The copyright stays below the last row.
#define CV_TITLE_XY CV_PICK(00357B30, 00359AB0)
X86_EXTERN_FUNC(CV_ORIGINAL(CV_TITLE_XY));
X86_FUNC(CV_HOOK(CV_TITLE_XY)) {
    uint32_t caller;
    std::memcpy(&caller, base + ctx.esp, 4);
    bool word = caller == CV_PICK(0x323978, 0x325428);
    bool bar = caller == CV_PICK(0x323DC2, 0x325872);
    bool glow = caller == CV_PICK(0x323E63, 0x325913);
    if (word || bar || glow) {
        int y;
        std::memcpy(&y, base + ctx.esp + 12, 4);
        int offset = glow ? 12 : 0;
        int line = y + offset;
        bool sound = (line & 31) == 4;  // first row at 68 with Sound Select, 76 without
        int row = (line - (sound ? 68 : 76)) / 32;
        bool plus = ngplus::Unlocked(base);
        int count = 4 + int(sound) + int(plus);
        int first = count == 6 ? 42 : count == 5 ? 50 : 68;
        int spacing = count == 6 ? 25 : count == 5 ? 30 : 32;
        auto highlight = s_title_cursor.load().highlight;
        if (word && row == 0)
            native_quit::Row(true, first + (count - 1) * spacing, highlight == native_quit::Extra::Quit,
                             plus ? first : 0, highlight == native_quit::Extra::Plus);
        if (plus) ++row;
        if (!word && highlight == native_quit::Extra::Quit) row = count - 1;
        if (!word && highlight == native_quit::Extra::Plus) row = 0;
        y = first + row * spacing - offset;
        std::memcpy(base + ctx.esp + 12, &y, 4);
    }
    CV_ORIGINAL(CV_TITLE_XY)(ctx, base);
}

// Adapted from illum1nerdi/Miasma-of-Gloom c58cb67. Only the root status list's input and
// drawing request nine rows. The existing frame table has ten entries in both releases.
#define CV_PLATE_LIST CV_PICK(0030BF80, 0030D7B0)
X86_EXTERN_FUNC(CV_ORIGINAL(CV_PLATE_LIST));
X86_FUNC(CV_HOOK(CV_PLATE_LIST)) {
    uint32_t caller;
    std::memcpy(&caller, base + ctx.esp, 4);
    if (caller == CV_PICK(0x30C2D3, 0x30DAF3) || caller == CV_PICK(0x310CCB, 0x3124DB)) {
        constexpr uint32_t rows[] = {9, 9};
        std::memcpy(base + ctx.esp + 8, rows, sizeof(rows));
    }
    CV_ORIGINAL(CV_PLATE_LIST)(ctx, base);
}

#define CV_PLATE_DRAW CV_PICK(00310200, 00311A10)
X86_EXTERN_FUNC(CV_ORIGINAL(CV_PLATE_DRAW));
X86_FUNC(CV_HOOK(CV_PLATE_DRAW)) {
    uint32_t args[6];  // caller, sprite, x, y, word, selected
    std::memcpy(args, base + ctx.esp, sizeof(args));
    if (args[0] == CV_PICK(0x310D34, 0x312544) && args[3] == 0x70 + 8 * 32) {
        // Draw the normal green background and cursor. Repeat its last layer instead of another page's word.
        uint32_t plate = 0x4A;
        std::memcpy(base + ctx.esp + 16, &plate, 4);
        native_quit::Row(false, args[3] + 12, args[5] != 0);
    }
    CV_ORIGINAL(CV_PLATE_DRAW)(ctx, base);
}

#define CV_PLATE_PAD CV_PICK(0030C2C0, 0030DAE0)
X86_EXTERN_FUNC(CV_ORIGINAL(CV_PLATE_PAD));
X86_FUNC(CV_HOOK(CV_PLATE_PAD)) {
    // The ninth line would dispatch page 10 on the next tick. Keep the root active during the question.
    uint8_t* transition = base + CV_PICK(0xB2555D, 0xB2CEBD);
    uint8_t before[2];
    std::memcpy(before, transition, 2);
    CV_ORIGINAL(CV_PLATE_PAD)(ctx, base);
    if (!before[0] && transition[0] == 2 && transition[1] == 10) {
        std::memcpy(transition, before, 2);
        native_quit::Ask(false);
    }
}
