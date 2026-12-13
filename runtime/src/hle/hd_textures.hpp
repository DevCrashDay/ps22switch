#pragma once

// Phase 4 M4.3: Clean-Room External HD Texture Pack Registry.
// Resolves replacement textures from sdmc:/switch/ps22switch/textures/<game_id>/
// by 64-bit texture hash within a bounded memory budget.

#include <cstddef>
#include <cstdint>
#include <string>

namespace ps2::hle {

struct HdTextureEntry {
    std::uint64_t tex_hash = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::size_t byte_size = 0;
    std::string path;
};

class HdTextureRegistry {
public:
    explicit HdTextureRegistry(std::size_t max_budget_bytes = 512ull * 1024ull * 1024ull);

    void reset(const std::string &game_id = "");
    bool register_replacement(std::uint64_t tex_hash, std::uint32_t width, std::uint32_t height,
                              std::size_t byte_size, const std::string &rel_name);
    const HdTextureEntry *find(std::uint64_t tex_hash) const;

    std::size_t entry_count() const;
    std::size_t bytes_committed() const { return bytes_committed_; }
    std::size_t max_budget_bytes() const { return max_budget_bytes_; }
    std::uint64_t hits() const { return hits_; }
    std::uint64_t misses() const { return misses_; }

private:
    std::size_t max_budget_bytes_;
    std::size_t bytes_committed_ = 0;
    std::string base_dir_;
    mutable std::uint64_t hits_ = 0;
    mutable std::uint64_t misses_ = 0;
    struct Impl;
    Impl *impl_ = nullptr;

public:
    ~HdTextureRegistry();
};

}  // namespace ps2::hle
