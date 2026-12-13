// Phase 4 Milestone 2: GPU Backend Abstraction & dksh_manifest Host Gate.

#include "gpu_backend.hpp"
#include "deko/dksh_manifest.hpp"

#include <cstdio>
#include <cstring>
#include <string>

int main() {
    constexpr auto caps = ps2::gs::gpu::active_backend_caps();
    static_assert(caps.name != nullptr, "BackendCaps name must be non-null");

    using namespace ps2::gs::gpu::deko;
    if (kDkshManifestCount != 32) {
        std::fprintf(stderr, "FAIL: expected 32 dksh manifest entries, got %zu\n", kDkshManifestCount);
        return 1;
    }

    int hw_spills = 0;
    bool found_hw_vs = false;
    bool found_hw_fs = false;
    for (std::size_t i = 0; i < kDkshManifestCount; ++i) {
        const auto &e = kDkshManifest[i];
        if (!e.name || !e.stage || !e.sha256 || std::strlen(e.sha256) != 64 || e.code_words < 16) {
            std::fprintf(stderr, "FAIL: invalid manifest entry %zu\n", i);
            return 1;
        }
        std::string name(e.name);
        std::string stage(e.stage);
        if (name.rfind("hw_", 0) == 0 && (stage == "vert" || stage == "frag")) {
            if (e.per_warp_scratch != 0) {
                std::fprintf(stderr, "FAIL: %s spilled %u bytes\n", e.name, e.per_warp_scratch);
                ++hw_spills;
            }
        }
        if (name == "hw_vs") found_hw_vs = true;
        if (name == "hw_fs") found_hw_fs = true;
    }

    if (!found_hw_vs || !found_hw_fs || hw_spills != 0) {
        std::fprintf(stderr, "FAIL: missing core hw shaders or spills=%d\n", hw_spills);
        return 1;
    }

    std::printf("phase4_m2: PASS (backend=%s, dksh_manifest=%zu, hw_spills=0)\n",
                caps.name, kDkshManifestCount);
    return 0;
}
