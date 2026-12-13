// Phase 3 Milestone 3.4: Gate 3 Speculative Runtime Chain of Verification test.

#include "cov_verifier.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

namespace {

void run_ref_kernel(uint32_t seed, std::array<uint32_t, 8>& regs, std::array<uint8_t, 64>& scratch) {
    uint32_t x = seed * 0x9E3779B1U + 1U;
    for (size_t i = 0; i < regs.size(); ++i) {
        x ^= (x << 13);
        x ^= (x >> 17);
        x ^= (x << 5);
        regs[i] = x;
    }
    for (size_t i = 0; i < scratch.size(); ++i) {
        scratch[i] = static_cast<uint8_t>((regs[i % regs.size()] >> ((i % 4) * 8)) & 0xFFU);
    }
}

void run_cand_kernel(
    uint32_t seed,
    std::array<uint32_t, 8>& regs,
    std::array<uint8_t, 64>& scratch,
    bool inject_bug,
    uint32_t step) {
    run_ref_kernel(seed, regs, scratch);
    if (inject_bug && step == 1337U) {
        scratch[19] ^= 0x01U;
    }
}

} // namespace

int main(int argc, char** argv) {
    bool inject_bug = false;
    bool json_out = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--inject-bug") {
            inject_bug = true;
        } else if (arg == "--json") {
            json_out = true;
        }
    }

    ps2::cov::set_enabled(true);
    constexpr uint32_t kSteps = 10'000;
    bool all_ok = true;
    std::string repro = "null";

    for (uint32_t step = 0; step < kSteps; ++step) {
        std::array<uint32_t, 8> ref_regs{};
        std::array<uint32_t, 8> cand_regs{};
        std::array<uint8_t, 64> ref_mem{};
        std::array<uint8_t, 64> cand_mem{};

        run_ref_kernel(step + 100U, ref_regs, ref_mem);
        run_cand_kernel(step + 100U, cand_regs, cand_mem, inject_bug, step);

        std::string cur_repro;
        if (!ps2::cov::verify_kernel("vu1_skin_batch", ref_regs, cand_regs, ref_mem, cand_mem, step, &cur_repro)) {
            all_ok = false;
            repro = cur_repro;
            break;
        }
    }

    if (json_out) {
        std::printf(
            "{\n"
            "  \"gate\": \"gate3_cov_verify\",\n"
            "  \"steps\": %u,\n"
            "  \"inject_bug\": %s,\n"
            "  \"reproducer\": %s,\n"
            "  \"passed\": %s\n"
            "}\n",
            kSteps,
            inject_bug ? "true" : "false",
            repro.c_str(),
            all_ok ? "true" : "false");
    } else {
        std::printf("gate3_cov_verify: steps=%u passed=%s reproducer=%s\n",
                    kSteps, all_ok ? "true" : "false", repro.c_str());
    }

    return all_ok ? 0 : 1;
}
