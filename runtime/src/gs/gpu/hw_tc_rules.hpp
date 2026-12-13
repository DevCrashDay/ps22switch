#pragma once

// Clean-room PS2 GS texture-cache & reinterpretation rules (Phase 3 M1.3).
// Covers sub-target RT offset matching (Jak II/3, Burnout 3, Snowblind 1280px right-half),
// Ace Combat 04 MINU=1015 RG-to-RGBA channel shuffle detection, Tri-Ace alpha-stencil
// detection, MSB-packed paletted texture classification (8H/4HL/4HH), and >1x point UV snap.

#include <cmath>
#include <cstdint>

namespace ps2::gs::gpu::tc {

struct SubTargetMatch {
    bool hit = false;
    int sub_x = 0;
    int sub_y = 0;
    bool snowblind_right_half = false;
};

// PS2 GS pixel storage formats (PSM).
inline constexpr std::uint32_t kPsmCt32 = 0x00u;
inline constexpr std::uint32_t kPsmCt24 = 0x01u;
inline constexpr std::uint32_t kPsmCt16 = 0x02u;
inline constexpr std::uint32_t kPsmCt16S = 0x0Au;
inline constexpr std::uint32_t kPsmT8 = 0x13u;
inline constexpr std::uint32_t kPsmT4 = 0x14u;
inline constexpr std::uint32_t kPsmT8H = 0x1Bu;
inline constexpr std::uint32_t kPsmT4HL = 0x24u;
inline constexpr std::uint32_t kPsmT4HH = 0x2Cu;

inline bool is_msb_palette(std::uint32_t tpsm) {
    return tpsm == kPsmT8H || tpsm == kPsmT4HL || tpsm == kPsmT4HH;
}

inline int psm_bpp(std::uint32_t psm) {
    switch (psm) {
        case kPsmCt32:
        case kPsmCt24:
        case kPsmT8H:
        case kPsmT4HL:
        case kPsmT4HH:
            return 32;
        case kPsmCt16:
        case kPsmCt16S:
            return 16;
        case kPsmT8:
            return 8;
        case kPsmT4:
            return 4;
        default:
            return 0;
    }
}

// Sub-target offset matching (`textureInsideRT` + Snowblind 1280px 16-bit right-half rule).
// FBP/TBP are in 2048-byte (64-word) block units; FBW/TBW are in 64-pixel page-width units.
inline SubTargetMatch texture_inside_rt(std::uint32_t tbp, std::uint32_t tbw, std::uint32_t tpsm,
                                        std::uint32_t fbp, std::uint32_t fbw, std::uint32_t fpsm,
                                        int rt_w, int rt_h) {
    SubTargetMatch m{};
    if (rt_w <= 0 || rt_h <= 0 || fbw == 0 || tbp < fbp) return m;

    // Snowblind Engine 1280px 16-bit right-half target: TBP0 = FBP + 0x140 (640px * 2B = 1280B? No: 10 pages * 32 blocks = 320 = 0x140 blocks).
    if ((fpsm == kPsmCt16 || fpsm == kPsmCt16S) && (tpsm == kPsmCt16 || tpsm == kPsmCt16S) && tbp == fbp + 0x140u) {
        m.hit = true;
        m.sub_x = 640;
        m.sub_y = 0;
        m.snowblind_right_half = true;
        return m;
    }

    const int fbpp = psm_bpp(fpsm);
    const int tbpp = psm_bpp(tpsm);
    if (fbpp != tbpp || (fbpp != 32 && fbpp != 16)) return m;
    if (tbw != 0 && tbw != fbw) return m;

    // Block size = 256 bytes; 32-bit page = 64x32 px (32 blocks), 16-bit page = 64x64 px (32 blocks).
    const std::uint32_t diff_blocks = tbp - fbp;
    const int page_h = (fbpp == 32) ? 32 : 64;
    const std::uint32_t blocks_per_row = fbw * 32u;
    if (blocks_per_row == 0) return m;

    const std::uint32_t page_row = diff_blocks / blocks_per_row;
    const std::uint32_t rem_blocks = diff_blocks % blocks_per_row;
    // Within a page row, each 64-px column is 32 blocks; sub-page block offsets map to 8x8 (32bpp) or 16x8 (16bpp) tiles.
    const std::uint32_t page_col = rem_blocks / 32u;
    const std::uint32_t sub_blk = rem_blocks % 32u;

    int sub_x = static_cast<int>(page_col * 64u);
    int sub_y = static_cast<int>(page_row) * page_h;
    if (sub_blk != 0) {
        // 32-bit page has 8x4 blocks of 8x8 px; 16-bit page has 4x8 blocks of 16x8 px.
        if (fbpp == 32) {
            sub_x += static_cast<int>(sub_blk & 7u) * 8;
            sub_y += static_cast<int>(sub_blk >> 3) * 8;
        } else {
            sub_x += static_cast<int>(sub_blk & 3u) * 16;
            sub_y += static_cast<int>(sub_blk >> 2) * 8;
        }
    }

    if (sub_x < rt_w && sub_y < rt_h) {
        m.hit = true;
        m.sub_x = sub_x;
        m.sub_y = sub_y;
    }
    return m;
}

// Ace Combat 04 MINU=1015 RG-to-RGBA region-repeat channel shuffle.
inline bool is_ace_combat_minu_shuffle(std::uint32_t clamp_wm_u, std::uint32_t minu, std::uint32_t tpsm) {
    return clamp_wm_u == 3u && minu == 1015u && (tpsm == kPsmCt32 || tpsm == kPsmCt24);
}

// Tri-Ace alpha-channel stencil volume (alpha-only write with alpha blending enabled).
inline bool is_triace_alpha_stencil(std::uint32_t fbmsk, std::uint32_t fpsm, bool abe) {
    return abe && fpsm == kPsmCt32 && fbmsk == 0x00FFFFFFu;
}

// Integer point-sampling alignment at >1x internal resolution to avoid bloom ghosting / right-edge bands.
inline float snap_point_uv(float u, int tex_size, int scale) {
    if (scale <= 1 || tex_size <= 0) return u;
    const float scaled_dim = static_cast<float>(tex_size * scale);
    return (std::floor(u * static_cast<float>(tex_size) * static_cast<float>(scale)) + 0.5f) / scaled_dim;
}

}  // namespace ps2::gs::gpu::tc
