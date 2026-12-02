#pragma once

#include <array>

namespace antcolonysim {

struct AllocationPoint {
    int x;
    int y;

    bool operator==(const AllocationPoint &) const = default;
};

using AllocationWeights = std::array<int, 3>;

class AllocationTriangle {
  public:
    // The vertex order defines the weight order. Collinear vertices are invalid.
    explicit AllocationTriangle(std::array<AllocationPoint, 3> vertices);

    // Project outside points onto the closest edge. Round to whole percentages totaling 100.
    [[nodiscard]] AllocationWeights weightsAt(AllocationPoint mouse) const noexcept;

    // Convert nonnegative percentages totaling 100 to the nearest screen point.
    [[nodiscard]] AllocationPoint pointAt(const AllocationWeights &weights) const;

  private:
    std::array<AllocationPoint, 3> vertices_;
    double area_;
};

} // namespace antcolonysim
