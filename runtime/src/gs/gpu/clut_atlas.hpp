#pragma once

// Ring-buffered 2D CLUT palette atlas (Phase 3 M2.2).
// Packs 16-entry (4-bit) and 256-entry (8-bit) GS palettes into persistent 2D atlas rows
// indexed by row ID so palette changes do not split hardware draw batches.

#include <array>
#include <cstdint>
#include <vector>

namespace ps2::gs::gpu {

struct ClutKey {
    std::uint32_t cbp = 0;
    std::uint32_t cpsm = 0;
    std::uint32_t csa = 0;
    bool is8 = false;

    bool operator==(const ClutKey &o) const {
        return cbp == o.cbp && cpsm == o.cpsm && csa == o.csa && is8 == o.is8;
    }
};

class ClutAtlas {
public:
    static constexpr std::uint16_t kMaxRows = 1024;
    static constexpr std::uint32_t kEntriesPerRow = 256;

    ClutAtlas();

    void reset();

    // Returns persistent atlas row_id [0..kMaxRows-1]. Sets hit=true if (key, page_epoch) matched.
    std::uint16_t acquire(const ClutKey &key, std::uint64_t page_epoch,
                          const std::uint32_t *rgba_entries, std::uint32_t count, bool &hit);

    void invalidate_vram_range(std::uint32_t cbp_start, std::uint32_t cbp_end);

    const std::uint32_t *row_data(std::uint16_t row) const {
        return &pixels_[static_cast<std::size_t>(row % kMaxRows) * kEntriesPerRow];
    }

    std::uint64_t hits() const { return hits_; }
    std::uint64_t misses() const { return misses_; }
    std::uint64_t evictions() const { return evictions_; }

private:
    struct Slot {
        bool valid = false;
        ClutKey key{};
        std::uint64_t page_epoch = 0;
    };

    std::array<Slot, kMaxRows> slots_{};
    std::vector<std::uint32_t> pixels_;
    std::uint16_t cursor_ = 0;
    std::uint64_t hits_ = 0;
    std::uint64_t misses_ = 0;
    std::uint64_t evictions_ = 0;
};

}  // namespace ps2::gs::gpu
