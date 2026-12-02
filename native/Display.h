#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace antcolonysim {

constexpr int pixelScale(unsigned dpi)
{
    return std::max(1, static_cast<int>(dpi / 96 + (dpi % 96 != 0)));
}

constexpr int displayDpiPercent(unsigned dpi) {
    return static_cast<int>((dpi ? dpi : 96u) * 100ULL / 96u);
}

constexpr int scaledDisplayLength(int logicalLength, int percent) {
    return std::max(1, static_cast<int>(static_cast<std::int64_t>(logicalLength) * percent / 100));
}

// A rational logical extent retains the exact observed pixel size at its source scale.
// Keeping that reference avoids rounding drift on repeated scale changes.
struct WindowedExtent {
    int width{}, height{}, percent{};

    [[nodiscard]] constexpr bool valid() const noexcept {
        return width > 0 && height > 0 && width <= 32767 && height <= 32767 &&
               percent > 0 && percent <= 1000;
    }

    [[nodiscard]] constexpr std::pair<int, int> pixelsAt(int scale) const noexcept {
        const auto dimension = [&](int value) {
            return static_cast<int>(std::clamp<std::int64_t>(
                (static_cast<std::int64_t>(value) * scale + percent / 2) / std::max(1, percent),
                1, 32767));
        };
        return {dimension(width), dimension(height)};
    }
    constexpr bool operator==(const WindowedExtent &) const = default;
};

constexpr std::pair<int, int> fitWindowedExtent(int width, int height, int availableWidth,
                                                int availableHeight) noexcept {
    if (availableWidth <= 0 || availableHeight <= 0 ||
        (width <= availableWidth && height <= availableHeight)) return {width, height};
    if (static_cast<std::int64_t>(width) * availableHeight >
        static_cast<std::int64_t>(height) * availableWidth) {
        return {availableWidth, std::max(1, static_cast<int>(
            static_cast<std::int64_t>(height) * availableWidth / width))};
    }
    return {std::max(1, static_cast<int>(static_cast<std::int64_t>(width) * availableHeight / height)),
            availableHeight};
}

struct FramePlacement {
    int left, top, width, height;

    static constexpr int sample(std::int64_t destinationPixel, int sourceExtent, int targetExtent) {
        return static_cast<int>((2 * destinationPixel + 1) * sourceExtent / (2LL * targetExtent));
    }

    constexpr bool logicalPoint(int& x, int& y, int sourceWidth, int sourceHeight) const
    {
        const auto localX = static_cast<std::int64_t>(x) - left;
        const auto localY = static_cast<std::int64_t>(y) - top;
        if (localX < 0 || localY < 0 || localX >= width || localY >= height ||
            sourceWidth <= 0 || sourceHeight <= 0) return false;

        // Map the center of the destination pixel, as the nearest sampler does.
        x = sample(localX, sourceWidth, width);
        y = sample(localY, sourceHeight, height);
        return true;
    }
};

struct DisplayLayout {
    int width{}, height{};
    FramePlacement target{};

    [[nodiscard]] constexpr bool logicalPoint(int &x, int &y) const {
        return target.logicalPoint(x, y, width, height);
    }
};

struct DisplayPixels {
    std::span<const std::uint32_t> pixels;
    int width, height;
};

class NearestDisplayBuffer {
  public:
    DisplayPixels raster(std::span<const std::uint32_t> source, DisplayLayout frame) {
        const auto &target = frame.target;
        if (target.width % frame.width == 0 && target.height % frame.height == 0)
            return {source, frame.width, frame.height};

        // Graphics APIs may choose either source texel on a fractional-scale tie.
        // Resolve those ties here with the same pixel-center rule as input.
        const auto pitch = static_cast<std::size_t>(target.width);
        pixels_.resize(pitch * target.height);
        columns_.resize(pitch);
        for (int x = 0; x < target.width; ++x)
            columns_[x] = FramePlacement::sample(x, frame.width, target.width);
        for (int y = 0; y < target.height; ++y) {
            const auto row = static_cast<std::size_t>(FramePlacement::sample(y, frame.height, target.height)) * frame.width;
            const auto dest = static_cast<std::size_t>(y) * pitch;
            for (int x = 0; x < target.width; ++x)
                pixels_[dest + x] = source[row + columns_[x]];
        }
        return {pixels_, target.width, target.height};
    }

  private:
    std::vector<std::uint32_t> pixels_;
    std::vector<int> columns_;
};

// The drawable and hit-test rectangle are always identical. A single scale is used
// on both axes before rounding physical and logical dimensions to whole pixels.
constexpr DisplayLayout fitDisplayFrame(int clientWidth, int clientHeight, int nominalPercent,
                                        int minimumWidth, int minimumHeight, bool responsive) {
    constexpr int maxExtent = 4096;
    if (clientWidth <= 0 || clientHeight <= 0 || minimumWidth <= 0 || minimumHeight <= 0 ||
        minimumWidth > maxExtent || minimumHeight > maxExtent) return {};

    std::int64_t numerator = std::clamp(nominalPercent, 1, 1000), denominator = 100;
    if (clientWidth * denominator < minimumWidth * numerator) {
        numerator = clientWidth;
        denominator = minimumWidth;
    }
    if (clientHeight * denominator < minimumHeight * numerator) {
        numerator = clientHeight;
        denominator = minimumHeight;
    }
    const auto longest = static_cast<std::int64_t>(std::max(clientWidth, clientHeight));
    if (responsive && longest * denominator > maxExtent * numerator &&
        minimumWidth * longest <= static_cast<std::int64_t>(clientWidth) * maxExtent &&
        minimumHeight * longest <= static_cast<std::int64_t>(clientHeight) * maxExtent) {
        // Raise both axes together when the requested density would exceed the canvas.
        numerator = longest;
        denominator = maxExtent;
    }
    const auto logical = [&](int available, int minimum) {
        return responsive ? static_cast<int>(std::clamp<std::int64_t>(available * denominator / numerator,
                                                                       minimum, maxExtent))
                          : minimum;
    };
    const auto physical = [&](int source) {
        return std::max(1, static_cast<int>(source * numerator / denominator));
    };
    const int width = logical(clientWidth, minimumWidth), height = logical(clientHeight, minimumHeight);
    const int shownWidth = physical(width), shownHeight = physical(height);
    return {width, height, {(clientWidth - shownWidth) / 2, (clientHeight - shownHeight) / 2,
                            shownWidth, shownHeight}};
}

constexpr FramePlacement fitIntegerFrame(int clientWidth, int clientHeight, int sourceWidth, int sourceHeight)
{
    if (clientWidth <= 0 || clientHeight <= 0 || sourceWidth <= 0 || sourceHeight <= 0) return {};

    const int scale = std::max(1, std::min(clientWidth / sourceWidth, clientHeight / sourceHeight));
    const int width = sourceWidth * scale;
    const int height = sourceHeight * scale;
    return {(clientWidth - width) / 2, (clientHeight - height) / 2, width, height};
}

} // namespace antcolonysim
