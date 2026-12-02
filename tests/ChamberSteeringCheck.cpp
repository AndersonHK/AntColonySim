#include "ChamberSteering.h"

#include <stdexcept>

namespace {

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

} // namespace

void checkChamberSteering() {
    using namespace antcolonysim;
    using Direction = GridDirection;
    const GridPoint head{16, 2};
    ChamberSteps open{};
    open.fill(true);
    int draws = 0;
    const auto fallbackNorth = [&] {
        ++draws;
        return Direction::North;
    };

    require(!chooseChamberStep(head, std::nullopt, true, open, fallbackNorth) &&
                !chooseChamberStep(head, head, true, open, fallbackNorth) && draws == 0,
            "A missing or reached chamber center drew a fallback");
    require(chooseChamberStep(head, GridPoint{19, 6}, true, open, fallbackNorth) ==
                Direction::SouthEast && draws == 0,
            "Directed chamber movement missed the best open diagonal");

    open[static_cast<std::size_t>(Direction::SouthEast)] = false;
    require(chooseChamberStep(head, GridPoint{17, 3}, false, open, fallbackNorth) ==
                Direction::East && draws == 0,
            "Equally good cardinal steps missed the first clockwise tie candidate");
    require(chooseChamberStep(head, GridPoint{17, 3}, true, open, fallbackNorth) ==
                Direction::South && draws == 0,
            "A shallow directed step failed to descend");

    require(chooseChamberStep(head, GridPoint{16, 1}, true, open, fallbackNorth) ==
                Direction::North && draws == 1,
            "A shallow fallback rejected an open step that does not descend");
    open[static_cast<std::size_t>(Direction::North)] = false;
    require(!chooseChamberStep(head, GridPoint{16, 1}, true, open, fallbackNorth) && draws == 2,
            "A blocked fallback succeeded or retried");
}
