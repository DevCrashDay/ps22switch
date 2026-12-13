// Phase 4 Milestone 3: Clean-Room HLE Hook Registry & Live Toggle Test.

#include "game_overrides.hpp"
#include "config.hpp"

#include <cstdio>

namespace {

bool test_ee_hook(ps2::hle::HookContext &ctx) {
    if (ctx.ee_ram) {
        auto *words = static_cast<std::uint32_t *>(ctx.ee_ram);
        words[0] = 0xCAFEBABEU;
    }
    return true;
}

bool test_gs_pass_hook(ps2::hle::HookContext &ctx) {
    if (ctx.gpu_target) {
        *static_cast<std::uint32_t *>(ctx.gpu_target) = 1U;
    }
    return true;
}

PS2_REGISTER_GAME_OVERRIDE((ps2::hle::OverrideDescriptor{
    "test_kinetica_sync",
    "kinetica",
    ps2::hle::HookKind::EeFunction,
    ps2::hle::HookPhase::Replace,
    0x0014E380U,
    0x1122334455667788ULL,
    &test_ee_hook,
    true,
}));

PS2_REGISTER_GAME_OVERRIDE((ps2::hle::OverrideDescriptor{
    "test_kinetica_bloom",
    "kinetica",
    ps2::hle::HookKind::GsScenePass,
    ps2::hle::HookPhase::Replace,
    0U,
    0xAABBCCDDEEFF0011ULL,
    &test_gs_pass_hook,
    true,
}));

}  // namespace

int main() {
    auto &reg = ps2::hle::OverrideRegistry::instance();
    if (reg.count() < 2) {
        std::fprintf(stderr, "FAIL: expected >= 2 auto-registered hooks, got %zu\n", reg.count());
        return 1;
    }

    std::uint32_t fake_ram[4] = {0, 0, 0, 0};
    std::uint32_t fake_target = 0;
    ps2::hle::HookContext ctx{};
    ctx.ee_ram = fake_ram;
    ctx.ee_ram_bytes = sizeof(fake_ram);
    ctx.gpu_target = &fake_target;

    // 1. Live toggle OFF -> must bypass
    ps2::config::set_hle_overrides_enabled(false);
    if (reg.dispatch_ee(0x0014E380U, 0x1122334455667788ULL, ctx) || fake_ram[0] != 0) {
        std::fprintf(stderr, "FAIL: hook ran when PS2_HLE_OVERRIDES=0\n");
        return 1;
    }

    // 2. Live toggle ON + wrong hash -> must reject and count mismatch
    ps2::config::set_hle_overrides_enabled(true);
    if (reg.dispatch_ee(0x0014E380U, 0xDEADBEEFULL, ctx) || reg.hash_mismatches() != 1) {
        std::fprintf(stderr, "FAIL: hash mismatch was not caught\n");
        return 1;
    }

    // 3. Valid hash -> must intercept EE & GS pass
    if (!reg.dispatch_ee(0x0014E380U, 0x1122334455667788ULL, ctx) || fake_ram[0] != 0xCAFEBABEU) {
        std::fprintf(stderr, "FAIL: valid EE hook did not fire\n");
        return 1;
    }
    if (!reg.dispatch_gs_pass(0xAABBCCDDEEFF0011ULL, ctx) || fake_target != 1U) {
        std::fprintf(stderr, "FAIL: valid GS pass hook did not fire\n");
        return 1;
    }

    std::printf("phase4_m3: PASS (hooks=%zu, ee_hits=%llu, gs_hits=%llu, hash_mismatches=%llu)\n",
                reg.count(),
                static_cast<unsigned long long>(reg.ee_hits()),
                static_cast<unsigned long long>(reg.gs_hits()),
                static_cast<unsigned long long>(reg.hash_mismatches()));
    return 0;
}
