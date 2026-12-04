#include "SurfaceScentField.h"

#include <algorithm>

namespace antcolonysim {
namespace {
constexpr SurfaceScentField::Concentration homeFadeLoss = 2;
constexpr SurfaceScentField::Concentration foodFadeCutoff = 16;
constexpr int alarmDiffusionCutoff = 16;
} // namespace

SurfaceScentField::Concentration SurfaceScentField::sample(GridPoint surface) const noexcept {
    return covers(surface) ? sampleCell(cellOf(surface)) : Concentration{};
}

SurfaceScentField::Concentration SurfaceScentField::sampleCell(GridPoint cell) const noexcept {
    return contains(cell) ? cells_[index(cell)] : Concentration{};
}

void SurfaceScentField::setCell(GridPoint cell, Concentration value) noexcept {
    if (contains(cell))
        cells_[index(cell)] = std::min(value, maximum);
}

void SurfaceScentField::replace(GridPoint surface, Concentration value) noexcept {
    if (covers(surface))
        cells_[index(cellOf(surface))] = std::min(value, maximum);
}

void SurfaceScentField::raise(GridPoint surface, Concentration lowerBound) noexcept {
    if (covers(surface)) {
        auto &concentration = cells_[index(cellOf(surface))];
        concentration = std::max(concentration, std::min(lowerBound, maximum));
    }
}

bool SurfaceScentField::dose(GridPoint surface, int delta, Concentration ceiling) noexcept {
    if (!covers(surface))
        return false;
    auto &concentration = cells_[index(cellOf(surface))];
    const int limit = maximum;
    const int boundedDelta = std::clamp(delta, -limit, limit);
    const auto next = static_cast<Concentration>(std::clamp(
        static_cast<int>(concentration) + boundedDelta, 0, static_cast<int>(std::min(ceiling, maximum))));
    const bool changed = next != concentration;
    concentration = next;
    return changed;
}

void SurfaceScentField::wash(GridPoint surface, unsigned amount) noexcept {
    if (covers(surface)) {
        auto &concentration = cells_[index(cellOf(surface))];
        concentration -= static_cast<Concentration>(std::min<unsigned>(concentration, amount));
    }
}

void SurfaceScentField::fadeHome() noexcept {
    for (auto &concentration : cells_)
        concentration -= std::min(concentration, homeFadeLoss);
}

void SurfaceScentField::fadeFood() noexcept {
    for (auto &concentration : cells_)
        concentration = concentration < foodFadeCutoff
                            ? 0 : static_cast<Concentration>(concentration - concentration / 2);
}

void SurfaceScentField::diffuseAlarm() noexcept {
    const auto previous = *this;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int adjacent = previous.sampleCell({x - 1, y}) + previous.sampleCell({x + 1, y}) +
                                 previous.sampleCell({x, y - 1}) + previous.sampleCell({x, y + 1});
            const int blended = (previous.sampleCell({x, y}) + adjacent / 4) / 2;
            cells_[index({x, y})] = blended > alarmDiffusionCutoff ? static_cast<Concentration>(blended) : 0;
        }
    }
}

} // namespace antcolonysim
