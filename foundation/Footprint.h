#pragma once

#include "DistanceField.h"
#include <cstddef>

namespace antcolonysim {

// A rectangle of map tiles, positioned by its top-left tile.
class Footprint {
  public:
    constexpr Footprint(GridPoint topLeft, int width, int height) noexcept
        : topLeft_(topLeft), width_(width), height_(height) {}

    static constexpr Footprint centeredSquare(GridPoint center, int radius) noexcept {
        return {{center.x - radius, center.y - radius}, 2 * radius + 1, 2 * radius + 1};
    }

    [[nodiscard]] constexpr bool overlaps(const Footprint &other) const noexcept {
        return width_ > 0 && height_ > 0 && other.width_ > 0 && other.height_ > 0 &&
               topLeft_.x < other.topLeft_.x + other.width_ && other.topLeft_.x < topLeft_.x + width_ &&
               topLeft_.y < other.topLeft_.y + other.height_ && other.topLeft_.y < topLeft_.y + height_;
    }

    template <typename Blocked>
    [[nodiscard]] constexpr bool collidesWith(Blocked blocked) const {
        for (int y = 0; y < height_; ++y)
            for (int x = 0; x < width_; ++x)
                if (blocked(GridPoint{topLeft_.x + x, topLeft_.y + y}))
                    return true;
        return false;
    }

    [[nodiscard]] constexpr std::size_t indexOf(GridPoint cell) const noexcept {
        return static_cast<std::size_t>((cell.y - topLeft_.y) * width_ + cell.x - topLeft_.x);
    }

    [[nodiscard]] constexpr GridPoint cellAt(std::size_t index) const noexcept {
        const auto width = static_cast<std::size_t>(width_);
        return {topLeft_.x + static_cast<int>(index % width), topLeft_.y + static_cast<int>(index / width)};
    }

  private:
    GridPoint topLeft_;
    int width_, height_;
};

} // namespace antcolonysim
