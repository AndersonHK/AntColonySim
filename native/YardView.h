#pragma once
#include "../foundation/AffineGridProjection.h"
#include "../foundation/Scenario.h"

namespace antcolonysim {

class YardProjection {
  public:
    explicit constexpr YardProjection(GridPoint viewportOrigin) noexcept
        : origin_(viewportOrigin), display_(origin_, column, row),
          selection_(origin_, column, row, selectionInset) {}

    [[nodiscard]] constexpr GridPoint offset(GridPoint patch) const noexcept {
        return display_.pointAt(patch).value_or(origin_);
    }

    [[nodiscard]] constexpr std::optional<GridPoint> pick(GridPoint pixel) const noexcept {
        return selection_.cellAt(pixel, {YardCampaign::width, YardCampaign::height});
    }

    [[nodiscard]] static constexpr GridPoint patchInset() noexcept { return selectionInset; }
    [[nodiscard]] static constexpr GridPoint patchExtent() noexcept { return {column.x, row.y}; }

  private:
    // Measured edge periods in the three installed overview strips.
    static constexpr AffineGridProjection::Step column{28, 0}, row{-10, 10};
    // The clickable boundary is calibrated independently of the painting origin.
    static constexpr GridPoint selectionInset{172, 66};
    GridPoint origin_;
    AffineGridProjection display_, selection_;
};

inline GridPoint yardPatchOffset(GridPoint origin, GridPoint patch) noexcept {
    return YardProjection(origin).offset(patch);
}
inline std::optional<GridPoint> yardPatchAt(GridPoint origin, GridPoint pixel) noexcept {
    return YardProjection(origin).pick(pixel);
}
} // namespace antcolonysim
