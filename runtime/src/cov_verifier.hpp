#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace ps2::cov {

/// Returns true if PS2_COV_VERIFY=1 is set in the environment or explicitly enabled.
bool is_enabled();

/// Explicitly override enable state (useful for unit tests).
void set_enabled(bool enabled);

struct MismatchReport {
    bool matched = true;
    const char* kernel = "";
    uint64_t step_id = 0;
    const char* kind = "none"; // "reg_count" | "reg" | "mem_size" | "mem_byte"
    uint32_t index = 0;
    uint32_t ref_val = 0;
    uint32_t cand_val = 0;
};

/// Compare reference vs candidate register outputs and memory store buffers.
MismatchReport compare_states(
    const char* kernel_name,
    std::span<const uint32_t> ref_regs,
    std::span<const uint32_t> cand_regs,
    std::span<const uint8_t> ref_mem,
    std::span<const uint8_t> cand_mem,
    uint64_t step_id);

/// Format a MismatchReport as a compact JSON reproducer string.
std::string format_reproducer_json(const MismatchReport& report);

/// Verify states and optionally populate reproducer_json_out on mismatch.
/// Returns true if matched.
bool verify_kernel(
    const char* kernel_name,
    std::span<const uint32_t> ref_regs,
    std::span<const uint32_t> cand_regs,
    std::span<const uint8_t> ref_mem,
    std::span<const uint8_t> cand_mem,
    uint64_t step_id,
    std::string* reproducer_json_out = nullptr);

/// Verify states and abort() with stderr JSON reproducer if mismatch occurs and CoV is enabled.
void verify_or_abort(
    const char* kernel_name,
    std::span<const uint32_t> ref_regs,
    std::span<const uint32_t> cand_regs,
    std::span<const uint8_t> ref_mem,
    std::span<const uint8_t> cand_mem,
    uint64_t step_id);

} // namespace ps2::cov
