#pragma once

#include "NestConstruction.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

namespace antcolonysim::routing {

namespace detail {

using construction::Cell;

inline constexpr std::array<Cell, 8> steps{{
    {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1},
}};
inline constexpr int maxColumns = 128;
inline constexpr int maxRows = 64;

constexpr Cell shift(Cell at, Cell offset) {
    return {at.column + offset.column, at.row + offset.row};
}

constexpr bool sameCell(Cell first, Cell second) {
    return first.column == second.column && first.row == second.row;
}

constexpr Cell toward(Cell origin, Cell target) {
    return {origin.column + std::clamp(target.column - origin.column, -1, 1),
            origin.row + std::clamp(target.row - origin.row, -1, 1)};
}

constexpr int squaredDistance(Cell first, Cell second) {
    const int across = first.column - second.column;
    const int down = first.row - second.row;
    return across * across + down * down;
}

} // namespace detail

// The caller defines legal transitions and action-specific stopping cells. The
// preferred route preserves clear clicks. A blocked route is searched afresh
// so that changing occupancy can open new alternatives on subsequent ticks.
template <typename CanTraverse, typename IsGoal>
[[nodiscard]] std::optional<int> selectHeading(construction::Cell origin, construction::Cell targetHint,
                                               int columns, int rows,
                                               CanTraverse&& canTraverse, IsGoal&& isGoal) {
    using namespace detail;
    const auto inBounds = [columns, rows](Cell at) {
        return at.column >= 0 && at.column < columns && at.row >= 0 && at.row < rows;
    };
    if (columns > maxColumns || rows > maxRows || !inBounds(origin) || !inBounds(targetHint) || isGoal(origin)) {
        return std::nullopt;
    }

    Cell at = origin;
    while (!sameCell(at, targetHint)) {
        const Cell next = toward(at, targetHint);
        if (!canTraverse(at, next)) {
            break;
        }
        if (isGoal(next)) {
            const Cell first = toward(origin, targetHint);
            const auto heading = std::find_if(steps.begin(), steps.end(), [origin, first](Cell offset) {
                return sameCell(shift(origin, offset), first);
            });
            return static_cast<int>(heading - steps.begin());
        }
        at = next;
    }

    // Ordering only the search roots makes all equally short paths prefer the
    // first step that leaves us closer to the clicked cell.
    constexpr std::array<int, 8> clockwise{0, 1, 2, 3, 4, 5, 6, 7};
    auto firstChoice = clockwise;
    std::sort(firstChoice.begin(), firstChoice.end(), [&](int first, int second) {
        const int firstDistance = squaredDistance(shift(origin, steps[first]), targetHint);
        const int secondDistance = squaredDistance(shift(origin, steps[second]), targetHint);
        return firstDistance == secondDistance ? first < second : firstDistance < secondDistance;
    });

    constexpr int capacity = maxColumns * maxRows;
    constexpr std::int8_t unvisited = -1;
    std::array<std::uint16_t, capacity> pending;
    std::array<std::int8_t, capacity> firstHeading;
    firstHeading.fill(unvisited);
    const auto indexFor = [columns](Cell cell) {
        return static_cast<std::uint16_t>(cell.row * columns + cell.column);
    };
    const auto originIndex = indexFor(origin);
    int head = 0;
    int tail = 1;
    pending[0] = originIndex;
    firstHeading[originIndex] = 0;

    while (head < tail) {
        const auto index = pending[head++];
        const Cell current{index % columns, index / columns};
        const auto& directions = index == originIndex ? firstChoice : clockwise;
        for (const int heading : directions) {
            const Cell next = shift(current, steps[heading]);
            if (!inBounds(next)) {
                continue;
            }
            const auto nextIndex = indexFor(next);
            if (firstHeading[nextIndex] != unvisited || !canTraverse(current, next)) {
                continue;
            }
            const int first = index == originIndex ? heading : firstHeading[index];
            if (isGoal(next)) {
                return first;
            }
            firstHeading[nextIndex] = static_cast<std::int8_t>(first);
            pending[tail++] = nextIndex;
        }
    }
    return std::nullopt;
}

} // namespace antcolonysim::routing
