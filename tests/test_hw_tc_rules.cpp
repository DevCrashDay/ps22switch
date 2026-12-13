#include "hw_tc_rules.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>

namespace tc = ps2::gs::gpu::tc;

int main() {
    // 1. Snowblind 1280px 16-bit right-half target offset (TBP0 = FBP + 0x140).
    {
        const auto m = tc::texture_inside_rt(0x140, 10, tc::kPsmCt16, 0x0, 10, tc::kPsmCt16, 1280, 448);
        assert(m.hit && m.snowblind_right_half && m.sub_x == 640 && m.sub_y == 0);
    }
    // 2. General sub-target offset matching (Jak II/3 eyes / Burnout 3 skies): 32bpp, 1 page right (+32 blocks) and 1 page down (+fbw*32 blocks).
    {
        const auto m = tc::texture_inside_rt(0x100 + 320 + 32, 10, tc::kPsmCt32, 0x100, 10, tc::kPsmCt32, 640, 448);
        assert(m.hit && !m.snowblind_right_half && m.sub_x == 64 && m.sub_y == 32);
    }
    // 3. Out-of-bounds TBP does not falsely match.
    {
        const auto m = tc::texture_inside_rt(0x100 + 20 * 320, 10, tc::kPsmCt32, 0x100, 10, tc::kPsmCt32, 640, 448);
        assert(!m.hit);
    }
    // 4. MSB-packed paletted textures (8H, 4HL, 4HH).
    assert(tc::is_msb_palette(tc::kPsmT8H));
    assert(tc::is_msb_palette(tc::kPsmT4HL));
    assert(tc::is_msb_palette(tc::kPsmT4HH));
    assert(!tc::is_msb_palette(tc::kPsmT8));
    // 5. Ace Combat 04 MINU=1015 RG-to-RGBA shuffle.
    assert(tc::is_ace_combat_minu_shuffle(3, 1015, tc::kPsmCt32));
    assert(!tc::is_ace_combat_minu_shuffle(2, 1015, tc::kPsmCt32));
    // 6. Tri-Ace alpha-channel stencil volume.
    assert(tc::is_triace_alpha_stencil(0x00FFFFFFu, tc::kPsmCt32, true));
    assert(!tc::is_triace_alpha_stencil(0u, tc::kPsmCt32, true));
    // 7. Integer point-sampling alignment at >1x scale.
    {
        const float u1 = tc::snap_point_uv(0.25f, 64, 1);
        assert(std::fabs(u1 - 0.25f) < 1e-6f);
        const float u2 = tc::snap_point_uv(0.251f, 64, 2);
        assert(std::fabs(u2 - (32.5f / 128.0f)) < 1e-6f);
    }
    std::printf("hw_tc_rules: all checks passed\n");
    return 0;
}
