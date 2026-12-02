#include "ScentNavigation.h"
#include "SurfaceScentField.h"

#include <limits>
#include <stdexcept>

namespace {
using namespace antcolonysim;
using Direction = GridDirection;

void require(bool ok, const char *reason) {
    if (!ok)
        throw std::runtime_error(reason);
}
void checkExploration() {
    constexpr GridPoint scout{20, 20};
    constexpr std::array legal{Direction::South, Direction::North, Direction::West};
    constexpr auto heading = Direction::NorthWest;
    SurfaceScentField home;
    ScentSample food;
    const auto choose = [&](Direction ordinary, unsigned random) {
        return exploreDirection(scout, home, food, legal, heading, ordinary, random);
    };
    require(!choose(Direction::South, 0), "Equal home scent changed the seeded wander");
    home.replace(scout, 200);
    require(choose(Direction::South, 0) == Direction::North &&
                choose(Direction::South, 1) == Direction::West,
            "Equal weaker exits did not use the seeded tie between equally small turns");
    require(!choose(Direction::North, 0), "The scout changed a seeded step that already had minimum scent");
    home.replace({20, 19}, 80);
    require(choose(Direction::South, 0) == Direction::West,
            "The scout missed a reachable new cell with the least home scent");
    require(!exploreDirection(scout, home, food, legal, Direction::East, Direction::North, 0),
            "Scent preference reversed the scout's heading");

    constexpr std::array front{Direction::North, Direction::NorthEast, Direction::South};
    require(exploreDirection(scout, home, food, front, Direction::East, Direction::South, 0) ==
                Direction::NorthEast,
            "Equivalent scent ignored the smaller heading change");
    food.current = 1;
    require(!choose(Direction::South, 0), "Exploration overrode food scent in the current cell");
    food = {};
    food.neighbors.back() = 1;
    require(!choose(Direction::South, 0), "Exploration overrode a locally visible food trail");
    food = {};
    home.replace(scout, 0);
    home.replace({19, 20}, 50);
    require(!choose(Direction::West, 0),
            "Same-cell low scent overrode the only useful seeded exit from a local minimum");
}
} // namespace

void checkScentNavigation() {
    checkExploration();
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
