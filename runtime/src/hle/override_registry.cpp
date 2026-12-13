#include "game_overrides.hpp"
#include "../config.hpp"

#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>

namespace ps2::hle {
namespace {

struct RegistryState {
    std::mutex mu;
    std::vector<OverrideDescriptor> hooks;
    std::atomic<std::uint64_t> ee_hits{0};
    std::atomic<std::uint64_t> gs_hits{0};
    std::atomic<std::uint64_t> hash_mismatches{0};
};

RegistryState &state() {
    static RegistryState s;
    return s;
}

}  // namespace

OverrideRegistry &OverrideRegistry::instance() {
    static OverrideRegistry reg;
    return reg;
}

bool OverrideRegistry::register_override(const OverrideDescriptor &desc) {
    if (!desc.name || !desc.callback) return false;
    auto &s = state();
    std::lock_guard<std::mutex> lk(s.mu);
    for (auto &h : s.hooks) {
        if (std::strcmp(h.name, desc.name) == 0) {
            h = desc;
            return true;
        }
    }
    s.hooks.push_back(desc);
    return true;
}

void OverrideRegistry::clear() {
    auto &s = state();
    std::lock_guard<std::mutex> lk(s.mu);
    s.hooks.clear();
    s.ee_hits.store(0, std::memory_order_relaxed);
    s.gs_hits.store(0, std::memory_order_relaxed);
    s.hash_mismatches.store(0, std::memory_order_relaxed);
}

std::size_t OverrideRegistry::count() const {
    auto &s = state();
    std::lock_guard<std::mutex> lk(s.mu);
    return s.hooks.size();
}

bool OverrideRegistry::set_hook_enabled(const char *name, bool enabled) {
    if (!name) return false;
    auto &s = state();
    std::lock_guard<std::mutex> lk(s.mu);
    for (auto &h : s.hooks) {
        if (std::strcmp(h.name, name) == 0) {
            h.enabled = enabled;
            return true;
        }
    }
    return false;
}

bool OverrideRegistry::dispatch_ee(std::uint32_t guest_va, std::uint64_t observed_hash, HookContext &ctx) const {
    if (!ps2::config::hle_overrides_enabled()) return false;
    auto &s = state();
    std::lock_guard<std::mutex> lk(s.mu);
    for (const auto &h : s.hooks) {
        if (!h.enabled || h.kind != HookKind::EeFunction || h.guest_va != guest_va) continue;
        if (h.expected_hash != 0 && h.expected_hash != observed_hash) {
            s.hash_mismatches.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        ctx.guest_pc = guest_va;
        ctx.code_hash = observed_hash;
        if (h.callback(ctx)) {
            s.ee_hits.fetch_add(1, std::memory_order_relaxed);
            return h.phase == HookPhase::Replace;
        }
    }
    return false;
}

bool OverrideRegistry::dispatch_gs_pass(std::uint64_t pass_hash, HookContext &ctx) const {
    if (!ps2::config::hle_overrides_enabled()) return false;
    auto &s = state();
    std::lock_guard<std::mutex> lk(s.mu);
    for (const auto &h : s.hooks) {
        if (!h.enabled || h.kind != HookKind::GsScenePass) continue;
        if (h.expected_hash != 0 && h.expected_hash != pass_hash) continue;
        ctx.code_hash = pass_hash;
        if (h.callback(ctx)) {
            s.gs_hits.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
    }
    return false;
}

std::uint64_t OverrideRegistry::ee_hits() const {
    return state().ee_hits.load(std::memory_order_relaxed);
}

std::uint64_t OverrideRegistry::gs_hits() const {
    return state().gs_hits.load(std::memory_order_relaxed);
}

std::uint64_t OverrideRegistry::hash_mismatches() const {
    return state().hash_mismatches.load(std::memory_order_relaxed);
}

}  // namespace ps2::hle
