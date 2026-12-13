#pragma once

#include <cstddef>
#include <cstdint>

namespace ps2::opt_kernels {

/// Clean-room hash-dispatched kernel descriptor (zero copyrighted bytes).
struct OptKernelEntry {
    uint64_t hash_id;
    const char* name;
    void (*fn_ptr)();
};

/// Flush denormals to signed zero and clamp Inf/NaN to +-0x7F7FFFFF.
uint32_t ps2_ftz_clamp_u32(uint32_t bits);

/// 4-vertex batched 4x4 column-major matrix * vec4 transform with PS2 FTZ+clamp.
void ps2_vec4_mat4_transform_batch4(
    const float* mat4x4_col_major,
    const float* in_xyzw,
    float* out_xyzw,
    size_t vertex_count);

/// 128-bit (4x int32) wrapping addition across `quad_count` 16-byte vectors.
void ps2_mmi_paddw_batch(
    const int32_t* a,
    const int32_t* b,
    int32_t* out,
    size_t quad_count);

/// 128-bit (4x int32) signed maximum across `quad_count` 16-byte vectors.
void ps2_mmi_pmaxw_batch(
    const int32_t* a,
    const int32_t* b,
    int32_t* out,
    size_t quad_count);

/// 4-vertex batched 2-bone linear blend skinning with PS2 FTZ+clamp.
void ps2_vu_skin_blend4(
    const float* mat_a_4x4,
    const float* mat_b_4x4,
    const float* in_xyzw,
    const float* weights_ab, // [wA0, wB0, wA1, wB1, ...]
    float* out_xyzw,
    size_t vertex_count);

/// Compute min/max alpha byte across `pixels` RGBA8 pixels using AArch64 NEON.
void ps2_rgba8_alpha_minmax(
    const uint8_t* rgba,
    size_t pixels,
    uint8_t* out_lo,
    uint8_t* out_hi);

/// Clean-room hash-dispatched lookup (returns nullptr if not registered).
const OptKernelEntry* lookup_opt_kernel(uint64_t hash_id);

/// Number of registered verified NEON kernels.
size_t opt_kernel_count();

} // namespace ps2::opt_kernels
