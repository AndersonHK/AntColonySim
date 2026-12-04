#include "DosSimPoint.h"
#include "DosSimSave.h"
#include "Nest.h"
#include "SurfaceWorld.h"
#include "YardLife.h"
#include "platform/SaveFiles.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace {

using namespace antcolonysim;
using Side = Nest::Colony;

void require(bool condition, const char *problem) {
    if (!condition)
        throw std::runtime_error(problem);
}

constexpr std::size_t mapCell(GridPoint at) {
    return static_cast<std::size_t>(at.x * SurfaceWorld::height + at.y);
}

class EntranceSaveFixture {
  public:
    EntranceSaveFixture() {
        const auto time = std::chrono::steady_clock::now().time_since_epoch().count();
        directory = std::filesystem::temp_directory_path() /
                    ("antcolonysim-entrances-" + std::to_string(storage::processId()) + "-" +
                     std::to_string(time));
        require(std::filesystem::create_directory(directory), "Could not reserve an entrance save fixture directory");
    }
    ~EntranceSaveFixture() {
        std::error_code error;
        std::filesystem::remove(file(), error);
        std::filesystem::remove(directory, error);
    }
    std::filesystem::path file() const { return directory / "entrances.ANT"; }

  private:
    std::filesystem::path directory;
};

void checkShiftedEntranceRoundTrip() {
    constexpr GridPoint oldBlack{9, 25}, oldRed{110, 58};
    constexpr GridPoint black{54, 20}, earlierBlack{59, 16}, red{92, 23}, earlierRed{90, 17};
    constexpr GridPoint border{55, 20}, puddle{61, 19};
    DosSimSave save;
    auto map = save.record("MapA");
    for (const auto at : {oldBlack, oldRed})
        map[mapCell(at)] = 0x50;
    for (const auto at : {black, border, puddle})
        map[mapCell(at)] = 0x76;
    save.set("HoleMapB", oldBlack.x, oldBlack.y);
    save.set("HoleMapR", oldRed.x, oldRed.y);

    SurfaceWorld surface(13);
    YardLife weather(13);
    surface.readDos(save);
    weather.readDos(save);
    require(surface.placeEntranceAt(false, earlierBlack.x, earlierBlack.y) &&
                surface.placeEntranceAt(false, black.x, black.y) &&
                surface.placeEntranceAt(true, earlierRed.x, earlierRed.y) &&
                surface.placeEntranceAt(true, red.x, red.y),
            "Could not place shifted mouths beside older DOS links");
    const auto moundBorder = surface.tile(border.x, border.y);
    surface.writeDos(save);
    weather.writeDos(save);
    require(readDosPoint(save, "LastNewHoleB") == black && readDosPoint(save, "LastNewExitB") == GridPoint{54, 0} &&
                readDosPoint(save, "LastNewHoleR") == red && readDosPoint(save, "LastNewExitR") == GridPoint{28, 0} &&
                save.get("HoleMapB", 54) == black.x && save.get("HoleMapR", 28) == red.x &&
                !save.get("HoleMapB", black.y) && !save.get("HoleMapR", red.y) &&
                map[mapCell(black)] == 0x50 && map[mapCell(border)] == moundBorder && map[mapCell(puddle)] == 0x76,
            "DOS export changed entrance columns, native mound art or unrelated rain");

    const EntranceSaveFixture fixture;
    saveDosSimSave(fixture.file(), save);
    auto loaded = loadDosSimSave(fixture.file());
    require(loaded == save && std::filesystem::file_size(fixture.file()) == DosSimSave::wireSize,
            "Entrance save did not preserve the English DOS wire layout");
    SurfaceWorld restored(17);
    restored.readDos(loaded);
    require(restored.entrance(false, 25) == oldBlack && restored.entrance(true, 58) == oldRed &&
                restored.entrance(false, 54) == black && restored.entrance(false, 59) == earlierBlack &&
                restored.entrance(true, 28) == red && restored.entrance(true, 26) == earlierRed &&
                restored.lastEntranceColumn(false) == 54 && restored.lastEntranceColumn(true) == 28,
            "Reloading .ANT mispaired a DOS-compatible or shifted native entrance");

    auto changedMap = loaded.record("MapA");
    changedMap[mapCell({earlierBlack.x, 37})] = 0x50;
    changedMap[mapCell({black.x, 39})] = 0x50;
    changedMap[mapCell({earlierRed.x, 26})] = 0x50;
    changedMap[mapCell(oldRed)] = 0;
    changedMap[mapCell({oldRed.x, 41})] = 0x50;
    restored.readDos(loaded);
    require(restored.entrance(false, 54) == black && restored.entrance(false, 59) == GridPoint{earlierBlack.x, 59} &&
                restored.entrance(true, 26) == GridPoint{earlierRed.x, 26} &&
                restored.entrance(true, 58) == oldRed,
            "Ambiguous or off-band DOS links were moved to unrelated mouth artwork");
}

DosSimSave worldFixture() {
    DosSimSave save;
    save.set("CurGameType", 2);
    save.set("MeNestStarted", 1);
    writeDosPoint(save, "CurYardPnt", {5, 9});
    save.set("YMapPopB", 17, 5 * 16 + 9);
    save.set("YMapPopR", 24, 9 * 16 + 5);
    save.set("YMapSeeds", 0x8234, 9 * 12 + 5);
    save.set("QueenStorageB", 7);
    save.set("SwarmCntB", 21);
    save.set("FlyAwayB", 148);
    save.set("SwarmDelayB", 11);
    save.set("QueenStorageR", 4);
    save.set("SwarmCntR", 15);
    save.set("FlyAwayR", 82);
    save.set("SwarmDelayR", 3);
    save.set("RainOn", 1);
    save.set("RainCnt", 100);
    save.set("RxTab", 12, 0);
    save.set("RyTab", 20, 0);
    save.set("WaterTable", 54);
    save.set("YardCycle", 123);
    save.set("BoyX", 201);
    save.set("BoyY", 73);
    save.set("BoyFrame", 5);
    save.set("NodeCnt", 1);
    save.set("DogFrame", 2);
    save.set("CatOn", 1);
    save.set("CatFrame", 2);
    save.set("BirdOn", 1);
    save.set("MePlane", 2);
    save.set("MeLocX", 12);
    save.set("MeLocY", 3);
    save.set("MeDir", 6);
    save.set("MeHealth", 42);
    save.set("MeType", 0x18);
    save.set("RebornX", 13);
    save.set("RebornY", 4);
    save.set("JustToBeMean", 0xabcd);
    auto surface = save.record("MapA");
    surface[mapCell({12, 20})] = 0x76;
    surface[mapCell({8, 22})] = 0x4a;
    surface[mapCell({9, 25})] = 0x50;
    save.set("HoleMapB", 9, 25);
    writeDosPoint(save, "LastNewHoleB", {9, 25});
    for (const auto name : {"MapB", "MapR"}) {
        auto nest = save.record(name);
        for (int x = 0; x < Nest::width; ++x) {
            for (int y = 0; y < Nest::height; ++y) {
                nest[mapCell({x, y})] = y >= 54 ? 0x5d : 0x2e;
            }
        }
        nest[mapCell({12, 3})] = 0;
        nest[mapCell({13, 4})] = 0x12;
        nest[mapCell({24, 54})] = 0x4e;
    }
    auto blackNest = save.record("MapB");
    for (int x = 12; x <= 25; ++x)
        blackNest[mapCell({x, 3})] = 0;
    blackNest[mapCell({25, 1})] = 0;
    blackNest[mapCell({25, 2})] = 0;
    blackNest[mapCell({25, 0})] = 0x18;
    return save;
}

void checkNourishmentDosRoundTrip(SurfaceWorld &surface) {
    for (const auto field : {"MeHealth", "HealthB", "HealthR", "H_BHeal", "H_RHeal"})
        require(DosSimSave::descriptor(field).elementSize == 2,
                "A DOS nourishment field changed signed word width");
    Nest nest(surface, Nest::Start{0, 0, false});
    const auto check = [&](unsigned initial, unsigned turns, int savedPoints, int savedMode) {
        auto save = worldFixture();
        nest.readDos(save);
        nest.nourishment() = Nourishment(initial);
        for (unsigned turn = 0; turn < turns; ++turn)
            nest.nourishment().advanceTurn();
        nest.writeDos(save);
        require(save.get("MeMode") == savedMode && save.get("MeHealth") == savedPoints,
                "DOS vitality quantization rounded incorrectly or changed alive state");
        nest.readDos(save);
        nest.restoreDosPlayerMarker();
        require(nest.nourishment().health() == static_cast<unsigned>(savedPoints) * Nourishment::unitsPerPoint &&
                    nest.nourishment().alive() == (savedMode == 0) &&
                    nest.adultAt(12, 3, Side::Black) == (savedMode == 0 ? 0xff : 0),
                "Reloaded DOS health or player occupancy differs from its encoded state");
    };
    check(100, 0, 100, 0);
    check(42, 64, 42, 0); // 128 raw units spent, exactly half a point.
    check(42, 65, 41, 0); // 130 raw units spent, just over half a point.
    check(1, 127, 1, 0);  // A positive subpoint reserve saves alive.
    check(1, 128, 0, 1);
    check(0, 0, 0, 1);
}

} // namespace

void checkWorldDos() {
    checkShiftedEntranceRoundTrip();
    auto save = worldFixture();
    constexpr std::array<std::uint8_t, 4> pointBytes{5, 0, 9, 0};
    require(std::ranges::equal(save.record("CurYardPnt"), pointBytes),
            "DOS points did not use x/y little-endian word order");
    SurfaceWorld surface(13);
    checkNourishmentDosRoundTrip(surface);
    Nest nest(surface);
    YardCampaign campaign(13);
    YardLife weather(13);
    surface.readDos(save);
    nest.readDos(save);
    campaign.readDos(save);
    weather.readDos(save);
    require(surface.entranceX(false, 25) == 9 && surface.lastEntranceColumn(false) == 25 &&
                surface.foodUnits() == 3 && nest.foodUnits(Side::Black) == 3,
            "DOS terrain import lost holes, axis order or visible food stock");
    require(weather.raining() && weather.waterTable() == 54 &&
                weather.surfaceTile(12, 20, surface.tile(12, 20)) == 0x76 &&
                nest.tile(24, 54, Side::Black) == 0x4e && nest.tile(25, 54, Side::Red) == 0x5d &&
                nest.terrainTile(25, 54, Side::Red) == 0x2e,
            "DOS import lost a rain phase or submerged terrain representation");
    require(nest.life(12, 3, Side::Black) == 0 && nest.yellow().direction == 6 &&
                nest.yellow().carryingFood && nest.nourishment().health() == 42 * Nourishment::unitsPerPoint,
            "DOS player import did not preserve its state separately from occupancy");
    nest.restoreDosPlayerMarker();
    require(nest.life(12, 3, Side::Black) == 0xff, "Missing restored DOS player marker");
    require(campaign.current() == GridPoint{5, 9} && campaign.seedAt(5, 9) == 0x8234 &&
                campaign.patch(5, 9).black == 17 && campaign.patch(9, 5).red == 24 &&
                campaign.queens() == 7 && campaign.flightSize() == 21 &&
                campaign.swarmTurns() == 148 && campaign.redQueens() == 4 &&
                campaign.redFlightSize() == 15 && campaign.redSwarmTurns() == 82,
            "DOS campaign import transposed the maps or lost a side's flight state");
    require(weather.sprites(true)[0].picture == 8005 && weather.sprites(false)[1].picture == 8502 &&
                weather.sprites(false)[2].picture == 1302 &&
                weather.sprites(false)[3].picture == 1250,
            "DOS yard actors did not restore their visible frames");

    const auto templateBytes = save;
    surface.writeDos(save);
    campaign.writeDos(save);
    nest.writeDos(save);
    weather.writeDos(save);
    for (const auto name : {"MapA", "MapB", "MapR", "HoleMapB", "HoleMapR",
                           "YMapPopB", "YMapPopR", "YMapSeeds", "RxTab"}) {
        require(std::ranges::equal(save.record(name), templateBytes.record(name)),
                "DOS export did not reconstruct the original mapped terrain or seed values");
    }
    require(save.get("MeType") == 0x18 && save.get("MeHealth") == 42 &&
                save.get("SwarmDelayB") == 11 && save.get("SwarmDelayR") == 3 &&
                save.get("JustToBeMean") == templateBytes.get("JustToBeMean"),
            "DOS export lost player cargo, flight timers, or an unrelated record");

    auto poses = templateBytes;
    poses.set("NodeNum", 16);
    poses.set("NodeCnt", 0);
    poses.set("DogDir", 5);
    poses.set("DogFrame", 103);
    poses.set("CatOn", 0);
    poses.set("CatFrame", 30);
    poses.set("CatCycle", 4095);
    poses.set("BirdOn", 2);
    poses.set("BirdFrame", 1);
    for (const int frame : {-1, 200, 201, 900, 901, 902, 903, 905}) {
        poses.set("BoyFrame", frame);
        weather.readDos(poses);
        const auto yard = weather.sprites(false);
        require(weather.sprites(true)[0].picture == (frame < 0 ? 0 : 8000 + frame) &&
                    yard[1].picture == 8603 && yard[2].picture == 0 && yard[3].picture == 1251,
                "DOS load rejected or changed an authored yard pose");
        weather.writeDos(poses);
        require(poses.get("BoyFrame") == frame && poses.get("CatFrame") == 30 &&
                    poses.get("CatCycle") == 4095,
                "DOS export lost a valid hidden frame or actor cycle");
    }
    auto missingPose = templateBytes;
    missingPose.set("BoyFrame", 904);
    bool rejectedPose = false;
    try {
        weather.readDos(missingPose);
    } catch (const std::runtime_error &) {
        rejectedPose = true;
    }
    require(rejectedPose, "DOS load accepted a boy frame absent from the installed atlas");

    auto crossing = templateBytes;
    crossing.set("MeMoveMe", 1);
    crossing.set("MeCmd", 0);
    crossing.set("MeGoalPlane", 1);
    crossing.set("MeGoalX", 15);
    crossing.set("MeGoalY", 25);
    nest.restoreDosPlayerOrder(crossing);
    require(nest.hasOrder(), "DOS load discarded an outstanding nest exit order");
    nest.writeDos(crossing);
    require(crossing.get("MeMoveMe") == 1 && crossing.get("MeGoalPlane") == 1 &&
                crossing.get("MeGoalX") == 15 && crossing.get("MeGoalY") == 25,
            "DOS export wrote the entrance waypoint instead of the real surface destination");
    for (int turn = 0; turn < 80 && nest.hasOrder(); ++turn)
        static_cast<void>(nest.step());
    const auto arrived = nest.yellow();
    require(!nest.hasOrder() && !arrived.underground && arrived.x == 15 && arrived.y == 25,
            "The restored DOS order failed to cross planes and reach its destination");
    require(nest.command(9, 25), "The imported surface mouth rejected a return command");
    for (int turn = 0; turn < 80 && nest.hasOrder(); ++turn)
        static_cast<void>(nest.step());
    const auto returned = nest.yellow();
    require(returned.underground && returned.colony == Side::Black && returned.x == 25 &&
                returned.y == 1 && returned.carryingFood,
            "The imported surface mouth failed to return to its saved shaft");

    auto dig = templateBytes;
    dig.set("MeMoveMe", 1);
    dig.set("MeCmd", 2);
    dig.set("MeGoalPlane", 2);
    dig.set("MeGoalX", 12);
    dig.set("MeGoalY", 4);
    dig.set("MeCrazyCnt", -2);
    surface.readDos(dig);
    nest.readDos(dig);
    nest.restoreDosPlayerMarker();
    nest.restoreDosPlayerOrder(dig);
    require(nest.hasOrder() && nest.step() == Nest::StepResult::Digging &&
                nest.yellow().y == 3 && nest.terrainTile(12, 4, Side::Black) >= 0x20,
            "The restored DOS dig order did not begin with a strike in place");
    nest.writeDos(dig);
    nest.readDos(dig);
    nest.restoreDosPlayerMarker();
    nest.restoreDosPlayerOrder(dig);
    require(nest.step() == Nest::StepResult::Digging && nest.yellow().y == 3 &&
                nest.terrainTile(12, 4, Side::Black) >= 0x20,
            "DOS load did not restart the partial dig order with an intact tile");
    require(nest.step() == Nest::StepResult::Dug && nest.yellow().y == 3 &&
                nest.terrainTile(12, 4, Side::Black) < 0x20,
            "The second strike did not excavate the selected tile in place");
    require(nest.step() == Nest::StepResult::Moved && nest.yellow().y == 4 && !nest.hasOrder(),
            "The restored DOS dig order did not enter the tile after excavating it");

    auto invalid = templateBytes;
    invalid.set("DogDir", 6);
    bool rejected = false;
    try {
        weather.readDos(invalid);
    } catch (const std::runtime_error &) {
        rejected = true;
    }
    require(rejected, "DOS yard import accepted a direction outside the movement table");
}
