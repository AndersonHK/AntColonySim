#include "ScentNavigation.h"
#include "SurfaceScentField.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace {
using namespace antcolonysim;
using Direction = GridDirection;

void require(bool ok, const char *reason) {
    if (!ok)
        throw std::runtime_error(reason);
}
void checkFieldPrecision() {
    using Field = SurfaceScentField;
    constexpr GridPoint at{20, 20};
    constexpr GridPoint sameCell{21, 21};
    constexpr GridPoint neighbor{22, 20};
    Field field;
    require(Field::maximum == 511, "Native scent full scale changed");
    for (Field::Concentration level = 0; level <= Field::maximum; ++level) {
        field.replace(at, level);
        require(field.sample(sameCell) == level, "A native scent level was lost in storage");
    }

    field.replace(at, 65535);
    require(field.sample(at) == 511 && field.sample(neighbor) == 0,
            "Native scent clamping or the 2×2 cell boundary changed");
    field.fadeHome();
    require(field.sample(at) == 509, "Home evaporation lost the half-level remainder");
    field.wash(at, 40);
    require(field.sample(at) == 469, "Rain did not deduct the native home scent dose");
    field.raise(at, 400);
    require(field.sample(at) == 469, "A weaker dose replaced a stronger half-level scent");
    field.dose(at, std::numeric_limits<int>::max(), 65535);
    require(field.sample(at) == 511, "Accumulated scent exceeded native full scale");
    field.dose(at, std::numeric_limits<int>::min());
    require(field.sample(at) == 0, "A signed scent dose underflowed");

    field.replace(at, 34);
    field.replace(neighbor, 15);
    field.fadeFood();
    require(field.sample(at) == 17 && field.sample(neighbor) == 0,
            "Food decay lost a half level or changed its native cutoff");
    field.fadeFood();
    require(field.sample(at) == 9, "Food decay discarded its prior half level");
    field.fadeFood();
    require(field.sample(at) == 0, "Faint food scent did not evaporate");

    field.replace(at, 138);
    field.diffuseAlarm();
    require(field.sample(at) == 69 && field.sample(neighbor) == 17,
            "Alarm diffusion lost a half level at the native cutoff");
    field.diffuseAlarm();
    require(field.sample(at) == 43 && field.sample(neighbor) == 17,
            "Alarm diffusion failed to retain half levels across turns");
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
    checkFieldPrecision();
    checkExploration();
    GameRandom random(1);
    ScentTurnTable turns;
    turns.fill(clockwiseDirections);
    constexpr auto heading = Direction::West;
    constexpr auto search = Direction::SouthEast;
    turns[static_cast<unsigned>(heading)][static_cast<unsigned>(Direction::East)] =
        Direction::NorthWest;

    ScentSample sample;
    require(forageDirection(heading, sample, search, turns, random) == search,
            "Unscented forager did not use the supplied search direction");
    require(homeDirection(heading, sample, search, turns, random, Direction::East) == Direction::NorthWest,
            "Unscented return did not apply the turn rule to the home bearing");
    require(homeDirection(heading, sample, search, turns, random) == search,
            "Return without a bearing did not search");

    sample.current = 15;
    sample.neighbors = {5, 0, 20, 0, 3, 20, 10, 0};
    for (bool home : {false, true}) {
        std::array<unsigned, 2> counts{};
        for (unsigned seed = 1; seed <= 65535; ++seed) {
            GameRandom tieRandom(static_cast<std::uint16_t>(seed));
            const auto chosen = home ? homeDirection(heading, sample, search, turns, tieRandom)
                                     : forageDirection(heading, sample, search, turns, tieRandom);
            require(chosen == Direction::NorthWest || chosen == Direction::SouthWest,
                    "An inferior scent won a tied decision");
            ++counts[chosen == Direction::SouthWest];
        }
        require(std::min(counts[0], counts[1]) == 32767,
                "Equal maxima did not receive equal representation across starting seeds");
    }
    sample.neighbors[5] = 19;
    sample.current = 20;
    require(forageDirection(heading, sample, search, turns, random) == Direction::NorthWest,
            "Equal local concentration prevented following a continuous trail");
    sample.current = 21;
    require(!forageDirection(heading, sample, search, turns, random) &&
                homeDirection(heading, sample, search, turns, random, Direction::North) == Direction::North,
            "Local maximum did not stop foraging or prefer an available home bearing");

    sample.current = 508;
    sample.neighbors = {0, 0, 510, 0, 0, 511, 0, 0};
    require(forageDirection(heading, sample, search, turns, random) == Direction::SouthWest &&
                homeDirection(heading, sample, search, turns, random) == Direction::SouthWest,
            "Sensing ignored a half-level gradient at native full scale");

    constexpr auto invalid = static_cast<Direction>(255);
    require(!forageDirection(invalid, {}, search, turns, random) &&
                !homeDirection(heading, {}, invalid, turns, random),
            "Invalid input heading or bearing indexed the turn table");
    turns[static_cast<unsigned>(heading)][static_cast<unsigned>(search)] = invalid;
    require(!forageDirection(heading, {}, search, turns, random),
            "Invalid turn table output was returned as a direction");

    sample = {};
    sample.neighbors.back() = SurfaceScentField::maximum;
    require(forageDirection(Direction::North, sample, search, turns, random) == Direction::NorthWest,
            "Largest scent value did not retain its order");
}
