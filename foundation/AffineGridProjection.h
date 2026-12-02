#pragma once

#include "DistanceField.h"

#include <utility>

namespace antcolonysim {

// A grid with integer basis vectors. Cells are half-open parallelograms.
class AffineGridProjection {
  public:
    struct Step { std::int16_t x, y; };

    constexpr AffineGridProjection(GridPoint origin, Step column, Step row,
                                   GridPoint inset = {}) noexcept
        : left_(std::int64_t{origin.x} + inset.x), top_(std::int64_t{origin.y} + inset.y),
          column_(column), row_(row) {}

    [[nodiscard]] constexpr std::optional<GridPoint> pointAt(GridPoint cell) const noexcept {
        const auto x = left_ + std::int64_t{cell.x} * column_.x + std::int64_t{cell.y} * row_.x;
        const auto y = top_ + std::int64_t{cell.x} * column_.y + std::int64_t{cell.y} * row_.y;
        if (!std::in_range<int>(x) || !std::in_range<int>(y))
            return std::nullopt;
        return GridPoint{static_cast<int>(x), static_cast<int>(y)};
    }

    [[nodiscard]] constexpr std::optional<GridPoint> cellAt(GridPoint pixel,
                                                            GridPoint extent) const noexcept {
        const auto determinant = cross(column_.x, column_.y, row_.x, row_.y);
        if (determinant == 0)
            return std::nullopt;
        const auto dx = pixel.x - left_, dy = pixel.y - top_;
        const auto sign = determinant < 0 ? -1 : 1;
        const auto column = sign * cross(dx, dy, row_.x, row_.y);
        const auto row = sign * cross(column_.x, column_.y, dx, dy);
        if (column < 0 || row < 0)
            return std::nullopt;
        const auto scale = sign * determinant;
        const auto x = column / scale, y = row / scale;
        if (x >= extent.x || y >= extent.y)
            return std::nullopt;
        return GridPoint{static_cast<int>(x), static_cast<int>(y)};
    }

  private:
    std::int64_t left_, top_;
    Step column_, row_;

    static constexpr std::int64_t cross(std::int64_t x, std::int64_t y, std::int64_t u,
                                        std::int64_t v) noexcept {
        return x * v - y * u;
    }
};

} // namespace antcolonysim
