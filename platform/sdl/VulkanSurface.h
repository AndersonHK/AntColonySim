#pragma once

#include <memory>

struct SDL_Window;

namespace antcolonysim {
class VulkanSurface;
[[nodiscard]] std::unique_ptr<VulkanSurface> makeSdlVulkanSurface(SDL_Window* window);
} // namespace antcolonysim
