#include "hd_textures.hpp"

#include <unordered_map>

namespace ps2::hle {

struct HdTextureRegistry::Impl {
    std::unordered_map<std::uint64_t, HdTextureEntry> map;
};

HdTextureRegistry::HdTextureRegistry(std::size_t max_budget_bytes)
    : max_budget_bytes_(max_budget_bytes), impl_(new Impl()) {}

HdTextureRegistry::~HdTextureRegistry() {
    delete impl_;
}

void HdTextureRegistry::reset(const std::string &game_id) {
    impl_->map.clear();
    bytes_committed_ = 0;
    hits_ = 0;
    misses_ = 0;
    base_dir_ = game_id.empty()
        ? ""
        : ("sdmc:/switch/ps22switch/textures/" + game_id + "/");
}

bool HdTextureRegistry::register_replacement(
    std::uint64_t tex_hash, std::uint32_t width, std::uint32_t height,
    std::size_t byte_size, const std::string &rel_name) {
    if (tex_hash == 0 || byte_size == 0 || rel_name.empty()) return false;
    if (bytes_committed_ + byte_size > max_budget_bytes_) return false;
    HdTextureEntry e{};
    e.tex_hash = tex_hash;
    e.width = width;
    e.height = height;
    e.byte_size = byte_size;
    e.path = base_dir_ + rel_name;
    auto [it, inserted] = impl_->map.emplace(tex_hash, std::move(e));
    if (!inserted) return false;
    bytes_committed_ += byte_size;
    return true;
}

const HdTextureEntry *HdTextureRegistry::find(std::uint64_t tex_hash) const {
    auto it = impl_->map.find(tex_hash);
    if (it == impl_->map.end()) {
        ++misses_;
        return nullptr;
    }
    ++hits_;
    return &it->second;
}

std::size_t HdTextureRegistry::entry_count() const {
    return impl_->map.size();
}

}  // namespace ps2::hle
