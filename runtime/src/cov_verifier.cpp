#include "cov_verifier.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ps2::cov {

namespace {
int g_override_enabled = -1; // -1 = read env, 0 = off, 1 = on
} // namespace

bool is_enabled() {
    if (g_override_enabled >= 0) {
        return g_override_enabled == 1;
    }
    const char* env = std::getenv("PS2_COV_VERIFY");
    return env != nullptr && std::strcmp(env, "1") == 0;
}

void set_enabled(bool enabled) {
    g_override_enabled = enabled ? 1 : 0;
}

MismatchReport compare_states(
    const char* kernel_name,
    std::span<const uint32_t> ref_regs,
    std::span<const uint32_t> cand_regs,
    std::span<const uint8_t> ref_mem,
    std::span<const uint8_t> cand_mem,
    uint64_t step_id) {
    MismatchReport rep{};
    rep.kernel = kernel_name ? kernel_name : "";
    rep.step_id = step_id;

    if (ref_regs.size() != cand_regs.size()) {
        rep.matched = false;
        rep.kind = "reg_count";
        rep.ref_val = static_cast<uint32_t>(ref_regs.size());
        rep.cand_val = static_cast<uint32_t>(cand_regs.size());
        return rep;
    }

    for (size_t i = 0; i < ref_regs.size(); ++i) {
        if (ref_regs[i] != cand_regs[i]) {
            rep.matched = false;
            rep.kind = "reg";
            rep.index = static_cast<uint32_t>(i);
            rep.ref_val = ref_regs[i];
            rep.cand_val = cand_regs[i];
            return rep;
        }
    }

    if (ref_mem.size() != cand_mem.size()) {
        rep.matched = false;
        rep.kind = "mem_size";
        rep.ref_val = static_cast<uint32_t>(ref_mem.size());
        rep.cand_val = static_cast<uint32_t>(cand_mem.size());
        return rep;
    }

    for (size_t i = 0; i < ref_mem.size(); ++i) {
        if (ref_mem[i] != cand_mem[i]) {
            rep.matched = false;
            rep.kind = "mem_byte";
            rep.index = static_cast<uint32_t>(i);
            rep.ref_val = ref_mem[i];
            rep.cand_val = cand_mem[i];
            return rep;
        }
    }

    return rep;
}

std::string format_reproducer_json(const MismatchReport& report) {
    char buf[512];
    std::snprintf(
        buf,
        sizeof(buf),
        "{\"kernel\":\"%s\",\"step_id\":%llu,\"kind\":\"%s\",\"index\":%u,\"ref_val\":\"0x%08X\",\"cand_val\":\"0x%08X\"}",
        report.kernel ? report.kernel : "",
        static_cast<unsigned long long>(report.step_id),
        report.kind ? report.kind : "none",
        report.index,
        report.ref_val,
        report.cand_val);
    return std::string(buf);
}

bool verify_kernel(
    const char* kernel_name,
    std::span<const uint32_t> ref_regs,
    std::span<const uint32_t> cand_regs,
    std::span<const uint8_t> ref_mem,
    std::span<const uint8_t> cand_mem,
    uint64_t step_id,
    std::string* reproducer_json_out) {
    MismatchReport rep = compare_states(kernel_name, ref_regs, cand_regs, ref_mem, cand_mem, step_id);
    if (!rep.matched && reproducer_json_out != nullptr) {
        *reproducer_json_out = format_reproducer_json(rep);
    }
    return rep.matched;
}

void verify_or_abort(
    const char* kernel_name,
    std::span<const uint32_t> ref_regs,
    std::span<const uint32_t> cand_regs,
    std::span<const uint8_t> ref_mem,
    std::span<const uint8_t> cand_mem,
    uint64_t step_id) {
    if (!is_enabled()) {
        return;
    }
    std::string repro;
    if (!verify_kernel(kernel_name, ref_regs, cand_regs, ref_mem, cand_mem, step_id, &repro)) {
        std::fprintf(stderr, "[PS2_COV_VERIFY] DIVERGENCE: %s\n", repro.c_str());
        std::abort();
    }
}

} // namespace ps2::cov
