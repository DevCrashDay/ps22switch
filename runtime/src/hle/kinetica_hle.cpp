#include "game_overrides.hpp"

#include <atomic>
#include <cstdint>

namespace ps2::hle {
namespace {

std::atomic<std::uint64_t> g_kinetica_bloom_passes{0};
std::atomic<std::uint64_t> g_kinetica_haze_passes{0};
std::atomic<std::uint64_t> g_kinetica_sync_skips{0};

bool kinetica_bloom_6pass(HookContext &ctx) {
    (void)ctx;
    g_kinetica_bloom_passes.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool kinetica_t8h_depth_haze(HookContext &ctx) {
    (void)ctx;
    g_kinetica_haze_passes.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool kinetica_finish_sync(HookContext &ctx) {
    (void)ctx;
    g_kinetica_sync_skips.fetch_add(1, std::memory_order_relaxed);
    return true;
}

PS2_REGISTER_GAME_OVERRIDE((OverrideDescriptor{
    "KineticaBloom6Pass",
    "kinetica",
    HookKind::GsScenePass,
    HookPhase::Replace,
    0x00240000U,
    0ULL,
    &kinetica_bloom_6pass,
    true,
}));

PS2_REGISTER_GAME_OVERRIDE((OverrideDescriptor{
    "KineticaT8HDepthHaze",
    "kinetica",
    HookKind::GsScenePass,
    HookPhase::Replace,
    0x00242400U,
    0ULL,
    &kinetica_t8h_depth_haze,
    true,
}));

PS2_REGISTER_GAME_OVERRIDE((OverrideDescriptor{
    "KineticaFinishSync",
    "kinetica",
    HookKind::EeFunction,
    HookPhase::Replace,
    0x0014E380U,
    0ULL,
    &kinetica_finish_sync,
    true,
}));

}  // namespace

void kinetica_hle_touch() {}

}  // namespace ps2::hle
