// The summoned Devil's ability selection and progress on the Devil chart.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "common/release.h"
#include "core/log.h"
#include "cpu/x86_ops.h"

#define CV_ABILITY_BUTTONS CV_PICK(000428D0, 00042AF0)
#define CV_ABILITY_KIND CV_PICK(001511F0, 001517B0)
#define CV_CHART_ROWS CV_PICK(00335ED0, 00337A50)
#define CV_CHART_SUMMON CV_PICK(001441F0, 00144500)
#define CV_DEVIL_ACTOR_TYPE CV_PICK(00150BE0, 001511A0)
#define CV_ELIGIBLE_ABILITY CV_PICK(00151260, 00151820)
#define CV_CHART_LABEL CV_PICK(0030FC20, 00311430)
#define CV_CHART_LAYOUT CV_PICK(00367140, 00369200)

X86_EXTERN_FUNC(CV_ORIGINAL(CV_ABILITY_BUTTONS));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_ABILITY_KIND));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CHART_ROWS));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CHART_SUMMON));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_DEVIL_ACTOR_TYPE));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_ELIGIBLE_ABILITY));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CHART_LABEL));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CHART_LAYOUT));

bool g_devil_chart_progress = false;

namespace {
template<class T> T ReadChart(const uint8_t* base, uint32_t at) {
    T v;
    std::memcpy(&v, base + at, sizeof(v));
    return v;
}

uint32_t DevilRecord(const uint8_t* base, int32_t id) {
    const auto count = ReadChart<uint32_t>(base, cv::kGold + 4);
    if (id <= 0 || count > 60) return 0;
    for (uint32_t i = 1; i < count; ++i) {
        const auto at = cv::kAttributes - 4 + i * 0x238;
        if (ReadChart<int32_t>(base, at + 8) == id) return at;
    }
    return 0;
}

bool Learned(const uint8_t* base, uint32_t record, int ability) {
    for (unsigned i = 0; i < 12; ++i)
        if (ReadChart<int>(base, record + 0xBC + 4*i) == ability) return true;
    return ReadChart<int>(base, record + 0x188) == ability;
}

bool HasEquivalent(const uint8_t* base, uint32_t record, int ability) {
    return Learned(base, record, ability) ||
           ((ability == 1 || ability == 9 || ability == 18) && Learned(base, record, ability + 1));
}

struct AbilityRow { int ability, condition, target, extra; };

uint32_t QueryChart(const X86Context& ctx, uint8_t* base, void (*query)(X86Context&, uint8_t*), uint32_t argument) {
    X86Context call = ctx;
    call.esp -= 64;
    std::memcpy(base + call.esp + 4, &argument, 4);
    query(call, base);
    return call.eax;
}

// The carousel omits passive abilities. Its cursor counts visible icons until it finds the selection,
// so a stale selection or a passive first entry puts the cursor just *after* the last icon (#49).
using Skills = std::array<uint32_t, 12>;
template<class Kind> constexpr uint32_t VisibleSkill(const Skills& learned, uint32_t selected, Kind kind) {
    auto visible = [&](uint32_t id) {
        if (!id || id >= 112) return false;  // 0x929's ability table
        auto type = kind(id);
        return type == 1 || type == 3 || type == 4 || type == 5;
    };
    if (std::find(learned.begin(), learned.end(), selected) != learned.end() && visible(selected)) return selected;
    for (auto id : learned)
        if (visible(id)) return id;
    return 0;
}

static_assert([] {
    // Include a gap, both ends of the twelve-entry list, every usable kind and a passive first entry.
    constexpr Skills learned{2, 1, 0, 3, 4, 0, 0, 0, 0, 0, 0, 5};
    auto kind = [](uint32_t id) { return id; };
    for (uint32_t id : {1u, 3u, 4u, 5u})
        if (VisibleSkill(learned, id, kind) != id) return false;
    return VisibleSkill(learned, 2, kind) == 1 && VisibleSkill(learned, 0, kind) == 1 &&
           VisibleSkill({2, 3}, 1, kind) == 3 && !VisibleSkill({2, 112}, 2, kind) && !VisibleSkill({}, 0, kind);
}());

struct ChartRow {
    uint32_t record = 0, rows = 0, form = 0;
    AbilityRow data{};
};

ChartRow SelectedRow(const X86Context& ctx, uint8_t* base) {
    const auto form = ReadChart<uint32_t>(base, CV_PICK(0x54DC30, 0x5519B8));
    // The same live actor query that opens the retail chart, including its summon suppression flags.
    auto record = DevilRecord(base, int32_t(QueryChart(ctx, base, CV_ORIGINAL(CV_CHART_SUMMON), 0)));
    if (!record || ReadChart<uint32_t>(base, record + 4) != form) return {0, 0, form, {}};
    const auto rows = QueryChart(ctx, base, CV_ORIGINAL(CV_CHART_ROWS), form);
    if (!rows || ctx.edi >= ReadChart<uint32_t>(base, rows)) return {};
    return {record, rows + 4, form, ReadChart<AbilityRow>(base, rows + 4 + ctx.edi * sizeof(AbilityRow))};
}

int SpecialTarget(const X86Context& ctx, uint8_t* base, const ChartRow& row) {
    // Level-qualified defeats, undamaged defeats and combos. The movement descriptor measures time.
    if (row.data.condition != 2 && row.data.condition != 4 && row.data.condition != 6) return 0;
    const auto id = ReadChart<uint32_t>(base, row.record + 8);
    const auto actor = QueryChart(ctx, base, CV_ORIGINAL(CV_DEVIL_ACTOR_TYPE), id);
    const uint32_t descriptors = CV_PICK(0x522EA8, 0x526928);
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t at = descriptors + 0x20 * i;
        if (ReadChart<uint32_t>(base, at) == actor && ReadChart<int>(base, at + 4) == row.data.ability)
            return ReadChart<int>(base, at + 12);
    }
    return 0;
}

// This only describes how to lay out the current draw call. Counts live in the Devil's record.
struct ChartLayout { int max_width; uint32_t align_x; };
thread_local ChartLayout layout{};
}

// Only the ability selector's button read, after fetching attribute 0x3A and before handling the
// D-pad and cast button. Both releases keep the selection in ESI and a local for the lookup loop.
// Repair both so the game itself writes the new selection, draws it and casts the same skill.
X86_FUNC(CV_HOOK(CV_ABILITY_BUTTONS)) {
    const auto caller = ReadChart<uint32_t>(base, ctx.esp);
    CV_ORIGINAL(CV_ABILITY_BUTTONS)(ctx, base);
    if (caller != CV_PICK(0x309BDE, 0x30B3FE)) return;
    const auto record = DevilRecord(base, int32_t(ctx.ebp));
    if (!record) return;
    const auto skills = ReadChart<Skills>(base, record + 0xBC);
    const auto next = VisibleSkill(skills, ctx.esi, [&](uint32_t id) {
        return QueryChart(ctx, base, CV_ORIGINAL(CV_ABILITY_KIND), id);
    });
    if (!next) {
        // Both direction loops search until they find a castable skill. Leave mode changes alone.
        ctx.eax &= ~0xCu;
    } else if (next != ctx.esi) {
        ctx.esi = next;
        std::memcpy(base + ctx.esp + 0x28, &next, sizeof(next));
    }
}

// hooks.cpp calls this at the highlighted condition lookup, after retail has decided to use its locked text.
uint32_t DevilChartCondition(const X86Context& ctx, uint8_t* base, uint32_t id) {
    if (!g_devil_chart_progress || id != 2865 ||
        ReadChart<uint32_t>(base, ctx.esp) != CV_PICK(0x31528E, 0x316B4E)) return id;
    const auto row = SelectedRow(ctx, base);
    if (!row.record || row.data.condition < 0 || row.data.condition > 6 ||
        HasEquivalent(base, row.record, row.data.ability)) return id;
    const auto hint = ReadChart<uint32_t>(base, CV_PICK(0x43BC2C, 0x43E274) + row.data.condition * 4);
    auto table = ReadChart<uint32_t>(base, cv::kStringTable);
    auto str = ReadChart<uint32_t>(base, table + 0x10 + hint * 4);
    if (!str || !base[str]) return id;
    static const bool trace = std::getenv("CV_CHART_TRACE") != nullptr;
    if (trace) LOGR("devil chart: locked ability %d condition %u", row.data.ability, hint);
    return hint;
}

X86_FUNC(CV_HOOK(CV_CHART_LAYOUT)) {
    if (!layout.max_width && !layout.align_x) {
        CV_ORIGINAL(CV_CHART_LAYOUT)(ctx, base);
        return;
    }
    auto initial = ctx;
    auto desc = ReadChart<uint32_t>(base, initial.esp + 4);
    CV_ORIGINAL(CV_CHART_LAYOUT)(ctx, base);
    int width = ReadChart<uint16_t>(base, desc + 14);
    float scale = 0.75f;
    while (layout.max_width > 0 && width > layout.max_width && scale > 1.0f/256.0f) {
        // Layout truncates each glyph's advance separately at a scale in 256ths.
        scale = std::max(1.0f/256.0f, scale * layout.max_width / width - 1.0f/256.0f);
        std::memcpy(base + initial.esp + 16, &scale, 4);
        ctx = initial;
        CV_ORIGINAL(CV_CHART_LAYOUT)(ctx, base);
        width = ReadChart<uint16_t>(base, desc + 14);
    }
    if (layout.align_x) {
        int x = -8 - width;
        std::memcpy(base + layout.align_x, &x, 4);
    }
}

X86_FUNC(CV_HOOK(CV_CHART_LABEL)) {
    if (!g_devil_chart_progress || ReadChart<uint32_t>(base, ctx.esp) != CV_PICK(0x315251, 0x316B11)) {
        CV_ORIGINAL(CV_CHART_LABEL)(ctx, base);
        return;
    }
    const auto row = SelectedRow(ctx, base);
    static const bool trace = std::getenv("CV_CHART_TRACE") != nullptr;
    if (trace && !row.record) LOGR("chart: retail ability row %u on form %u", ctx.edi, row.form);
    char text[32]{};
    if (row.record && !HasEquivalent(base, row.record, row.data.ability)) {
        auto owned = [&](int ability) { return HasEquivalent(base, row.record, ability); };
        if (row.data.condition == 1) {
            // The retail selector returns zero below threshold. If a grant is already ready, including an event
            // grant, it clears the points. Otherwise identify the ordinary row by the selector's order and gates.
            int ready = int(QueryChart(ctx, base, CV_ORIGINAL(CV_ELIGIBLE_ABILITY), ReadChart<uint32_t>(base, row.record + 8)));
            bool next = (!ready || ready == row.data.ability) && (row.data.ability != 2 || Learned(base, row.record, 1));
            for (uint32_t i = 0; !ready && next && i < ctx.edi; ++i) {
                const auto prior = ReadChart<AbilityRow>(base, row.rows + i * sizeof(AbilityRow));
                if (prior.condition == 1 && !owned(prior.ability) &&
                    (prior.ability != 2 || Learned(base, row.record, 1))) next = false;
            }
            if (next) std::snprintf(text, sizeof(text), "%d/%d", ReadChart<int>(base, row.record + 0xA4), row.data.target);
            else std::snprintf(text, sizeof(text), "/%d", row.data.target);
        } else if (const int target = SpecialTarget(ctx, base, row)) {
            std::snprintf(text, sizeof(text), "%d/%d", ReadChart<int>(base, row.record + 0x130), target);
        }
    }
    if (!text[0]) {
        CV_ORIGINAL(CV_CHART_LABEL)(ctx, base);
        return;
    }
    // The game's label builder measures the actual glyphs at its current scale. Its x argument remains on the
    // stack until the measured layout is submitted. Right-align the number, then fit the name in the space left.
    X86Context call = ctx;
    uint32_t string = ctx.esp - sizeof(text);
    std::memcpy(base + string, text, sizeof(text));
    call.esp -= 128;
    std::memcpy(base + call.esp, base + ctx.esp, 28);
    std::memcpy(base + call.esp + 20, &string, 4);
    uint32_t x_arg = call.esp + 4;
    layout.align_x = x_arg;
    CV_ORIGINAL(CV_CHART_LABEL)(call, base);
    const int x = ReadChart<int>(base, x_arg);
    layout = {x + 184 - 4, 0};
    CV_ORIGINAL(CV_CHART_LABEL)(ctx, base);
    layout = {};
    if (trace) LOGR("devil chart: ability %d drawn %s at %d, name ends %d", row.data.ability, text, x, int(ctx.eax));
}
