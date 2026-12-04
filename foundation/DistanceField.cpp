#include "DistanceField.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <stdexcept>

namespace antcolonysim {
namespace {

constexpr int unreachable = -1;
constexpr std::array<GridPoint, clockwiseDirections.size()> offsets{{
    {0, -1},
    {1, -1},
    {1, 0},
    {1, 1},
    {0, 1},
    {-1, 1},
    {-1, 0},
    {-1, -1},
}};

std::size_t gridArea(int width, int height) {
    if (width <= 0 || height <= 0) {
        throw std::invalid_argument("Distance field dimensions must be positive");
    }
    if (width > std::numeric_limits<int>::max() / height) {
        throw std::length_error("Distance field area exceeds the cell index range");
    }
    return static_cast<std::size_t>(width * height);
}

int shiftCoordinate(int coordinate, int delta) noexcept {
    if ((delta < 0 && coordinate == std::numeric_limits<int>::min()) ||
        (delta > 0 && coordinate == std::numeric_limits<int>::max())) {
        return coordinate;
    }
    return coordinate + delta;
}

} // namespace

GridPoint gridNeighbor(GridPoint from, GridDirection direction) noexcept {
    const auto index = static_cast<std::size_t>(direction);
    if (index >= offsets.size()) {
        return from;
    }
    const auto offset = offsets[index];
    return {shiftCoordinate(from.x, offset.x), shiftCoordinate(from.y, offset.y)};
}

DistanceField::DistanceField(int width, int height)
    : width_(width), height_(height), distances_(gridArea(width, height), unreachable) {}

bool DistanceField::contains(GridPoint point) const noexcept {
    return point.x >= 0 && point.x < width_ && point.y >= 0 && point.y < height_;
}

int DistanceField::index(GridPoint point) const noexcept {
    return point.y * width_ + point.x;
}

void DistanceField::rebuild(std::span<const std::uint8_t> passable,
                            std::span<const GridPoint> targets) {
    if (passable.size() != distances_.size()) {
        throw std::invalid_argument("Passability grid size does not match the distance field");
    }
    frontier_.clear();
    std::ranges::fill(distances_, unreachable);
    if (targets.empty())
        return;
    frontier_.reserve(distances_.size());

    for (const auto point : targets) {
        if (!contains(point)) {
            continue;
        }
        const int cell = index(point);
        if (passable[cell] != 0 && distances_[cell] == unreachable) {
            distances_[cell] = 0;
            frontier_.push_back(cell);
        }
    }

    for (std::size_t read = 0; read < frontier_.size(); ++read) {
        const int cell = frontier_[read];
        const GridPoint point{cell % width_, cell / width_};
        const int nextDistance = distances_[cell] + 1;
        for (const auto direction : clockwiseDirections) {
            const auto next = gridNeighbor(point, direction);
            if (!contains(next)) {
                continue;
            }
            const int neighbor = index(next);
            if (passable[neighbor] == 0 || distances_[neighbor] != unreachable) {
                continue;
            }
            distances_[neighbor] = nextDistance;
            frontier_.push_back(neighbor);
        }
    }
}

int DistanceField::distance(GridPoint point) const noexcept {
    return contains(point) ? distances_[index(point)] : unreachable;
}

std::optional<GridDirection>
DistanceField::step(GridPoint from, std::span<const GridDirection> preference) const noexcept {
    const int current = distance(from);
    if (current <= 0) {
        return std::nullopt;
    }
    for (const auto direction : preference) {
        if (distance(gridNeighbor(from, direction)) == current - 1) {
            return direction;
        }
    }
    return std::nullopt;
}

} // namespace antcolonysim
