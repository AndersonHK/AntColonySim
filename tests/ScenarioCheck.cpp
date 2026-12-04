#include "QuickGame.h"
#include "DistanceField.h"
#include "DosSimSave.h"
#include "EditionProfile.h"
#include "FoundingSiteFixture.h"
#include "GameDesktop.h"
#include "GuiResources.h"
#include "LocalTables.h"
#include "NativeSnapshot.h"
#include "Resources.h"
#include "Tiles.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <optional>
#include <stdexcept>

void checkScenarioDesktop(const antcolonysim::Resources &resources);
antcolonysim::DosSimSave persistScenarioSave(const antcolonysim::DosSimSave &save);

namespace {
using namespace antcolonysim;
using namespace std::chrono_literals;
using Side = Nest::Colony;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

bool click(QuickGame &game, GridPoint at, bool right, bool below = false, Side side = Side::Black) {
    game.showPlane(below, side);
    game.centerAt(at.x, at.y);
    const auto [left, top] = game.viewOrigin();
    return game.command((at.x - left) * 16, (at.y - top) * 16, right);
}

template <typename Predicate>
void until(QuickGame &game, unsigned limit, Predicate ready, const char *message) {
    for (unsigned i = 0; i < limit && !ready(); ++i)
        game.update(125ms);
    require(ready(), message);
}

void checkTutorial(const Resources &resources) {
    QuickGame game(resources, 0x3751, GameMode::Tutorial);
    const int entrance = game.lastEntranceColumn(Side::Black);
    using enum TutorialLesson;
    require(game.tutorial().lesson() == Welcome && !game.tutorial().instruction().empty(),
            "Tutorial did not start with guidance");
    require(game.tutorialAction(TutorialAction::Acknowledge) &&
                !game.tutorialAction(TutorialAction::Acknowledge),
            "Tutorial accepted an unrelated acknowledgment");
    const auto at = game.yellow();
    require(click(game, {at.x, at.y + 2}, true, true), "Tutorial excavation was rejected");
    until(
        game, 24, [&] { return game.tutorial().lesson() == GoOutside; },
        "Tutorial did not detect player digging");
    const auto mouth = game.surfaceEntrance(Side::Black, entrance);
    require(mouth && click(game, *mouth, false),
            "Tutorial did not route toward the surface");
    until(
        game, 64, [&] { return game.tutorial().lesson() >= Explore; },
        "Tutorial did not detect emergence");
    if (game.tutorial().lesson() == Explore) {
        const auto out = game.yellow();
        std::optional<GridPoint> step;
        for (const auto direction : clockwiseDirections) {
            const auto next = gridNeighbor({out.x, out.y}, direction);
            if (next.x >= 0 && next.x < SurfaceWorld::width && next.y >= 0 && next.y < SurfaceWorld::height &&
                game.groundAt(next.x, next.y) < 0x50 && !game.lifeAt(next.x, next.y)) {
                step = next;
                break;
            }
        }
        require(step && click(game, *step, false), "Tutorial surface movement rejected");
    }
    until(
        game, 32, [&] { return game.tutorial().lesson() == Gather; },
        "Tutorial did not detect surface movement");
    const auto food = game.tutorial().foodTarget();
    require(food && click(game, *food, true), "Tutorial did not provide a food target");
    until(
        game, 32, [&] { return game.tutorial().lesson() == Return; },
        "Tutorial did not detect a carried ration");
    require(click(game, {entrance, 1}, false, true), "Tutorial could not return to the black nest");
    until(
        game, 64, [&] { return game.tutorial().lesson() == Deposit; },
        "Tutorial did not detect food brought home");
    const auto home = game.yellow();
    require(click(game, {home.x, home.y + 2}, true, true), "Tutorial deposit order rejected");
    until(
        game, 32, [&] { return game.tutorial().lesson() == Activity; },
        "Tutorial did not detect a deposit");
    int storedFood = 0;
    for (int y = 1; y < Nest::height; ++y)
        for (int x = 0; x < Nest::width; ++x) {
            const auto tile = game.groundAt(x, y);
            if (tile >= 0x10 && tile <= 0x13)
                storedFood += tile - 0x10 + 1;
        }
    require(storedFood > 0 && game.simulation().census(Side::Black).food == storedFood,
            "The player's deposit left the completed turn's food census out of date");
    game.setAllocation(false, {40, 30, 30});
    require(game.tutorial().complete(), "Tutorial did not finish after activity changed");

    const auto restored = QuickGame::fromDos(resources, game.toDos());
    require(restored->tutorial().complete(), "Tutorial did not restore completed lessons");
}

void checkDosSessionFields(const Resources &resources) {
    ScoreRules fractionalRule{};
    fractionalRule.quickMultiplier = 2;
    fractionalRule.quickDivisor = fractionalRule.turnsPerStep = fractionalRule.quickRampSteps = 1;
    fractionalRule.tiersPerOutcome = 1;
    fractionalRule.ratingStride = 1;
    const auto fractional = evaluateScore(fractionalRule, std::array<int, 8>{},
                                          3 * Nourishment::unitsPerPoint / 2, 1, false, false);
    require(fractional.overall == 4, "Scoring rounded the player's reserve before the rules were applied");

    QuickGame tutorial(resources, 0x3751, GameMode::Tutorial);
    auto lesson = tutorial.toDos();
    // DOS shows the yellow-ant introduction at 2. The next native checkpoint is digging.
    lesson.set("TutLesson", 2);
    lesson.set("CurExpTool", 0);
    auto learning = QuickGame::fromDos(resources, lesson);
    require(learning->mode() == GameMode::Tutorial &&
                learning->tutorial().lesson() == TutorialLesson::Dig,
            "An intermediate DOS lesson did not project to native digging");
    learning->setTracking(true);
    learning->pan(1, 1);
    const auto untouchedLesson = persistScenarioSave(learning->toDos());
    require(untouchedLesson.get("TutLesson") == 2 && untouchedLesson.get("CurExpTool") == 0 &&
                untouchedLesson.get("OptionStates", 0) == 1,
            "Changing view controls discarded the original DOS lesson");
    const auto ant = learning->yellow();
    require(click(*learning, {ant.x, ant.y + 2}, true, true),
            "The imported lesson could not dispatch an ordinary dig command");
    until(*learning, 24, [&] { return learning->tutorial().lesson() == TutorialLesson::GoOutside; },
          "Progress from an intermediate DOS lesson did not reach the next checkpoint");
    require(learning->toDos().get("TutLesson") == 10,
            "The DOS lesson did not update after native progress");

    lesson.set("TutLesson", 54);
    const auto late = QuickGame::fromDos(resources, lesson);
    require(late->tutorial().complete() && late->toDos().get("TutLesson") == 54,
            "A DOS lesson beyond the native guide did not round-trip");
    const auto edition = readEditionProfile(resources.dataDirectory() / editionProfileFilename);
    const auto beforeScore = late->toDos();
    const auto score = late->statusScore();
    require(score.total.has_value() == edition.score.has_value() && late->toDos() == beforeScore,
            "The reimported scoring rules were ignored or scoring changed the save");
    if (edition.score) {
        const auto expected = evaluateScore(*edition.score, score.percentages, late->yellowHealth(),
                                             late->turns(), false, false);
        require(score.total->overall == expected.overall && score.total->rating == expected.rating,
                "Imported session scoring did not use the edition profile");
    }

    QuickGame experimental(resources, 0x3751, GameMode::Experimental);
    auto editor = experimental.toDos();
    for (int originalTool : {0, 37}) {
        // Zero is the DOS inspect tool. The second code exercises an unknown saved selector.
        editor.set("CurExpTool", originalTool);
        auto editing = QuickGame::fromDos(resources, editor);
        require(editing->mode() == GameMode::Experimental &&
                    editing->experimentalTool() == ExperimentalTool::Food,
                "An unmapped DOS tool did not use the native default");
        editing->setExperimentalTool(ExperimentalTool::Food);
        editing->showPlane(true, Side::Red);
        const auto untouchedTool = persistScenarioSave(editing->toDos());
        require(untouchedTool.get("CurExpTool") == originalTool && untouchedTool.get("MapPlane") == 3,
                "An unchanged native tool lost its imported DOS selector");
        editing->setExperimentalTool(ExperimentalTool::Dig);
        require(click(*editing, {50, 50}, false, true) && editing->toDos().get("CurExpTool") == 2,
                "Choosing and using Dig did not record the DOS dig selector");
        editing->setExperimentalTool(ExperimentalTool::Food);
        const auto changedTool = persistScenarioSave(editing->toDos());
        require(changedTool.get("CurExpTool") == 4 &&
                    QuickGame::fromDos(resources, changedTool)->experimentalTool() == ExperimentalTool::Food,
                "Returning to the fallback tool resurrected the original DOS selector");
    }
}

void prepareQueenFlood(DosSimSave &save, Side side) {
    constexpr int depth = Nest::height - 4;
    const bool red = side == Side::Red;
    const auto map = red ? "MapR" : "MapB";
    const auto types = save.record(red ? "RlistT" : "BlistT");
    const auto columns = save.record(red ? "RlistX" : "BlistX");
    const auto count = static_cast<std::size_t>(save.get(red ? "ListIndexR" : "ListIndexB"));
    int parts = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const int caste = types[i] & 0x78;
        if (caste != 0x60 && caste != 0x68)
            continue;
        save.set(red ? "RlistY" : "BlistY", depth, i);
        save.set(map, 0, columns[i] * Nest::height + depth);
        ++parts;
    }
    require(parts == 2, "Quick Game fixture lacked a resident queen");
    save.set("WaterTable", depth + 1);
    save.set("RainOn", 1);
    save.set("RainCnt", 300);
}

void checkQuickOutcome(const Resources &resources) {
    QuickGame opening(resources, 0x3751);
    const auto initial = opening.toDos();
    GameDesktop desktop(resources, 0);
    for (const auto victim : {Side::Black, Side::Red}) {
        auto save = initial;
        prepareQueenFlood(save, victim);
        auto game = QuickGame::fromDos(resources, save);
        require(game->quickOutcome() == CampaignOutcome::InProgress &&
                    game->simulation().census(Side::Black).queenAlive &&
                    game->simulation().census(Side::Red).queenAlive,
                "Quick Game result fixture did not start with two live queens");
        desktop.begin(*game);
        desktop.observe(*game);
        const int speed = desktop.speedFactor();
        until(
            *game, 300, [&] { return game->quickOutcome() != CampaignOutcome::InProgress; },
            "Flooded resident queen did not end Quick Game");
        const bool blackWon = victim == Side::Red;
        const auto expected = blackWon ? CampaignOutcome::Won : CampaignOutcome::Lost;
        const auto other = blackWon ? Side::Black : Side::Red;
        require(game->quickOutcome() == expected && !game->simulation().census(victim).queenAlive &&
                    game->simulation().census(other).queenAlive,
                "Quick Game declared the wrong winner after a resident queen died");
        desktop.observe(*game);
        require(desktop.layers(*game).valid() && desktop.key(*game, 32) &&
                    desktop.speedFactor() == speed && !desktop.takeEvent(),
                "Live Quick Game did not open the result panel on queen death");
        const auto turn = game->turns();
        game->update(2s);
        require(game->turns() == turn && !game->commandAtWorld({32, 2}, true, true, Side::Black),
                "Finished Quick Game continued simulating or accepted a movement order");

        save = persistScenarioSave(game->toDos());
        require(save.get("IsGameOver") == 1 && save.get("BlackWon") == int(blackWon),
                "Quick Game did not write the DOS result fields");
        auto restored = QuickGame::fromDos(resources, save);
        desktop.begin(*restored);
        const auto layers = desktop.layers(*restored);
        require(layers.valid() && restored->quickOutcome() == expected && restored->turns() == turn,
                "Finished Quick Game did not restore its result and turn");
        require(desktop.key(*restored, 32) && !desktop.takeEvent(),
                "Result dialog let another action bypass the acknowledgment");
        if (blackWon) {
            const auto button = ui::readWindow(resources, 24).at(12).rect;
            const int x = (button.left() + button.right()) / 2,
                      y = (button.top() + button.bottom()) / 2;
            desktop.down(*restored, x, y, false);
            desktop.up(*restored, x, y);
        } else {
            require(desktop.key(*restored, 13), "Quick Game did not accept result acknowledgment");
        }
        const auto next = desktop.takeEvent();
        require(next && next->action == DesktopAction::NewGame && !desktop.takeEvent(),
                "Quick Game result did not return to the scenario chooser exactly once");

        save.set("IsGameOver", 0);
        save.set("BlackWon", 0);
        auto older = QuickGame::fromDos(resources, save);
        older->update(125ms);
        require(older->quickOutcome() == CampaignOutcome::InProgress && older->turns() == turn + 1,
                "An older in-progress save incorrectly ended from an already missing queen");
    }

    auto both = initial;
    prepareQueenFlood(both, Side::Black);
    prepareQueenFlood(both, Side::Red);
    const auto together = QuickGame::fromDos(resources, both);
    until(
        *together, 300, [&] { return together->quickOutcome() != CampaignOutcome::InProgress; },
        "Simultaneous resident queen deaths did not end Quick Game");
    require(together->quickOutcome() == CampaignOutcome::Won &&
                !together->simulation().census(Side::Black).queenAlive &&
                !together->simulation().census(Side::Red).queenAlive,
            "Quick Game simultaneous losses did not follow the DOS recount order");
}

void checkFullVictoryResult(const Resources &resources) {
    QuickGame opening(resources, 0x3751);
    auto save = opening.toDos();
    const auto home = opening.yard().current();
    save.set("CurGameType", 2);
    save.set("MeNestStarted", 1);
    save.set("ColonyTotalBlack", 26);
    save.set("YMapPopB", 1, home.x * YardCampaign::height + home.y);
    for (int n = 0; n < 25; ++n)
        save.set("YMapPopB", 1, n);
    std::ranges::fill(save.record("YMapPopR"), std::uint8_t{0});
    save.set("YMapPopR", 1, home.x * YardCampaign::height + home.y);
    for (auto &type : save.record("AlistT"))
        if (type & 0x80)
            type = 0;
    prepareQueenFlood(save, Side::Red);

    auto paced = QuickGame::fromDos(resources, save);
    require(paced->outcome() == CampaignOutcome::InProgress && !paced->yard().houseSold() &&
                paced->simulation().census(Side::Red).queenAlive,
            "Full Game victory fixture began with a completed milestone");
    until(*paced, 160, [&] { return paced->outcome() != CampaignOutcome::InProgress; },
          "Eliminating the last red colony failed to finish the Full Game");
    require(paced->outcome() == CampaignOutcome::Won && paced->yard().houseSold() &&
                !paced->simulation().census(Side::Red).queenAlive,
            "Full Game did not win after the house sale and last red queen death");

    auto game = QuickGame::fromDos(resources, save);
    GameDesktop desktop(resources, 0);
    desktop.begin(*game);
    desktop.observe(*game);
    game->update(20s);
    const auto finalTurn = paced->turns();
    require(game->outcome() == CampaignOutcome::Won && game->turns() == finalTurn,
            "A batched update advanced past Full Game victory");
    const auto frozen = game->toDos();
    game->update(2s);
    require(game->toDos() == frozen && !game->mate() && !game->placeQueen(0, 0) &&
                !game->transferPatch(0, 0) &&
                !game->commandAtWorld({32, 2}, false, true, Side::Black),
            "Full Game state changed after victory before the payoff was drawn");
    game->setAutomaticPlacement(!game->yard().automatic());
    require(game->toDos() == frozen, "Completed Full Game changed its queen-placement mode");

    desktop.observe(*game);
    require(desktop.eventPictureActive() && desktop.advancePresentation(500ms) &&
                desktop.eventPictureActive() && !desktop.takeEvent(),
            "Live Full Game victory did not play its payoff before the result");
    require(desktop.advancePresentation(12s) && !desktop.eventPictureActive() &&
                desktop.advancePresentation(1ms) && !desktop.takeEvent(),
            "The payoff did not advance to an awaiting result without leaving the session");
    const auto panel = desktop.layers(*game);
    require(panel.valid() && desktop.key(*game, 'J'),
            "Full Game result did not accept its acknowledgement");
    const auto next = desktop.takeEvent();
    require(next && next->action == DesktopAction::NewGame && !desktop.takeEvent(),
            "Full Game victory did not dispatch the chooser exactly once");

    auto skip = QuickGame::fromDos(resources, save);
    desktop.begin(*skip);
    skip->update(20s);
    desktop.down(*skip, 300, 330, false);
    desktop.up(*skip, 300, 330);
    require(!desktop.eventPictureActive() && !desktop.takeEvent() &&
                desktop.advancePresentation(*skip, 1ms),
            "Skipping the payoff before a repaint bypassed the Full Game result");
    desktop.down(*skip, 10, 10, false);
    desktop.up(*skip, 10, 10);
    const auto clicked = desktop.takeEvent();
    require(clicked && clicked->action == DesktopAction::NewGame && !desktop.takeEvent(),
            "A fresh click after skipping the payoff did not acknowledge the result");
    require(skip->turns() == finalTurn &&
                persistScenarioSave(skip->toDos()).get("BlackWon") == 1,
            "A completed Full Game lost its victory record");

    auto timed = QuickGame::fromDos(resources, frozen);
    desktop.begin(*timed);
    require(desktop.advancePresentation(*timed, 98'999ms) && !desktop.takeEvent(),
            "The Full Game result timed out before its DOS wait elapsed");
    require(desktop.advancePresentation(*timed, 1ms),
            "The Full Game result did not advance while hidden");
    const auto expired = desktop.takeEvent();
    require(expired && expired->action == DesktopAction::NewGame &&
                timed->turns() == finalTurn && !desktop.advancePresentation(*timed, 1s) &&
                !desktop.takeEvent(),
            "The timed Full Game result did not dispatch a single chooser event");
}

void foundColony(QuickGame &game) {
    require(game.foundingQueen() && !game.underground() &&
                !game.simulation().census(Side::Black).queenAlive && !game.mate(),
            "Full Game did not start as an unfounded queen");
    const auto site = test::nearbyFoundingSite(game);
    require(site.has_value(), "The Full Game fixture lacked a clear founding footprint");
    require(!click(game, {100, 24}, true), "Full Game accepted an unsafe founding site");
    require(click(game, *site, true), "Full Game rejected founding on open soil");
    until(game, 96, [&] { return game.yellow().underground; }, "Queen did not dig a hole");
    require(game.foundingQueen() && !game.startBrood(), "Hole digging spent the queen");
    const int shaft = game.yellow().x;
    require(click(game, {shaft, 8}, true, true), "Queen could not dig a shaft");
    until(game, 28, [&] { return game.yellow().y == 8; }, "Queen did not reach chamber");
    require(click(game, {shaft, 6}, false, true), "Queen could not position for brood");
    until(game, 8, [&] { return game.yellow().y == 6; }, "Queen did not return");
    require(game.startBrood(), "Start Brood did not settle the queen");
    require(game.underground() && game.simulation().census(Side::Black).queenAlive &&
                game.yard().patch(11, 8).black > 0,
            "Full Game founding did not create a playable colony and update the yard");
}

void checkRedStartingShafts(const Resources &resources) {
    if (!readEditionProfile(resources.dataDirectory() / editionProfileFilename).raidPolicy)
        return;
    constexpr unsigned breedingReserve = 60 * Nourishment::unitsPerPoint;
    constexpr unsigned openingWindow = 3'072;

    QuickGame underfedOpening(resources, 4, GameMode::Full);
    foundColony(underfedOpening);
    auto underfedSave = underfedOpening.toDos();
    underfedOpening.showPlane(true, Side::Red);
    std::optional<GridPoint> eggSite;
    for (int y = 2; y < Nest::height && !eggSite; ++y)
        for (int x = 0; x < Nest::width && !eggSite; ++x)
            if (underfedOpening.groundAt(x, y) < 0x10 && !underfedOpening.lifeAt(x, y))
                eggSite = GridPoint{x, y};
    require(eggSite.has_value(), "The underfed red fixture lacked a free hatch cell");
    const int egg = underfedSave.get("ListIndexR");
    underfedSave.set("RlistX", eggSite->x, egg);
    underfedSave.set("RlistY", eggSite->y, egg);
    underfedSave.set("RlistT", 0x87, egg);
    underfedSave.set("RlistM", 8, egg);
    underfedSave.set("RlistS", 0, egg);
    underfedSave.set("ListIndexR", egg + 1);
    underfedSave.set("HealthR", 40);
    underfedSave.set("Cycle", 127); // The next turn advances both brood schedules.

    auto underfed = QuickGame::fromDos(resources, underfedSave);
    const auto beforeHatch = underfed->simulation().census(Side::Red);
    require(beforeHatch.queenAlive && beforeHatch.queenReserve < breedingReserve && beforeHatch.breeders == 0,
            "The underfed fixture did not restore a living queen below the breeding threshold");
    underfed->update(125ms);
    const auto &afterHatch = underfed->simulation().census(Side::Red);
    require(afterHatch.queenAlive && afterHatch.queenReserve < breedingReserve &&
                afterHatch.hatched > beforeHatch.hatched && afterHatch.breeders == 0,
            "An underfed red colony did not hatch ordinary brood at low reserve");
    const auto &underfedYard = underfed->yard();
    require(!underfedYard.redSwarmTurns() && !underfedYard.redFlightSize() &&
                underfedYard.history().redStarted == 1,
            "The underfed red colony opened a breeding flight without recruiting a pair");

    QuickGame crowded(resources, 13, GameMode::Full);
    foundColony(crowded);
    const auto initialFloor = crowded.toDos().get("TilesDugR");
    const auto home = crowded.yard().current();
    bool queuedPair = false, departedPair = false, settled = false;
    for (unsigned turn = 0; turn < openingWindow; ++turn) {
        const auto before = crowded.simulation().census(Side::Red);
        const auto priorFlight = crowded.yard().redFlightSize();
        crowded.update(125ms);
        const auto &after = crowded.simulation().census(Side::Red);
        const auto &yard = crowded.yard();
        if (!queuedPair && after.queenReserve >= breedingReserve && after.maleBreeders && after.newQueens &&
            yard.redSwarmTurns()) {
            const auto save = crowded.toDos();
            bool maleBelow = false, queenBelow = false;
            for (int i = 0; i < save.get("ListIndexR"); ++i) {
                const int caste = save.get("RlistT", static_cast<std::size_t>(i)) & 0xf0;
                maleBelow |= caste == 0xa0;
                queenBelow |= caste == 0xc0;
            }
            queuedPair = maleBelow && queenBelow;
        }
        departedPair |= queuedPair && yard.redFlightSize() == priorFlight + 2 && yard.redQueens() &&
                        before.maleBreeders == after.maleBreeders + 1 &&
                        before.newQueens == after.newQueens + 1;
        if (!settled && departedPair && yard.history().redStarted > 1) {
            for (int x = 0; x < YardCampaign::width && !settled; ++x)
                for (int y = 0; y < YardCampaign::height && !settled; ++y)
                    settled = GridPoint{x, y} != home && yard.patch(x, y).red > 0;
        }
        if (settled && after.dugTiles && after.delivered)
            break;
    }
    require(queuedPair, "The crowded red fixture never recruited a living underground pair");
    require(departedPair && settled, "A recruited red pair failed to exit and settle another site");
    const auto &red = crowded.simulation().census(Side::Red);
    require(red.dugTiles && red.delivered && crowded.toDos().get("TilesDugR") > initialFloor,
            "The red colony escaped its early queue without resuming physical digging and food delivery");
}

void checkFounderSave(const Resources &resources) {
    QuickGame opening(resources, 0x3751, GameMode::Full);
    const auto first = opening.yellow();
    require(opening.controlledCaste() == Nest::Caste::NewQueen &&
                opening.controlledType() == 0x40 && !first.underground && first.direction == 2 &&
                first.x >= 17 && first.x <= 47 && first.y >= 25 && first.y <= 39 &&
                opening.groundAt(first.x, first.y) < 0x10 && !opening.startBrood() &&
                !opening.firstBroods(),
            "Full Game did not begin with the controlled new queen");
    const auto site = test::nearbyFoundingSite(opening, true);
    require(site.has_value(), "The founder save fixture lacks a clear site near rock");
    if (*site == GridPoint{first.x, first.y}) {
        const GridPoint beside{first.x + 1, first.y};
        require(click(opening, beside, false), "The founder could not move beside the dig site");
        until(
            opening, 8, [&] { return GridPoint{opening.yellow().x, opening.yellow().y} == beside; },
            "The founder did not reach the tile beside the dig site");
    }
    require(GridPoint{opening.yellow().x, opening.yellow().y} != *site &&
                click(opening, *site, true),
            "The founder save fixture needs a queued dig away from the current tile");
    const auto enRoute = persistScenarioSave(opening.toDos());
    require(enRoute.get("MeType") == 0x40 && !enRoute.get("MeNestStarted") &&
                enRoute.get("MeMoveMe") && enRoute.get("MeCmd") == 2,
            "The pending surface dig was absent from the founder save");
    auto game = QuickGame::fromDos(resources, enRoute);
    until(
        *game, 96, [&] { return game->yellow().underground; },
        "The restored queen did not arrive and dig the requested hole");
    const int shaft = game->yellow().x;
    require(shaft == site->x && game->surfaceEntrance(Side::Black, shaft) == site &&
                game->controlledCaste() == Nest::Caste::NewQueen &&
                game->foundingQueen() && !game->digHole() && !game->startBrood(),
            "Digging a hole changed the founder or allowed brood in the entrance");
    require(click(*game, {shaft, 2}, false, true), "The queen could not extend the restored shaft");
    until(*game, 8, [&] { return game->yellow().y == 2; }, "The founder missed the shallow shaft");
    const auto shallowState = game->toDos();
    const auto shallow = game->submit(FounderOrder::StartBrood);
    require(shallow.status == SessionActionStatus::Blocked && !shallow.broodStarted &&
                !game->latestBroodStarted() && game->toDos() == shallowState,
            "Rejected Start Brood changed the shallow shaft session");
    require(click(*game, {shaft, 5}, false, true), "The queen could not dig a suitable chamber");
    until(*game, 12, [&] { return game->yellow().y == 5; }, "The founder missed the chamber");

    const auto savedQueen = persistScenarioSave(game->toDos());
    require(savedQueen.get("MePlane") == 2 && savedQueen.get("MeType") == 0x40 &&
                !savedQueen.get("MeNestStarted"),
            "An underground founder lost her caste or became settled on save");
    game = QuickGame::fromDos(resources, savedQueen);
    require(game->surfaceEntrance(Side::Black, shaft) == site,
            "Saving the underground founder changed the surface mouth");
    const auto founder = game->yellow();
    const GridPoint head{founder.x, founder.y};
    const unsigned reverse = (static_cast<unsigned>(founder.direction) + 4) % 8;
    const auto tail = gridNeighbor(head, clockwiseDirections[reverse]);
    const auto worker = gridNeighbor(tail, clockwiseDirections[reverse]);
    const auto brood = game->submit(FounderOrder::StartBrood);
    const auto actions = game->actionCount();
    const auto rejected = game->submit(FounderOrder::StartBrood);
    require(brood.accepted() && rejected.status == SessionActionStatus::Unavailable &&
                !rejected.broodStarted && game->actionCount() == actions && game->firstBroods() == 1,
            "The restored founder could not start brood exactly once");
    require(brood.broodStarted && brood.broodStarted->sequence == 1 &&
                GridPoint{brood.broodStarted->founder.x, brood.broodStarted->founder.y} == head &&
                GridPoint{brood.broodStarted->worker.x, brood.broodStarted->worker.y} == worker &&
                brood.broodStarted->worker.direction == static_cast<int>(reverse),
            "Committed founding did not report both actor poses");
    require(game->simulation().queen(Side::Black) == head &&
                game->lifeAt(head.x, head.y) == 0x60 + founder.direction &&
                game->lifeAt(tail.x, tail.y) == 0x68 + founder.direction &&
                game->lifeAt(worker.x, worker.y) == 0xff &&
                GridPoint{game->yellow().x, game->yellow().y} == worker &&
                game->controlledCaste() == Nest::Caste::Worker && game->yellowHealth() == Nourishment::maximumReserve,
            "Brood placement did not establish the resident queen and a distinct healthy worker");
    const auto savedWorker = persistScenarioSave(game->toDos());
    require(savedWorker.get("MeType") == 0x10 && savedWorker.get("MeNestStarted"),
            "Saving the new worker reused the imported founder's caste");
    game = QuickGame::fromDos(resources, savedWorker);
    require(game->controlledCaste() == Nest::Caste::Worker && !game->foundingQueen() &&
                !game->latestBroodStarted() && game->simulation().queen(Side::Black) == head,
            "Reloading a settled colony replayed birth or lost the worker");

    QuickGame manual(resources, 0x3751, GameMode::Full);
    require(click(manual, *site, false), "The founder could not walk to the Dig Hole site");
    until(
        manual, 96, [&] { return GridPoint{manual.yellow().x, manual.yellow().y} == *site; },
        "The queen missed the Dig Hole site");
    require(manual.digHole() && manual.yellow().underground && !manual.firstBroods(),
            "The current-tile Dig Hole command failed or started brood by itself");
}

void checkFounderCapture(const Resources &resources) {
    QuickGame opening(resources, 0x3751, GameMode::Full);
    opening.update(4s);
    const auto at = opening.yellow();
    const auto patch = opening.yard().current();
    require(opening.yard().patch(patch.x, patch.y).black == 1 && opening.yellowHealth() > 0,
            "The founder loss fixture needs the living queen counted alone in her patch");

    auto exposed = opening.toDos();
    exposed.set("SpidOn", 0);
    exposed.record("MapA")[static_cast<std::size_t>(at.x * SurfaceWorld::height + at.y)] = 0x38;
    exposed.set("LionIndex", 1);
    exposed.set("LionListX", at.x, 0);
    exposed.set("LionListY", at.y, 0);
    exposed.set("LionListM", 0, 0);
    exposed.set("LionListS", 0, 0);
    auto game = QuickGame::fromDos(resources, exposed);
    GameDesktop desktop(resources, 0);
    desktop.begin(*game);
    until(
        *game, 16, [&] { return game->simulation().encounters().yellowPitCaptures == 1; },
        "An active pit did not capture the unfounded queen");
    require(game->simulation().playerDefeated() &&
                game->yard().outcome() == CampaignOutcome::Lost &&
                !game->yard().patch(patch.x, patch.y).black && !game->lifeAt(at.x, at.y) &&
                !game->yellowHealth() && !game->digHole(),
            "The captured founder left a controllable ant or phantom colony");
    const auto lost = persistScenarioSave(game->toDos());
    require(lost.get("MeType") == 0x40 && lost.get("MeMode") == 1 && !lost.get("MeHealth") &&
                lost.get("IsGameOver") && !lost.get("MeNestStarted"),
            "The save represented a captured founder as a live queen");
    desktop.observe(*game);
    require(desktop.advancePresentation(*game, 12s) && desktop.advancePresentation(*game, 12s) &&
                desktop.eventPictureActive(),
            "The loss presentation did not reach its held cause card");
    require(desktop.key(*game, 13) && !desktop.eventPictureActive() && !desktop.takeEvent(),
            "Dismissing the cause card skipped the Full Game result");
    const auto finalTurn = game->turns();
    game->update(10s);
    require(game->turns() == finalTurn && !desktop.eventPictureActive() &&
                desktop.advancePresentation(*game, 100ms) && !desktop.takeEvent() &&
                desktop.key(*game, 13),
            "Full Game loss resumed simulation or skipped its result");
    const auto next = desktop.takeEvent();
    require(next && next->action == DesktopAction::NewGame && !desktop.takeEvent(),
            "Full Game loss did not dispatch the scenario chooser");
    game = QuickGame::fromDos(resources, lost);
    game->update(125ms);
    require(game->simulation().playerDefeated() &&
                game->yard().outcome() == CampaignOutcome::Lost &&
                !game->simulation().encounters().rebirths && !game->lifeAt(at.x, at.y) &&
                !game->commandAtWorld({at.x, at.y}, false, false, Side::Black),
            "Restoring the lost campaign brought back the captured founder");
}

std::unique_ptr<QuickGame> blackFlightFixture(const Resources &resources, std::uint16_t seed,
                                             bool withQueen) {
    QuickGame opening(resources, seed, GameMode::Full);
    foundColony(opening);
    auto save = opening.toDos();
    const int slot = save.get("ListIndexB");
    const int shaft = opening.yellow().x;
    const auto addBreeder = [&](int index, int row, Nest::Caste caste) {
        require(opening.groundAt(shaft, row) < 0x10 && !opening.lifeAt(shaft, row),
                "The flight fixture lacked an empty shaft cell");
        save.set("BlistX", shaft, index);
        save.set("BlistY", row, index);
        save.set("BlistT", static_cast<int>(caste), index);
        save.set("BlistM", 0, index);
        save.set("BlistS", 0, index);
    };
    addBreeder(slot, 3, Nest::Caste::Male);
    if (withQueen)
        addBreeder(slot + 1, 4, Nest::Caste::NewQueen);
    save.set("ListIndexB", slot + 1 + withQueen);
    auto game = QuickGame::fromDos(resources, save);
    const auto &census = game->simulation().census(Side::Black);
    require(census.maleBreeders == 1 && census.newQueens == static_cast<int>(withQueen),
            "The flight fixture did not restore its intended underground breeders");
    return game;
}

int visibleBreeders(QuickGame &game, bool underground, Side side = Side::Black) {
    game.showPlane(underground, side);
    int count = 0;
    const int width = underground ? Nest::width : SurfaceWorld::width;
    const int color = side == Side::Red ? 0x80 : 0;
    for (int y = 0; y < SurfaceWorld::height; ++y)
        for (int x = 0; x < width; ++x) {
            const auto caste = game.lifeAt(x, y) & 0xf0;
            count += caste == color + 0x20 || caste == color + 0x40;
        }
    return count;
}

void observeFlight(QuickGame &game, bool expectFounder) {
    const int cohort = visibleBreeders(game, true);
    require(cohort > 0 && visibleBreeders(game, false) == 0,
            "The campaign flight fixture expected a breeder still in the nest");
    require(game.mate() && !game.mate() && !game.transferPatch(1, 2),
            "Full Game mating eligibility failed");
    int surfaceBreeders = 0;
    unsigned countedDepartures = 0, previousFlight = 0;
    std::uint64_t firstSurface = 0, firstDeparture = 0;
    bool stored = false;
    for (unsigned t = 0; t < YardCampaign::matingTurns + 260; ++t) {
        game.update(125ms);
        const int previous = surfaceBreeders;
        surfaceBreeders = visibleBreeders(game, false);
        const auto flight = game.yard().flightSize();
        if (flight > previousFlight)
            countedDepartures += flight - previousFlight;
        previousFlight = flight;
        if (!firstSurface && surfaceBreeders > 0)
            firstSurface = game.turns();
        if (!firstDeparture && previous > surfaceBreeders && game.yard().flightSize() > 0)
            firstDeparture = game.turns();
        stored |= game.yard().queens() > 0;
        if (firstDeparture && !game.yard().swarmTurns())
            break;
    }
    require(firstSurface && firstDeparture > firstSurface,
            "The flight witness did not follow a breeder to the surface and into the swarm");
    require(countedDepartures == static_cast<unsigned>(cohort) &&
                game.simulation().census(Side::Black).breeders == 0,
            "The completed flight did not account for every breeder in the cohort");
    require(!game.yard().swarmTurns() && stored == expectFounder &&
                (game.yard().queens() > 0) == expectFounder,
            "A completed flight did not have the expected seeded founder outcome");
}

void checkCampaign(const Resources &resources) {
    // Each black emigrant can yield a founder. Use separate empty-cargo cohorts
    // with seeds that exercise both outcomes of the black flight draw.
    const auto unsuccessfulFlight = blackFlightFixture(resources, 2, false);
    auto &noFounder = *unsuccessfulFlight;
    observeFlight(noFounder, false);
    require(!noFounder.placeQueen(8, 8) && !noFounder.transferPatch(8, 8) &&
                noFounder.yard().patch(8, 8).black == 0,
            "A departure without a founder incorrectly enabled placement or transfer");
    const auto savedFailure = persistScenarioSave(noFounder.toDos());
    const auto restoredFailure = QuickGame::fromDos(resources, savedFailure);
    require(restoredFailure->yard().flightSize() == noFounder.yard().flightSize() &&
                restoredFailure->yard().queens() == 0 && !restoredFailure->placeQueen(8, 8) &&
                visibleBreeders(*restoredFailure, false) == visibleBreeders(noFounder, false),
            "The unsuccessful flight lost its saved surface and storage state");

    const auto successfulFlight = blackFlightFixture(resources, 11, true);
    observeFlight(*successfulFlight, true);
    const auto origin = successfulFlight->yard().current();
    const auto founders = successfulFlight->yard().foundersAt(origin, false);
    require(!founders.empty() && founders.front().sequence && founders.front().sourceActor &&
                founders.front().reserve > 0 && founders.front().reserve < Nourishment::maximumReserve,
            "The completed flight lost its departing breeder identity or reserve");
    const auto resumedFlight = QuickGame::fromNative(resources, successfulFlight->toNative());
    require(std::ranges::equal(founders, resumedFlight->yard().foundersAt(origin, false)),
            "A native save lost the airborne founders' identities or nourishment");
    const auto savedFlight = persistScenarioSave(successfulFlight->toDos());
    const auto dosFlight = QuickGame::fromDos(resources, savedFlight);
    require(dosFlight->yard().queens() == founders.size() &&
                dosFlight->yard().flightSize() == successfulFlight->yard().flightSize() &&
                dosFlight->yard().foundersAt(origin, false).front() == YardFounder{1},
            "DOS import did not give its aggregate reserve deterministic founder defaults");
    auto &game = *resumedFlight;
    game.setAllocation(true, {0, 0, 100});
    const auto stored = game.yard().queens();
    require(!game.yard().automatic() && !game.placeQueen(7, 4) && game.placeQueen(8, 8) &&
                game.yard().queens() + 1 == stored && !game.placeQueen(8, 8),
            "Full Game queen placement did not enforce range and ownership");
    const auto reserve = std::min(Nourishment::maximumReserve,
                                  static_cast<unsigned>(founders.front().reserve) + founders.front().carriedFood);
    require(game.simulationAt(8, 8).census(Side::Black).queenReserve == reserve,
            "The settled queen did not receive the emigrant's reserve and carried food");
    require(!game.transferPatch(8, 8) && game.yard().current() == origin,
            "A new colony without any brood or mobile ants accepted transfer");
    until(game, 512, [&] { return game.simulationAt(8, 8).census(Side::Black).eggs > 0; },
          "The emigrant queen did not lay brood for transfer");
    require(game.transferPatch(8, 8) && game.yard().current() == GridPoint{8, 8} &&
                game.simulation().census(Side::Black).queenAlive &&
                game.simulation().allocation(true) == ColonySimulation::Weights{0, 0, 100},
            "Full Game transfer did not load a claimed patch with active allocation");
    const auto savedSuccess = persistScenarioSave(game.toDos());
    const auto restored = QuickGame::fromDos(resources, savedSuccess);
    require(restored->yard().current() == game.yard().current() &&
                restored->yard().patch(11, 8).black == game.yard().patch(11, 8).black &&
                restored->yard().queens() == game.yard().queens() &&
                restored->yard().history().blackStarted == game.yard().history().blackStarted,
            "Full Game did not restore the campaign");

    YardCampaign yard(42);
    yard.founded();
    yard.storeQueens(2);
    require(!yard.placeQueen(7, 8) && yard.placeQueen(8, 8), "Three-patch placement radius failed");
    yard.transfer(8, 8);
    require(!yard.queens(), "The new patch inherited another colony's queen reserve");
    for (int x : {5, 2}) {
        yard.storeQueens(1);
        require(yard.placeQueen(x, 8), "Campaign expansion rejected");
        yard.transfer(x, 8);
    }
    for (int y = 0; y < 16; ++y) {
        yard.transfer(1, y);
        yard.storeQueens(2);
        require(yard.placeQueen(0, y) && yard.placeQueen(1, y), "Indoor placement rejected");
    }
    yard.transfer(11, 8);
    yard.advance(50, 0, true);
    for (int t = 1; t < 32; ++t)
        yard.advance(50, 0, true);
    require(yard.securedSites() > 24 && yard.outcome() == CampaignOutcome::Won,
            "House occupancy and elimination of red colonies did not end the game");
    YardCampaign failed(43);
    failed.advance(0, 2, false);
    require(failed.outcome() == CampaignOutcome::Lost,
            "Campaign loss did not detect the last colony or founder");
}

void checkAutomaticQueens() {
    YardCampaign yard(42);
    const GridPoint active{3, 7}, house{1, 7}, yardSite{4, 7}, contested{5, 7};
    const auto wireIndex = [](GridPoint at) {
        return static_cast<std::size_t>(at.x * YardCampaign::height + at.y);
    };
    yard.transfer(active.x, active.y);
    DosSimSave save;
    save.set("CurGameType", 2);
    yard.writeDos(save);
    for (int x = 0; x <= 6; ++x)
        for (int y = 4; y <= 10; ++y) {
            const GridPoint at{x, y};
            const bool open = at == active || at == house || at == yardSite || at == contested;
            save.set("YMapPopB", open ? 0 : 12, wireIndex(at));
        }
    save.set("YMapPopR", 7, wireIndex(contested));
    save.set("QueenStorageB", 1);
    save.set("FlyAwayB", 1);
    save.set("SwarmDelayB", 15);
    save.set("LayDownQueenMode", 1);
    yard.readDos(save);

    yard.advanceSwarm();
    yard.advance(0, 0, true);
    require(!yard.swarmTurns() && !yard.queens() && yard.patch(house.x, house.y).black == 1 &&
                !yard.patch(active.x, active.y).black && !yard.patch(yardSite.x, yardSite.y).black &&
                !yard.patch(contested.x, contested.y).black,
            "Automatic placement did not choose the open house at recruitment expiry");

    yard.storeQueens(4);
    yard.advance(0, 0, true);
    require(yard.queens() == 2 && yard.patch(yardSite.x, yardSite.y).black == 1 &&
                yard.patch(contested.x, contested.y).black == 1 && yard.patch(contested.x, contested.y).red == 7 &&
                !yard.patch(active.x, active.y).black && !yard.patch(7, 7).black && yard.patch(2, 7).black == 12 &&
                yard.history().blackStarted == 3,
            "Automatic placement consumed reserves without founding distinct legal colonies");

    yard.advance(0, 0, true);
    yard.writeDos(save);
    require(save.get("QueenStorageB") == 2 && save.get("SwarmDelayB") == 15 &&
                save.get("LayDownQueenMode") == 1,
            "Unplaced queens or legacy DOS placement fields did not survive saving");

    YardCampaign manual(42);
    manual.founded();
    manual.storeQueens(1);
    manual.advance(12, 1, true);
    require(manual.queens() == 1 && manual.placeQueen(8, 8) && !manual.queens(),
            "Manual placement no longer kept the queen until the player chose a site");
}

DosSimSave breederFlightFixture(QuickGame &opening, Side side, int breeders, bool departing = false) {
    auto save = opening.toDos();
    const int first = save.get("ListIndexA");
    int next = first;
    opening.showPlane(false, side);
    const int color = side == Side::Red ? 0x80 : 0;
    // The loader rebuilds the census from distinct living male and queen actors.
    for (int y = 16; y < 48 && next < first + breeders; ++y)
        for (int x = 64; x < 96 && next < first + breeders; ++x) {
            if (opening.groundAt(x, y) >= 0x10 || opening.lifeAt(x, y))
                continue;
            save.set("AlistX", x, next);
            save.set("AlistY", y, next);
            save.set("AlistT", color + ((next - first) % 2 ? 0x20 : 0x40), next);
            save.set("AlistM", departing && next == first ? 16 : 0, next);
            save.set("AlistS", 0, next);
            ++next;
        }
    require(next == first + breeders, "The flight fixture lacked empty ground for breeders");
    save.set("ListIndexA", next);
    return save;
}

void checkAutomaticMating(const Resources &resources) {
    QuickGame quick(resources, 2);
    quick.setAutomaticMating(true);
    require(!quick.automaticMating(), "Quick Game enabled Full Game auto-mating");

    QuickGame opening(resources, 2, GameMode::Full);
    require(!opening.automaticMating(), "New Full Game defaulted to automatic mating");
    foundColony(opening);
    opening.setAutomaticMating(true);
    opening.update(125ms);
    require(!opening.yard().swarmTurns(), "Auto-mating opened a flight without breeders");

    const auto ready = breederFlightFixture(opening, Side::Black, 2);
    auto game = QuickGame::fromDos(resources, ready);
    require(!game->automaticMating() && game->simulation().breederFlightReady(Side::Black, 0) &&
                !game->simulation().breederFlightReady(Side::Black, 50),
            "Restored breeders or the flight-capacity check were incorrect");
    const auto beforeToggle = game->toDos();
    game->setAutomaticMating(true);
    require(game->automaticMating() && game->toDos() == beforeToggle && !game->yard().swarmTurns(),
            "The session-only auto-mating toggle changed DOS bytes or started outside a turn");
    game->update(125ms);
    require(game->yard().swarmTurns() == YardCampaign::matingTurns - 1 && !game->mate(),
            "Auto-mating did not open the first eligible window or allowed a duplicate flight");
    game->update(125ms);
    require(game->yard().swarmTurns() == YardCampaign::matingTurns - 2,
            "The auto-mating window restarted on the next turn");
    game->setAutomaticMating(false);
    game->update(125ms);
    const auto restored = QuickGame::fromDos(resources, game->toDos());
    require(!restored->automaticMating() && restored->yard().swarmTurns() == YardCampaign::matingTurns - 3,
            "Turning off auto-mating or loading a DOS save interrupted an existing flight");

    const auto pending = QuickGame::fromDos(resources, breederFlightFixture(opening, Side::Black, 2, true));
    require(!pending->yard().swarmTurns() && !pending->simulation().breederFlightReady(Side::Black, 0),
            "An earlier departing breeder allowed a duplicate automatic window after expiry");

    auto manual = QuickGame::fromDos(resources, ready);
    manual->update(125ms);
    require(!manual->yard().swarmTurns() && manual->mate() &&
                manual->yard().swarmTurns() == YardCampaign::matingTurns,
            "Manual mating stopped working with the automatic option off");
}

void checkRedFlight(const Resources &resources) {
    QuickGame opening(resources, 2, GameMode::Full);
    foundColony(opening);
    auto below = QuickGame::fromDos(resources, breederFlightFixture(opening, Side::Red, 1));
    require(below->simulation().census(Side::Red).newQueens == 1,
            "The unmatched-breeder fixture did not restore its living new queen");
    below->update(125ms);
    require(below->simulation().census(Side::Red).breeders == 1 &&
                !below->yard().redSwarmTurns() && !below->yard().redFlightSize(),
            "An unmatched red breeder opened a recruitment window");

    auto departing = QuickGame::fromDos(resources, breederFlightFixture(opening, Side::Red, 2, true));
    require(!departing->yard().redSwarmTurns(), "The saved emigrant fixture started a new window");
    departing->update(125ms);
    require(departing->yard().redFlightSize() == 2 && departing->yard().redQueens() == 1 &&
                !departing->simulation().census(Side::Red).breeders,
            "A saved red emigrant could not meet its living mate on the surface");

    auto loneMale = breederFlightFixture(opening, Side::Red, 1, true);
    const auto male = static_cast<std::size_t>(loneMale.get("ListIndexA") - 1);
    for (const auto record : {"AlistX", "AlistY", "AlistM", "AlistS"})
        loneMale.set(record, loneMale.get(record, male), 0);
    loneMale.set("AlistT", 0xa0, 0);
    // A lone emigrant should time out independently of workers and surface predators.
    loneMale.set("ListIndexA", 1);
    loneMale.set("SpidOn", 0);
    loneMale.set("LionIndex", 0);
    auto abandoned = QuickGame::fromDos(resources, loneMale);
    for (unsigned turn = 0; turn < YardCampaign::matingTurns; ++turn)
        abandoned->update(125ms);
    const auto ended = abandoned->toDos();
    bool released = false;
    for (const auto [count, type, task] : {std::array{"ListIndexA", "AlistT", "AlistM"},
                                          std::array{"ListIndexR", "RlistT", "RlistM"}})
        for (int record = 0; record < ended.get(count); ++record) {
            const auto i = static_cast<std::size_t>(record);
            const int duty = ended.get(task, i);
            if ((ended.get(type, i) & 0xf8) == 0xa0 && duty != 15 && duty != 16)
                released = true;
        }
    require(released && !abandoned->yard().hasSwarm() && abandoned->yard().history().redStarted == 1,
            "An unmatched saved red emigrant did not leave flight duty after the grace period");

    const auto ready = QuickGame::fromDos(resources, breederFlightFixture(opening, Side::Red, 21));
    auto &game = *ready;
    require(game.simulation().census(Side::Red).breeders == 21,
            "The flight fixture did not restore 21 living breeders");
    require(game.yard().history().redStarted == 1,
            "Red flight fixture must start with only the local red colony");
    auto previous = visibleBreeders(game, false, Side::Red);
    bool departed = false;
    bool stored = false;
    for (unsigned turn = 0; turn < 6'500 && game.yard().history().redStarted == 1; ++turn) {
        const auto priorSwarm = game.yard().redFlightSize();
        game.update(125ms);
        const auto &yard = game.yard();
        const auto live = visibleBreeders(game, false, Side::Red);
        if (turn == 0)
            require(yard.redSwarmTurns() != 0, "Eligible red breeders did not start recruitment");
        departed |= live < previous && yard.redFlightSize() > priorSwarm;
        stored |= departed && yard.redQueens() != 0;
        previous = live;
    }
    require(departed && stored && game.yard().history().redStarted > 1,
            "Autonomous red flight did not move live breeders through founding");
    const auto &yard = game.yard();
    std::optional<GridPoint> established;
    for (int x = 0; x < YardCampaign::width && !established; ++x)
        for (int y = 0; y < YardCampaign::height && !established; ++y)
            if (yard.current() != GridPoint{x, y} && yard.patch(x, y).red > 0)
                established = GridPoint{x, y};
    require(established.has_value(), "Red flight did not leave a colony in another patch");
    const int initial = yard.patch(established->x, established->y).red;
    until(
        game, 2'000, [&] { return yard.patch(established->x, established->y).red > initial; },
        "A red colony founded by flight did not subsequently grow");
    previous = visibleBreeders(game, false, Side::Red);
    require(game.yard().queens() == 0 && game.yard().flightSize() == 0 &&
                game.yard().swarmTurns() == 0,
            "Red flight consumed or credited the player's black flight state");

    const auto saved = persistScenarioSave(game.toDos());
    const auto restored = QuickGame::fromDos(resources, saved);
    const auto &actual = restored->yard();
    const auto &expected = game.yard();
    require(actual.history() == expected.history() &&
                actual.redFlightSize() == expected.redFlightSize() &&
                actual.redQueens() == expected.redQueens() &&
                actual.redSwarmTurns() == expected.redSwarmTurns() &&
                visibleBreeders(*restored, false, Side::Red) == previous,
            "Red flight and its living actors changed across snapshot restore");
    for (int x = 0; x < YardCampaign::width; ++x)
        for (int y = 0; y < YardCampaign::height; ++y)
            require(actual.patch(x, y).red == expected.patch(x, y).red,
                    "The restored snapshot placed red expansion on a different patch");

    YardCampaign exposed(1);
    require(!exposed.mateRed(2, 0, true) && !exposed.mateRed(0, 2, true) &&
                !exposed.mateRed(1, 1, false) && exposed.mateRed(1, 1, true),
            "The red recruitment gate did not require a living queen and both breeder castes");
    exposed.addRedFlight(9, 2);
    require(exposed.hasSwarm(), "A red-only swarm did not attract predation");
    exposed.addFlight(8, 8);
    exposed.birdTakesQueens();
    require(exposed.redQueens() == 1 && exposed.redFlightSize() == 7 && exposed.queens() == 7 &&
                exposed.flightSize() == 7,
            "The bird did not debit occupied swarms and stored queens of both sides");
    exposed.transfer(8, 8);
    require(!exposed.hasSwarm() && !exposed.redSwarmTurns(),
            "The destination inherited its source's swarm or recruitment timer");
    exposed.transfer(YardCampaign::startingPatch.x, YardCampaign::startingPatch.y);
    require(exposed.redQueens() == 1 && exposed.redFlightSize() == 7 && exposed.queens() == 7 &&
                exposed.redSwarmTurns() == YardCampaign::matingTurns,
            "Returning to the flight origin lost its swarm or recruitment timer");
}

void checkNaturalRedExpansion(const Resources &resources) {
    for (const auto seed : {std::uint16_t{2}, std::uint16_t{7}}) {
        QuickGame game(resources, seed, GameMode::Full);
        foundColony(game);
        const auto origin = game.yard().current();
        require(game.yard().history().redStarted == 1 && !game.yard().redQueens(),
                "Natural red expansion must start with one resident colony and an empty reserve");
        bool recruited = false, leftTogether = false;
        std::optional<GridPoint> second;
        for (unsigned tick = 0; tick < 3'072 && !second; ++tick) {
            const auto before = game.simulation().census(Side::Red);
            const auto priorSwarm = game.yard().redFlightSize();
            game.update(125ms);
            const auto &after = game.simulation().census(Side::Red);
            const auto &yard = game.yard();
            recruited |= yard.redSwarmTurns() && after.hatched > 0 && after.maleBreeders > 0 && after.newQueens > 0;
            if (yard.redFlightSize() == priorSwarm + 2 && yard.redQueens()) {
                leftTogether |= before.maleBreeders == after.maleBreeders + 1 &&
                                before.newQueens == after.newQueens + 1;
            }
            if (yard.history().redStarted == 1)
                continue;
            for (int y = 0; y < YardCampaign::height && !second; ++y)
                for (int x = 0; x < YardCampaign::width && !second; ++x)
                    if (GridPoint{x, y} != origin && yard.patch(x, y).red > 0)
                        second = GridPoint{x, y};
        }
        require(recruited && leftTogether && second && game.yard().history().redStarted == 2 &&
                    game.yard().current() == origin && !game.yard().queens(),
                "A naturally raised red pair did not depart and establish a second colony");
        require(std::max(std::abs(second->x - origin.x), std::abs(second->y - origin.y)) <= 4,
                "A red founder landed beyond its source patch's flight range");
        const auto &landing = game.simulationAt(second->x, second->y);
        require(landing.census(Side::Red).queenAlive && landing.census(Side::Red).adults() == 1 &&
                    !landing.census(Side::Red).eggs,
                "A founder did not create a live resident queen at the tick boundary");
        for (unsigned turn = 0; turn < 768 && !landing.census(Side::Red).hatched; ++turn)
            game.update(125ms);
        require(landing.census(Side::Red).hatched && landing.census(Side::Red).adults() > 1 &&
                    game.yard().patch(second->x, second->y).red == landing.census(Side::Red).adults(),
                "The offscreen queen did not raise brood or publish the resulting adult census");
    }
}

void checkRedLandingRules() {
    YardCampaign yard(42);
    const auto origin = yard.current();
    const GridPoint first{origin.x - 4, origin.y - 4}, second{origin.x, origin.y + 4};
    const auto wireIndex = [](GridPoint at) {
        return static_cast<std::size_t>(at.x * YardCampaign::height + at.y);
    };
    DosSimSave save;
    save.set("CurGameType", 2);
    yard.writeDos(save);
    for (int x = origin.x - 4; x < YardCampaign::width; ++x)
        for (int y = origin.y - 4; y <= origin.y + 4; ++y)
            save.set("YMapPopR", 12, wireIndex({x, y}));
    yard.readDos(save);
    require(!yard.mateRed(1, 1, true), "Red recruited into a region without a legal destination");

    save.set("YMapPopR", 0, wireIndex(first));
    save.set("YMapPopR", 0, wireIndex(second));
    save.set("QueenStorageR", 3);
    save.set("SwarmCntR", 6);
    save.set("SwarmDelayR", 17);
    yard.readDos(save);
    const auto started = yard.history().redStarted;
    yard.advance(0, 12, true);
    require(yard.patch(first.x, first.y).red == 1 && yard.patch(second.x, second.y).red == 1 &&
                yard.patch(origin.x, origin.y).red == 12 && yard.redQueens() == 1 &&
                yard.history().redStarted == started + 2,
            "Red founders did not fill distinct legal sites before retaining the surplus");
}

int checkGeneratedMouths(const QuickGame &game, const DosSimSave &save, Side side, bool indoor) {
    const bool red = side == Side::Red;
    const auto nest = save.record(red ? "MapR" : "MapB");
    const auto terrain = save.record("MapA");
    std::array<std::uint8_t, Nest::width * Nest::height> passable{};
    for (int y = 1; y < Nest::height; ++y)
        for (int x = 0; x < Nest::width; ++x)
            passable[y * Nest::width + x] = nest[x * Nest::height + y] < 0x20;
    require((save.get(red ? "RlistT" : "BlistT", 0) & 0x78) == 0x60,
            "A generated colony lacked its resident queen");
    const std::array chamber{GridPoint{save.get(red ? "RlistX" : "BlistX", 0),
                                       save.get(red ? "RlistY" : "BlistY", 0)}};
    DistanceField routes(Nest::width, Nest::height);
    routes.rebuild(passable, chamber);
    int count = 0;
    GridPoint previous{};
    for (int column = 1; column < Nest::width - 1; ++column) {
        const auto pairedMouth = game.surfaceEntrance(side, column);
        require((nest[column * Nest::height] == 0x18) == pairedMouth.has_value(),
                "Generated shaft lacked a paired surface mouth");
        if (!pairedMouth)
            continue;
        const auto [x, y] = *pairedMouth;
        require(x > 0 && x < SurfaceWorld::width - 1 && x == SurfaceWorld::surfaceX(red, column),
                "Generated mouth was outside its shaft's surface band");
        require(y > 0 && y < SurfaceWorld::height - 1,
                "Generated mouth lacked space for a landing inside the surface boundary");
        require(!count || (x > previous.x &&
                    (indoor || x - previous.x > 2 || std::abs(y - previous.y) > 2)),
                "Generated mouths overlapped or changed their shaft order");
        previous = *pairedMouth;
        const auto tile = terrain[x * SurfaceWorld::height + y];
        require(indoor ? tile >= 0x80 && tile <= 0x8f : tile == 0x50,
                "Generated surface entrance lacked its mouth tile");
        if (!indoor) {
            const auto &rim = localTables().rules.holeBorder;
            for (std::size_t i = 0; i < clockwiseDirections.size(); ++i) {
                const auto cell = gridNeighbor(*pairedMouth, clockwiseDirections[i]);
                require(terrain[cell.x * SurfaceWorld::height + cell.y] == rim[i],
                        "Generated surface entrance lacked its full mound");
            }
        }
        require(routes.distance({column, 1}) > 0,
                "Generated entrance had no open route to its queen chamber");
        ++count;
    }
    return count;
}

void checkGeneratedStartingShafts(const Resources &resources) {
    std::array<bool, Nest::width> blackStarts{}, redStarts{}, fullRedStarts{};
    for (const auto seed : {1u, 2u, 13u, 32u, 57u, 14161u, 32766u, 65535u}) {
        QuickGame quick(resources, static_cast<std::uint16_t>(seed));
        QuickGame repeat(resources, static_cast<std::uint16_t>(seed));
        QuickGame full(resources, static_cast<std::uint16_t>(seed), GameMode::Full);
        const auto save = quick.toDos();
        const auto fullSave = full.toDos();
        require(save == repeat.toDos(), "A Quick Game seed produced different starting maps");
        require(checkGeneratedMouths(quick, save, Side::Black, false) == 1 &&
                    checkGeneratedMouths(quick, save, Side::Red, false) == 1 &&
                    checkGeneratedMouths(full, fullSave, Side::Red, false) == 1,
                "A fresh colony did not have exactly one connected starting entrance");
        require(full.foundingQueen() && !full.yellow().underground && full.lastEntranceColumn(Side::Black) == 0,
                "A generated Full Game start supplied a black entrance before the player founded it");
        const int middle = SurfaceWorld::width / 2;
        require(quick.surfaceEntrance(Side::Black, quick.lastEntranceColumn(Side::Black))->x < middle &&
                    quick.surfaceEntrance(Side::Red, quick.lastEntranceColumn(Side::Red))->x >= middle &&
                    full.surfaceEntrance(Side::Red, full.lastEntranceColumn(Side::Red))->x >= middle,
                "A generated starting mouth was outside its colony's half of the surface");
        blackStarts.at(quick.lastEntranceColumn(Side::Black)) = true;
        redStarts.at(quick.lastEntranceColumn(Side::Red)) = true;
        fullRedStarts.at(full.lastEntranceColumn(Side::Red)) = true;
    }
    require(std::ranges::count(blackStarts, true) >= 4 && std::ranges::count(redStarts, true) >= 4 &&
                std::ranges::count(fullRedStarts, true) >= 4,
            "Changing the starting seed did not vary underground entrance columns");
}

void checkDosTransferredMaps(const Resources &resources) {
    const auto verify = [&](GridPoint destination, bool indoor) {
        QuickGame source(resources, 18727, GameMode::Full);
        auto input = source.toDos();
        const auto home = source.yard().current();
        input.set("YMapPopB", 1, home.x * YardCampaign::height + home.y);
        const auto index = destination.x * YardCampaign::height + destination.y;
        input.set("YMapPopB", 48, index);
        input.set("YMapPopR", 32, index);
        input.set("YMapPopB", 1, 8 * YardCampaign::height + 8);
        input.set("YMapPopR", 1, 8 * YardCampaign::height + 9);
        input.set("YMapSeeds", 14161, destination.y * YardCampaign::width + destination.x);
        const auto transfer = [&] {
            auto game = QuickGame::fromDos(resources, input);
            for (std::size_t i = 0; i < YardCampaign::patchCount; ++i) {
                const auto at = YardCampaign::position(i);
                if (at == home)
                    continue;
                const auto &patch = game->simulationAt(at.x, at.y);
                const auto wire = static_cast<std::size_t>(at.x * YardCampaign::height + at.y);
                require(patch.census(Side::Black).adults() == input.get("YMapPopB", wire) &&
                            patch.census(Side::Red).adults() == input.get("YMapPopR", wire),
                        "An imported live patch changed its recorded black or red census");
            }
            require(game->transferPatch(destination.x, destination.y), "DOS transfer fixture rejected");
            return game;
        };
        const auto transferred = transfer();
        const auto actual = transferred->toDos();
        const auto regenerated = transfer()->toDos();
        const int blackMouths = checkGeneratedMouths(*transferred, actual, Side::Black, indoor);
        const int redMouths = checkGeneratedMouths(*transferred, actual, Side::Red, indoor);
        require(blackMouths > 0 && redMouths > 0,
                "A transferred nest lost its connected entrances");
        const auto restoredGame = QuickGame::fromDos(resources, persistScenarioSave(actual));
        const auto restored = restoredGame->toDos();
        require(checkGeneratedMouths(*restoredGame, restored, Side::Black, indoor) == blackMouths &&
                    checkGeneratedMouths(*restoredGame, restored, Side::Red, indoor) == redMouths,
                "Saving and reloading changed the regenerated shafts");
        for (const auto side : {Side::Black, Side::Red})
            for (int column = 1; column < Nest::width - 1; ++column)
                require(restoredGame->surfaceEntrance(side, column) ==
                            transferred->surfaceEntrance(side, column),
                        "Saving and reloading moved a regenerated surface mouth");
        for (const auto record : {"MapA", "MapB", "MapR", "HoleMapB", "HoleMapR"}) {
            require(std::ranges::equal(actual.record(record), restored.record(record)),
                    "The generated transfer maps changed after saving and reloading");
            require(std::ranges::equal(actual.record(record), regenerated.record(record)),
                    "Repeating a transfer changed its generated maps or entrance links");
        }
        require(actual.get("BpopT") == 48 && actual.get("RpopT") == 32 &&
                    (indoor || actual.get("FoodA") > 0) && actual.get("MeType") == 0x10,
                "Transfer lost its expected populations, outdoor food, or player caste");
    };
    verify({10, 8}, false);
    verify({0, 0}, true);

    QuickGame source(resources, 18727, GameMode::Full);
    auto boundary = source.toDos();
    const auto home = source.yard().current();
    boundary.set("YMapPopB", 1, home.x * YardCampaign::height + home.y);
    for (int y : {5, 6})
        boundary.set("YMapPopB", 48, 2 * YardCampaign::height + y);
    auto game = QuickGame::fromDos(resources, boundary);
    for (int y : {5, 6}) {
        const bool isRoom = y == 5;
        require(game->transferPatch(2, y) && game->houseTerrain() == isRoom,
                "Transfer did not select the terrain bank at the room catalog boundary");
        game = QuickGame::fromDos(resources, persistScenarioSave(game->toDos()));
        require(game->yard().current() == GridPoint{2, y} && game->houseTerrain() == isRoom,
                "DOS restore lost the terrain bank at the room catalog boundary");
    }
}

void checkTransferCargo(const Resources &resources) {
    QuickGame initial(resources, 13, GameMode::Full);
    foundColony(initial);
    auto saved = initial.toDos();
    const auto home = initial.yard().current();
    constexpr GridPoint away{8, 8};
    constexpr GridPoint queenOnly{9, 8};
    initial.showPlane(false, Side::Black);
    std::optional<GridPoint> landing;
    for (int y = 4; y < SurfaceWorld::height && !landing; ++y) {
        for (int x = 0; x < SurfaceWorld::nestColumns && !landing; ++x) {
            if (initial.groundAt(x, y) < 0x10 && !initial.lifeAt(x, y))
                landing = GridPoint{x, y};
        }
    }
    require(landing.has_value(), "The cargo transfer fixture lacked a free surface cell");
    saved.set("MePlane", 1);
    saved.set("MapPlane", 1);
    saved.set("MeLocX", landing->x);
    saved.set("MeLocY", landing->y);
    saved.set("MeType", 0x18);
    saved.set("MeHealth", 63);
    for (auto &type : saved.record("AlistT"))
        if (type < 0x80)
            type = 0;
    for (auto &type : saved.record("BlistT"))
        if (type < 0x60)
            type = 0;
    saved.set("YMapPopB", 2, away.x * YardCampaign::height + away.y);
    saved.set("YMapPopB", 1, queenOnly.x * YardCampaign::height + queenOnly.y);
    auto game = QuickGame::fromDos(resources, saved);
    const auto departing = game->yellow();
    const auto &source = game->simulationAt(home.x, home.y);
    const auto &destination = game->simulationAt(away.x, away.y);
    const auto &empty = game->simulationAt(queenOnly.x, queenOnly.y);
    require(departing.carryingFood && source.census(Side::Black).adults() == 1 &&
                source.census(Side::Black).eggs == 0 && destination.census(Side::Black).workers == 1 &&
                destination.census(Side::Black).eggs == 0 && empty.census(Side::Black).adults() == 1,
            "The transfer fixture did not isolate the reserved bodies");
    const auto before = game->actionCount();
    require(!game->transferPatch(queenOnly.x, queenOnly.y) && game->yard().current() == home &&
                game->actionCount() == before && game->adultAt(landing->x, landing->y) == 0xff,
            "A queen-only transfer changed the source without an available body");
    const auto beforeDeparting = game->toNative();
    require(game->transferPatch(away.x, away.y) && !game->yellow().carryingFood &&
                !source.playerAlive() && source.census(Side::Black).workers == 1 &&
                destination.playerAlive() && destination.census(Side::Black).workers == 0 &&
                destination.census(Side::Black).hatched == 0,
            "Transfer did not release the original worker and possess the existing destination worker");

    const auto clean = game->toNative();
    const auto archive = NativeSnapshot::read(clean);
    auto sections = std::vector<NativeSnapshot::Section>(archive.patches().begin(), archive.patches().end());
    auto &homeSection = sections.at(YardCampaign::index(home.x, home.y));
    auto oldHome = std::vector<std::uint8_t>(homeSection.bytes.begin(), homeSection.bytes.end());
    // The surface life grid follows the surface terrain grid in a native patch.
    const auto bodyCell = (SurfaceWorld::width + landing->x) * SurfaceWorld::height + landing->y;
    require(oldHome.at(bodyCell) == 0x18 + departing.direction,
            "The offscreen worker did not replace the yellow surface marker with its food pose");
    oldHome[bodyCell] = 0xff;
    homeSection.bytes = oldHome;
    game = QuickGame::fromNative(resources, NativeSnapshot::write(archive.yard(), sections));
    require(game->toNative() == clean, "Restoring a stale yellow marker did not restore its black occupant");

    const auto oldControl = NativeSnapshot::read(beforeDeparting);
    homeSection.bytes = oldControl.patches()[homeSection.index].bytes;
    auto oldRules = NativeSnapshot::write(archive.yard(), sections);
    constexpr std::size_t rulesOffset = 10;
    oldRules.at(rulesOffset) = 1;
    oldRules.at(rulesOffset + 1) = 0;
    require(NativeSnapshot::read(oldRules).storedRules() == 1,
            "The offscreen body fixture did not load with the earlier rules version");
    game = QuickGame::fromNative(resources, oldRules);
    const auto migrated = game->toNative();
    require(NativeSnapshot::read(migrated).storedRules() == NativeSnapshot::rulesVersion &&
                migrated == clean,
            "An offscreen legacy yellow body did not become an autonomous black ant under the current rules");
    require(game->transferPatch(home.x, home.y), "Returning to a cargo carrier failed");
    const auto ant = game->yellow();
    require(!ant.underground && GridPoint{ant.x, ant.y} == *landing && ant.carryingFood &&
                game->yellowHealth() == 63 * Nourishment::unitsPerPoint &&
                game->lifeAt(ant.x, ant.y) == 0xff,
            "Control transfer changed the worker's surface pose, health, cargo or occupancy");

    initial.showPlane(true, Side::Black);
    std::optional<GridPoint> eggSite;
    for (int y = 2; y < Nest::height && !eggSite; ++y)
        for (int x = 0; x < Nest::width && !eggSite; ++x)
            if (initial.groundAt(x, y) < 0x20 && !initial.lifeAt(x, y))
                eggSite = GridPoint{x, y};
    require(eggSite.has_value(), "The egg transfer fixture lacked an open tunnel tile");
    const auto eggRecord = saved.get("ListIndexB");
    saved.set("BlistX", eggSite->x, eggRecord);
    saved.set("BlistY", eggSite->y, eggRecord);
    saved.set("BlistT", 3, eggRecord);
    saved.set("BlistM", 8, eggRecord);
    saved.set("BlistS", 0, eggRecord);
    saved.set("ListIndexB", eggRecord + 1);
    game = QuickGame::fromDos(resources, saved);
    require(game->transferPatch(away.x, away.y), "The egg fixture could not leave its home patch");
    const auto &homeBrood = game->simulationAt(home.x, home.y).census(Side::Black);
    require(homeBrood.eggs == 1 && homeBrood.workers == 1 && homeBrood.hatched == 0,
            "The home patch did not have both an egg and a replacement ant");
    require(game->transferPatch(home.x, home.y), "Transfer with both a replacement egg and ant failed");
    const auto hatched = game->yellow();
    require(hatched.underground && GridPoint{hatched.x, hatched.y} == *eggSite && !hatched.carryingFood &&
                game->adultAt(eggSite->x, eggSite->y) == 0xff && homeBrood.eggs == 0 &&
                homeBrood.hatched == 1 && homeBrood.workers == 1,
            "Transfer did not hatch the egg before selecting the existing worker");
}

void checkYardHistory() {
    YardCampaign yard(42);
    require(yard.history() == YardHistory{0, 1, 0, 0},
            "The starting red colony was not recorded in yard history");
    const auto home = yard.current();
    const GridPoint expansion{home.x - 1, home.y};
    yard.founded();
    yard.founded();
    for (int i = 0; i < 32; ++i)
        yard.advance(5, 3, true);
    yard.storeQueens(1);
    require(yard.placeQueen(expansion.x, expansion.y) && yard.history() == YardHistory{2, 1, 0, 0},
            "Founding and manual placement did not count exactly one event per new colony");
    require(yard.canTransfer(expansion.x, expansion.y), "Could not transfer to recorded colony");
    yard.transfer(expansion.x, expansion.y);
    for (int i = 0; i < 32; ++i)
        yard.advance(0, 6, true);
    for (int i = 0; i < 64; ++i)
        yard.advance(0, 0, true);
    require(yard.history() == YardHistory{2, 2, 1, 1},
            "The yard lost or double-counted a colony transition");
    require(yard.canTransfer(home.x, home.y), "The original colony did not survive the fixture");
    yard.transfer(home.x, home.y);
    yard.storeQueens(1);
    require(yard.placeQueen(expansion.x, expansion.y) && yard.history() == YardHistory{3, 2, 1, 1},
            "Refounding a lost colony did not record a new event");
}

void checkExperimental(const Resources &resources) {
    QuickGame game(resources, 0x3751, GameMode::Experimental);
    require(!game.underground(), "Experimental should start on the surface");
    const auto initial = game.yellow();
    game.showPlane(true, Side::Black);
    require(game.lifeAt(initial.x, initial.y) != 0xff,
            "Experimental simulation has a hidden yellow actor");
    const GridPoint dig{50, 50};
    game.setExperimentalTool(ExperimentalTool::Dig);
    require(click(game, dig, false, true) && game.groundAt(dig.x, dig.y) < 0x20,
            "Experimental digging did not open a floor tile");
    const int nestFood = game.simulation().census(Side::Black).food;
    game.setExperimentalTool(ExperimentalTool::Food);
    const auto floor = game.groundAt(dig.x, dig.y);
    for (int added = 1; added <= 3; ++added)
        require(click(game, dig, false, true) &&
                    game.simulation().census(Side::Black).food == nestFood + added,
                "Adding food to a nest tile left the census stale before the next turn");
    require(click(game, dig, true, true) &&
                game.simulation().census(Side::Black).food == nestFood &&
                game.groundAt(dig.x, dig.y) == floor,
            "An erasure did not clear the whole nest pile and restore its floor immediately");
    require(click(game, dig, false, true), "Experimental tool did not restock the tunnel tile");
    game.setExperimentalTool(ExperimentalTool::Dig);
    require(click(game, dig, true, true) && game.groundAt(dig.x, dig.y) >= 0x20 &&
                game.simulation().census(Side::Black).food == nestFood,
            "Filling a stocked tunnel tile did not immediately update the food census");
    game.showPlane(false, Side::Black);
    GridPoint at{20, 20};
    while (game.groundAt(at.x, at.y) >= 16 || game.lifeAt(at.x, at.y))
        ++at.x;
    game.setExperimentalTool(ExperimentalTool::Barrier);
    const auto original = game.groundAt(at.x, at.y);
    require(click(game, at, false) && game.groundAt(at.x, at.y) >= 0x54 && click(game, at, true) &&
                game.groundAt(at.x, at.y) == original,
            "Experimental barrier did not protect and restore terrain");
    game.setExperimentalTool(ExperimentalTool::Food);
    require(click(game, at, false) && game.groundAt(at.x, at.y) == 0x48 && click(game, at, true) &&
                game.groundAt(at.x, at.y) < 0x10,
            "Experimental food did not add and remove a ration");
    const auto population = game.simulation().census(Side::Red).adults();
    game.setExperimentalTool(ExperimentalTool::RedAnt);
    require(click(game, at, false) &&
                game.simulation().census(Side::Red).adults() == population + 1,
            "Experimental ant tool did not create a live actor");
    game.setExperimentalTool(ExperimentalTool::Insecticide);
    require(click(game, at, false) && game.simulation().census(Side::Red).adults() == population &&
                !game.lifeAt(at.x, at.y),
            "Experimental insecticide did not remove a live actor");
    game.setExperimentalTool(ExperimentalTool::BlackFoodScent);
    require(
        click(game, at, false) && game.simulation().scent(Side::Black, true, at.x, at.y) == 192 &&
            click(game, at, true) && game.simulation().scent(Side::Black, true, at.x, at.y) == 64,
        "Experimental scent did not update the foraging layer");
    const auto restored = QuickGame::fromDos(resources, game.toDos());
    require(restored->simulation().scent(Side::Black, true, at.x, at.y) == 64 &&
                restored->groundAt(at.x, at.y) == game.groundAt(at.x, at.y),
            "Experimental tools did not preserve the saved patch");
}

bool straightCaterpillar(const Caterpillar &animal) {
    const auto direction = static_cast<int>(animal.heading());
    if (direction & 1)
        return false;
    auto previous = animal.body().front();
    const auto back = clockwiseDirections[(direction + 4) % 8];
    for (const auto at : std::span{animal.body()}.subspan(1)) {
        if (at != gridNeighbor(previous, back))
            return false;
        previous = at;
    }
    return true;
}

void checkBentCaterpillarSave(const Resources &resources) {
    QuickGame game(resources, 0x3751, GameMode::Experimental);
    until(
        game, 450,
        [&] {
            const auto *animal = game.simulation().caterpillar();
            return animal && !straightCaterpillar(*animal);
        },
        "The seeded native caterpillar did not form a bend");
    const auto *before = game.simulation().caterpillar();
    const auto save = game.toDos();
    auto restored = QuickGame::fromDos(resources, save);
    const auto *after = restored->simulation().caterpillar();
    require(after && straightCaterpillar(*after) &&
                after->body().front() == before->body().front() &&
                after->body().size() <= before->body().size(),
            "Saving a bent caterpillar did not retain a legal straight footprint at its head");
    int occupied = 0;
    for (int x = 0; x < SurfaceWorld::width; ++x)
        for (int y = 0; y < SurfaceWorld::height; ++y) {
            if (restored->lifeAt(x, y) == ColonySimulation::caterpillarMarker) {
                require(after->occupies({x, y}), "A stale caterpillar marker survived restoration");
                ++occupied;
            }
            const int tile = restored->groundAt(x, y);
            require(tile < 0x68 || tile > 0x6f, "Legacy caterpillar art remained in native ground");
        }
    require(occupied == static_cast<int>(after->body().size()),
            "The restored caterpillar occupied the wrong number of cells");
}

void checkCaterpillarArchiveTiles(const Resources &resources) {
    struct Example {
        GridPoint head, trail;
        int direction, phase;
        std::array<std::uint8_t, 6> wireTiles;
        std::size_t length;
        std::uint8_t lastDrawn;
    };
    constexpr std::array examples{
        Example{{2, 8}, {-1, 0}, 1, 2, {0x6b, 0x69, 0x6a}, 3, 0x6a},
        Example{{8, 7}, {0, 1}, 0, 2, {0x6c, 0x6d, 0x6e}, 3, 0x6e},
        Example{{127, 8}, {1, 0}, 3, 4, {0x68}, 1, 0x68},
        Example{{8, 18}, {0, -1}, 2, 5, {0x6f, 0x6d, 0x6d, 0x6d, 0x6d, 0x6d}, 6, 0x6e},
    };
    const QuickGame initial(resources, 0x3751, GameMode::Full);
    const auto pristine = initial.toDos();
    const Tiles archive(resources);
    const auto mapIndex = [](GridPoint at) { return at.x * SurfaceWorld::height + at.y; };
    std::vector<std::uint32_t> frame(QuickGame::width * QuickGame::height);
    for (const auto &sample : examples) {
        auto saved = pristine;
        saved.set("PillarState", 1);
        saved.set("PillarX", sample.head.x);
        saved.set("PillarY", sample.head.y);
        saved.set("PillDir", sample.direction);
        saved.set("PillarSeg", sample.phase);
        Caterpillar::Body expected;
        auto at = sample.head;
        for (std::size_t i = 0; i < sample.length; ++i) {
            const auto slot = ((sample.direction & 1) ? at.x : at.y) % 6;
            saved.set("PillarMap", 3, slot);
            saved.set("MapA", sample.wireTiles[i], mapIndex(at));
            expected.push_back(at);
            at = {at.x + sample.trail.x, at.y + sample.trail.y};
        }

        auto game = QuickGame::fromDos(resources, saved);
        const auto *animal = game->simulation().caterpillar();
        require(animal && animal->body() == expected, "DOS tile fixture did not restore its body");
        game->showPlane(false, Side::Black);
        game->centerAt(sample.head.x, sample.head.y);
        game->render(frame);
        const auto [left, top] = game->viewOrigin();
        const auto output = game->toDos();
        require(output.get("PillDir") == sample.direction && output.get("PillarSeg") == sample.phase,
                "DOS caterpillar phase or direction changed on re-export");
        for (std::size_t i = 0; i < expected.size(); ++i) {
            const auto [x, y] = expected[i];
            require(game->groundAt(x, y) == 3 &&
                        output.get("MapA", mapIndex({x, y})) == sample.wireTiles[i],
                    "Caterpillar export changed a head, body or phase tip index");
            std::array<std::uint32_t, Tiles::pixelCount> expectedPixels;
            archive.draw(expectedPixels, i + 1 == expected.size() ? sample.lastDrawn
                                                                   : sample.wireTiles[i]);
            require(x >= left && x - left < QuickGame::width / Tiles::side && y >= top &&
                        y - top < QuickGame::height / Tiles::side,
                    "Caterpillar archive tile fell outside the test view");
            const auto raster = frame.begin() + (y - top) * Tiles::side * QuickGame::width +
                                (x - left) * Tiles::side;
            for (int line = 0; line < Tiles::side; ++line) {
                const auto row = expectedPixels.begin() + line * Tiles::side;
                require(std::equal(row, row + Tiles::side, raster + line * QuickGame::width),
                        "Caterpillar segment differs from its installed planar atlas pixels");
            }
        }
    }
}

void checkCaterpillar(const Resources &resources) {
    QuickGame experiment(resources, 0x3751, GameMode::Experimental);
    QuickGame duplicate(resources, 0x3751, GameMode::Experimental);
    const auto *animal = experiment.simulation().caterpillar();
    require(animal && duplicate.simulation().caterpillar(), "Seed did not spawn a caterpillar");
    const auto start = animal->body();
    require(start == duplicate.simulation().caterpillar()->body(),
            "Caterpillar placement was not determined by the seed");
    const auto savedStraight = experiment.toDos();
    auto loadedStraight = QuickGame::fromDos(resources, savedStraight);
    const auto *loaded = loadedStraight->simulation().caterpillar();
    require(loaded && loaded->body() == start && loaded->heading() == animal->heading(),
            "A straight native caterpillar changed its body during DOS save and restore");
    for (const auto at : start)
        require(loadedStraight->groundAt(at.x, at.y) == experiment.groundAt(at.x, at.y) &&
                    loadedStraight->lifeAt(at.x, at.y) == ColonySimulation::caterpillarMarker,
                "Saving an active native caterpillar left a ground-art ghost");
    unsigned moves = 0;
    for (int t = 0; t < 36; ++t) {
        const auto previous = animal->body();
        experiment.update(125ms);
        duplicate.update(125ms);
        animal = experiment.simulation().caterpillar();
        const auto *other = duplicate.simulation().caterpillar();
        require(animal && other && animal->body() == other->body(),
                "Seeded caterpillar movement diverged");
        const auto current = animal->body();
        if (current != previous) {
            ++moves;
            require(std::equal(current.begin() + 1, current.end(), previous.begin()),
                    "Caterpillar segments did not follow the previous head and body");
        }
        for (const auto [x, y] : current)
            require(experiment.lifeAt(x, y) == ColonySimulation::caterpillarMarker &&
                        experiment.groundAt(x, y) < 0x10,
                    "Caterpillar did not consistently occupy cleared ground");
    }
    require(moves > 1, "Caterpillar remained static");
    const auto body = animal->body();
    experiment.setExperimentalTool(ExperimentalTool::Insecticide);
    for (unsigned health = 3; health > 0; --health) {
        require(experiment.simulation().caterpillar()->health() == health &&
                    click(experiment, body.front(), false),
                "Caterpillar did not take a dose from the insecticide tool");
    }
    require(!experiment.simulation().caterpillar(), "Defeated caterpillar remained active");
    for (const auto [x, y] : body)
        require(experiment.lifeAt(x, y) == 0 && experiment.groundAt(x, y) == 0x4b,
                "Caterpillar did not release usable food when defeated");
    const auto restored = QuickGame::fromDos(resources, experiment.toDos());
    require(restored->groundAt(body.front().x, body.front().y) == 0x4b,
            "The food left by the caterpillar was missing from the DOS save");

    QuickGame quick(resources, 0x3751);
    const auto *quickAnimal = quick.simulation().caterpillar();
    require(quickAnimal && click(quick, quickAnimal->body().front(), true),
            "Quick Game did not accept an attack on a caterpillar");
    until(
        quick, 400, [&] { return !quick.simulation().caterpillar(); },
        "Quick Game ant could not approach and attack a caterpillar");
}
} // namespace

void checkCaterpillarScenario(const antcolonysim::Resources &resources) {
    checkCaterpillar(resources);
    checkCaterpillarArchiveTiles(resources);
    checkBentCaterpillarSave(resources);
}

void checkScenarios(const antcolonysim::Resources &resources) {
    {
        antcolonysim::QuickGame batched(resources, 0x3751), partitioned(resources, 0x3751);
        static_cast<void>(batched.update(std::chrono::milliseconds{875}));
        for (int slice = 0; slice < 35; ++slice)
            static_cast<void>(partitioned.update(std::chrono::milliseconds{25}));
        require(batched.turns() == 7 && partitioned.turns() == 7 &&
                    batched.toDos() == partitioned.toDos(),
                "Turn ordering depends on elapsed-time batch size");
    }
    checkQuickOutcome(resources);
    checkFullVictoryResult(resources);
    checkTutorial(resources);
    checkDosSessionFields(resources);
    checkFounderSave(resources);
    checkFounderCapture(resources);
    checkGeneratedStartingShafts(resources);
    checkRedStartingShafts(resources);
    checkCampaign(resources);
    checkAutomaticQueens();
    checkAutomaticMating(resources);
    checkDosTransferredMaps(resources);
    checkTransferCargo(resources);
    checkRedFlight(resources);
    checkNaturalRedExpansion(resources);
    checkRedLandingRules();
    checkYardHistory();
    checkExperimental(resources);
    checkCaterpillarScenario(resources);
    checkScenarioDesktop(resources);
}
