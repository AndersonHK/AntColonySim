#pragma once

#include <vulkan/vulkan_core.h>

#include <vector>

namespace antcolonysim {

// The host owns the window and outlives its presenter. The presenter owns the
// Vulkan surface and destroys it before releasing this loader adapter.
class VulkanSurface {
public:
    virtual ~VulkanSurface() = default;
    [[nodiscard]] virtual PFN_vkGetInstanceProcAddr loader() const noexcept = 0;
    [[nodiscard]] virtual std::vector<const char*> extensions() const = 0;
    [[nodiscard]] virtual VkSurfaceKHR create(VkInstance instance) const = 0;
    [[nodiscard]] virtual VkExtent2D drawableExtent() const noexcept = 0;

    // The default keeps platform surface creation on the host thread. Win32
    // permits an explicit worker-side rebuild when the driver loses the surface.
    [[nodiscard]] virtual bool canRecreateOnWorker() const noexcept { return false; }
};

} // namespace antcolonysim
