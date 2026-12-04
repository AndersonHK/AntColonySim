#include "Predator.h"
#include "SurfaceWorld.h"

#include <array>
#include <cstdlib>
#include <limits>
#include <stdexcept>

namespace {
using namespace antcolonysim;
using Direction = GridDirection;

void require(bool ok, const char *reason) {
    if (!ok)
        throw std::runtime_error(reason);
}

bool inBounds(GridPoint point) {
    return point.x >= 0 && point.x < 8 && point.y >= 0 && point.y < 8;
}

void checkMovingPrey() {
    Predator hunter({3, 3}, Direction::East, {3, 2, 2, 0, 3});
    GameRandom random(7);
    std::array prey{PredatorPrey{90, {6, 3}}, PredatorPrey{1, {0, 3}}};
    require(!hunter.step(prey, inBounds, random) && hunter.state().position == GridPoint{3, 3} &&
                hunter.state().target == 1u,
            "Predator moved before its interval or used prey order to break a tie");
    require(!hunter.step(prey, inBounds, random) && hunter.state().position == GridPoint{2, 3} &&
                hunter.state().heading == Direction::West && hunter.state().animationFrame == 1,
            "Predator did not move and animate toward the selected live target");
    prey[1].position = {0, 4};
    require(!hunter.step(prey, inBounds, random) && !hunter.step(prey, inBounds, random) &&
                hunter.state().position == GridPoint{1, 4} &&
                hunter.state().heading == Direction::SouthWest,
            "Predator kept chasing a stale location after the prey moved");
    require(!hunter.step(prey, inBounds, random) && hunter.step(prey, inBounds, random) == 1u &&
                hunter.state().position == prey[1].position && hunter.state().cooldown == 2 &&
                hunter.state().animationFrame == 0 && !hunter.state().target,
            "Capture did not occur at the reached prey cell or did not start recovery");

    const std::array newArrival{PredatorPrey{32, {0, 4}}};
    require(!hunter.step(newArrival, inBounds, random) &&
                !hunter.step(newArrival, inBounds, random) &&
                hunter.state().position == GridPoint{0, 4},
            "Predator captured or moved during cooldown");
    require(hunter.step(newArrival, inBounds, random) == 32u,
            "Predator did not capture a later prey at actual contact");
}

void checkTerrainAndRandomWalk() {
    Predator hunter({2, 1}, Direction::South, {8, 1, 0, 0, 2});
    GameRandom random(112);
    constexpr GridPoint rock{2, 2};
    const auto ground = [rock](GridPoint point) { return inBounds(point) && point != rock; };
    constexpr std::array prey{PredatorPrey{9, {2, 4}}};
    require(!hunter.step(prey, ground, random) && hunter.state().position == GridPoint{1, 2},
            "Predator did not take a legal step around obstructing terrain");
    require(!hunter.step(prey, ground, random) && hunter.step(prey, ground, random) == 9u,
            "Predator did not finish a physically traversable pursuit");

    Predator first({3, 3}, Direction::North, {1, 1, 0, 4, 3});
    Predator second({3, 3}, Direction::North, {1, 1, 0, 4, 3});
    GameRandom left(0x3751), right(0x3751);
    bool walked = false, waited = false;
    for (int turn = 0; turn < 32; ++turn) {
        const auto previous = first.state().position;
        require(!first.step({}, inBounds, left) && !second.step({}, inBounds, right),
                "Empty prey list produced an invented capture");
        const auto a = first.state(), b = second.state();
        require(a.position == b.position && a.heading == b.heading &&
                    a.animationFrame == b.animationFrame && left.state() == right.state() &&
                    inBounds(a.position),
                "Wandering was nondeterministic or left passable terrain");
        walked |= a.position != previous;
        waited |= a.position == previous;
    }
    require(walked && waited,
            "Unscented predator did not mix occasional wandering with idle turns");
}

void checkSpiderWandering() {
    constexpr PredatorConfig spiderConfig{20, 4, 32, 2, 8};
    constexpr std::uint16_t seed = 0x3751;
    constexpr auto passable = [](GridPoint) { return true; };
    Predator openGround({0, 0}, Direction::North, spiderConfig);
    GameRandom random(seed);
    std::array<bool, clockwiseDirections.size()> headings{};
    for (int turn = 0; turn < 2048; ++turn) {
        const auto previous = openGround.state().position;
        (void)openGround.step({}, passable, random);
        const auto state = openGround.state();
        if (state.position != previous)
            headings[static_cast<std::size_t>(state.heading)] = true;
    }
    for (const bool visited : headings)
        require(visited, "Spider wandering excluded a heading on open ground");

    constexpr int width = SurfaceWorld::width, height = SurfaceWorld::height;
    constexpr auto onPatch = [](GridPoint point) {
        return point.x >= 0 && point.x < width && point.y >= 0 && point.y < height;
    };
    constexpr std::array corners{GridPoint{0, 0}, GridPoint{width - 1, 0},
                                 GridPoint{0, height - 1}, GridPoint{width - 1, height - 1}};
    constexpr int duration = 48000;
    for (const auto corner : corners) {
        Predator spider(corner, Direction::North, spiderConfig);
        GameRandom wandering(seed);
        int turnsNearCorner = 0;
        for (int turn = 0; turn < duration; ++turn) {
            (void)spider.step({}, onPatch, wandering);
            const auto at = spider.state().position;
            require(onPatch(at), "Wandering spider left the surface patch");
            if (std::abs(at.x - corner.x) <= 4 && std::abs(at.y - corner.y) <= 4)
                ++turnsNearCorner;
        }
        require(turnsNearCorner < duration / 2,
                "Wandering spider spent most of the run at its starting corner");
    }
}

void checkPitsAndLimits() {
    constexpr std::array pits{GridPoint{1, 1}, GridPoint{4, 5}};
    constexpr std::array prey{PredatorPrey{2, {1, 0}}, PredatorPrey{8, {1, 1}},
                              PredatorPrey{4, {4, 5}}};
    require(
        pitCapture(pits, prey) == 4u && !pitCapture({}, prey) && !pitCapture(pits, {}),
        "Pit capture selected a neighbor, invented a prey, or used input order to resolve a tie");

    constexpr auto low = std::numeric_limits<int>::min();
    constexpr auto high = std::numeric_limits<int>::max();
    Predator hunter({low, low}, Direction::North, {3, 1, 0, 0, 1});
    GameRandom random(2);
    constexpr std::array distant{PredatorPrey{2, {high, high}}};
    const auto impassable = [](GridPoint) { return false; };
    require(!hunter.step(distant, impassable, random) && !hunter.state().target &&
                hunter.state().position == GridPoint{low, low},
            "Extreme coordinates overflowed the detection radius");

    bool rejected = false;
    try {
        static_cast<void>(Predator({0, 0}, Direction::North, {8, 0, 1, 1, 1}));
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    require(rejected, "Predator accepted a zero movement interval");
}
} // namespace

void checkPredator() {
    checkMovingPrey();
    checkTerrainAndRandomWalk();
    checkSpiderWandering();
    checkPitsAndLimits();
}
