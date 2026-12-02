#include "../native/AllocationTriangle.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace {

using antcolonysim::AllocationPoint;
using antcolonysim::AllocationTriangle;
using antcolonysim::AllocationWeights;

void require(bool condition, const char *reason) {
    if (!condition)
        throw std::runtime_error(reason);
}

template <typename Operation> void rejects(Operation operation, const char *reason) {
    try {
        operation();
    } catch (const std::invalid_argument &) {
        return;
    }
    throw std::runtime_error(reason);
}

} // namespace

void checkAllocation() {
    const AllocationTriangle triangle({{{0, 0}, {100, 0}, {0, 100}}});
    require(triangle.weightsAt({0, 0}) == AllocationWeights{100, 0, 0},
            "Allocation at first vertex differs");
    require(triangle.weightsAt({100, 0}) == AllocationWeights{0, 100, 0},
            "Allocation at second vertex differs");
    require(triangle.weightsAt({0, 100}) == AllocationWeights{0, 0, 100},
            "Allocation at third vertex differs");
    require(triangle.weightsAt({20, 30}) == AllocationWeights{50, 20, 30},
            "Interior allocation differs");
    require(triangle.weightsAt({80, 80}) == AllocationWeights{0, 50, 50},
            "Closest edge midpoint differs");
    require(triangle.weightsAt({130, 40}) == AllocationWeights{0, 95, 5},
            "Oblique outside projection differs");
    require(triangle.weightsAt({-5, 150}) == AllocationWeights{0, 0, 100},
            "Outside corner projection differs");
    require(triangle.pointAt({50, 20, 30}) == AllocationPoint{20, 30},
            "Weighted screen point differs");

    const AllocationTriangle clockwise({{{-90, -90}, {-90, 0}, {0, -90}}});
    require(clockwise.weightsAt({-60, -60}) == AllocationWeights{34, 33, 33},
            "Centroid rounding differs");
    require(clockwise.pointAt({35, 30, 35}) == AllocationPoint{-59, -63},
            "Signed screen point rounding differs");

    for (int x = -30; x <= 130; x += 7) {
        for (int y = -30; y <= 130; y += 7) {
            const auto weights = triangle.weightsAt({x, y});
            require(std::ranges::all_of(weights,
                                        [](int weight) { return weight >= 0 && weight <= 100; }) &&
                        std::accumulate(weights.begin(), weights.end(), 0) == 100,
                    "Allocation percentages do not total 100");
        }
    }

    constexpr int min = std::numeric_limits<int>::min();
    constexpr int max = std::numeric_limits<int>::max();
    const AllocationTriangle narrow({{{min, min}, {max, max - 1}, {max - 1, max - 2}}});
    require(narrow.weightsAt({max, max - 1}) == AllocationWeights{0, 100, 0},
            "Narrow triangle orientation was lost");
    require(narrow.pointAt({0, 100, 0}) == AllocationPoint{max, max - 1},
            "Large weighted screen point overflowed");

    rejects([&] { static_cast<void>(triangle.pointAt({33, 33, 33})); },
            "Invalid percentage total was accepted");
    rejects([&] { static_cast<void>(triangle.pointAt({-1, 51, 50})); },
            "Negative percentage was accepted");
    rejects([] { static_cast<void>(AllocationTriangle({{{0, 0}, {10, 10}, {20, 20}}})); },
            "Collinear vertices were accepted");
}
