#include "ScentNavigation.h"

#include <limits>
#include <stdexcept>

namespace {
using namespace antcolonysim;
using Direction = GridDirection;

void require(bool ok, const char *reason) {
    if (!ok)
        throw std::runtime_error(reason);
}
} // namespace

void checkScentNavigation() {
    ScentTurnTable turns;
    turns.fill(clockwiseDirections);
    constexpr auto heading = Direction::West;
    constexpr auto search = Direction::SouthEast;
    turns[static_cast<unsigned>(heading)][static_cast<unsigned>(Direction::East)] =
        Direction::NorthWest;

    ScentSample sample;
    require(forageDirection(heading, sample, search, turns) == search,
            "Unscented forager did not use the supplied search direction");
    require(homeDirection(heading, sample, search, turns, Direction::East) == Direction::NorthWest,
            "Unscented return did not apply the turn rule to the home bearing");
    require(homeDirection(heading, sample, search, turns) == search,
            "Return without a bearing did not search");

    sample.current = 15;
    sample.neighbors = {5, 0, 20, 0, 3, 20, 10, 0};
    require(
        forageDirection(heading, sample, search, turns) == Direction::NorthWest &&
            homeDirection(heading, sample, search, turns, Direction::North) == Direction::NorthWest,
        "Equal strongest scents did not select the first clockwise bearing and use its turn rule");
    sample.current = 20;
    require(forageDirection(heading, sample, search, turns) == Direction::NorthWest,
            "Equal local concentration prevented following a continuous trail");
    sample.current = 21;
    require(!forageDirection(heading, sample, search, turns) &&
                homeDirection(heading, sample, search, turns, Direction::North) == Direction::North,
            "Local maximum did not stop foraging or prefer an available home bearing");

    constexpr auto invalid = static_cast<Direction>(255);
    require(!forageDirection(invalid, {}, search, turns) &&
                !homeDirection(heading, {}, invalid, turns),
            "Invalid input heading or bearing indexed the turn table");
    turns[static_cast<unsigned>(heading)][static_cast<unsigned>(search)] = invalid;
    require(!forageDirection(heading, {}, search, turns),
            "Invalid turn table output was returned as a direction");

    sample = {};
    sample.neighbors.back() = std::numeric_limits<unsigned>::max();
    require(forageDirection(Direction::North, sample, search, turns) == Direction::NorthWest,
            "Largest scent value did not retain its order");
}
