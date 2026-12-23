#pragma once

#include "ps2/vu_ops.hpp"

#include <cstdint>

namespace ps2::vu::jit::arm64 {

bool selftest();
bool difftest();
ProgramFn compile(const std::uint8_t *code, std::uint32_t entry);
void log_stats();

}  // namespace ps2::vu::jit::arm64
