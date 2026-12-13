#pragma once

// 4 KiB page write-stamp epoch tracker across GS VRAM (4 MiB) and EE RAM (32 MiB)
// (Phase 3 M2.3). Skips redundant re-hashing and re-uploads when page epochs match.

#include <array>
#include <cstdint>

namespace ps2::gs::gpu {

class DirtyPageTracker {
public:
    static constexpr std::uint32_t kPageShift = 12u;
    static constexpr std::uint32_t kPageSize = 1u << kPageShift;  // 4 KiB
    static constexpr std::uint32_t kVramBytes = 4u << 20;         // 4 MiB
    static constexpr std::uint32_t kVramPages = kVramBytes >> kPageShift;
    static constexpr std::uint32_t kEeBytes = 32u << 20;          // 32 MiB
    static constexpr std::uint32_t kEePages = kEeBytes >> kPageShift;

    DirtyPageTracker() { reset(); }

    void reset();

    void mark_vram_range(std::uint32_t byte_off, std::uint32_t bytes);
    void mark_ee_range(std::uint32_t addr, std::uint32_t bytes);

    std::uint64_t vram_range_epoch(std::uint32_t byte_off, std::uint32_t bytes) const;
    std::uint64_t ee_range_epoch(std::uint32_t addr, std::uint32_t bytes) const;

    bool is_vram_unchanged(std::uint32_t byte_off, std::uint32_t bytes, std::uint64_t cached_epoch) const {
        return vram_range_epoch(byte_off, bytes) == cached_epoch;
    }

    static std::uint64_t fnv1a_range(const void *data, std::uint32_t bytes);

private:
    std::uint64_t stamp_ = 1;
    std::array<std::uint64_t, kVramPages> vram_epochs_{};
    std::array<std::uint64_t, kEePages> ee_epochs_{};
};

}  // namespace ps2::gs::gpu
