#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace antcolonysim {

class SnapshotReader;
class SnapshotWriter;

struct GridPoint {
    int x;
    int y;
    bool operator==(const GridPoint &) const = default;
};

enum class GridDirection : std::uint8_t {
    North,
    NorthEast,
    East,
    SouthEast,
    South,
    SouthWest,
    West,
    NorthWest,
};

inline constexpr std::array clockwiseDirections{
    GridDirection::North, GridDirection::NorthEast, GridDirection::East, GridDirection::SouthEast,
    GridDirection::South, GridDirection::SouthWest, GridDirection::West, GridDirection::NorthWest,
};

[[nodiscard]] GridPoint gridNeighbor(GridPoint from, GridDirection direction) noexcept;

class DistanceField {
  public:
    explicit DistanceField(int width, int height);
    void writeSnapshot(SnapshotWriter &writer) const;
    void readSnapshot(SnapshotReader &reader);

    // Each nonzero row-major cell is passable. Diagonal steps have unit cost,
    // like cardinal steps. Targets outside the grid or on blocked cells are ignored.
    void rebuild(std::span<const std::uint8_t> passable, std::span<const GridPoint> targets);

    // -1 means outside the grid or unreachable. A usable target has distance zero.
    [[nodiscard]] int distance(GridPoint point) const noexcept;

    // Takes the first preferred direction that strictly reduces distance.
    // Directions omitted from the preference are excluded from this decision.
    [[nodiscard]] std::optional<GridDirection>
    step(GridPoint from,
         std::span<const GridDirection> preference = clockwiseDirections) const noexcept;

  private:
    int width_;
    int height_;
    std::vector<int> distances_;
    std::vector<int> frontier_;

    [[nodiscard]] bool contains(GridPoint point) const noexcept;
    [[nodiscard]] int index(GridPoint point) const noexcept;
};

} // namespace antcolonysim
