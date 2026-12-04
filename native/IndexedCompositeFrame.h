#pragma once

#include "Opening.h"
#include "IndexedDisplayData.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace antcolonysim {

struct IndexedCompositeFrame {
    static constexpr int width = Opening::width;
    static constexpr int height = Opening::height;
    static constexpr std::size_t pixelCount = width * height;
    static constexpr int maxWidth = 4096;
    static constexpr int maxHeight = 4096;

    // Both planes are full-size and row-major. World pixels and palette colors use 0x00RRGGBB.
    std::span<const std::uint8_t> ui;
    std::span<const std::uint32_t> world;
    std::span<const std::uint32_t, 256> palette;
    int worldLeft;
    int worldTop;
    std::uint8_t worldIndex;
    int frameWidth = width;
    int frameHeight = height;
    std::span<const std::uint16_t> displayUi{};
    const IndexedDisplayData *display{};

    [[nodiscard]] static constexpr bool validExtent(int w, int h) noexcept {
        return w > 0 && w <= maxWidth && h > 0 && h <= maxHeight;
    }

    [[nodiscard]] static constexpr std::size_t pixelsFor(int w, int h) noexcept {
        return validExtent(w, h) ? static_cast<std::size_t>(w) * static_cast<std::size_t>(h) : 0;
    }

    [[nodiscard]] bool valid() const noexcept {
        const auto count = pixelsFor(frameWidth, frameHeight);
        return count != 0 && ui.size() == count && world.size() == count &&
               (displayUi.empty() || (display && displayUi.size() == count));
    }

    [[nodiscard]] int clippedWorldLeft() const noexcept {
        return std::clamp(worldLeft, -frameWidth, frameWidth);
    }

    [[nodiscard]] int clippedWorldTop() const noexcept {
        return std::clamp(worldTop, -frameHeight, frameHeight);
    }
};

class IndexedFrameSnapshot {
  public:
    explicit IndexedFrameSnapshot(const IndexedCompositeFrame &frame)
        : left_(frame.worldLeft), top_(frame.worldTop), worldIndex_(frame.worldIndex),
          width_(frame.frameWidth), height_(frame.frameHeight) {
        if (!frame.valid())
            throw std::invalid_argument("Invalid indexed composite snapshot");
        ui_.assign(frame.ui.begin(), frame.ui.end());
        world_.assign(frame.world.begin(), frame.world.end());
        displayUi_.assign(frame.displayUi.begin(), frame.displayUi.end());
        if (frame.display)
            display_ = *frame.display;
        std::ranges::copy(frame.palette, palette_.begin());
    }

    [[nodiscard]] IndexedCompositeFrame view() const noexcept {
        return {ui_, world_, palette_, left_, top_, worldIndex_, width_, height_, displayUi_,
                display_ ? &*display_ : nullptr};
    }

  private:
    std::vector<std::uint8_t> ui_;
    std::vector<std::uint32_t> world_;
    std::vector<std::uint16_t> displayUi_;
    std::optional<IndexedDisplayData> display_;
    std::array<std::uint32_t, 256> palette_{};
    int left_, top_;
    std::uint8_t worldIndex_;
    int width_, height_;
};

} // namespace antcolonysim
