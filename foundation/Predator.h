#pragma once

#include "DistanceField.h"
#include "GameRandom.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>

namespace antcolonysim {

struct PredatorPrey {
    std::uint32_t id;
    GridPoint position;
};

struct PredatorConfig {
    unsigned detectionRadius = 8;
    unsigned moveInterval = 2;
    unsigned captureCooldown = 8;
    unsigned wanderChance = 4;
    unsigned animationFrames = 2;
};

struct PredatorState {
    GridPoint position;
    GridDirection heading;
    unsigned animationFrame{};
    unsigned cooldown{};
    std::optional<std::uint32_t> target;
};

class Predator {
  public:
    using Passable = std::function<bool(GridPoint)>;

    Predator(GridPoint spawn, GridDirection heading, PredatorConfig config = {});
    [[nodiscard]] PredatorState state() const noexcept {
        return state_;
    }
    void restoreState(PredatorState state);
    struct Snapshot {
        PredatorState state;
        unsigned movePhase;
        std::optional<GridPoint> lastPosition;
    };
    [[nodiscard]] Snapshot snapshot() const noexcept { return {state_, movePhase_, lastPosition_}; }
    void restoreSnapshot(const Snapshot &snapshot);

    // Detection uses a square radius. All positions outside the host grid must
    // be rejected by passable. Include otherwise traversable prey tiles. A
    // capture occurs only at the predator's position, and the host owns removal.
    [[nodiscard]] std::optional<std::uint32_t> step(std::span<const PredatorPrey> prey,
                                                    const Passable &passable, GameRandom &random);

  private:
    PredatorState state_;
    PredatorConfig config_;
    unsigned movePhase_{};
    std::optional<GridPoint> lastPosition_;

    [[nodiscard]] std::optional<GridDirection> chase(GridPoint target,
                                                     const Passable &passable) const;
    [[nodiscard]] std::optional<GridDirection> wander(const Passable &passable,
                                                      GameRandom &random) const;
    [[nodiscard]] std::optional<std::uint32_t>
    captureAt(std::span<const PredatorPrey> prey) noexcept;
};

// Stationary pits capture on the exact supplied cells. Lowest prey ID wins
// when several prey are on pits in the same check.
[[nodiscard]] std::optional<std::uint32_t> pitCapture(std::span<const GridPoint> pits,
                                                      std::span<const PredatorPrey> prey) noexcept;

} // namespace antcolonysim
