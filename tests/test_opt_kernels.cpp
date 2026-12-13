// Phase 3 Milestone 4.2: Bit-exact verification & microbenchmark for opt_kernels.

#include "neon_kernels.hpp"

#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct XorShift64 {
    uint64_t s = 0xD1B54A32D192ED03ULL;
    uint64_t next() {
        uint64_t x = s;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        s = x;
        return x;
    }
    uint32_t u32() { return static_cast<uint32_t>(next()); }
    float f32_safe() {
        uint32_t b = u32();
        return std::bit_cast<float>(ps2::opt_kernels::ps2_ftz_clamp_u32(b));
    }
};

float ref_clamp(float f) {
    return std::bit_cast<float>(ps2::opt_kernels::ps2_ftz_clamp_u32(std::bit_cast<uint32_t>(f)));
}

void ref_mat4_vec4(const float* m, const float* v, float* o) {
    for (int r = 0; r < 4; ++r) {
        float acc = ref_clamp(ref_clamp(m[0 * 4 + r]) * ref_clamp(v[0]));
        acc = ref_clamp(acc + ref_clamp(ref_clamp(m[1 * 4 + r]) * ref_clamp(v[1])));
        acc = ref_clamp(acc + ref_clamp(ref_clamp(m[2 * 4 + r]) * ref_clamp(v[2])));
        acc = ref_clamp(acc + ref_clamp(ref_clamp(m[3 * 4 + r]) * ref_clamp(v[3])));
        o[r] = acc;
    }
}

} // namespace

int main(int argc, char** argv) {
    bool do_bench = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--bench") {
            do_bench = true;
        }
    }

    if (ps2::opt_kernels::opt_kernel_count() < 4 ||
        ps2::opt_kernels::lookup_opt_kernel(0x208DAC72F8FBB476ULL) == nullptr) {
        std::fprintf(stderr, "Registry lookup failed\n");
        return 1;
    }

    constexpr size_t kVerts = 100'000;
    XorShift64 rng{};
    float mat_a[16]{};
    float mat_b[16]{};
    for (int i = 0; i < 16; ++i) {
        mat_a[i] = static_cast<float>((i % 5) - 2) * 0.25f;
        mat_b[i] = static_cast<float>(((i + 3) % 5) - 2) * 0.25f;
    }

    std::vector<float> in_v(kVerts * 4);
    std::vector<float> out_v(kVerts * 4);
    std::vector<float> ref_v(kVerts * 4);
    std::vector<float> weights(kVerts * 2);
    std::vector<int32_t> ia(kVerts * 4);
    std::vector<int32_t> ib(kVerts * 4);
    std::vector<int32_t> ic(kVerts * 4);
    std::vector<int32_t> id(kVerts * 4);

    static constexpr uint32_t kAdv[] = {
        0x00000000U, 0x80000000U, 0x00000001U, 0x807FFFFFU,
        0x3F800000U, 0xBF800000U, 0x7F7FFFFFU, 0xFF800000U,
    };

    for (size_t i = 0; i < kVerts * 4; ++i) {
        uint32_t bits = (i < 64) ? kAdv[i % 8] : rng.u32();
        in_v[i] = std::bit_cast<float>(bits);
        ia[i] = static_cast<int32_t>(rng.u32());
        ib[i] = static_cast<int32_t>(rng.u32());
    }
    for (size_t i = 0; i < kVerts; ++i) {
        weights[i * 2 + 0] = 0.75f;
        weights[i * 2 + 1] = 0.25f;
    }

    ps2::opt_kernels::ps2_vec4_mat4_transform_batch4(mat_a, in_v.data(), out_v.data(), kVerts);
    for (size_t i = 0; i < kVerts; ++i) {
        ref_mat4_vec4(mat_a, in_v.data() + i * 4, ref_v.data() + i * 4);
        for (int k = 0; k < 4; ++k) {
            uint32_t ob = std::bit_cast<uint32_t>(out_v[i * 4 + k]);
            uint32_t rb = std::bit_cast<uint32_t>(ref_v[i * 4 + k]);
            if (ob != rb) {
                std::fprintf(stderr, "mat4 mismatch at v=%zu lane=%d: 0x%08X vs 0x%08X\n", i, k, ob, rb);
                return 1;
            }
        }
    }

    ps2::opt_kernels::ps2_mmi_paddw_batch(ia.data(), ib.data(), ic.data(), kVerts);
    ps2::opt_kernels::ps2_mmi_pmaxw_batch(ia.data(), ib.data(), id.data(), kVerts);
    for (size_t i = 0; i < kVerts * 4; ++i) {
        int32_t exp_add = static_cast<int32_t>(static_cast<uint32_t>(ia[i]) + static_cast<uint32_t>(ib[i]));
        int32_t exp_max = ia[i] > ib[i] ? ia[i] : ib[i];
        if (ic[i] != exp_add || id[i] != exp_max) {
            std::fprintf(stderr, "MMI mismatch at %zu\n", i);
            return 1;
        }
    }

    ps2::opt_kernels::ps2_vu_skin_blend4(mat_a, mat_b, in_v.data(), weights.data(), out_v.data(), kVerts);

    std::vector<uint8_t> rgba(4096 * 4);
    uint8_t exp_lo = 255, exp_hi = 0;
    for (size_t i = 0; i < 4096; ++i) {
        uint8_t a = static_cast<uint8_t>((rng.u32() % 200) + 17);
        rgba[i * 4 + 0] = 0x11;
        rgba[i * 4 + 1] = 0x22;
        rgba[i * 4 + 2] = 0x33;
        rgba[i * 4 + 3] = a;
        if (a < exp_lo) exp_lo = a;
        if (a > exp_hi) exp_hi = a;
    }
    uint8_t got_lo = 0, got_hi = 0;
    ps2::opt_kernels::ps2_rgba8_alpha_minmax(rgba.data(), 4096, &got_lo, &got_hi);
    if (got_lo != exp_lo || got_hi != exp_hi ||
        ps2::opt_kernels::lookup_opt_kernel(0xA5A5123456780003ULL) == nullptr) {
        std::fprintf(stderr, "rgba8_alpha_minmax mismatch: got (%u,%u) vs exp (%u,%u)\n",
                     got_lo, got_hi, exp_lo, exp_hi);
        return 1;
    }

    if (do_bench) {
        auto t0 = std::chrono::steady_clock::now();
        for (int r = 0; r < 10; ++r) {
            ps2::opt_kernels::ps2_vec4_mat4_transform_batch4(mat_a, in_v.data(), out_v.data(), kVerts);
        }
        auto dt = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("opt_kernels: PASS (100k verts x4, 10x mat4 bench = %.2f ms)\n", dt);
    } else {
        std::printf("opt_kernels: PASS (100k verts bit-exact, registry=%zu)\n", ps2::opt_kernels::opt_kernel_count());
    }
    return 0;
}
