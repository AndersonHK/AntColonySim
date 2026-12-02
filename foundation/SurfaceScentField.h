#pragma once

#include "DistanceField.h"

namespace antcolonysim {

class SurfaceScentField {
  public:
    static constexpr int width = 64;
    static constexpr int height = 32;
    using Concentration = std::uint8_t;

    [[nodiscard]] static constexpr GridPoint cellOf(GridPoint surface) noexcept {
        return {surface.x / 2, surface.y / 2};
    }
    [[nodiscard]] static constexpr bool covers(GridPoint surface) noexcept {
        return surface.x >= 0 && surface.x < width * 2 && surface.y >= 0 && surface.y < height * 2;
    }

    [[nodiscard]] Concentration sample(GridPoint surface) const noexcept;
    [[nodiscard]] Concentration sampleCell(GridPoint cell) const noexcept;
    void setCell(GridPoint cell, Concentration value) noexcept;
    void replace(GridPoint surface, Concentration value) noexcept;
    void raise(GridPoint surface, Concentration lowerBound) noexcept;
    bool dose(GridPoint surface, int delta, Concentration ceiling = 255) noexcept;
    void wash(GridPoint surface, unsigned amount) noexcept;
    void fadeHome() noexcept;
    void fadeFood() noexcept;
    void diffuseAlarm() noexcept;

  private:
    std::array<Concentration, width * height> cells_{};

    [[nodiscard]] static constexpr bool contains(GridPoint cell) noexcept {
        return cell.x >= 0 && cell.x < width && cell.y >= 0 && cell.y < height;
    }
    [[nodiscard]] static constexpr std::size_t index(GridPoint cell) noexcept {
        return static_cast<std::size_t>(cell.y * width + cell.x);
    }
};

} // namespace antcolonysim
