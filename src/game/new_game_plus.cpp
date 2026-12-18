// Offer New Game+ on the New Game save page only. The game already has
// a new name and a fresh run here. Leave Continue, ordinary saves and the
// end-of-game clear save on their original paths.
#include <atomic>

#include "common/new_game_plus.h"
#include "common/release.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "xdk/d3d8.h"

#define CV_MENU_SOUND CV_PICK(0031F930, 00321350)
#define CV_NEW_ACTORS CV_PICK(00333040, 00334BF0)
#define CV_NEW_RUN CV_PICK(003215E0, 00323080)
#define CV_INDEX_ACTORS CV_PICK(00336310, 00337E90)
#define CV_OFFER_DEVIL CV_PICK(001AF5D0, 001B0260)
#define CV_STORY_DEVIL CV_PICK(00151060, 00151620)
#define CV_STORE_DEVIL CV_PICK(00348320, 00349F80)
#define CV_SET_ATTRIBUTE CV_PICK(00335D30, 003378B0)

X86_EXTERN_FUNC(CV_ORIGINAL(CV_MENU_SOUND));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_NEW_ACTORS));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_NEW_RUN));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_INDEX_ACTORS));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_OFFER_DEVIL));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_STORY_DEVIL));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_STORE_DEVIL));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_SET_ATTRIBUTE));

int RoomId();  // telemetry.cpp

namespace ngplus {
namespace {

constexpr uint32_t kAction = CV_PICK(0xB4CBD8, 0xB54538);
constexpr uint32_t kPage = cv::kSavePage;
constexpr uint32_t kSaves = CV_PICK(0xB4D070, 0xB549D0);
constexpr uint32_t kDevilChart = CV_PICK(0xB01C20, 0xB09230);
std::atomic<Prompt> g_prompt{};
std::atomic<int> g_deferredRoom{0};

// A cdecl guest call below the current stack, as in warp.cpp.
void Call(X86Context& ctx, uint8_t* base, void (*fn)(X86Context&, uint8_t*), uint32_t arg = 0) {
    X86Context call = ctx;
    call.esp -= 256;
    Put(base + call.esp, 0, 0);
    Put(base + call.esp, 4, arg);
    fn(call, base);
}

}  // namespace

int TakeFullNotice() {
    return g_deferredRoom.load() ? g_deferredRoom.exchange(0) : 0;
}

Prompt Current() {
    auto p = g_prompt.load();
    return uint32_t(d3d::Swaps()) - p.frame <= 1 ? p : Prompt{};
}

// The selector (sub_00340EE0) has read the repeat directions into EBX
// and just asked for new presses in EAX. It reads its cursor next.
void Press(X86Context& ctx, uint8_t* base) {
    const uint8_t* slots = base + kSaves;
    uint32_t i = Get(base + kPage, 16);
    if (Get(base, kAction) != 4 || Get(base, kPage) != 1 || Get(base + kPage, 8) != 1 || i >= kSlots) {
        g_prompt = Prompt{};
        return;
    }
    const uint8_t* source = slots + i * kSlotSize;
    Prompt p{d3d::Swaps(), 0, 0, 0, 0};
    bool available = false;
    for (unsigned j = 0; j < kSlots; ++j) {
        const uint8_t* slot = slots + j * kSlotSize;
        if (!Get(slot)) ++p.empty;
        else if (Eligible(slot)) {
            available = true;
            if (j == i) p.source = uint8_t(i + 1);
        }
    }
    if (!p.source) {
        // Point out a clear farther down the list, leaving the controls alone.
        g_prompt = available ? p : Prompt{};
        return;
    }
    uint32_t mode = Get(source, kInfo);
    p.mode = uint8_t(mode);
    auto last = Current();
    // The selector plays the confirmation sound itself. Reuse its other
    // sounds on the button presses we consume here.
    auto sound = [&](unsigned id) { Call(ctx, base, CV_ORIGINAL(CV_MENU_SOUND), id); };
    const uint32_t pressed = ctx.eax;
    if (last.source == p.source && last.target) {
        int target = last.target - 1;
        ctx.ebx = ctx.eax = 0;  // consume even a simultaneous move and accept
        if (!(pressed & 0x220) && target < int(kSlots) && !Get(slots + target * kSlotSize)) {
            if (pressed & 0x110) {
                // Mode comes from the completed slot, even with an ordinary new name.
                // Repeat the same two initializers as sub_003219A0 if it was different.
                if (Get(base, cv::kGameInfo) != mode) {
                    Call(ctx, base, CV_ORIGINAL(CV_NEW_ACTORS));
                    Call(ctx, base, CV_ORIGINAL(CV_NEW_RUN), mode);
                }
                Inherit(source, base + cv::kGameInfo, base + cv::kInventory, base + kDevilChart);
                Call(ctx, base, CV_ORIGINAL(CV_INDEX_ACTORS));
                Put(base + kPage, 16, target);
                ctx.eax = 0x100;  // choose the empty slot through the native save path
                LOGR("new game plus: slot %u to %d, mode %u", i + 1, target + 1, mode);
                g_prompt = Prompt{};
                return;
            }
            if (pressed & 0xF) target = Empty(slots, target, (pressed & 5) ? -1 : 1);
            p.target = uint8_t(target + 1);
            if (p.target != last.target) sound(0x58000A);
        } else {
            sound(0x58000C);
        }
    } else if (pressed & 0x800) {  // Y
        ctx.ebx = ctx.eax = 0;
        p.target = uint8_t(Empty(slots, i, 1) + 1);
        sound(p.target ? 0x58000B : 0x58000D);
    }
    g_prompt = p;
}

}  // namespace ngplus

// Decide before the tombstone dismisses the active summon and starts a
// sequence which waits for a new Devil. Leave the class unclaimed so the
// player can make room and return.
X86_FUNC(CV_HOOK(CV_OFFER_DEVIL)) {
    CV_ORIGINAL(CV_OFFER_DEVIL)(ctx, base);
    if (ctx.eax && ngplus::FullRoster(base + cv::kGameInfo, base + cv::kInventory)) {
        ngplus::g_deferredRoom = RoomId();
        ctx.eax = 0;
    }
}

// In a second cycle the seven pockets can already be open when the story
// gives another Devil. The award appends a pocket and selects it. Let it use
// the last pocket, then move the former occupant to an empty pocket or to
// Julia's store with the game's own order update, never deleting a record.
X86_FUNC(CV_HOOK(CV_STORY_DEVIL)) {
    using namespace ngplus;
    uint8_t* inv = base + cv::kInventory;
    if (!Get(base + cv::kGameInfo, 4) || Get(inv, kCapacity) != kPockets) {
        CV_ORIGINAL(CV_STORY_DEVIL)(ctx, base);
        return;
    }
    auto last = Get(inv, kParty + 4 * (kPockets - 1));
    Put(inv, kCapacity, kPockets - 1);
    CV_ORIGINAL(CV_STORY_DEVIL)(ctx, base);
    Put(inv, kCapacity, kPockets);
    if (int32_t(ctx.eax) <= 0 || !last) return;
    for (unsigned i = 0; i < kPockets - 1; ++i) {
        if (!Get(inv, kParty + 4 * i)) {
            Put(inv, kParty + 4 * i, last);
            return;
        }
    }
    Call(ctx, base, CV_ORIGINAL(CV_STORE_DEVIL), last);
}

// The Extra I.D. Pocket pickup can also be found again. An eighth pocket
// would overlap the capacity field itself.
X86_FUNC(CV_HOOK(CV_SET_ATTRIBUTE)) {
    using namespace ngplus;
    auto* stack = base + ctx.esp;
    if (Get(stack) == CV_PICK(0x2F899C, 0x2FA14E) && Get(stack, 8) == 0x78 &&
        Get(stack, 12) > kPockets && Get(base + cv::kGameInfo, 4)) Put(stack, 12, kPockets);
    CV_ORIGINAL(CV_SET_ATTRIBUTE)(ctx, base);
}
