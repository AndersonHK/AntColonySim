#define VK_NO_PROTOTYPES
#include "VulkanSurface.h"
#include "../../native/VulkanSurface.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_video.h>
#include <SDL3/SDL_vulkan.h>

#include <bit>
#include <stdexcept>
#include <string>

namespace antcolonysim {
namespace {

class SdlVulkanSurface final : public VulkanSurface {
public:
    explicit SdlVulkanSurface(SDL_Window* window) : window_(window) {
        if (!window || (SDL_GetWindowFlags(window) & SDL_WINDOW_VULKAN) == 0)
            throw std::invalid_argument("The SDL Vulkan adapter requires a Vulkan window");
    }
    PFN_vkGetInstanceProcAddr loader() const noexcept override {
        return std::bit_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
    }
    std::vector<const char*> extensions() const override {
        Uint32 count{};
        const auto names = SDL_Vulkan_GetInstanceExtensions(&count);
        if (!names)
            throw std::runtime_error(std::string("Could not query SDL Vulkan extensions: ") + SDL_GetError());
        return {names, names + count};
    }
    VkSurfaceKHR create(VkInstance instance) const override {
        VkSurfaceKHR surface{};
        if (!SDL_Vulkan_CreateSurface(window_, instance, nullptr, &surface))
            throw std::runtime_error(std::string("Could not create SDL Vulkan surface: ") + SDL_GetError());
        return surface;
    }
    VkExtent2D drawableExtent() const noexcept override {
        int width{}, height{};
        if ((SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0 ||
            !SDL_GetWindowSizeInPixels(window_, &width, &height) || width <= 0 || height <= 0)
            return {};
        return {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    }

private:
    SDL_Window* window_;
};

} // namespace

std::unique_ptr<VulkanSurface> makeSdlVulkanSurface(SDL_Window* window) {
    return std::make_unique<SdlVulkanSurface>(window);
}

} // namespace antcolonysim
