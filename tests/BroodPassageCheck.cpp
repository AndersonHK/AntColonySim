#include "Tiles.h"
#include "DosSimPoint.h"
#include "QuickGame.h"
#include "Resources.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <stdexcept>

namespace {

using namespace antcolonysim;
using namespace std::chrono_literals;
using Side = Nest::Colony;
using Bank = TileSprite::Bank;
using Inversion = TileSprite::Inversion;

constexpr GridPoint stacked{32, 3};
constexpr GridPoint adultStart{32, 4};
constexpr GridPoint destination{32, 2};

void require(bool condition, const char *problem) {
    if (!condition)
        throw std::runtime_error(problem);
}

void setLifeRecord(DosSimSave &save, std::size_t slot, GridPoint at, int type, int mode,
                   int status = 0) {
    save.set("BlistX", at.x, slot);
    save.set("BlistY", at.y, slot);
    save.set("BlistT", type, slot);
    save.set("BlistM", mode, slot);
    save.set("BlistS", status, slot);
}

DosSimSave corridor(const Resources &resources) {
    auto save = QuickGame(resources, 14161).toDos();
    save.set("GameTime", 2);
    save.set("Cycle", 2);
    save.set("WaterTable", 64);
    save.set("RainOn", 0);
    save.set("SpidOn", 0);
    save.set("ListIndexA", 0);
    save.set("ListIndexB", 2);
    save.set("ListIndexR", 0);
    save.set("MeMoveMe", 0);
    save.set("MeMode", 0);
    save.set("MePlane", 2);
    save.set("MeLocX", adultStart.x);
    save.set("MeLocY", adultStart.y);
    save.set("MeType", 0x10);
    save.set("MeDir", 0);
    save.set("MeHealth", 100);
    std::ranges::fill(save.record("MapA"), std::uint8_t{0});
    std::ranges::fill(save.record("MapB"), std::uint8_t{0x2e});
    std::ranges::fill(save.record("MapR"), std::uint8_t{0x2e});
    std::ranges::fill(save.record("HoleMapB"), std::uint8_t{0});
    std::ranges::fill(save.record("HoleMapR"), std::uint8_t{0});
    save.record("MapA")[32 * SurfaceWorld::height + 32] = 0x50;
    auto map = save.record("MapB");
    map[32 * Nest::height] = 0x18;
    for (int y = 1; y <= 5; ++y)
        map[static_cast<std::size_t>(32 * Nest::height + y)] = 0;
    save.set("HoleMapB", 32, 32);
    writeDosPoint(save, "LastNewHoleB", {32, 32});
    writeDosPoint(save, "LastNewExitB", {32, 0});
    setLifeRecord(save, 0, stacked, 2, 8);
    setLifeRecord(save, 1, stacked, 5, 8);
    return save;
}

void checkRenderedTile(QuickGame &game, GridPoint at, std::span<const std::uint32_t, Tiles::pixelCount> expected,
                       int scentLayer = -1) {
    game.centerAt(at.x, at.y);
    const auto [left, top] = game.viewOrigin();
    std::vector<std::uint32_t> frame(QuickGame::width * QuickGame::height);
    game.render(frame, -1, scentLayer);
    for (int row = 0; row < Tiles::side; ++row) {
        const auto source = expected.begin() + row * Tiles::side;
        const auto output = frame.begin() + ((at.y - top) * Tiles::side + row) * QuickGame::width +
                            (at.x - left) * Tiles::side;
        require(std::equal(source, source + Tiles::side, output),
                "The local frame did not paint ground brood in the expected layers");
    }
}

void checkStackedEgg(const Tiles &tiles, QuickGame &game, std::optional<TileSprite> adult = {}) {
    std::array<std::uint32_t, Tiles::pixelCount> expected{};
    tiles.compose(expected, 0x90, adult, TileSprite{2, Bank::Nest, Inversion::AllPlanes});
    checkRenderedTile(game, stacked, expected);
}

} // namespace

void checkBroodPassage(const Resources &resources) {
    auto save = corridor(resources);
    const Tiles tiles(resources);
    {
        constexpr GridPoint drop{70, 20};
        auto outside = save;
        outside.set("MePlane", 1);
        outside.set("MapPlane", 1);
        outside.set("MeLocX", drop.x);
        outside.set("MeLocY", drop.y);
        outside.record("MapA")[drop.x * SurfaceWorld::height + drop.y] = 0x48;
        outside.set("ListIndexA", 1);
        outside.set("AlistX", 71, 0);
        outside.set("AlistY", 20, 0);
        outside.set("AlistT", 0x83, 0);
        outside.set("AlistM", 8, 0);
        auto player = QuickGame::fromDos(resources, outside);
        const auto handle = [&](int x) {
            return player->commandWorld(x, 20, true, false, Side::Black) &&
                   player->update(125ms) == Nest::StepResult::BroodHandled;
        };
        require(handle(71) && player->toDos().get("MeEgg") == 0x83,
                "Yellow failed to pick up a red surface egg");
        player = QuickGame::fromDos(resources, player->toDos());
        require(handle(70), "Yellow failed to set the egg down on its current tile");
        const auto dropped = player->toDos();
        require(dropped.get("ListIndexA") == 1 && dropped.get("AlistX", 0) == 70 &&
                    dropped.get("AlistT", 0) == 0x83,
                "The surface drop lost the red egg's identity or position");
        const TileSprite yellow{static_cast<std::uint8_t>(0x10 + player->yellow().direction),
                                Bank::Surface, Inversion::None};
        const TileSprite redEgg{3, Bank::Surface, Inversion::SecondPlane};
        std::array<std::uint32_t, Tiles::pixelCount> expected{};
        tiles.compose(expected, 0x48, yellow, redEgg);
        checkRenderedTile(*player, drop, expected);
        tiles.packScent(expected, player->simulation().alarmScent(drop), yellow, redEgg);
        checkRenderedTile(*player, drop, expected, 0);
        require(handle(70), "The surface egg under yellow could not be picked up again");
    }
    {
        auto red = save;
        red.set("MePlane", 3);
        red.set("MeLocY", stacked.y);
        red.set("MeDir", 2);
        red.set("ListIndexR", 1);
        red.record("MapR")[stacked.x * Nest::height + stacked.y] = 0x11;
        red.set("RlistX", stacked.x, 0);
        red.set("RlistY", stacked.y, 0);
        red.set("RlistT", 0x83, 0);
        red.set("RlistM", 8, 0);
        red.set("RlistS", 0, 0);
        auto player = QuickGame::fromDos(resources, red);
        player->showPlane(true, Side::Red);
        const TileSprite yellow{0x12, Bank::Nest, Inversion::None};
        const TileSprite redEgg{3, Bank::Nest, Inversion::SecondPlane};
        std::array<std::uint32_t, Tiles::pixelCount> expected{};
        tiles.compose(expected, 0xa1, yellow, redEgg);
        checkRenderedTile(*player, stacked, expected);
    }
    {
        auto foodFloor = save;
        foodFloor.record("MapB")[destination.x * Nest::height + destination.y] = 0x11;
        auto courier = QuickGame::fromDos(resources, foodFloor);
        const auto handle = [&](GridPoint at) {
            require(courier->commandWorld(at.x, at.y, true, true, Side::Black),
                    "Yellow ant rejected a brood order");
            for (int turn = 0; turn < 8; ++turn) {
                const auto step = courier->update(125ms);
                if (step == Nest::StepResult::BroodHandled || step == Nest::StepResult::Rejected)
                    return step;
            }
            throw std::runtime_error("Yellow ant did not complete its brood order");
        };
        require(handle(stacked) == Nest::StepResult::BroodHandled &&
                    courier->controlledType() == 8 && courier->simulation().groundBroodAt(Side::Black, stacked) == 1,
                "Picking up one egg also moved its stack mate");
        const auto loaded = courier->toDos();
        require(loaded.get("MeEgg") == 2 && loaded.get("ListIndexB") == 1,
                "Saving a carried egg duplicated it or lost its stage");
        courier = QuickGame::fromDos(resources, loaded);
        require(handle(stacked) == Nest::StepResult::Rejected && courier->controlledType() == 8,
                "Player stacked eggs or lost the rejected drop");
        require(handle(destination) == Nest::StepResult::BroodHandled &&
                    courier->controlledType() == 0x10 &&
                    courier->simulation().groundBroodAt(Side::Black, destination) == 1 &&
                    courier->simulation().census(Side::Black).food == 2 &&
                    courier->simulation().census(Side::Black).eggs == 2,
                "The delivered egg or its underlying food stack was lost");
    }
    auto player = QuickGame::fromDos(resources, save);
    player->showPlane(true, Side::Black);
    require(player->lifeAt(stacked.x, stacked.y) == 2 &&
                player->simulation().census(Side::Black).eggs == 2,
            "A loaded stack lost brood or exposed the wrong slot");
    require(player->commandWorld(destination.x, destination.y, false, true, Side::Black),
            "Player input rejected the route over stacked brood");
    player->update(125ms);
    require(GridPoint{player->yellow().x, player->yellow().y} == stacked &&
                player->lifeAt(stacked.x, stacked.y) == 0xff,
            "The player could not enter the egg tile");
    checkStackedEgg(tiles, *player, TileSprite{static_cast<std::uint8_t>(0x10 + player->yellow().direction),
                                              Bank::Nest, Inversion::None});
    player->update(125ms);
    require(GridPoint{player->yellow().x, player->yellow().y} == destination &&
                player->lifeAt(stacked.x, stacked.y) == 2,
            "The player's movement did not reveal the brood again");
    checkStackedEgg(tiles, *player);

    save.set("MeMode", 2);
    save.set("ListIndexB", 3);
    setLifeRecord(save, 2, adultStart, 0x10, 2);
    auto worker = QuickGame::fromDos(resources, save);
    worker->showPlane(true, Side::Black);
    worker->update(125ms);
    const auto workerMarker = worker->lifeAt(stacked.x, stacked.y);
    require((workerMarker & 0xf0) == 0x10,
            "Autonomous routing avoided the only exit through stacked brood");
    checkStackedEgg(tiles, *worker, TileSprite{workerMarker, Bank::Nest, Inversion::AllPlanes});
    worker->update(125ms);
    require(worker->lifeAt(stacked.x, stacked.y) == 2 &&
                (worker->lifeAt(destination.x, destination.y) & 0x70) == 0x10 &&
                worker->simulation().census(Side::Black).eggs == 2,
            "An autonomous step displaced or erased brood data");
    checkStackedEgg(tiles, *worker);

    setLifeRecord(save, 2, adultStart, 0x0e, 1, 4);
    auto nurse = QuickGame::fromDos(resources, save);
    nurse->showPlane(true, Side::Black);
    const auto &census = nurse->simulation().census(Side::Black);
    require(census.eggs == 3 && census.carriedBrood == 1 &&
                nurse->simulation().carriedBroodStage(Side::Black, adultStart) == 4 &&
                (nurse->lifeAt(adultStart.x, adultStart.y) & 0x70) == 0x10,
            "Carried brood was not attached to its worker on DOS load");
    const auto exported = nurse->toDos();
    const auto types = exported.record("BlistT").first(3);
    require(std::ranges::count(types, 2) == 1 && std::ranges::count(types, 5) == 1 &&
                std::ranges::count(types, 0x0e) == 1 && exported.get("BlistS", 0) == 4,
            "DOS export duplicated carried brood or lost one of the stacked stages");

    // Queen and closed soil leave no spare nursery floor two cells from the stack.
    save.set("ListIndexB", 5);
    save.record("MapB")[32 * Nest::height + 5] = 0x2e;
    setLifeRecord(save, 2, adultStart, 0x10, 1);
    setLifeRecord(save, 3, {32, 1}, 0x60, 9);
    setLifeRecord(save, 4, {32, 2}, 0x68, 9);
    auto blocked = QuickGame::fromDos(resources, save);
    require(blocked->simulation().census(Side::Black).queenAlive,
            "Rollback fixture lost the queen defining its laying cell");
    blocked->update(125ms);
    require(blocked->simulation().census(Side::Black).carriedBrood == 0 &&
                blocked->simulation().groundBroodAt(Side::Black, stacked) == 2,
            "A nurse took brood even though it had no reachable nursery destination");
}
