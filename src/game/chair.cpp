// The Complete Chair's two feather strips have their cull byte clear. Between models the game clears its
// cached cull enable without resetting D3D. If the plumes draw first, the model renderer skips the setter
// and inherits the previous model's one-sided state.
#include "common/release.h"
#include "cpu/x86_ops.h"
#include "gpu/state.h"
#include "xdk/hle.h"

namespace {

uint32_t StalePlumeCull(const X86Context& ctx, uint8_t* base) {
    const uint32_t part = ctx.eax, model = X86_MEM32(ctx.esp + 8);
    const uint32_t offset = part - model;
    if (offset != 0x100 && offset != 0x2064) return 0;  // first two strips in model resource 0x3526
    if (X86_MEM8(part + 0x44) || X86_MEM32(cv::kModelCull)) return 0;
    const uint32_t mode = X86_MEM32(SYM(D3D_RenderState) + 4 * gpu::kRsCullMode);
    if (!mode) return 0;
    X86Context lookup = ctx;
    return kernel::CallGuest(lookup, cv::kDarResource, {0x3526}) == model ? mode : 0;
}

}  // namespace

X86_EXTERN_FUNC(CV_ORIGINAL(CV_MODEL_PART));
X86_FUNC(CV_HOOK(CV_MODEL_PART)) {
    const uint32_t previous = StalePlumeCull(ctx, base);
    if (previous) GUEST_CALL(D3DDevice_SetRenderState_CullMode, ctx, {0});
    CV_ORIGINAL(CV_MODEL_PART)(ctx, base);
    if (previous) GUEST_CALL(D3DDevice_SetRenderState_CullMode, ctx, {previous});
}
