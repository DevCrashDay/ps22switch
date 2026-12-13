#include "clut_atlas.hpp"

#include <algorithm>
#include <cstring>

namespace ps2::gs::gpu {

ClutAtlas::ClutAtlas() : pixels_(static_cast<std::size_t>(kMaxRows) * kEntriesPerRow, 0u) {}

void ClutAtlas::reset() {
    for (auto &s : slots_) s = Slot{};
    std::fill(pixels_.begin(), pixels_.end(), 0u);
    cursor_ = 0;
    hits_ = misses_ = evictions_ = 0;
}

std::uint16_t ClutAtlas::acquire(const ClutKey &key, std::uint64_t page_epoch,
                                 const std::uint32_t *rgba_entries, std::uint32_t count, bool &hit) {
    for (std::uint16_t row = 0; row < kMaxRows; ++row) {
        const Slot &s = slots_[row];
        if (s.valid && s.key == key && s.page_epoch == page_epoch) {
            hit = true;
            ++hits_;
            return row;
        }
    }

    hit = false;
    ++misses_;
    const std::uint16_t row = cursor_;
    cursor_ = static_cast<std::uint16_t>((cursor_ + 1u) % kMaxRows);
    if (slots_[row].valid) ++evictions_;

    slots_[row] = Slot{true, key, page_epoch};
    std::uint32_t *dst = &pixels_[static_cast<std::size_t>(row) * kEntriesPerRow];
    const std::uint32_t n = std::min(count, kEntriesPerRow);
    if (rgba_entries && n > 0) std::memcpy(dst, rgba_entries, n * sizeof(std::uint32_t));
    if (n < kEntriesPerRow) std::memset(dst + n, 0, (kEntriesPerRow - n) * sizeof(std::uint32_t));
    return row;
}

void ClutAtlas::invalidate_vram_range(std::uint32_t cbp_start, std::uint32_t cbp_end) {
    for (auto &s : slots_) {
        if (s.valid && s.key.cbp >= cbp_start && s.key.cbp <= cbp_end) {
            s.valid = false;
        }
    }
}

}  // namespace ps2::gs::gpu
