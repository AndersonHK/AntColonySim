#pragma once

#include "Opening.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace antcolonysim {

struct IndexedCompositeFrame {
    static constexpr int width = Opening::width;
    static constexpr int height = Opening::height;
    static constexpr std::size_t pixelCount = width * height;

    // Both planes are full-size and row-major. World pixels and palette colors use 0x00RRGGBB.
    std::span<const std::uint8_t> ui;
    std::span<const std::uint32_t> world;
    std::span<const std::uint32_t, 256> palette;
    int worldLeft;
    int worldTop;
    std::uint8_t worldIndex;

    [[nodiscard]] bool valid() const noexcept {
        return ui.size() == pixelCount && world.size() == pixelCount;
    }

    [[nodiscard]] int clippedWorldLeft() const noexcept {
        return std::clamp(worldLeft, -width, width);
    }

    [[nodiscard]] int clippedWorldTop() const noexcept {
        return std::clamp(worldTop, -height, height);
    }
};

class IndexedFrameSnapshot {
  public:
    explicit IndexedFrameSnapshot(const IndexedCompositeFrame &frame)
        : ui_(frame.ui.begin(), frame.ui.end()), world_(frame.world.begin(), frame.world.end()),
          left_(frame.worldLeft), top_(frame.worldTop), worldIndex_(frame.worldIndex) {
        if (!frame.valid())
            throw std::invalid_argument("Invalid indexed composite snapshot");
        std::ranges::copy(frame.palette, palette_.begin());
    }

    [[nodiscard]] IndexedCompositeFrame view() const noexcept {
        return {ui_, world_, palette_, left_, top_, worldIndex_};
    }

  private:
    std::vector<std::uint8_t> ui_;
    std::vector<std::uint32_t> world_;
    std::array<std::uint32_t, 256> palette_{};
    int left_, top_;
    std::uint8_t worldIndex_;
};

inline void composeIndexedFrame(const IndexedCompositeFrame &frame,
                                std::span<std::uint32_t> output) {
    if (!frame.valid() || output.size() != IndexedCompositeFrame::pixelCount) {
        throw std::invalid_argument("Invalid indexed composite frame size");
    }
    constexpr int width = IndexedCompositeFrame::width;
    constexpr int height = IndexedCompositeFrame::height;
    const int left = frame.clippedWorldLeft();
    const int top = frame.clippedWorldTop();
    for (int y = 0; y < height; ++y) {
        const int worldY = y - top;
        for (int x = 0; x < width; ++x) {
            const auto pixel = static_cast<std::size_t>(y * width + x);
            const auto index = frame.ui[pixel];
            const int worldX = x - left;
            output[pixel] = (index == frame.worldIndex && worldX >= 0 && worldX < width &&
                             worldY >= 0 && worldY < height)
                                ? frame.world[static_cast<std::size_t>(worldY * width + worldX)]
                                : frame.palette[index];
        }
    }
}

} // namespace antcolonysim
