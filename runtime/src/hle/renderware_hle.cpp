#include "game_overrides.hpp"
#include "../opt_kernels/neon_kernels.hpp"

#include <atomic>
#include <cstdint>

namespace ps2::hle {
namespace {

std::atomic<std::uint64_t> g_rw_camera_end{0};
std::atomic<std::uint64_t> g_rw_world_render{0};
std::atomic<std::uint64_t> g_rw_matrix_fast{0};

bool rw_camera_end_update(HookContext &ctx) {
    (void)ctx;
    g_rw_camera_end.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool rw_world_render(HookContext &ctx) {
    // Unrecognized custom RenderWare atomic pipe falls back to standard hwdraw (return false).
    if (!ctx.gpu_target) return false;
    g_rw_world_render.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool rw_matrix_transform_fast(HookContext &ctx) {
    if (!ctx.ee_ram || ctx.ee_ram_bytes < 16 * sizeof(float) * 2) return false;
    const auto *mat = static_cast<const float *>(ctx.ee_ram);
    const auto *in_v = mat + 16;
    auto *out_v = static_cast<float *>(ctx.scratchpad ? ctx.scratchpad : ctx.gpu_target);
    if (!out_v) return false;
    ps2::opt_kernels::ps2_vec4_mat4_transform_batch4(mat, in_v, out_v, 4);
    g_rw_matrix_fast.fetch_add(1, std::memory_order_relaxed);
    return true;
}

PS2_REGISTER_GAME_OVERRIDE((OverrideDescriptor{
    "RwCameraEndUpdate",
    "renderware3",
    HookKind::GsScenePass,
    HookPhase::Replace,
    0x001A1240U,
    0ULL,
    &rw_camera_end_update,
    true,
}));

PS2_REGISTER_GAME_OVERRIDE((OverrideDescriptor{
    "RpWorldRender",
    "renderware3",
    HookKind::GsScenePass,
    HookPhase::Replace,
    0x001B4000U,
    0ULL,
    &rw_world_render,
    true,
}));

PS2_REGISTER_GAME_OVERRIDE((OverrideDescriptor{
    "RwMatrixTransformFast",
    "renderware3",
    HookKind::EeFunction,
    HookPhase::Replace,
    0x001B4800U,
    0ULL,
    &rw_matrix_transform_fast,
    true,
}));

}  // namespace

void renderware_hle_touch() {}

}  // namespace ps2::hle
