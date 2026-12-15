#ifdef _WIN32
// Prepare common vertex programs from the player's own executable while the game starts.
// Use the renderer's normal HLSL generator, after WidescreenInit installed the shader hooks.
#include "common/release.h"
#include "gpu/pipeline_cache.h"
#include "gpu/shaders.h"
#include "kernel/memory.h"

#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace {

// The same program table is in both releases' preloaded data sections. Each record
// names a program by offset and fingerprint, plus the input mask observed at draw
// time. Prepare the two screen quads used by the opening screens first.
constexpr uint32_t kPrograms = CV_PICK(0x005cc200, 0x005d0230);
struct Variant {
    uint32_t offset;
    uint16_t inputs;
    uint16_t instructions;
    uint64_t fingerprint;
    bool screen_quad = false;
};
constexpr Variant kCommon[] = {
    {0x00098, 0x0f,  7, 0x0fe51955a28d1473ull, true},
    {0x00000, 0x0f,  9, 0x6de9a2f414e78fcdull, true},
    {0x00000, 0x0f,  9, 0x6de9a2f414e78fcdull},
    {0x00098, 0x0f,  7, 0x0fe51955a28d1473ull},
    {0x001a8, 0x0f, 10, 0x152aeee8482cd7d7ull},
    {0x00448, 0x1f,  9, 0x46062e28b66f7ac1ull},
    {0x00560, 0x0f, 11, 0xf68b89f0f0db052full},
    {0x012d0, 0x0f, 19, 0xe1e0b8abd44f6479ull},
    {0x01408, 0x0f, 30, 0xb4eb035b8fa4a4fdull},
    {0x1d6a0, 0x1f, 27, 0xb6492079a37bee21ull},
    {0x1d858, 0x1f, 32, 0x620918c01e8fa17bull},
    {0x1dcf8, 0x1f, 38, 0x44ac2bba8c0ab7a3ull},
    {0x1e900, 0x1f, 49, 0x11e6fe2d41418915ull},
    {0x1f878, 0x1f, 59, 0xaf1351e7649e3fc3ull},
    {0x20ad0, 0x1f, 67, 0xc8dccbcd38085979ull},
    {0x22128, 0x1f, 40, 0x43b4600c8b196ad5ull},
    {0x22dd0, 0x1f, 51, 0x9df845149bc05fd1ull},
    {0x23de8, 0x1f, 60, 0x8216e959252f2ab7ull},
    {0x27a60, 0x1f, 50, 0x451a7a8763e435e7ull},
    {0x2c628, 0x01,  7, 0x495d98b7e789741full},
    {0x2c7b8, 0x07, 30, 0xbe3f86df6ec8acd9ull},
};

}  // namespace

void PrepareVertexShaders() {
    const char* enabled = std::getenv("XBE_VERTEX_WARMUP");
    if (enabled && *enabled == '0') return;
    std::vector<std::string> sources;
    sources.reserve(std::size(kCommon));
    for (const Variant& v : kCommon) {
        const uint32_t address = kPrograms + v.offset;
        const uint32_t bytes = v.instructions * 16u;
        if (!mem::IsCommitted(address) || !mem::IsCommitted(address + 4 + bytes - 1)) continue;
        const auto* at = mem::Base() + address;
        uint32_t header;
        std::memcpy(&header, at, sizeof(header));
        if (header != (uint32_t(v.instructions) << 16 | 0x2078) ||
            (gpu::Hash(at + 4, bytes) | 1) != v.fingerprint) continue;
        std::vector<uint32_t> program(bytes / 4);
        std::memcpy(program.data(), at + 4, bytes);
        auto source = gpu::ReversedDepthHlsl(gpu::VertexProgramHlsl(program, v.inputs));
        sources.push_back(v.screen_quad ? gpu::QuadHlsl(std::move(source)) : std::move(source));
    }
    gpu::QueueVertexShaders(std::move(sources));
}
#endif
