#pragma once

// Phase 4 Milestone 3.1: Clean-Room Modular HLE Hook Registry.
// Supports EE Function Hooks (guest_va + verified code_hash) and GS/Scene Pass Hooks,
// gated by PS2_HLE_OVERRIDES=1|0 and per-hook enable flags with zero overhead on non-hooked paths.

#include <cstddef>
#include <cstdint>

namespace ps2::hle {

enum class HookKind : std::uint8_t {
    EeFunction = 0,
    GsScenePass = 1,
};

enum class HookPhase : std::uint8_t {
    Replace = 0,
    Pre = 1,
    Post = 2,
};

struct HookContext {
    std::uint32_t guest_pc = 0;
    std::uint64_t code_hash = 0;
    void *ee_ram = nullptr;
    std::size_t ee_ram_bytes = 0;
    void *scratchpad = nullptr;
    void *cpu_regs = nullptr;
    void *gpu_target = nullptr;
};

using HookCallback = bool (*)(HookContext &ctx);

struct OverrideDescriptor {
    const char *name = "";
    const char *engine = "";
    HookKind kind = HookKind::EeFunction;
    HookPhase phase = HookPhase::Replace;
    std::uint32_t guest_va = 0;
    std::uint64_t expected_hash = 0;
    HookCallback callback = nullptr;
    bool enabled = true;
};

class OverrideRegistry {
public:
    static OverrideRegistry &instance();

    bool register_override(const OverrideDescriptor &desc);
    void clear();
    std::size_t count() const;

    bool set_hook_enabled(const char *name, bool enabled);

    // Returns true if a matching verified EE hook ran and replaced the guest function.
    bool dispatch_ee(std::uint32_t guest_va, std::uint64_t observed_hash, HookContext &ctx) const;

    // Returns true if a matching verified GS/Scene pass hook intercepted the pass.
    bool dispatch_gs_pass(std::uint64_t pass_hash, HookContext &ctx) const;

    std::uint64_t ee_hits() const;
    std::uint64_t gs_hits() const;
    std::uint64_t hash_mismatches() const;
};

struct AutoRegistrar {
    explicit AutoRegistrar(const OverrideDescriptor &desc) {
        OverrideRegistry::instance().register_override(desc);
    }
};

}  // namespace ps2::hle

#define PS2_HLE_CONCAT_IMPL(a, b) a##b
#define PS2_HLE_CONCAT(a, b) PS2_HLE_CONCAT_IMPL(a, b)

#define PS2_REGISTER_GAME_OVERRIDE(desc_expr) \
    static ::ps2::hle::AutoRegistrar PS2_HLE_CONCAT(_ps2_hle_reg_, __LINE__)(desc_expr)
