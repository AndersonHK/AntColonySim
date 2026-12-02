#include "NestDepth.h"

#include <array>
#include <cstdint>
#include <stdexcept>

namespace {
using namespace antcolonysim;
using Direction = GridDirection;

void require(bool ok, const char *reason) {
    if (!ok)
        throw std::runtime_error(reason);
}
} // namespace

void checkNestDepth() {
    constexpr int width = 7;
    constexpr int height = 7;
    DistanceField depth(width, height);
    std::array<std::uint8_t, width * height> tunnel{};
    const auto excavate = [&](GridPoint at) { tunnel[at.y * width + at.x] = 1; };
    constexpr GridPoint entrance{3, 0};
    constexpr GridPoint shelf{3, 1};
    constexpr GridPoint floor{3, 2};
    constexpr GridPoint branch{4, 2};
    constexpr GridPoint deepFloor{4, 3};
    constexpr GridPoint pocket{0, 2};
    for (const auto at : {entrance, shelf, floor, branch, deepFloor, pocket})
        excavate(at);
    constexpr std::array mouths{entrance, GridPoint{1, 0}};
    depth.rebuild(tunnel, mouths);
    require(depth.distance(entrance) == 0 && depth.distance(pocket) == -1 &&
                depth.distance({1, 0}) == -1,
            "Blocked entrance or unconnected pocket became part of the tunnel network");
    require(depth.distance(floor) == 2 && depth.distance(deepFloor) == 3,
            "Distance did not measure traversable depth into the branch");
    require(nestInwardStep(depth, shelf) == Direction::SouthEast &&
                nestInwardStep(depth, floor) == Direction::SouthEast &&
                !nestInwardStep(depth, deepFloor),
            "Inward selection did not follow the branch to its deepest depot");

    constexpr std::array preferDown{Direction::South, Direction::SouthEast};
    constexpr std::array blockedBranch{Direction::South, Direction::West, Direction::East};
    require(nestInwardStep(depth, shelf, preferDown) == Direction::South,
            "Inward selection disregarded a caller's allowed direction order");
    require(!nestInwardStep(depth, floor, blockedBranch),
            "A carrier chose solid soil or same-depth floor when its deeper route was unavailable");

    excavate({4, 4});
    depth.rebuild(tunnel, mouths);
    require(nestInwardStep(depth, deepFloor) == Direction::South && depth.distance({4, 4}) == 4,
            "New excavated floor did not extend the reachable depth field");
    tunnel[width + 3] = 0;
    depth.rebuild(tunnel, mouths);
    require(depth.distance(deepFloor) == -1 && !nestInwardStep(depth, deepFloor),
            "Blocked entrance approach left a disconnected depot reachable");
}
