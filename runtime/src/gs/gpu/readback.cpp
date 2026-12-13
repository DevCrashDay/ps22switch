#include "readback.hpp"

#include <algorithm>
#include <cstring>

namespace ps2::gs::gpu {

void ReadbackController::reset() {
    ring_[0].clear();
    ring_[1].clear();
    front_ = 0;
    has_front_ = false;
    shadow_rects_.clear();
    sync_calls_ = async_hits_ = shadow_probes_ = bypassed_ = 0;
}

void ReadbackController::begin_frame() {
    shadow_rects_.clear();
}

void ReadbackController::record_shadow_rect(int x0, int y0, int x1, int y1, std::uint32_t rgba) {
    shadow_rects_.push_back(ShadowRect{std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1), rgba});
}

void ReadbackController::execute(ps2::config::ReadbackMode mode, std::uint8_t *dst, std::uint32_t offset,
                                 std::uint32_t bytes, int probe_x, int probe_y, int probe_w, int probe_h,
                                 const SyncFn &sync_fn) {
    if (!dst || bytes == 0) return;

    switch (mode) {
        case ps2::config::ReadbackMode::Disabled:
            ++bypassed_;
            return;

        case ps2::config::ReadbackMode::ShadowProbe: {
            if (probe_w > 0 && probe_h > 0 && probe_w <= 16 && probe_h <= 16 &&
                bytes >= static_cast<std::uint32_t>(probe_w * probe_h * 4)) {
                ++shadow_probes_;
                auto *out = reinterpret_cast<std::uint32_t *>(dst + offset);
                for (int dy = 0; dy < probe_h; ++dy) {
                    const int py = probe_y + dy;
                    for (int dx = 0; dx < probe_w; ++dx) {
                        const int px = probe_x + dx;
                        std::uint32_t val = 0;
                        for (const auto &r : shadow_rects_) {
                            if (px >= r.x0 && px < r.x1 && py >= r.y0 && py < r.y1) val = r.rgba;
                        }
                        out[dy * probe_w + dx] = val;
                    }
                }
                return;
            }
            if (sync_fn) {
                ++sync_calls_;
                sync_fn(dst, offset, bytes);
            }
            return;
        }

        case ps2::config::ReadbackMode::Unsynchronized: {
            const int back = front_ ^ 1;
            if (ring_[back].size() < bytes) ring_[back].resize(bytes, 0);
            if (has_front_ && ring_[front_].size() >= bytes) {
                std::memcpy(dst + offset, ring_[front_].data(), bytes);
                ++async_hits_;
            }
            // Capture into back slot for the next frame's readback.
            if (sync_fn) sync_fn(ring_[back].data(), 0, bytes);
            front_ = back;
            has_front_ = true;
            return;
        }

        case ps2::config::ReadbackMode::Accurate:
        default:
            if (sync_fn) {
                ++sync_calls_;
                sync_fn(dst, offset, bytes);
            }
            return;
    }
}

}  // namespace ps2::gs::gpu
