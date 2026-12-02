#pragma once

#include "DistanceField.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

namespace antcolonysim {

// Maps half-open cell and pixel rectangles with the same integer edges for paint and hit tests.
class MapProjection {
  public:
    constexpr MapProjection(std::array<int, 4> pixelBounds, int columns, int rows) noexcept
        : bounds_(pixelBounds), columns_(columns), rows_(rows) {}

    [[nodiscard]] constexpr std::optional<GridPoint> cellAt(GridPoint pixel) const noexcept {
        if (!valid() || pixel.x < bounds_[0] || pixel.x >= bounds_[2] || pixel.y < bounds_[1] ||
            pixel.y >= bounds_[3])
            return std::nullopt;
        return GridPoint{index(pixel.x, bounds_[0], bounds_[2], columns_),
                         index(pixel.y, bounds_[1], bounds_[3], rows_)};
    }

    [[nodiscard]] constexpr std::array<int, 4> cellBounds(GridPoint cell) const noexcept {
        if (cell.x < 0 || cell.x >= columns_ || cell.y < 0 || cell.y >= rows_)
            return {};
        return regionBounds({cell.x, cell.y, cell.x + 1, cell.y + 1});
    }

    [[nodiscard]] constexpr std::array<int, 4>
    regionBounds(std::array<int, 4> cells) const noexcept {
        if (!valid())
            return {};
        const int left = std::clamp(cells[0], 0, columns_);
        const int top = std::clamp(cells[1], 0, rows_);
        const int right = std::clamp(cells[2], 0, columns_);
        const int bottom = std::clamp(cells[3], 0, rows_);
        if (left >= right || top >= bottom)
            return {};
        return {edge(left, bounds_[0], bounds_[2], columns_),
                edge(top, bounds_[1], bounds_[3], rows_),
                edge(right, bounds_[0], bounds_[2], columns_),
                edge(bottom, bounds_[1], bounds_[3], rows_)};
    }

  private:
    std::array<int, 4> bounds_;
    int columns_;
    int rows_;

    [[nodiscard]] constexpr bool valid() const noexcept {
        return columns_ > 0 && rows_ > 0 && bounds_[0] < bounds_[2] && bounds_[1] < bounds_[3];
    }

    [[nodiscard]] static constexpr int edge(int cell, int begin, int end, int count) noexcept {
        const auto extent = std::int64_t{end} - begin;
        return static_cast<int>(begin + std::int64_t{cell} * extent / count);
    }

    [[nodiscard]] static constexpr int index(int pixel, int begin, int end, int count) noexcept {
        const auto extent = std::int64_t{end} - begin;
        const auto local = std::int64_t{pixel} - begin;
        // Find the last cell edge at or before this pixel, including shared edges in a downscale.
        return static_cast<int>(((local + 1) * count - 1) / extent);
    }
};

} // namespace antcolonysim
