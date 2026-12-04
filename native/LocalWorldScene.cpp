#include "LocalWorldScene.h"
#include "QuickGame.h"
#include "../foundation/CaterpillarTiles.h"

namespace antcolonysim {
namespace {

using Bank = TileSprite::Bank;
using Inversion = TileSprite::Inversion;
using Side = Nest::Colony;

constexpr std::uint8_t controlledMarker = 0xff;
constexpr int fightBase = 0x70;
constexpr unsigned fightFrames = 7;

TileSprite selected(Bank bank, int index) {
    return {static_cast<std::uint8_t>(index & 0x7f), bank, Inversion::None};
}

TileSprite ambient(Bank bank, int marker) {
    const auto inversion = marker >= 0x80 && marker < 0xf0 ? Inversion::SecondPlane
                                                         : Inversion::AllPlanes;
    return {static_cast<std::uint8_t>(marker & 0x7f), bank, inversion};
}

bool contains(const LocalWorldScene &scene, GridPoint at) {
    return at.x >= scene.origin.x && at.x - scene.origin.x < scene.columns &&
           at.y >= scene.origin.y && at.y - scene.origin.y < scene.rows;
}

LocalWorldCell &cellAt(LocalWorldScene &scene, GridPoint at) {
    return scene.cells[(at.y - scene.origin.y) * scene.columns + at.x - scene.origin.x];
}

} // namespace

void describeLocalWorld(const QuickGame &game, LocalWorldScene &scene, int eggStage, int scentLayer,
                        const YellowPose *pose, bool firstBrood) {
    const bool underground = game.underground();
    const auto side = game.viewedColony();
    const auto bank = underground ? Bank::Nest : Bank::Surface;
    const auto plane = !underground ? CombatPlane::Surface : side == Side::Black
                                           ? CombatPlane::BlackNest : CombatPlane::RedNest;
    const auto &colony = game.simulation();
    const auto *animal = underground ? nullptr : colony.caterpillar();
    const auto yellow = game.yellow();
    const int yellowType = game.controlledType();
    const auto yellowTile = [&](int direction) {
        return selected(bank, yellowType + (yellowType < 8 ? 0 : direction));
    };
    const bool showPose = pose && pose->position.plane == plane &&
                          (!pose->fighting ||
                           colony.fightingAt(pose->position.x, pose->position.y, underground, side));
    const GridPoint replace = showPose ? GridPoint{pose->position.x, pose->position.y}
                                       : GridPoint{-1, -1};
    const bool showEgg = underground && eggStage >= 1 && eggStage <= 7;
    const bool showScent = !underground && scentLayer >= 0 && scentLayer <= 4;
    const auto battle = ambient(bank, fightBase + static_cast<int>(colony.turns() % fightFrames));

    for (int row = 0; row < scene.rows; ++row) {
        for (int col = 0; col < scene.columns; ++col) {
            const GridPoint at{scene.origin.x + col, scene.origin.y + row};
            auto &cell = scene.cells[row * scene.columns + col];
            cell = {};
            if (showScent) {
                cell.scent = scentLayer == 0 ? colony.alarmScent(at)
                    : colony.scent(scentLayer >= 3 ? Side::Red : Side::Black,
                                   scentLayer == 2 || scentLayer == 4, at.x, at.y);
            } else {
                cell.ground = static_cast<std::uint8_t>(game.groundAt(at.x, at.y) + (underground ? 0x90u : 0u));
            }
            if (const auto corpse = colony.corpseAt({at.x, at.y, plane})) {
                const auto poseIndex = corpsePoseAt(at) + (static_cast<int>(*corpse) - 1) * 4;
                cell.corpse = TileSprite{static_cast<std::uint8_t>(poseIndex), Bank::Corpse, Inversion::None};
            }
            const auto life = game.lifeAt(at.x, at.y);
            if (showPose && at == replace) {
                cell.sprite = pose->fighting ? ambient(bank, fightBase + pose->direction)
                                             : yellowTile(pose->direction);
            } else if (colony.fightingAt(at.x, at.y, underground, side)) {
                cell.sprite = battle;
            } else if (!life || (animal && life == ColonySimulation::caterpillarMarker) ||
                       (showPose && life == controlledMarker)) {
                continue;
            } else if (life == controlledMarker && showEgg) {
                cell.sprite = firstBrood ? ambient(bank, eggStage) : selected(bank, eggStage);
            } else if (life == controlledMarker) {
                cell.sprite = yellowTile(yellow.direction);
            } else if (firstBrood && underground && side == Side::Black && (life & 0xf0) == 0x60) {
                cell.sprite = selected(bank, life);
            } else {
                cell.sprite = ambient(bank, life);
            }
        }
    }

    if (animal) {
        const auto &body = animal->body();
        for (std::size_t part = 0; part < body.size(); ++part) {
            const auto at = body[part];
            if (at != replace && contains(scene, at) &&
                game.lifeAt(at.x, at.y) == ColonySimulation::caterpillarMarker) {
                const auto tile = caterpillarTiles::segment(body, animal->heading(), part,
                                                            part + 1 == body.size());
                auto &cell = cellAt(scene, at);
                cell.ground = caterpillarTiles::encode(tile);
                cell.scent.reset();
                cell.corpse.reset();
            }
        }
    }
    if (!underground) {
        const auto state = colony.spider();
        scene.spider = LocalSpiderPose{state.position, state.heading, state.animationFrame};
    }
}

} // namespace antcolonysim
