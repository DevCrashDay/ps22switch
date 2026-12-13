#include "config.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>

namespace ps2::config {
namespace {

std::atomic<int> g_readback_override{-1};

}  // namespace

ReadbackMode parse_readback_mode(const char *s) {
    if (!s || !*s) return ReadbackMode::Accurate;
    if (std::strcmp(s, "unsynchronized") == 0 || std::strcmp(s, "async") == 0) return ReadbackMode::Unsynchronized;
    if (std::strcmp(s, "shadow_probe") == 0 || std::strcmp(s, "shadow") == 0) return ReadbackMode::ShadowProbe;
    if (std::strcmp(s, "disabled") == 0 || std::strcmp(s, "off") == 0 || std::strcmp(s, "0") == 0)
        return ReadbackMode::Disabled;
    return ReadbackMode::Accurate;
}

ReadbackMode readback_mode() {
    const int ov = g_readback_override.load(std::memory_order_relaxed);
    if (ov >= 0) return static_cast<ReadbackMode>(ov);
    static const ReadbackMode env_mode = parse_readback_mode(std::getenv("PS2_READBACK_MODE"));
    return env_mode;
}

void set_readback_mode(ReadbackMode mode) {
    g_readback_override.store(static_cast<int>(mode), std::memory_order_relaxed);
}

const char *readback_mode_name(ReadbackMode mode) {
    switch (mode) {
        case ReadbackMode::Accurate: return "accurate";
        case ReadbackMode::Unsynchronized: return "unsynchronized";
        case ReadbackMode::ShadowProbe: return "shadow_probe";
        case ReadbackMode::Disabled: return "disabled";
    }
    return "accurate";
}

}  // namespace ps2::config
