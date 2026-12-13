#pragma once

// Tiered READ_FIFO hardware download modes (Phase 3 M2.4):
//   Accurate:       full synchronous GPU-to-CPU readback
//   Unsynchronized: 1-frame-lagged 2-slot ring readback (0 GPU stall)
//   ShadowProbe:    CPU-side lightweight 1x1..16x16 occlusion probe rasterizer
//   Disabled:       immediate bypass

#include "../../config.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace ps2::gs::gpu {

struct ShadowRect {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::uint32_t rgba = 0;
};

class ReadbackController {
public:
    using SyncFn = std::function<void(std::uint8_t *dst, std::uint32_t offset, std::uint32_t bytes)>;

    void reset();

    void begin_frame();
    void record_shadow_rect(int x0, int y0, int x1, int y1, std::uint32_t rgba);

    // Executes a readback according to mode. For ShadowProbe, if w <= 16 && h <= 16, answers
    // purely on CPU without calling sync_fn; larger transfers fall back to sync_fn.
    void execute(ps2::config::ReadbackMode mode, std::uint8_t *dst, std::uint32_t offset,
                 std::uint32_t bytes, int probe_x, int probe_y, int probe_w, int probe_h,
                 const SyncFn &sync_fn);

    std::uint64_t sync_calls() const { return sync_calls_; }
    std::uint64_t async_hits() const { return async_hits_; }
    std::uint64_t shadow_probes() const { return shadow_probes_; }
    std::uint64_t bypassed() const { return bypassed_; }

private:
    std::vector<std::uint8_t> ring_[2];
    int front_ = 0;
    bool has_front_ = false;
    std::vector<ShadowRect> shadow_rects_;
    std::uint64_t sync_calls_ = 0;
    std::uint64_t async_hits_ = 0;
    std::uint64_t shadow_probes_ = 0;
    std::uint64_t bypassed_ = 0;
};

}  // namespace ps2::gs::gpu
