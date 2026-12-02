#include "DistanceField.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {

using namespace antcolonysim;

void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void checkMultipleTargets() {
    DistanceField field(3, 3);
    std::array<std::uint8_t, 9> passable;
    passable.fill(255);
    constexpr std::array targets{GridPoint{2, 0}, GridPoint{0, 0}, GridPoint{2, 0},
                                 GridPoint{-1, 0}};
    require(field.distance({1, 1}) == -1 && !field.step({1, 1}), "Unbuilt field contains a route");
    field.rebuild(passable, targets);
    require(field.distance({1, 1}) == 1 && field.distance({1, 2}) == 2,
            "Multisource field did not count diagonal moves as one step");
    require(field.distance({2, 0}) == 0 && !field.step({2, 0}), "A target has an outgoing step");
    require(field.distance({3, 1}) == -1 && !field.step({3, 1}), "Out-of-bounds cell has a route");
    require(field.step({1, 1}) == GridDirection::NorthEast, "Default direction order changed");

    constexpr std::array preferred{GridDirection::North, GridDirection::NorthWest,
                                   GridDirection::NorthEast};
    constexpr std::array ignored{static_cast<GridDirection>(255), GridDirection::South};
    require(field.step({1, 1}, preferred) == GridDirection::NorthWest,
            "Caller direction order was ignored");
    require(!field.step({1, 1}, ignored), "An invalid or nonprogressing direction was selected");
    require(!field.step({1, 1}, {}), "Empty direction order returned a step");

    auto reordered = targets;
    std::ranges::reverse(reordered);
    field.rebuild(passable, reordered);
    require(field.step({1, 1}, preferred) == GridDirection::NorthWest,
            "Equal routes depend on target order");

    field.rebuild(passable, {});
    require(field.distance({2, 0}) == -1 && !field.step({1, 1}),
            "An empty target list kept an old route");
}

void checkTerrainChanges() {
    constexpr int width = 7;
    constexpr int height = 5;
    DistanceField field(width, height);
    std::array<std::uint8_t, width * height> passable;
    passable.fill(1);
    for (int y = 0; y < height - 1; ++y) {
        passable[y * width + 3] = 0;
    }
    constexpr GridPoint source{0, 0};
    constexpr GridPoint goal{6, 0};
    constexpr std::array targets{goal, GridPoint{3, 2}};
    field.rebuild(passable, targets);
    require(field.distance(source) == 8 && field.distance({3, 2}) == -1,
            "Wall did not force a detour or blocked target seeded the field");
    auto current = source;
    for (int steps = 8; steps > 0; --steps) {
        const auto next = field.step(current);
        require(next.has_value(), "Reachable origin has no next step");
        current = gridNeighbor(current, *next);
        require(field.distance(current) == steps - 1,
                "Selected step did not reduce distance by one");
    }
    require(current == goal, "Repeated step selection did not reach the target");

    passable[(height - 1) * width + 3] = 0;
    field.rebuild(passable, targets);
    require(field.distance(source) == -1 && !field.step(source),
            "Closed wall left a route between components");
    constexpr std::array relocatedTarget{source};
    field.rebuild(passable, relocatedTarget);
    require(field.distance(source) == 0 && field.distance(goal) == -1,
            "Rebuild retained the old target or terrain");

    bool rejected = false;
    try {
        field.rebuild(std::span{passable}.first(1), targets);
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    require(rejected && field.distance(source) == 0,
            "Invalid rebuild inputs damaged the previous distances");
}

void checkSmallAndInvalidGrids() {
    DistanceField single(1, 1);
    constexpr std::array origin{GridPoint{0, 0}};
    constexpr std::array<std::uint8_t, 1> blocked{0};
    constexpr std::array<std::uint8_t, 1> open{1};
    single.rebuild(blocked, origin);
    require(single.distance(origin.front()) == -1, "One blocked cell became a target");
    single.rebuild(open, origin);
    require(single.distance(origin.front()) == 0 && !single.step(origin.front()),
            "Single-cell route is invalid");

    bool invalidSize = false;
    try {
        static_cast<void>(DistanceField(0, 1));
    } catch (const std::invalid_argument &) {
        invalidSize = true;
    }
    bool overflow = false;
    try {
        static_cast<void>(DistanceField(std::numeric_limits<int>::max(), 2));
    } catch (const std::length_error &) {
        overflow = true;
    }
    require(invalidSize && overflow, "Invalid dimensions were accepted");
}

} // namespace

void checkDistanceField() {
    checkMultipleTargets();
    checkTerrainChanges();
    checkSmallAndInvalidGrids();
}
