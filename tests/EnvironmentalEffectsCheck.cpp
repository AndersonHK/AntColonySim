#include "ColonySimulation.h"

#include <limits>
#include <stdexcept>

namespace {
using namespace antcolonysim;
using Side = Nest::Colony;
constexpr std::uint16_t seed = 0x3751;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

void checkRain() {
    SurfaceWorld world(seed);
    Nest nest(world);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    constexpr GridPoint target{50, 20}, adjacentCell{52, 20}, sameCell{51, 21};
    for (unsigned channel = 0; channel < 5; ++channel) {
        require(colony.editScent(target, channel, false),
                "Could not prepare the washed scent cell");
        require(colony.editScent(adjacentCell, channel, false), "Could not prepare adjacent scent");
    }
    require(!colony.wetSurfaceCell({-1, 20}) && !colony.wetSurfaceCell({SurfaceWorld::width, 20}),
            "Rain accepted a point outside the surface");
    require(colony.wetSurfaceCell(sameCell), "Rain rejected a playable surface point");
    for (const auto side : {Side::Black, Side::Red}) {
        require(colony.scent(side, false, target.x, target.y) == 76 &&
                    colony.scent(side, true, target.x, target.y) == 0 &&
                    colony.scent(side, true, adjacentCell.x, adjacentCell.y) == 96,
                "Rain did not wash the intended half-resolution scent cell");
    }
    require(colony.alarmScent(target) == 0 && colony.alarmScent(adjacentCell) == 96 &&
                colony.wetSurfaceCell(target, std::numeric_limits<unsigned>::max()) &&
                colony.scent(Side::Black, false, target.x, target.y) == 0,
            "Rain did not clear alarm scent or saturate home scent at zero");
}

void checkFlood() {
    SurfaceWorld world(seed);
    Nest nest(world);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    const auto player = nest.yellow();
    constexpr GridPoint food{20, 40}, victim{21, 40};
    nest.excavate(food.x, food.y, Side::Black);
    nest.excavate(victim.x, victim.y, Side::Red);
    const auto floor = nest.terrainTile(food.x, food.y, Side::Black);
    require(nest.storeFood(food.x, food.y, Side::Black) &&
                nest.storeFood(food.x, food.y, Side::Black) &&
                colony.addAnt(victim, true, Side::Red, Side::Red),
            "Could not prepare an underground stock and actor for flooding");
    const auto result = colony.setFloodDepth(40);
    require(result.adults == 1 && result.food == 2 && !result.player &&
                colony.census(Side::Red).queenAlive && colony.census(Side::Black).food == 0 &&
                !nest.life(victim.x, victim.y, Side::Red) &&
                nest.life(player.x, player.y, Side::Black) == 0xff,
            "Partial flooding removed the wrong actors or food");
    require(nest.tile(food.x, food.y, Side::Black) == 0x4e &&
                nest.tile(1, food.y, Side::Black) == 0x5d &&
                nest.tile(1, food.y - 1, Side::Black) == 0x2e &&
                nest.terrainTile(food.x, food.y, Side::Black) == floor &&
                !nest.commandInView(food.x, food.y, true, true, Side::Black) &&
                !nest.storeFood(food.x, food.y, Side::Black) &&
                !colony.addAnt(victim, true, Side::Red, Side::Red),
            "Flooded tunnels accepted movement, food, or new actors");
    require(colony.setFloodDepth(40).adults == 0 && colony.setFloodDepth(40).food == 0,
            "Repeating the floodline counted a prior loss again");
    require(colony.setFloodDepth(Nest::height).adults == 0 && !nest.flooded(food.y) &&
                nest.tile(food.x, food.y, Side::Black) == floor &&
                nest.commandInView(food.x, food.y, false, true, Side::Black),
            "Drying did not restore the underlying tunnel and targeting");
    nest.stop();

    for (int t = 0; t < 96 && colony.census(Side::Black).eggs == 0; ++t)
        colony.step();
    const int eggs = colony.census(Side::Black).eggs + colony.census(Side::Red).eggs;
    require(eggs > 0, "Flood fixture did not produce brood");
    const auto deep = colony.setFloodDepth(0);
    require(deep.player && deep.brood == static_cast<unsigned>(eggs) && deep.adults >= 2 &&
                nest.waterTable() == 1 && !colony.census(Side::Black).queenAlive &&
                !colony.census(Side::Red).queenAlive && colony.census(Side::Black).eggs == 0 &&
                colony.encounters().lastPlayerHazard == HazardCause::Flood &&
                colony.encounters().playerHazardAt.plane == CombatPlane::BlackNest &&
                colony.playerDefeated() && colony.yellowHealth() == 0,
            "Deep flood failed to remove the brood, queens, or player");
    const auto priorDeaths = colony.encounters().deaths;
    const auto repeated = colony.setFloodDepth(1);
    require(!repeated.player && repeated.adults == 0 && repeated.brood == 0 &&
                colony.encounters().deaths == priorDeaths &&
                colony.encounters().hazardPlayerDeaths == 1,
            "Flood deaths were counted twice");
}

void checkSurfaceImpacts() {
    SurfaceWorld world(seed);
    Nest nest(world);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    require(nest.command(32, 0), "Surface impact fixture could not target the exit");
    for (int t = 0; t < 64 && nest.yellow().underground; ++t)
        nest.step();
    const auto player = nest.yellow();
    require(!player.underground, "Surface impact fixture did not emerge");
    GridPoint add{32, 8};
    while (add.x < 64 && (world.tile(add.x, add.y) >= 0x50 || world.life(add.x, add.y)))
        ++add.x;
    require(add.x < 64 && colony.addAnt(add, false, Side::Black, Side::Black),
            "Surface impact fixture could not add a worker");
    const auto count = colony.census(Side::Black).adults();
    require(colony.strikeSurface({add.x, add.y, -1, 5}, HazardCause::Mower).adults == 0 &&
                colony.strikeSurface({std::numeric_limits<int>::min(), add.y,
                                      std::numeric_limits<int>::max(), 1},
                                     HazardCause::Mower)
                        .adults == 0 &&
                colony.census(Side::Black).adults() == count,
            "Invalid or remote rectangles hit a surface actor");
    const auto mower = colony.strikeSurface({add.x, add.y, 1, 1}, HazardCause::Mower);
    require(mower.adults == 1 && !mower.player && world.life(add.x, add.y) == 0 &&
                colony.census(Side::Black).adults() == count - 1 &&
                colony.census(Side::Black).queenAlive,
            "Mower did not remove exactly the intended surface worker");
    const auto foot = colony.strikeSurface({player.x, player.y, 1, 1}, HazardCause::Foot);
    const auto repeat = colony.strikeSurface({player.x, player.y, 1, 1}, HazardCause::Mower);
    require(foot.player && !repeat.player && colony.encounters().hazardPlayerDeaths == 1 &&
                colony.encounters().lastPlayerHazard == HazardCause::Foot &&
                colony.encounters().playerHazardAt ==
                    CombatPosition{player.x, player.y, CombatPlane::Surface} &&
                colony.encounters().deaths == 2 && colony.fightingPlayer() &&
                world.life(player.x, player.y) == 0,
            "Foot impact did not record one controlled-ant death at the impact location");
    colony.step();
    const auto replacement = nest.yellow();
    require(colony.encounters().rebirths == 1 && replacement.underground &&
                nest.life(replacement.x, replacement.y, Side::Black) == 0xff,
            "A surviving queen could not replace the controlled ant after a hazard");
}
} // namespace

void checkEnvironmentalEffects() {
    checkRain();
    checkFlood();
    checkSurfaceImpacts();
}
