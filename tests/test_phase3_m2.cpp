#include "clut_atlas.hpp"
#include "config.hpp"
#include "dirty_pages.hpp"
#include "draw_buffer.hpp"
#include "readback.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace ps2::gs::gpu;

int main() {
    // 1. 4 KiB DirtyPageTracker isolation & unchanged-range skipping.
    DirtyPageTracker pages;
    const std::uint64_t e0 = pages.vram_range_epoch(0x10000, 4096);
    assert(pages.is_vram_unchanged(0x10000, 4096, e0));
    pages.mark_vram_range(0x20000, 4096);  // unrelated page
    assert(pages.is_vram_unchanged(0x10000, 4096, e0));
    pages.mark_vram_range(0x10000, 128);   // overlapping page
    assert(!pages.is_vram_unchanged(0x10000, 4096, e0));

    // 2. Palette-heavy trace: 120 alternating 4-bit/8-bit paletted draws + 40 non-overlapping uploads.
    ClutAtlas atlas;
    DrawBuffer dbuf;
    std::vector<std::uint32_t> pal(256, 0xFF112233u);
    std::uint32_t vert = 0;
    for (int i = 0; i < 120; ++i) {
        const std::uint32_t pal_id = static_cast<std::uint32_t>(i % 4);
        const std::uint32_t cbp = 0x4000u + pal_id * 0x1000u;
        const std::uint64_t ep = pages.vram_range_epoch(cbp, 1024);
        bool hit = false;
        const std::uint16_t row = atlas.acquire(ClutKey{cbp, 0u, 0u, (i % 2) == 0}, ep, pal.data(), 256, hit);
        if ((i % 3) == 0) {
            // Non-overlapping texture upload on page bit 10+ (draw uses bit 0 for read, bit 1 for write).
            dbuf.push_upload(PendingUpload{static_cast<std::uint32_t>(i), 1ull << (10 + (i % 4))});
        }
        dbuf.push_draw(BufferedDraw{0x0u, 0x1000u, 0x42u, row, vert, 6u, 1ull << 0, 1ull << 1});
        vert += 6u;
    }
    dbuf.flush();

    const double hit_rate = 100.0 * static_cast<double>(atlas.hits()) /
                            static_cast<double>(atlas.hits() + atlas.misses());
    const auto &st = dbuf.stats();
    std::printf("M2 sim: clut_hit=%.1f%% draw_red=%.1f%% barrier_red=%.1f%% hoisted=%llu\n",
                hit_rate, st.draw_reduction_pct(), st.barrier_reduction_pct(),
                static_cast<unsigned long long>(st.uploads_hoisted));
    assert(hit_rate > 75.0);
    assert(st.draw_reduction_pct() >= 35.0);
    assert(st.barrier_reduction_pct() >= 35.0);
    assert(st.uploads_hoisted == 40);

    // 3. ReadbackController tiered modes.
    ReadbackController rb;
    std::vector<std::uint8_t> dst(1024, 0);
    int sync_count = 0;
    auto sync_cb = [&](std::uint8_t *out, std::uint32_t off, std::uint32_t bytes) {
        ++sync_count;
        std::memset(out + off, static_cast<int>(0xA0 + sync_count), bytes);
    };

    rb.execute(ps2::config::ReadbackMode::Accurate, dst.data(), 0, 64, 0, 0, 8, 8, sync_cb);
    assert(sync_count == 1 && dst[0] == 0xA1);

    rb.execute(ps2::config::ReadbackMode::Disabled, dst.data(), 0, 64, 0, 0, 8, 8, sync_cb);
    assert(sync_count == 1 && rb.bypassed() == 1);

    rb.begin_frame();
    rb.record_shadow_rect(10, 10, 20, 20, 0xFF00FF00u);
    std::vector<std::uint8_t> probe_buf(8 * 8 * 4, 0);
    rb.execute(ps2::config::ReadbackMode::ShadowProbe, probe_buf.data(), 0,
               static_cast<std::uint32_t>(probe_buf.size()), 12, 12, 8, 8, sync_cb);
    assert(sync_count == 1 && rb.shadow_probes() == 1);
    const std::uint32_t px = *reinterpret_cast<const std::uint32_t *>(probe_buf.data());
    assert(px == 0xFF00FF00u);

    // Unsynchronized: 1st call populates back buffer; 2nd call returns 1st frame's snapshot immediately.
    std::vector<std::uint8_t> async_buf(64, 0);
    rb.execute(ps2::config::ReadbackMode::Unsynchronized, async_buf.data(), 0, 64, 0, 0, 8, 8, sync_cb);
    rb.execute(ps2::config::ReadbackMode::Unsynchronized, async_buf.data(), 0, 64, 0, 0, 8, 8, sync_cb);
    assert(rb.async_hits() == 1 && async_buf[0] == 0xA2);

    std::printf("phase3_m2: PASS\n");
    return 0;
}
