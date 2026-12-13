#pragma once

// Runtime configuration flags (Phase 3 M2.4).
// Supports per-game / env-configured READ_FIFO download modes.

#include <cstdint>

namespace ps2::config {

enum class ReadbackMode : std::uint8_t {
    Accurate = 0,
    Unsynchronized = 1,
    ShadowProbe = 2,
    Disabled = 3,
};

ReadbackMode readback_mode();
void set_readback_mode(ReadbackMode mode);
const char *readback_mode_name(ReadbackMode mode);
ReadbackMode parse_readback_mode(const char *s);

}  // namespace ps2::config
