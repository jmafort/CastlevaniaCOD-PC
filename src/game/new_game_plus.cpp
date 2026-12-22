// New Game+ reuses the title's Load list to choose a completed game and
// a destination, then hands the new run to the regular New Game writer.
#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <memory>

#include "common/new_game_plus.h"
#include "common/release.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "xdk/d3d8.h"

#define CV_NAME_PAGE CV_PICK(00321BA0, 00323640)
#define CV_NEW_GAME CV_PICK(00321D00, 003237A0)
#define CV_CONTINUE CV_PICK(00321550, 00322FF0)
#define CV_MENU_STEP CV_PICK(00044160, 00044380)
#define CV_SET_MENU_STEP CV_PICK(00044180, 000443A0)
#define CV_TEXT_SIZE CV_PICK(00367790, 00369780)
#define CV_SLOT_TEXT CV_PICK(00367E40, 00369E50)
#define CV_SLOT_LIST CV_PICK(00340EE0, 00342A70)
#define CV_MENU_SOUND CV_PICK(0031F930, 00321350)
#define CV_NEW_ACTORS CV_PICK(00333040, 00334BF0)
#define CV_NEW_RUN CV_PICK(003215E0, 00323080)
#define CV_INDEX_ACTORS CV_PICK(00336310, 00337E90)
#define CV_OFFER_DEVIL CV_PICK(001AF5D0, 001B0260)
#define CV_STORY_DEVIL CV_PICK(00151060, 00151620)
#define CV_STORE_DEVIL CV_PICK(00348320, 00349F80)
#define CV_SET_ATTRIBUTE CV_PICK(00335D30, 003378B0)
#define CV_ENEMY_HP CV_PICK(00090660, 000909B0)
#define CV_ENEMY_ATTACK CV_PICK(00090730, 00090A70)
#define CV_ENEMY_MAGIC CV_PICK(000907C0, 00090B00)
#define CV_READ_FLAG CV_PICK(002F6230, 002F78B0)

X86_EXTERN_FUNC(CV_ORIGINAL(CV_NAME_PAGE));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_NEW_GAME));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CONTINUE));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_MENU_STEP));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_SET_MENU_STEP));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_TEXT_SIZE));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_SLOT_TEXT));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_SLOT_LIST));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_MENU_SOUND));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_NEW_ACTORS));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_NEW_RUN));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_INDEX_ACTORS));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_OFFER_DEVIL));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_STORY_DEVIL));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_STORE_DEVIL));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_SET_ATTRIBUTE));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_ENEMY_HP));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_ENEMY_ATTACK));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_ENEMY_MAGIC));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_ENEMY_ROW));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_READ_FLAG));

int RoomId();  // telemetry.cpp

namespace ngplus {
namespace {

constexpr uint32_t kAction = CV_PICK(0xB4CBD8, 0xB54538);
constexpr uint32_t kPage = cv::kSavePage;
constexpr uint32_t kSaves = CV_PICK(0xB4D070, 0xB549D0);
constexpr uint32_t kDevilChart = CV_PICK(0xB01C20, 0xB09230);
// Only the guest menu thread changes the transaction. Rendering uses
// the small, frame-stamped copy below. The source and destination are
// rechecked after the game reopens the save device for writing.
struct Transfer {
    Selection choice;
    bool starting = false;
    bool inherited = false;
    int target = -1;
    std::array<uint8_t, kSlotSize> sourceData, targetData;

    bool Matches(const uint8_t* slots) const {
        return target >= 0 && target < int(kSlots) && target != choice.source &&
               choice.source >= 0 && choice.source < int(kSlots) &&
               !std::memcmp(sourceData.data(), slots + choice.source * kSlotSize, kSlotSize) &&
               !std::memcmp(targetData.data(), slots + target * kSlotSize, kSlotSize);
    }
};
std::unique_ptr<Transfer> transfer;
std::atomic<Prompt> g_prompt{};
std::atomic<uint64_t> g_cycleDraw[kSlots]{};
std::atomic<int> g_deferredRoom{0};

// A cdecl guest call below the current stack, as in warp.cpp.
uint32_t Call(const X86Context& ctx, uint8_t* base, void (*fn)(X86Context&, uint8_t*), uint32_t arg = 0) {
    X86Context call = ctx;
    call.esp -= 256;
    Put(base + call.esp, 0, 0);
    Put(base + call.esp, 4, arg);
    fn(call, base);
    return call.eax;
}

// Use the game's own Bestiary order (sub_00092240). Only the list of types
// is constant. The mode, cycle and loaded enemy tables can all change on load.
bool Listed(uint8_t* base, unsigned type) {
    static const auto listed = [base] {
        std::array<bool, 256> types{};
        constexpr uint32_t book = CV_PICK(0x432EB8, 0x4353D8);
        for (unsigned i = 0; i < 160; ++i) {
            auto id = Get(base, book + i * 4);
            if (id < types.size()) types[id] = true;
        }
        return types;
    }();
    return type < listed.size() && listed[type];
}

// Called after a cdecl getter returns, with the type argument still on
// the stack. Preserve the original result on every unscaled path. Flag
// 0x10008010 selects the alternate encounter levels in sub_00090570.
unsigned Adjusted(const X86Context& ctx, uint8_t* base, unsigned field) {
    const auto cycle = Get(base, cv::kGameInfo + 4);
    if (!Tier(cycle)) return 0;
    const auto mode = Get(base, cv::kGameInfo), type = Get(base, ctx.esp);
    if (mode > 2 || !ScaleEnemy(type, Listed(base, type)) ||
        Call(ctx, base, CV_ORIGINAL(CV_READ_FLAG), 0x10008010)) return 0;
    const auto row = Call(ctx, base, CV_ORIGINAL(CV_ENEMY_ROW), type);
    const auto levels = Get(base, CV_PICK(0xAF7614, 0xAFEA1C));  // sub_0005FF90(2)
    if (!row || !levels) return 0;
    const auto level = Get(base, row + (mode == 1 ? 0x66 : 0x64)) & 0xFFFF;
    if (!level || level > 99) return 0;
    const auto scale = Scale(mode, cycle);
    if (field == 0x10) {
        const float hp = std::bit_cast<float>(Get(base, row + field));
        const float factor = std::bit_cast<float>(Get(base, levels + 16 + HealthRow(level) * 24));
        return hp > 0 && factor > 0 ? Health(hp, factor, scale) : 0;
    }
    const auto power = int16_t(Get(base, row + field));
    const auto factor = int32_t(Get(base, levels + 16 + level * 24 + 8));
    return power > 0 && factor > 0 ? Attack(mode, power, factor, scale) : 0;
}

}  // namespace

int TakeFullNotice() {
    return g_deferredRoom.load() ? g_deferredRoom.exchange(0) : 0;
}

Prompt Current() {
    auto p = g_prompt.load();
    return uint32_t(d3d::Swaps()) - p.frame <= 1 ? p : Prompt{};
}

// Like Current(), report only what the game has actually drawn.
uint32_t DrawnCycle(unsigned row) {
    if (row >= kSlots) return 0;
    const auto draw = g_cycleDraw[row].load();
    return uint32_t(d3d::Swaps()) - uint32_t(draw >> 32) <= 1 ? uint32_t(draw) : 0;
}

bool Unlocked(const uint8_t* base) {
    return FirstClear(base + kSaves) >= 0;
}

void Title(bool plus) {
    transfer = plus ? std::make_unique<Transfer>() : nullptr;
    g_prompt = Prompt{};
}

// Retain the native cursor, repeat speed, slot details and Clear emblem.
// Only the back action may leave this page. A normal Load would resume the
// old story and restore event flags before New Game initialized the map.
void Select(X86Context& ctx, uint8_t* base, int cursor) {
    auto& run = *transfer;
    auto& pick = run.choice;
    auto* slots = base + kSaves;
    auto sound = [&](unsigned id) { Call(ctx, base, CV_ORIGINAL(CV_MENU_SOUND), id); };
    const uint32_t pressed = ctx.eax;
    ctx.eax = 0;
    if (pick.page == Page::Confirm || (pressed & 0x330)) ctx.ebx = 0;
    if ((pressed & 0x220) || ((pressed & 0x110) && pick.page == Page::Confirm && !pick.yes)) {
        if (!pick.Back(cursor)) {
            ctx.eax = 0x200;
            g_prompt = Prompt{};
            return;
        }
        sound(0x58000C);
    } else if (pick.page == Page::Confirm) {
        if ((pressed & 0x110) && cursor != pick.source && Eligible(slots + pick.source * kSlotSize)) {
            run.target = cursor;
            std::memcpy(run.sourceData.data(), slots + pick.source * kSlotSize, kSlotSize);
            std::memcpy(run.targetData.data(), slots + cursor * kSlotSize, kSlotSize);
            // Leave the selector without resuming the old story. The normal
            // cancel button would also play the wrong sound on acceptance.
            Put(base, kPage, 6);
            Put(base, kPage + 4, 0);
            sound(0x58000B);
            g_prompt = Prompt{};
            return;
        }
        if (pressed & 0xF) {
            pick.yes = (pressed & 5) != 0;
            sound(0x58000A);
        }
    } else if (pressed & 0x110) {
        sound(pick.Choose(slots, cursor) ? 0x58000B : 0x58000D);
    }
    Put(base + kPage, 16, cursor);
    int from = pick.page == Page::Source ? cursor : pick.source;
    auto* source = slots + from * kSlotSize;
    Prompt p{};
    p.frame = d3d::Swaps();
    p.page = pick.page;
    if (Eligible(source)) {
        p.source = uint8_t(from + 1);
        p.mode = Get(source, kInfo);
        p.tier = Tier(NextCycle(Get(source, kInfo + 4)));
    }
    if (pick.page != Page::Source) {
        p.target = uint8_t(cursor + 1);
        p.occupied = Get(slots + cursor * kSlotSize) != 0;
        p.yes = pick.yes;
    }
    g_prompt = p;
}

// The selector (sub_00340EE0) has read the repeat directions into EBX
// and just asked for new presses in EAX. It reads its cursor next.
void Press(X86Context& ctx, uint8_t* base) {
    const uint8_t* slots = base + kSaves;
    uint32_t i = Get(base + kPage, 16);
    if (transfer && Get(base, kAction) == 1 && Get(base, kPage) == 1 && i < kSlots) {
        Select(ctx, base, int(i));
        return;
    }
    if (Get(base, kAction) != 4 || Get(base, kPage) != 1 || Get(base + kPage, 8) != 1 || i >= kSlots) {
        g_prompt = Prompt{};
        return;
    }
    const uint8_t* source = slots + i * kSlotSize;
    Prompt p{};
    p.frame = d3d::Swaps();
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
    p.tier = Tier(NextCycle(Get(source, kInfo + 4)));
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

// Only repeat the "%s" draw for a name on Load. The two return addresses
// identify the slot text helper and its name call (not the area or the
// selected slot's detail panel). EDI holds the zero-based slot number.
X86_FUNC(CV_HOOK(CV_SLOT_TEXT)) {
    using namespace ngplus;
    const auto* stack = base + ctx.esp;
    const auto row = ctx.edi;
    if (Get(stack) != CV_PICK(0x33E5E2, 0x340172) || Get(stack, 0x38) != CV_PICK(0x33EA24, 0x3405B4) ||
        row >= kSlots || Get(base, kAction) != 1) {
        CV_ORIGINAL(CV_SLOT_TEXT)(ctx, base);
        return;
    }
    const auto cycle = SlotCycle(base + kSaves + row * kSlotSize);
    if (!cycle) {
        CV_ORIGINAL(CV_SLOT_TEXT)(ctx, base);
        return;
    }

    // Reuse the same font, colour, baseline and row fade. Keep the string
    // and scratch arguments off the live frame and out of the save data.
    auto call = ctx;
    call.esp -= 128;
    auto* args = base + call.esp;
    std::memcpy(args, stack, 28);
    Put(args, 4, Get(stack, 4) + 94);  // area starts at name X + 144
    Put(args, 24, call.esp + 32);
    std::snprintf(reinterpret_cast<char*>(args + 32), 16, "NG+%u", cycle);

    // Measure both at the native scale. Only unusually wide names or
    // counters need compression. Leave seven units between columns.
    constexpr auto scaleX = CV_PICK(0x565544, 0x5693F8);
    const auto original = Get(base, scaleX);
    auto fit = [&](uint32_t text, unsigned limit) {
        auto measure = call;
        measure.esp -= 64;
        auto* params = base + measure.esp;
        Put(params, 0, 0);
        Put(params, 4, text);
        Put(params, 8, measure.esp + 16);
        Put(params, 12, 0);
        Put(params, 16, 0);
        CV_ORIGINAL(CV_TEXT_SIZE)(measure, base);
        return std::bit_cast<uint32_t>(FitSlotText(std::bit_cast<float>(original), Get(params, 16), limit));
    };
    const auto nameScale = fit(Get(stack, 24), 87);
    const auto cycleScale = fit(Get(args, 24), 43);
    Put(base, scaleX, cycleScale);
    CV_ORIGINAL(CV_SLOT_TEXT)(call, base);
    Put(base, scaleX, nameScale);
    CV_ORIGINAL(CV_SLOT_TEXT)(ctx, base);
    Put(base, scaleX, original);
    g_cycleDraw[row] = (uint64_t(d3d::Swaps()) << 32) | cycle;
}

// Run the complete Continue screen first. Its setup and teardown keep
// the loading sprite off the slot details while the player chooses.
// Both title commands return 2 on cancel. Only a confirmed selection
// restarts this menu step, clearing its child steps for New Game.
X86_FUNC(CV_HOOK(CV_NEW_GAME)) {
    using namespace ngplus;
    if (!transfer || transfer->starting) {
        CV_ORIGINAL(CV_NEW_GAME)(ctx, base);
        if (ctx.eax) transfer.reset();
        return;
    }
    CV_ORIGINAL(CV_CONTINUE)(ctx, base);
    if (!ctx.eax) return;
    if (ctx.eax != 2 || !transfer->Matches(base + kSaves)) {
        transfer.reset();
        return;
    }
    transfer->starting = true;
    Call(ctx, base, CV_ORIGINAL(CV_SET_MENU_STEP), Call(ctx, base, CV_ORIGINAL(CV_MENU_STEP)));
    ctx.eax = 0;
}

// Keep the name from the completed run. The ordinary New Game path still
// uses name entry and the mode codes.
X86_FUNC(CV_HOOK(CV_NAME_PAGE)) {
    using namespace ngplus;
    if (!transfer || !transfer->starting) {
        CV_ORIGINAL(CV_NAME_PAGE)(ctx, base);
        return;
    }
    Put(base, CV_PICK(0xB29184, 0xB30AE8), 1);
    ctx.esp += 4;
    ctx.eax = 1;
    auto* name = base + cv::kGameInfo + 16;
    std::memcpy(name, transfer->sourceData.data() + kInfo + 16, 32);
    name[31] = 0;
}

// The selected save, including one with an ordinary name, sets the mode.
X86_FUNC(CV_HOOK(CV_NEW_RUN)) {
    using namespace ngplus;
    bool plus = transfer && transfer->starting &&
                Get(base + ctx.esp) == CV_PICK(0x3219DA, 0x32347A);
    if (plus) Put(base + ctx.esp, 4, Get(transfer->sourceData.data(), kInfo));
    CV_ORIGINAL(CV_NEW_RUN)(ctx, base);
    if (plus) {
        Inherit(transfer->sourceData.data(), base + cv::kGameInfo, base + cv::kInventory, base + kDevilChart);
        Call(ctx, base, CV_ORIGINAL(CV_INDEX_ACTORS));
        transfer->inherited = true;
    }
}

X86_FUNC(CV_HOOK(CV_SLOT_LIST)) {
    using namespace ngplus;
    if (transfer && Get(base, kPage) == 0) {
        if (Get(base, kAction) == 1) {
            int first = FirstClear(base + kSaves);
            if (first >= 0) Put(base + kPage, 16, first);
        } else if (Get(base, kAction) == 4) {
            // Both choices were made on Load. Use the native selector's
            // accepted/cancelled exit so it records the slot and writes the
            // file exactly as it does for a new game. Never accept stale data.
            if (transfer->inherited && transfer->Matches(base + kSaves)) {
                Put(base + kPage, 16, transfer->target);
                Put(base, kPage, 5);
                LOGR("new game plus: slot %d to %d", transfer->choice.source + 1, transfer->target + 1);
            } else {
                Put(base, kPage, 6);
                LOGR("new game plus: could not verify the transfer, cancelled");
            }
            transfer.reset();
        }
    }
    CV_ORIGINAL(CV_SLOT_LIST)(ctx, base);
}

// Spawns, health bars, AI and Bestiary use the type getter, including
// callers that never use the actor getter in enemies.cpp. HP returns in
// ST(0), while the two attack getters return integers in EAX.
X86_FUNC(CV_HOOK(CV_ENEMY_HP)) {
    CV_ORIGINAL(CV_ENEMY_HP)(ctx, base);
    if (auto hp = ngplus::Adjusted(ctx, base, 0x10)) X87_ST(0) = hp;
}

X86_FUNC(CV_HOOK(CV_ENEMY_ATTACK)) {
    CV_ORIGINAL(CV_ENEMY_ATTACK)(ctx, base);
    if (auto attack = ngplus::Adjusted(ctx, base, 0x38)) ctx.eax = attack;
}

X86_FUNC(CV_HOOK(CV_ENEMY_MAGIC)) {
    CV_ORIGINAL(CV_ENEMY_MAGIC)(ctx, base);
    if (auto attack = ngplus::Adjusted(ctx, base, 0x3A)) ctx.eax = attack;
}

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
