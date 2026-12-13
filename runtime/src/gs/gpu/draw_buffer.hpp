#pragma once

// PCSX2 2.8-style draw buffering & upload hoisting (Phase 3 M2.1).
// Buffers compatible consecutive GS primitives (including across CLUT palette changes when
// atlas-indexed) and hoists non-overlapping texture uploads ahead of the draw batch.

#include <cstdint>
#include <vector>

namespace ps2::gs::gpu {

struct BufferedDraw {
    std::uint32_t fbp = 0;
    std::uint32_t zbp = 0;
    std::uint32_t state_key = 0;
    std::uint16_t clut_row = 0;
    std::uint32_t first_vert = 0;
    std::uint32_t vert_count = 0;
    std::uint64_t read_page_mask = 0;
    std::uint64_t write_page_mask = 0;
};

struct PendingUpload {
    std::uint32_t id = 0;
    std::uint64_t page_mask = 0;
};

struct DrawBufferStats {
    std::uint64_t draw_calls_raw = 0;
    std::uint64_t draw_calls_coalesced = 0;
    std::uint64_t barriers_raw = 0;
    std::uint64_t barriers_coalesced = 0;
    std::uint64_t uploads_hoisted = 0;
    std::uint64_t compute_syncs = 0;

    double draw_reduction_pct() const {
        if (!draw_calls_raw) return 0.0;
        return 100.0 * static_cast<double>(draw_calls_raw - draw_calls_coalesced) /
               static_cast<double>(draw_calls_raw);
    }

    double barrier_reduction_pct() const {
        if (!barriers_raw) return 0.0;
        return 100.0 * static_cast<double>(barriers_raw - barriers_coalesced) /
               static_cast<double>(barriers_raw);
    }
};

class DrawBuffer {
public:
    void reset() {
        draws_.clear();
        hoisted_uploads_.clear();
        batch_read_pages_ = 0;
        batch_write_pages_ = 0;
        stats_ = DrawBufferStats{};
    }

    void push_draw(const BufferedDraw &d) {
        ++stats_.draw_calls_raw;
        if (!draws_.empty()) {
            BufferedDraw &last = draws_.back();
            const bool same_target_state =
                (last.fbp == d.fbp && last.zbp == d.zbp && last.state_key == d.state_key);
            const bool contiguous_verts = (last.first_vert + last.vert_count == d.first_vert);
            const bool no_self_hazard = ((d.read_page_mask & batch_write_pages_) == 0);
            if (same_target_state && contiguous_verts && no_self_hazard) {
                last.vert_count += d.vert_count;
                last.read_page_mask |= d.read_page_mask;
                last.write_page_mask |= d.write_page_mask;
                batch_read_pages_ |= d.read_page_mask;
                batch_write_pages_ |= d.write_page_mask;
                return;
            }
        }
        draws_.push_back(d);
        batch_read_pages_ |= d.read_page_mask;
        batch_write_pages_ |= d.write_page_mask;
        ++stats_.draw_calls_coalesced;
    }

    void push_upload(const PendingUpload &u) {
        ++stats_.barriers_raw;
        const std::uint64_t touched = batch_read_pages_ | batch_write_pages_;
        if ((u.page_mask & touched) == 0) {
            // Non-overlapping upload: hoist ahead of the buffered draw batch with zero barrier split.
            hoisted_uploads_.push_back(u);
            ++stats_.uploads_hoisted;
            return;
        }
        flush();
        ++stats_.barriers_coalesced;
        hoisted_uploads_.push_back(u);
    }

    void note_compute_sync() { ++stats_.compute_syncs; }

    void flush() {
        hoisted_uploads_.clear();
        draws_.clear();
        batch_read_pages_ = 0;
        batch_write_pages_ = 0;
    }

    const std::vector<BufferedDraw> &draws() const { return draws_; }
    const std::vector<PendingUpload> &hoisted_uploads() const { return hoisted_uploads_; }
    const DrawBufferStats &stats() const { return stats_; }

private:
    std::vector<BufferedDraw> draws_;
    std::vector<PendingUpload> hoisted_uploads_;
    std::uint64_t batch_read_pages_ = 0;
    std::uint64_t batch_write_pages_ = 0;
    DrawBufferStats stats_{};
};

}  // namespace ps2::gs::gpu
