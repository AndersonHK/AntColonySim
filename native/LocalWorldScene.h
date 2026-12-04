#pragma once

#include "Tiles.h"
#include "../foundation/DistanceField.h"

#include <optional>
#include <span>

namespace antcolonysim {

class QuickGame;
struct YellowPose;
struct CombatPosition;

struct LocalWorldCell {
    std::uint8_t ground{};
    std::optional<TileSprite> sprite;
    std::optional<TileSprite> brood;
    std::optional<TileSprite> corpse;
    std::optional<SurfaceScentField::Concentration> scent;
};

struct LocalSpiderPose {
    GridPoint cell;
    GridDirection direction;
    unsigned frame;
};

struct LocalWorldScene {
    GridPoint origin;
    int columns, rows;
    std::span<LocalWorldCell> cells;
    std::optional<LocalSpiderPose> spider;
};

void describeLocalWorld(const QuickGame &game, LocalWorldScene &scene, int eggStage, int scentLayer,
                        const YellowPose *pose, bool firstBrood,
                        const CombatPosition *deathAt = nullptr);

} // namespace antcolonysim
