#include "AllocationTriangle.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace antcolonysim {
namespace {

double area(AllocationPoint a, AllocationPoint b, AllocationPoint c) noexcept {
    const double abX = static_cast<double>(b.x) - a.x;
    const double abY = static_cast<double>(b.y) - a.y;
    const double acX = static_cast<double>(c.x) - a.x;
    const double acY = static_cast<double>(c.y) - a.y;
    const double secondProduct = abY * acX;
    // Recover the product's rounding error so narrow triangles retain their orientation.
    const double correction = std::fma(-abY, acX, secondProduct);
    return std::fma(abX, acY, -secondProduct) + correction;
}

AllocationWeights wholePercentages(std::array<double, 3> weights) noexcept {
    const auto total = std::accumulate(weights.begin(), weights.end(), 0.0);
    AllocationWeights rounded{};
    int remaining = 100;
    for (std::size_t vertex = 0; vertex < weights.size(); ++vertex) {
        weights[vertex] = 100 * weights[vertex] / total;
        rounded[vertex] = static_cast<int>(weights[vertex]);
        weights[vertex] -= rounded[vertex];
        remaining -= rounded[vertex];
    }

    // Award leftover points to the largest fractional parts, resolving ties in vertex order.
    while (remaining > 0) {
        std::size_t largest = 0;
        for (std::size_t vertex = 1; vertex < weights.size(); ++vertex) {
            if (weights[vertex] > weights[largest] + 1e-12)
                largest = vertex;
        }
        ++rounded[largest];
        weights[largest] = -1.0;
        --remaining;
    }
    return rounded;
}

} // namespace

AllocationTriangle::AllocationTriangle(std::array<AllocationPoint, 3> vertices)
    : vertices_(vertices), area_(area(vertices[0], vertices[1], vertices[2])) {
    if (area_ == 0)
        throw std::invalid_argument(
            "The allocation triangle requires three noncollinear vertices.");
}

AllocationWeights AllocationTriangle::weightsAt(AllocationPoint mouse) const noexcept {
    const auto &[a, b, c] = vertices_;
    std::array weights{area(b, c, mouse) / area_, area(c, a, mouse) / area_,
                       area(a, b, mouse) / area_};
    if (std::ranges::all_of(weights, [](double weight) { return weight >= 0; })) {
        return wholePercentages(weights);
    }

    auto closest = std::numeric_limits<double>::infinity();
    for (std::size_t start = 0; start < vertices_.size(); ++start) {
        const auto end = (start + 1) % vertices_.size();
        const auto from = vertices_[start];
        const auto to = vertices_[end];
        const double dx = static_cast<double>(to.x) - from.x;
        const double dy = static_cast<double>(to.y) - from.y;
        const double x = static_cast<double>(mouse.x) - from.x;
        const double y = static_cast<double>(mouse.y) - from.y;
        const double t = std::clamp((x * dx + y * dy) / (dx * dx + dy * dy), 0.0, 1.0);
        const double offsetX = x - t * dx;
        const double offsetY = y - t * dy;
        const double squared = offsetX * offsetX + offsetY * offsetY;
        if (squared < closest) {
            closest = squared;
            weights = {};
            weights[start] = 1 - t;
            weights[end] = t;
        }
    }
    return wholePercentages(weights);
}

AllocationPoint AllocationTriangle::pointAt(const AllocationWeights &weights) const {
    if (!std::ranges::all_of(weights, [](int weight) { return weight >= 0 && weight <= 100; }) ||
        std::accumulate(weights.begin(), weights.end(), 0) != 100) {
        throw std::invalid_argument("Allocation weights must be nonnegative and sum to 100.");
    }

    std::int64_t x = 0;
    std::int64_t y = 0;
    for (std::size_t vertex = 0; vertex < vertices_.size(); ++vertex) {
        const auto weight = static_cast<std::int64_t>(weights[vertex]);
        x += weight * vertices_[vertex].x;
        y += weight * vertices_[vertex].y;
    }
    const auto round = [](std::int64_t weighted) {
        return static_cast<int>((weighted + (weighted < 0 ? -50 : 50)) / 100);
    };
    return {round(x), round(y)};
}

} // namespace antcolonysim
