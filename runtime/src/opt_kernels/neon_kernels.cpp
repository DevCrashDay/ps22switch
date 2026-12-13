#include "neon_kernels.hpp"

#include <bit>
#include <cstring>

#ifdef __aarch64__
#include <arm_neon.h>
#endif

namespace ps2::opt_kernels {

uint32_t ps2_ftz_clamp_u32(uint32_t bits) {
    uint32_t sign = bits & 0x80000000U;
    uint32_t exp = (bits >> 23) & 0xFFU;
    if (exp == 0U) {
        return sign;
    }
    if (exp == 0xFFU) {
        return sign | 0x7F7FFFFFU;
    }
    return bits;
}

namespace {

inline float clamp_f32(float f) {
    return std::bit_cast<float>(ps2_ftz_clamp_u32(std::bit_cast<uint32_t>(f)));
}

inline float ps2_mul_f32(float a, float b) {
    return clamp_f32(clamp_f32(a) * clamp_f32(b));
}

inline float ps2_add_f32(float a, float b) {
    return clamp_f32(clamp_f32(a) + clamp_f32(b));
}

#ifdef __aarch64__
inline float32x4_t neon_ftz_clamp(float32x4_t v) {
    uint32x4_t bits = vreinterpretq_u32_f32(v);
    uint32x4_t sign = vandq_u32(bits, vdupq_n_u32(0x80000000U));
    uint32x4_t abs_bits = vandq_u32(bits, vdupq_n_u32(0x7FFFFFFFU));
    uint32x4_t is_denorm = vcltq_u32(abs_bits, vdupq_n_u32(0x00800000U));
    uint32x4_t is_inf_nan = vcgeq_u32(abs_bits, vdupq_n_u32(0x7F800000U));
    uint32x4_t clamped = vorrq_u32(sign, vdupq_n_u32(0x7F7FFFFFU));
    uint32x4_t r = vbslq_u32(is_denorm, sign, bits);
    r = vbslq_u32(is_inf_nan, clamped, r);
    return vreinterpretq_f32_u32(r);
}
#endif

} // namespace

void ps2_vec4_mat4_transform_batch4(
    const float* mat4x4_col_major,
    const float* in_xyzw,
    float* out_xyzw,
    size_t vertex_count) {
#ifdef __aarch64__
    // Hoist invariant 4x4 matrix columns once outside vertex loop.
    const float32x4_t c0 = neon_ftz_clamp(vld1q_f32(mat4x4_col_major + 0));
    const float32x4_t c1 = neon_ftz_clamp(vld1q_f32(mat4x4_col_major + 4));
    const float32x4_t c2 = neon_ftz_clamp(vld1q_f32(mat4x4_col_major + 8));
    const float32x4_t c3 = neon_ftz_clamp(vld1q_f32(mat4x4_col_major + 12));

    size_t i = 0;
    // Unroll 4 vertices in parallel to hide Cortex-A57 FADD (5c) and FMUL (6c) latencies.
    for (; i + 4 <= vertex_count; i += 4) {
        const float32x4_t v0 = neon_ftz_clamp(vld1q_f32(in_xyzw + (i + 0) * 4));
        const float32x4_t v1 = neon_ftz_clamp(vld1q_f32(in_xyzw + (i + 1) * 4));
        const float32x4_t v2 = neon_ftz_clamp(vld1q_f32(in_xyzw + (i + 2) * 4));
        const float32x4_t v3 = neon_ftz_clamp(vld1q_f32(in_xyzw + (i + 3) * 4));

        float32x4_t r0 = neon_ftz_clamp(vmulq_laneq_f32(c0, v0, 0));
        float32x4_t r1 = neon_ftz_clamp(vmulq_laneq_f32(c0, v1, 0));
        float32x4_t r2 = neon_ftz_clamp(vmulq_laneq_f32(c0, v2, 0));
        float32x4_t r3 = neon_ftz_clamp(vmulq_laneq_f32(c0, v3, 0));

        r0 = neon_ftz_clamp(vaddq_f32(r0, neon_ftz_clamp(vmulq_laneq_f32(c1, v0, 1))));
        r1 = neon_ftz_clamp(vaddq_f32(r1, neon_ftz_clamp(vmulq_laneq_f32(c1, v1, 1))));
        r2 = neon_ftz_clamp(vaddq_f32(r2, neon_ftz_clamp(vmulq_laneq_f32(c1, v2, 1))));
        r3 = neon_ftz_clamp(vaddq_f32(r3, neon_ftz_clamp(vmulq_laneq_f32(c1, v3, 1))));

        r0 = neon_ftz_clamp(vaddq_f32(r0, neon_ftz_clamp(vmulq_laneq_f32(c2, v0, 2))));
        r1 = neon_ftz_clamp(vaddq_f32(r1, neon_ftz_clamp(vmulq_laneq_f32(c2, v1, 2))));
        r2 = neon_ftz_clamp(vaddq_f32(r2, neon_ftz_clamp(vmulq_laneq_f32(c2, v2, 2))));
        r3 = neon_ftz_clamp(vaddq_f32(r3, neon_ftz_clamp(vmulq_laneq_f32(c2, v3, 2))));

        r0 = neon_ftz_clamp(vaddq_f32(r0, neon_ftz_clamp(vmulq_laneq_f32(c3, v0, 3))));
        r1 = neon_ftz_clamp(vaddq_f32(r1, neon_ftz_clamp(vmulq_laneq_f32(c3, v1, 3))));
        r2 = neon_ftz_clamp(vaddq_f32(r2, neon_ftz_clamp(vmulq_laneq_f32(c3, v2, 3))));
        r3 = neon_ftz_clamp(vaddq_f32(r3, neon_ftz_clamp(vmulq_laneq_f32(c3, v3, 3))));

        vst1q_f32(out_xyzw + (i + 0) * 4, r0);
        vst1q_f32(out_xyzw + (i + 1) * 4, r1);
        vst1q_f32(out_xyzw + (i + 2) * 4, r2);
        vst1q_f32(out_xyzw + (i + 3) * 4, r3);
    }
    for (; i < vertex_count; ++i) {
        const float32x4_t v = neon_ftz_clamp(vld1q_f32(in_xyzw + i * 4));
        float32x4_t r = neon_ftz_clamp(vmulq_laneq_f32(c0, v, 0));
        r = neon_ftz_clamp(vaddq_f32(r, neon_ftz_clamp(vmulq_laneq_f32(c1, v, 1))));
        r = neon_ftz_clamp(vaddq_f32(r, neon_ftz_clamp(vmulq_laneq_f32(c2, v, 2))));
        r = neon_ftz_clamp(vaddq_f32(r, neon_ftz_clamp(vmulq_laneq_f32(c3, v, 3))));
        vst1q_f32(out_xyzw + i * 4, r);
    }
#else
    for (size_t i = 0; i < vertex_count; ++i) {
        const float* v = in_xyzw + i * 4;
        float* o = out_xyzw + i * 4;
        for (int row = 0; row < 4; ++row) {
            float acc = ps2_mul_f32(mat4x4_col_major[0 * 4 + row], v[0]);
            acc = ps2_add_f32(acc, ps2_mul_f32(mat4x4_col_major[1 * 4 + row], v[1]));
            acc = ps2_add_f32(acc, ps2_mul_f32(mat4x4_col_major[2 * 4 + row], v[2]));
            acc = ps2_add_f32(acc, ps2_mul_f32(mat4x4_col_major[3 * 4 + row], v[3]));
            o[row] = acc;
        }
    }
#endif
}

void ps2_mmi_paddw_batch(
    const int32_t* a,
    const int32_t* b,
    int32_t* out,
    size_t quad_count) {
#ifdef __aarch64__
    size_t i = 0;
    for (; i + 4 <= quad_count; i += 4) {
        int32x4_t a0 = vld1q_s32(a + (i + 0) * 4);
        int32x4_t b0 = vld1q_s32(b + (i + 0) * 4);
        int32x4_t a1 = vld1q_s32(a + (i + 1) * 4);
        int32x4_t b1 = vld1q_s32(b + (i + 1) * 4);
        int32x4_t a2 = vld1q_s32(a + (i + 2) * 4);
        int32x4_t b2 = vld1q_s32(b + (i + 2) * 4);
        int32x4_t a3 = vld1q_s32(a + (i + 3) * 4);
        int32x4_t b3 = vld1q_s32(b + (i + 3) * 4);
        vst1q_s32(out + (i + 0) * 4, vaddq_s32(a0, b0));
        vst1q_s32(out + (i + 1) * 4, vaddq_s32(a1, b1));
        vst1q_s32(out + (i + 2) * 4, vaddq_s32(a2, b2));
        vst1q_s32(out + (i + 3) * 4, vaddq_s32(a3, b3));
    }
    for (; i < quad_count; ++i) {
        vst1q_s32(out + i * 4, vaddq_s32(vld1q_s32(a + i * 4), vld1q_s32(b + i * 4)));
    }
#else
    for (size_t i = 0; i < quad_count * 4; ++i) {
        out[i] = static_cast<int32_t>(static_cast<uint32_t>(a[i]) + static_cast<uint32_t>(b[i]));
    }
#endif
}

void ps2_mmi_pmaxw_batch(
    const int32_t* a,
    const int32_t* b,
    int32_t* out,
    size_t quad_count) {
#ifdef __aarch64__
    size_t i = 0;
    for (; i + 4 <= quad_count; i += 4) {
        int32x4_t a0 = vld1q_s32(a + (i + 0) * 4);
        int32x4_t b0 = vld1q_s32(b + (i + 0) * 4);
        int32x4_t a1 = vld1q_s32(a + (i + 1) * 4);
        int32x4_t b1 = vld1q_s32(b + (i + 1) * 4);
        int32x4_t a2 = vld1q_s32(a + (i + 2) * 4);
        int32x4_t b2 = vld1q_s32(b + (i + 2) * 4);
        int32x4_t a3 = vld1q_s32(a + (i + 3) * 4);
        int32x4_t b3 = vld1q_s32(b + (i + 3) * 4);
        vst1q_s32(out + (i + 0) * 4, vmaxq_s32(a0, b0));
        vst1q_s32(out + (i + 1) * 4, vmaxq_s32(a1, b1));
        vst1q_s32(out + (i + 2) * 4, vmaxq_s32(a2, b2));
        vst1q_s32(out + (i + 3) * 4, vmaxq_s32(a3, b3));
    }
    for (; i < quad_count; ++i) {
        vst1q_s32(out + i * 4, vmaxq_s32(vld1q_s32(a + i * 4), vld1q_s32(b + i * 4)));
    }
#else
    for (size_t i = 0; i < quad_count * 4; ++i) {
        out[i] = a[i] > b[i] ? a[i] : b[i];
    }
#endif
}

void ps2_vu_skin_blend4(
    const float* mat_a_4x4,
    const float* mat_b_4x4,
    const float* in_xyzw,
    const float* weights_ab,
    float* out_xyzw,
    size_t vertex_count) {
    for (size_t i = 0; i < vertex_count; ++i) {
        float ta[4]{};
        float tb[4]{};
        ps2_vec4_mat4_transform_batch4(mat_a_4x4, in_xyzw + i * 4, ta, 1);
        ps2_vec4_mat4_transform_batch4(mat_b_4x4, in_xyzw + i * 4, tb, 1);
        const float wa = weights_ab[i * 2 + 0];
        const float wb = weights_ab[i * 2 + 1];
        for (int k = 0; k < 4; ++k) {
            out_xyzw[i * 4 + k] = ps2_add_f32(ps2_mul_f32(ta[k], wa), ps2_mul_f32(tb[k], wb));
        }
    }
}

void ps2_rgba8_alpha_minmax(
    const uint8_t* rgba,
    size_t pixels,
    uint8_t* out_lo,
    uint8_t* out_hi) {
    uint8_t lo = 255;
    uint8_t hi = 0;
    size_t i = 0;
#ifdef __aarch64__
    if (pixels >= 16) {
        uint8x16_t vlo = vdupq_n_u8(255);
        uint8x16_t vhi = vdupq_n_u8(0);
        for (; i + 16 <= pixels; i += 16) {
            uint8x16x4_t px = vld4q_u8(rgba + i * 4);
            vlo = vminq_u8(vlo, px.val[3]);
            vhi = vmaxq_u8(vhi, px.val[3]);
        }
        lo = vminvq_u8(vlo);
        hi = vmaxvq_u8(vhi);
    }
#endif
    for (; i < pixels; ++i) {
        const uint8_t a = rgba[i * 4 + 3];
        if (a < lo) lo = a;
        if (a > hi) hi = a;
    }
    *out_lo = lo;
    *out_hi = hi;
}

namespace {
const OptKernelEntry kRegistry[] = {
    {0x208DAC72F8FBB476ULL, "ps2_vec4_mat4_transform_batch4", reinterpret_cast<void (*)()>(&ps2_vec4_mat4_transform_batch4)},
    {0x32DD8BC221D13FF5ULL, "ps2_vu_skin_blend4", reinterpret_cast<void (*)()>(&ps2_vu_skin_blend4)},
    {0xA5A5123456780001ULL, "ps2_mmi_paddw_batch", reinterpret_cast<void (*)()>(&ps2_mmi_paddw_batch)},
    {0xA5A5123456780002ULL, "ps2_mmi_pmaxw_batch", reinterpret_cast<void (*)()>(&ps2_mmi_pmaxw_batch)},
    {0xA5A5123456780003ULL, "ps2_rgba8_alpha_minmax", reinterpret_cast<void (*)()>(&ps2_rgba8_alpha_minmax)},
};
} // namespace

const OptKernelEntry* lookup_opt_kernel(uint64_t hash_id) {
    for (const auto& entry : kRegistry) {
        if (entry.hash_id == hash_id) {
            return &entry;
        }
    }
    return nullptr;
}

size_t opt_kernel_count() {
    return sizeof(kRegistry) / sizeof(kRegistry[0]);
}

} // namespace ps2::opt_kernels
