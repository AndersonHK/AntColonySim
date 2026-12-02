#pragma once

#include <Windows.h>

#include <memory>

namespace antcolonysim {
class VulkanSurface;
[[nodiscard]] std::unique_ptr<VulkanSurface> makeWin32VulkanSurface(HWND window);
} // namespace antcolonysim
