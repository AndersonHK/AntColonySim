#pragma once

#include <algorithm>
#include <cstdint>

namespace antcolonysim {

constexpr int pixelScale(unsigned dpi)
{
    return std::max(1, static_cast<int>(dpi / 96 + (dpi % 96 != 0)));
}

struct FramePlacement {
    int left, top, width, height;

    constexpr bool logicalPoint(int& x, int& y, int sourceWidth, int sourceHeight) const
    {
        const auto localX = static_cast<std::int64_t>(x) - left;
        const auto localY = static_cast<std::int64_t>(y) - top;
        if (localX < 0 || localY < 0 || localX >= width || localY >= height ||
            sourceWidth <= 0 || sourceHeight <= 0) return false;

        // Map the center of the destination pixel, as the nearest sampler does.
        x = static_cast<int>((2 * localX + 1) * sourceWidth / (2LL * width));
        y = static_cast<int>((2 * localY + 1) * sourceHeight / (2LL * height));
        return true;
    }
};

constexpr FramePlacement fitIntegerFrame(int clientWidth, int clientHeight, int sourceWidth, int sourceHeight)
{
    if (clientWidth <= 0 || clientHeight <= 0 || sourceWidth <= 0 || sourceHeight <= 0) return {};

    const int scale = std::max(1, std::min(clientWidth / sourceWidth, clientHeight / sourceHeight));
    const int width = sourceWidth * scale;
    const int height = sourceHeight * scale;
    return {(clientWidth - width) / 2, (clientHeight - height) / 2, width, height};
}

} // namespace antcolonysim
