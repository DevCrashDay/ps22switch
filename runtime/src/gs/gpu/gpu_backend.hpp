#pragma once

// Clean GPU backend capability abstraction (Phase 4 M2.1).
// Allows Switch builds to target native deko3d (dk3d) or Mesa NVK (vk)
// behind PS2_SWITCH_GPU_BACKEND=dk3d|nvk.

#include <cstdint>

namespace ps2::gs::gpu {

enum class BackendKind : std::uint8_t {
    Deko3d = 0,
    VulkanNvk = 1,
    WgpuNative = 2,
    Software = 3,
};

struct BackendCaps {
    BackendKind kind = BackendKind::Software;
    const char *name = "software";
    bool zero_runtime_shader_compile = false;
    bool supports_early_z_zcull = false;
    bool requires_explicit_fence_flush_on_readback = false;
};

inline constexpr BackendCaps active_backend_caps() {
#if defined(PS2_DEKO3D_RENDER)
    return {BackendKind::Deko3d, "deko3d", true, true, true};
#elif defined(PS2_VULKAN)
    return {BackendKind::VulkanNvk, "vulkan_nvk", false, true, true};
#elif defined(PS2_GPU)
    return {BackendKind::WgpuNative, "wgpu_native", false, true, true};
#else
    return {BackendKind::Software, "software", true, false, false};
#endif
}

}  // namespace ps2::gs::gpu
