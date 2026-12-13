#include "dirty_pages.hpp"

#include <algorithm>

namespace ps2::gs::gpu {

void DirtyPageTracker::reset() {
    stamp_ = 1;
    vram_epochs_.fill(1);
    ee_epochs_.fill(1);
}

void DirtyPageTracker::mark_vram_range(std::uint32_t byte_off, std::uint32_t bytes) {
    if (bytes == 0) return;
    const std::uint32_t start = byte_off & (kVramBytes - 1u);
    const std::uint32_t span = std::min(bytes, kVramBytes);
    const std::uint32_t p0 = start >> kPageShift;
    const std::uint32_t p1 = ((start + span - 1u) & (kVramBytes - 1u)) >> kPageShift;
    const std::uint64_t next = ++stamp_;
    if (p0 <= p1) {
        for (std::uint32_t p = p0; p <= p1; ++p) vram_epochs_[p] = next;
    } else {
        for (std::uint32_t p = p0; p < kVramPages; ++p) vram_epochs_[p] = next;
        for (std::uint32_t p = 0; p <= p1; ++p) vram_epochs_[p] = next;
    }
}

void DirtyPageTracker::mark_ee_range(std::uint32_t addr, std::uint32_t bytes) {
    if (bytes == 0) return;
    const std::uint32_t start = addr & (kEeBytes - 1u);
    const std::uint32_t span = std::min(bytes, kEeBytes);
    const std::uint32_t p0 = start >> kPageShift;
    const std::uint32_t p1 = ((start + span - 1u) & (kEeBytes - 1u)) >> kPageShift;
    const std::uint64_t next = ++stamp_;
    if (p0 <= p1) {
        for (std::uint32_t p = p0; p <= p1; ++p) ee_epochs_[p] = next;
    } else {
        for (std::uint32_t p = p0; p < kEePages; ++p) ee_epochs_[p] = next;
        for (std::uint32_t p = 0; p <= p1; ++p) ee_epochs_[p] = next;
    }
}

std::uint64_t DirtyPageTracker::vram_range_epoch(std::uint32_t byte_off, std::uint32_t bytes) const {
    if (bytes == 0) return 0;
    const std::uint32_t start = byte_off & (kVramBytes - 1u);
    const std::uint32_t span = std::min(bytes, kVramBytes);
    const std::uint32_t p0 = start >> kPageShift;
    const std::uint32_t p1 = ((start + span - 1u) & (kVramBytes - 1u)) >> kPageShift;
    std::uint64_t h = 14695981039346656037ull;
    const auto mix = [&](std::uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    if (p0 <= p1) {
        for (std::uint32_t p = p0; p <= p1; ++p) mix(vram_epochs_[p]);
    } else {
        for (std::uint32_t p = p0; p < kVramPages; ++p) mix(vram_epochs_[p]);
        for (std::uint32_t p = 0; p <= p1; ++p) mix(vram_epochs_[p]);
    }
    return h;
}

std::uint64_t DirtyPageTracker::ee_range_epoch(std::uint32_t addr, std::uint32_t bytes) const {
    if (bytes == 0) return 0;
    const std::uint32_t start = addr & (kEeBytes - 1u);
    const std::uint32_t span = std::min(bytes, kEeBytes);
    const std::uint32_t p0 = start >> kPageShift;
    const std::uint32_t p1 = ((start + span - 1u) & (kEeBytes - 1u)) >> kPageShift;
    std::uint64_t h = 14695981039346656037ull;
    const auto mix = [&](std::uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    if (p0 <= p1) {
        for (std::uint32_t p = p0; p <= p1; ++p) mix(ee_epochs_[p]);
    } else {
        for (std::uint32_t p = p0; p < kEePages; ++p) mix(ee_epochs_[p]);
        for (std::uint32_t p = 0; p <= p1; ++p) mix(ee_epochs_[p]);
    }
    return h;
}

std::uint64_t DirtyPageTracker::fnv1a_range(const void *data, std::uint32_t bytes) {
    const auto *p = static_cast<const std::uint8_t *>(data);
    std::uint64_t h = 14695981039346656037ull;
    for (std::uint32_t i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

}  // namespace ps2::gs::gpu
