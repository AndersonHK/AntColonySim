#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#include "VulkanSurface.h"
#include "../../native/VulkanSurface.h"

#include <vulkan/vulkan.h>

#include <bit>
#include <stdexcept>

namespace antcolonysim {
namespace {

class Win32VulkanSurface final : public VulkanSurface {
public:
    explicit Win32VulkanSurface(HWND window) : window_(window) {
        library_ = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library_)
            throw std::runtime_error("The Windows Vulkan loader is unavailable");
    }
    ~Win32VulkanSurface() override { FreeLibrary(library_); }

    PFN_vkGetInstanceProcAddr loader() const noexcept override {
        return std::bit_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(library_, "vkGetInstanceProcAddr"));
    }
    std::vector<const char*> extensions() const override {
        return {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    }
    VkSurfaceKHR create(VkInstance instance) const override {
        const auto create = std::bit_cast<PFN_vkCreateWin32SurfaceKHR>(loader()(instance, "vkCreateWin32SurfaceKHR"));
        if (!create)
            throw std::runtime_error("Vulkan Win32 surface support is unavailable");
        VkWin32SurfaceCreateInfoKHR info{};
        info.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
        info.hinstance = GetModuleHandleW(nullptr);
        info.hwnd = window_;
        VkSurfaceKHR surface{};
        if (create(instance, &info, nullptr, &surface) != VK_SUCCESS)
            throw std::runtime_error("Vulkan could not create the Win32 surface");
        return surface;
    }
    VkExtent2D drawableExtent() const noexcept override {
        RECT client{};
        if (IsIconic(window_) || !GetClientRect(window_, &client) || client.right <= 0 || client.bottom <= 0)
            return {};
        return {static_cast<std::uint32_t>(client.right), static_cast<std::uint32_t>(client.bottom)};
    }
    bool canRecreateOnWorker() const noexcept override { return true; }

private:
    HWND window_;
    HMODULE library_{};
};

} // namespace

std::unique_ptr<VulkanSurface> makeWin32VulkanSurface(HWND window) {
    return std::make_unique<Win32VulkanSurface>(window);
}

} // namespace antcolonysim
