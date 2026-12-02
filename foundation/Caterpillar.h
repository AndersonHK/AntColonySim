#pragma once

#include "DistanceField.h"
#include "GameRandom.h"
#include <functional>
#include <vector>

namespace antcolonysim {

class Caterpillar {
  public:
    static constexpr unsigned segments = 5;
    static constexpr unsigned maximumSegments = 6;
    using Body = std::vector<GridPoint>;
    using Clear = std::function<bool(GridPoint)>;
    Caterpillar(Body body, GridDirection direction);
    [[nodiscard]] const Body &body() const noexcept {
        return body_;
    }
    [[nodiscard]] GridDirection heading() const noexcept {
        return direction_;
    }
    [[nodiscard]] bool occupies(GridPoint point) const noexcept;
    [[nodiscard]] bool inReach(GridPoint attacker) const noexcept;
    [[nodiscard]] bool alive() const noexcept {
        return health_ > 0;
    }
    [[nodiscard]] unsigned health() const noexcept {
        return health_;
    }
    bool move(const Clear &clear, GameRandom &random);
    bool strike() noexcept;

  private:
    Body body_;
    GridDirection direction_;
    unsigned health_ = 3;
};

} // namespace antcolonysim
