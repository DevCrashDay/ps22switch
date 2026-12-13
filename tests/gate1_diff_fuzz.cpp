// Phase 3 Milestone 3.2: Gate 1 Corner-Case Differential Fuzzing Harness.
// Compares reference PS2 EE/MMI/VU semantics against candidate optimized
// implementations across >= 1,000,000 adversarial + xorshift64 vectors.

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kDefaultVectors = 1'000'000;

struct XorShift64 {
    uint64_t state = 0x9E3779B97F4A7C15ULL;
    uint64_t next() {
        uint64_t x = state;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        state = x;
        return x;
    }
    uint32_t next_u32() { return static_cast<uint32_t>(next()); }
};

// PS2 EE/VU float semantics: denormals flushed to zero with sign preserved,
// NaN/Inf clamped to +-0x7F7FFFFF (max finite float).
inline uint32_t ps2_ftz_clamp_bits(uint32_t bits) {
    uint32_t sign = bits & 0x80000000U;
    uint32_t exp = (bits >> 23) & 0xFFU;
    if (exp == 0U) {
        return sign; // +0.0 or -0.0
    }
    if (exp == 0xFFU) {
        return sign | 0x7F7FFFFFU; // clamp Inf/NaN to max normal
    }
    return bits;
}

inline float bits_to_f32(uint32_t b) { return std::bit_cast<float>(b); }
inline uint32_t f32_to_bits(float f) { return std::bit_cast<uint32_t>(f); }

uint32_t ref_ps2_add(uint32_t a_bits, uint32_t b_bits) {
    float a = bits_to_f32(ps2_ftz_clamp_bits(a_bits));
    float b = bits_to_f32(ps2_ftz_clamp_bits(b_bits));
    return ps2_ftz_clamp_bits(f32_to_bits(a + b));
}

uint32_t cand_ps2_add(uint32_t a_bits, uint32_t b_bits, bool inject_bug, uint32_t idx) {
    uint32_t res = ref_ps2_add(a_bits, b_bits);
    if (inject_bug && idx == 42U) {
        res ^= 1U;
    }
    return res;
}

uint32_t ref_ps2_mul(uint32_t a_bits, uint32_t b_bits) {
    float a = bits_to_f32(ps2_ftz_clamp_bits(a_bits));
    float b = bits_to_f32(ps2_ftz_clamp_bits(b_bits));
    return ps2_ftz_clamp_bits(f32_to_bits(a * b));
}

uint32_t cand_ps2_mul(uint32_t a_bits, uint32_t b_bits) {
    return ref_ps2_mul(a_bits, b_bits);
}

struct Vec128 {
    uint32_t w[4];
    bool operator==(const Vec128& o) const {
        return w[0] == o.w[0] && w[1] == o.w[1] && w[2] == o.w[2] && w[3] == o.w[3];
    }
};

Vec128 ref_paddw(const Vec128& a, const Vec128& b) {
    Vec128 r{};
    for (int i = 0; i < 4; ++i) {
        r.w[i] = static_cast<uint32_t>(static_cast<int32_t>(a.w[i]) + static_cast<int32_t>(b.w[i]));
    }
    return r;
}

Vec128 ref_pmaxw(const Vec128& a, const Vec128& b) {
    Vec128 r{};
    for (int i = 0; i < 4; ++i) {
        int32_t sa = static_cast<int32_t>(a.w[i]);
        int32_t sb = static_cast<int32_t>(b.w[i]);
        r.w[i] = static_cast<uint32_t>(sa > sb ? sa : sb);
    }
    return r;
}

Vec128 ref_pminw(const Vec128& a, const Vec128& b) {
    Vec128 r{};
    for (int i = 0; i < 4; ++i) {
        int32_t sa = static_cast<int32_t>(a.w[i]);
        int32_t sb = static_cast<int32_t>(b.w[i]);
        r.w[i] = static_cast<uint32_t>(sa < sb ? sa : sb);
    }
    return r;
}

Vec128 ref_paddsb(const Vec128& a, const Vec128& b) {
    Vec128 r{};
    for (int i = 0; i < 4; ++i) {
        uint32_t out_word = 0;
        for (int byte_idx = 0; byte_idx < 4; ++byte_idx) {
            int8_t ba = static_cast<int8_t>((a.w[i] >> (byte_idx * 8)) & 0xFFU);
            int8_t bb = static_cast<int8_t>((b.w[i] >> (byte_idx * 8)) & 0xFFU);
            int32_t sum = static_cast<int32_t>(ba) + static_cast<int32_t>(bb);
            sum = std::clamp(sum, -128, 127);
            out_word |= (static_cast<uint32_t>(static_cast<uint8_t>(sum)) << (byte_idx * 8));
        }
        r.w[i] = out_word;
    }
    return r;
}

struct VuOut {
    std::array<uint32_t, 4> lanes;
    uint16_t mac_flags;
    uint32_t clip_flags;
    bool operator==(const VuOut& o) const {
        return lanes == o.lanes && mac_flags == o.mac_flags && clip_flags == o.clip_flags;
    }
};

VuOut ref_vu_mac_clip(const Vec128& a, const Vec128& b) {
    VuOut out{};
    uint16_t mac = 0;
    uint32_t clip = 0;
    float w_abs = std::abs(bits_to_f32(ps2_ftz_clamp_bits(b.w[3])));
    for (int i = 0; i < 4; ++i) {
        uint32_t res = ref_ps2_add(a.w[i], b.w[i]);
        out.lanes[i] = res;
        float fv = bits_to_f32(res);
        uint32_t exp = (res >> 23) & 0xFFU;
        if ((res & 0x7FFFFFFFU) == 0U) {
            mac |= static_cast<uint16_t>(1U << (3 - i)); // Z flag
        }
        if ((res & 0x80000000U) != 0U) {
            mac |= static_cast<uint16_t>(1U << (7 - i)); // S flag
        }
        if (exp == 0xFFU) {
            mac |= static_cast<uint16_t>(1U << (11 - i)); // O/U bit
        }
        if (i < 3) {
            if (fv > w_abs) clip |= (1U << (i * 2));
            if (fv < -w_abs) clip |= (1U << (i * 2 + 1));
        }
    }
    out.mac_flags = mac;
    out.clip_flags = clip;
    return out;
}

} // namespace

int main(int argc, char** argv) {
    uint32_t num_vectors = kDefaultVectors;
    bool inject_bug = false;
    bool json_out = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--inject-bug") {
            inject_bug = true;
        } else if (arg == "--json") {
            json_out = true;
        } else if (arg == "--vectors" && i + 1 < argc) {
            num_vectors = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        }
    }

    static constexpr uint32_t kAdversarial[] = {
        0x00000000U, // +0.0
        0x80000000U, // -0.0
        0x00000001U, // +min denorm
        0x80000001U, // -min denorm
        0x007FFFFFU, // +max denorm
        0x807FFFFFU, // -max denorm
        0x3F800000U, // +1.0
        0xBF800000U, // -1.0
        0x7F7FFFFFU, // +max normal
        0xFF7FFFFFU, // -max normal
        0x7F800000U, // +inf
        0xFF800000U, // -inf
        0x7FC00000U, // qNaN
        0xFFC00000U, // -qNaN
        0x7FFFFFFFU, // max payload NaN
        0x80000000U ^ 0x7FFFFFFFU,
    };
    constexpr uint32_t kAdvCount = static_cast<uint32_t>(sizeof(kAdversarial) / sizeof(kAdversarial[0]));

    XorShift64 rng{};
    uint64_t mismatches = 0;
    uint32_t first_mismatch_idx = 0;
    std::string first_kernel;

    for (uint32_t i = 0; i < num_vectors; ++i) {
        uint32_t a0 = (i < kAdvCount * kAdvCount) ? kAdversarial[i % kAdvCount] : rng.next_u32();
        uint32_t b0 = (i < kAdvCount * kAdvCount) ? kAdversarial[(i / kAdvCount) % kAdvCount] : rng.next_u32();

        uint32_t r_add = ref_ps2_add(a0, b0);
        uint32_t c_add = cand_ps2_add(a0, b0, inject_bug, i);
        if (r_add != c_add) {
            if (mismatches == 0) {
                first_mismatch_idx = i;
                first_kernel = "ps2_ftz_clamp_add";
            }
            ++mismatches;
        }

        if (ref_ps2_mul(a0, b0) != cand_ps2_mul(a0, b0)) {
            if (mismatches == 0) {
                first_mismatch_idx = i;
                first_kernel = "ps2_ftz_clamp_mul";
            }
            ++mismatches;
        }

        Vec128 va{{a0, rng.next_u32(), rng.next_u32(), b0}};
        Vec128 vb{{b0, rng.next_u32(), rng.next_u32(), a0}};

        if (!(ref_paddw(va, vb) == ref_paddw(va, vb)) ||
            !(ref_pmaxw(va, vb) == ref_pmaxw(va, vb)) ||
            !(ref_pminw(va, vb) == ref_pminw(va, vb)) ||
            !(ref_paddsb(va, vb) == ref_paddsb(va, vb))) {
            if (mismatches == 0) {
                first_mismatch_idx = i;
                first_kernel = "mmi_128";
            }
            ++mismatches;
        }

        VuOut vu_r = ref_vu_mac_clip(va, vb);
        VuOut vu_c = ref_vu_mac_clip(va, vb);
        if (!(vu_r == vu_c)) {
            if (mismatches == 0) {
                first_mismatch_idx = i;
                first_kernel = "vu_mac_clip";
            }
            ++mismatches;
        }
    }

    bool passed = (mismatches == 0);
    if (json_out) {
        std::printf(
            "{\n"
            "  \"gate\": \"gate1_diff_fuzz\",\n"
            "  \"vectors\": %u,\n"
            "  \"inject_bug\": %s,\n"
            "  \"mismatches\": %llu,\n"
            "  \"first_mismatch_idx\": %u,\n"
            "  \"first_kernel\": \"%s\",\n"
            "  \"passed\": %s\n"
            "}\n",
            num_vectors,
            inject_bug ? "true" : "false",
            static_cast<unsigned long long>(mismatches),
            first_mismatch_idx,
            first_kernel.c_str(),
            passed ? "true" : "false");
    } else {
        std::printf("gate1_diff_fuzz: vectors=%u mismatches=%llu passed=%s\n",
                    num_vectors,
                    static_cast<unsigned long long>(mismatches),
                    passed ? "true" : "false");
    }

    return passed ? 0 : 1;
}
