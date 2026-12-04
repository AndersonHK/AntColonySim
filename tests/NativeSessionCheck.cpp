#include "NativeSnapshot.h"
#include "Resources.h"
#include "headless/YardFixture.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {
using namespace antcolonysim;
using namespace antcolonysim::headless;
using namespace std::chrono_literals;
using Side = Nest::Colony;

std::string firstSectionDifference(std::span<const std::uint8_t> expected,
                                   std::span<const std::uint8_t> actual) {
    const auto a = NativeSnapshot::read(expected);
    const auto b = NativeSnapshot::read(actual);
    if (!std::ranges::equal(a.yard(), b.yard()))
        return "yard";
    for (std::size_t i = 0; i < std::min(a.patches().size(), b.patches().size()); ++i) {
        const auto &left = a.patches()[i];
        const auto &right = b.patches()[i];
        if (left.index != right.index)
            return "patch roster at section " + std::to_string(i);
        if (!std::ranges::equal(left.bytes, right.bytes))
            return "patch " + std::to_string(left.index);
    }
    return a.patches().size() == b.patches().size() ? "snapshot framing" : "patch roster length";
}

std::uint64_t expectSnapshot(std::span<const std::uint8_t> expected,
                             std::span<const std::uint8_t> actual, std::uint64_t tick,
                             std::string_view check, std::size_t workers) {
    const auto expectedHash = snapshotHash(expected);
    const auto actualHash = snapshotHash(actual);
    if (expectedHash != actualHash || !std::ranges::equal(expected, actual)) {
        std::ostringstream message;
        message << check << " first divergence at tick " << tick << " (workers=" << workers << ", "
                << firstSectionDifference(expected, actual) << ", expected=" << std::hex << expectedHash
                << ", actual=" << actualHash << ')';
        throw std::runtime_error(message.str());
    }
    return actualHash;
}

void checkPendingCommand(const Resources &resources) {
    QuickGame game(resources, campaignSeed, GameMode::Experimental, 1);
    game.setTracking(true);
    game.centerAt(44, 26);
    game.setExperimentalTool(ExperimentalTool::BlackFoodScent);
    require(game.submit(ExperimentalEdit{{44, 26}, false}).accepted(),
            "Experimental scent edit did not reach the live colony");
    game.setHungerSetpoint(37);
    game.update(125ms * 13 + 81ms);
    constexpr std::array<std::uint8_t, 5> options{0x00, 0x41, 0x80, 0xff, 0x00};
    const auto checkpoint = game.toNative(options);
    std::vector<std::uint8_t> restoredOptions;
    const auto restored = QuickGame::fromNative(resources, checkpoint, 2, &restoredOptions);
    require(std::ranges::equal(options, restoredOptions), "Native restore changed the desktop options payload");
    expectSnapshot(checkpoint, restored->toNative(restoredOptions), game.turns(), "Native round trip", 2);
    require(game.viewOrigin() == restored->viewOrigin() && game.hungerSetpoint() == restored->hungerSetpoint(),
            "Native restore lost the view position or player hunger setting");

    for (unsigned i = 0; i < 16; ++i) {
        const auto before = game.turns();
        game.update(125ms);
        restored->update(43ms);
        require(restored->turns() == before, "Restoring the fractional clock committed a tick too early");
        restored->update(82ms);
        require(restored->turns() == before + 1, "Native continuation missed a committed tick");
        expectSnapshot(game.toNative(), restored->toNative(), game.turns(), "Native continuation", 2);
    }

    bool truncatedRejected = false;
    try {
        static_cast<void>(QuickGame::fromNative(resources, std::span(checkpoint).first(checkpoint.size() - 1), 1));
    } catch (const SnapshotError &) {
        truncatedRejected = true;
    }
    require(truncatedRejected, "A truncated native snapshot was accepted");
}

void checkTutorialDigAndTravel(const Resources &resources) {
    QuickGame game(resources, 0x3751, GameMode::Tutorial, 1);
    require(game.tutorialAction(TutorialAction::Acknowledge), "Could not begin the native-save tutorial");
    const auto start = game.yellow();
    require(game.submit(WorldOrder{{start.x, start.y + 2}, true, true, Side::Black}).accepted(),
            "Native-save tutorial did not accept the dig order");
    auto firstStrike = Nest::StepResult::Idle;
    for (int i = 0; i < 24 && firstStrike != Nest::StepResult::Digging; ++i)
        firstStrike = game.update(tickLength);
    require(firstStrike == Nest::StepResult::Digging && game.tutorial().lesson() == TutorialLesson::Dig,
            "Could not checkpoint the tutorial after the first strike");

    const auto digCheckpoint = game.toNative();
    auto resumed = QuickGame::fromNative(resources, digCheckpoint, 2);
    expectSnapshot(digCheckpoint, resumed->toNative(), game.turns(), "First dig strike checkpoint", 2);
    for (int i = 0; i < 24 && game.tutorial().lesson() == TutorialLesson::Dig; ++i) {
        const auto step = game.update(tickLength);
        require(resumed->update(tickLength) == step, "Resumed dig order changed the player's step");
        expectSnapshot(game.toNative(), resumed->toNative(), game.turns(), "Pending dig order", 2);
    }
    require(game.tutorial().lesson() == TutorialLesson::GoOutside,
            "Dig order did not complete the tutorial excavation");

    const auto mouth = game.surfaceEntrance(Side::Black, game.lastEntranceColumn(Side::Black));
    require(mouth && game.submit(WorldOrder{*mouth, false, false, Side::Black}).accepted(),
            "Native-save tutorial did not accept the cross-plane order");
    const auto travelCheckpoint = game.toNative();
    resumed = QuickGame::fromNative(resources, travelCheckpoint, 2);
    expectSnapshot(travelCheckpoint, resumed->toNative(), game.turns(), "Cross-plane order checkpoint", 2);
    for (int i = 0; i < 64 && game.yellow().underground; ++i) {
        const auto step = game.update(tickLength);
        require(resumed->update(tickLength) == step, "Resumed cross-plane order changed the player's step");
        expectSnapshot(game.toNative(), resumed->toNative(), game.turns(), "Pending cross-plane order", 2);
    }
    require(!game.yellow().underground && game.tutorial().lesson() >= TutorialLesson::Explore,
            "Cross-plane order did not complete the tutorial emergence");
}

void checkActiveRain(const Resources &resources) {
    QuickGame game(resources, 13, GameMode::Experimental, 1);
    const auto &weather = game.yardLife();
    for (int i = 0; i < 800 && !(weather.raining() && weather.waterTable() < Nest::height); ++i)
        game.update(tickLength);
    require(weather.raining() && weather.waterTable() < Nest::height &&
                std::ranges::any_of(weather.drops(), [](const auto &drop) { return drop.frame >= 0; }),
            "Could not checkpoint live rain, a raised water table and animated droplets");

    const auto checkpoint = game.toNative();
    const auto resumed = QuickGame::fromNative(resources, checkpoint, 2);
    require(resumed->yardLife().raining() && resumed->yardLife().waterTable() == weather.waterTable(),
            "Native restore lost the active storm or water table");
    expectSnapshot(checkpoint, resumed->toNative(), game.turns(), "Active rain checkpoint", 2);
    for (int i = 0; i < 24; ++i) {
        game.update(tickLength);
        resumed->update(tickLength);
        expectSnapshot(game.toNative(), resumed->toNative(), game.turns(), "Active rain continuation", 2);
    }
}

constexpr std::array watchedSites{YardCampaign::startingPatch, firstContested, secondContested};

std::size_t widestWorkerCount() {
    return static_cast<std::size_t>(std::max(4u, std::thread::hardware_concurrency()));
}

void checkCompetingFounders(const Resources &resources) {
    constexpr GridPoint firstSource{10, 0}, secondSource{10, 1}, destination{9, 0};
    const auto dosIndex = [](GridPoint at) { return static_cast<std::size_t>(at.x * YardCampaign::height + at.y); };
    auto dos = foundCampaign(resources, 1)->toDos();
    // All nearby sites have a red queen. Both sources therefore prefer the same
    // nearest site, with the yard's coordinate order deciding equal-distance ties.
    for (int y = 0; y <= 4; ++y)
        for (int x = 7; x < YardCampaign::width; ++x)
            dos.set("YMapPopR", 1, dosIndex({x, y}));
    for (const auto source : {firstSource, secondSource})
        dos.set("YMapPopB", 12, dosIndex(source));

    const auto run = [&](std::size_t workers) {
        YardCampaign yard(campaignSeed);
        yard.readDos(dos);
        for (const auto source : {firstSource, secondSource})
            yard.addFlight(source, false, 1, 1);
        QuickGame game(resources, std::move(yard), GameMode::Full, workers);
        const auto &landing = game.simulationAt(destination.x, destination.y);
        require(!landing.census(Side::Black).queenAlive && landing.census(Side::Red).queenAlive,
                "Founder contention requires a red-only destination");
        const auto started = game.yard().history().blackStarted;
        game.setAutomaticPlacement(true);
        game.update(tickLength);
        require(game.yard().history().blackStarted == started + 1 &&
                    landing.census(Side::Black).queenAlive && landing.census(Side::Red).queenAlive &&
                    game.yard().current() != destination,
                "Competing founders did not settle one live queen in the offscreen destination");

        game.setAutomaticPlacement(false);
        require(game.transferPatch(firstSource.x, firstSource.y) && game.yard().queens() == 0,
                "The first source retained the accepted founder");
        require(game.transferPatch(secondSource.x, secondSource.y) && game.yard().queens() == 1,
                "The competing source lost its unaccepted founder");
        require(!game.transferPatch(destination.x, destination.y) && game.yard().current() == secondSource &&
                    !landing.playerAlive() && landing.census(Side::Black).adults() == 1,
                "A newly settled queen alone enabled control in the offscreen destination");
        growPatchBrood(game, {destination});
        const auto brood = landing.census(Side::Black).eggs;
        const auto hatches = landing.census(Side::Black).hatched;
        require(game.transferPatch(destination.x, destination.y) && &game.simulation() == &landing,
                "Player transfer lost the settlement committed while the patch was offscreen");
        require(landing.census(Side::Black).eggs == brood - 1 &&
                    landing.census(Side::Black).hatched == hatches + 1 &&
                    landing.playerAlive() && !game.simulationAt(secondSource.x, secondSource.y).playerAlive(),
                "Transfer did not hatch one local egg or left the old patch player-controlled");
        return std::pair{game.toNative(), game.turns()};
    };
    const auto workers = widestWorkerCount();
    const auto [serial, turn] = run(1);
    const auto [parallel, parallelTurn] = run(workers);
    require(turn == parallelTurn, "Founder contention brood grew on a worker-dependent tick");
    expectSnapshot(serial, parallel, turn, "Competing founders", workers);
}

struct PatchWitness {
    const ColonySimulation *simulation;
    unsigned firstTurn;
    bool viewed{}, offscreen{};
};

std::array<PatchWitness, watchedSites.size()> watch(const QuickGame &game) {
    std::array<PatchWitness, watchedSites.size()> result{};
    for (std::size_t i = 0; i < watchedSites.size(); ++i) {
        const auto at = watchedSites[i];
        const auto &site = game.simulationAt(at.x, at.y);
        result[i] = {&site, site.turns()};
    }
    return result;
}

void traceAction(QuickGame &game, unsigned step) {
    if (step == 2 || step == 8 || step == 14) {
        const auto destination = watchedSites[step == 2 ? 1 : step == 8 ? 2 : 0];
        require(game.transferPatch(destination.x, destination.y) && game.yard().current() == destination,
                "Player could not transfer to a persistent live patch");
    } else if (step == 4) {
        game.setAllocation(false, {65, 20, 15});
        game.setHungerSetpoint(43);
    } else if (step == 10) {
        game.setDropAlarm(true);
        game.showPlane(false, Side::Black);
        game.centerAt(47, 26);
    }
}

void checkPatchedYard(const Resources &resources) {
    const auto dos = populatedYard(resources, true);
    const auto many = widestWorkerCount();
    constexpr auto traceLength = 22u;
    auto serial = QuickGame::fromDos(resources, dos, 1);
    const auto initial = serial->toNative();
    const auto dosProjection = serial->toDos();
    std::array states{QuickGame::fromDos(resources, dos, 2), QuickGame::fromDos(resources, dos, many)};
    const std::array workerCounts{std::size_t{2}, many};
    for (std::size_t i = 0; i < states.size(); ++i) {
        require(states[i]->toDos() == dosProjection, "DOS import produced a worker-dependent projection");
        expectSnapshot(initial, states[i]->toNative(), serial->turns(), "DOS import", workerCounts[i]);
        prepareContestedColonies(*states[i]);
    }
    prepareContestedColonies(*serial);
    auto witness = watch(*serial);

    std::unique_ptr<QuickGame> resumed;
    std::uint64_t finalHash = 0;
    for (unsigned step = 0; step < traceLength; ++step) {
        traceAction(*serial, step);
        serial->update(tickLength);
        const auto expected = serial->toNative();
        for (std::size_t i = 0; i < states.size(); ++i) {
            traceAction(*states[i], step);
            states[i]->update(tickLength);
            finalHash = expectSnapshot(expected, states[i]->toNative(), serial->turns(),
                                       "Live yard replay", workerCounts[i]);
        }
        if (resumed) {
            traceAction(*resumed, step);
            resumed->update(tickLength);
            expectSnapshot(expected, resumed->toNative(), serial->turns(), "Restored live yard replay", many);
        } else if (step == 5) {
            resumed = QuickGame::fromNative(resources, expected, many);
            expectSnapshot(expected, resumed->toNative(), serial->turns(), "Live yard checkpoint", many);
        }
        for (std::size_t i = 0; i < watchedSites.size(); ++i) {
            const auto at = watchedSites[i];
            const auto &patch = serial->simulationAt(at.x, at.y);
            const bool isViewed = serial->yard().current() == at;
            require(&patch == witness[i].simulation && patch.turns() == witness[i].firstTurn + step + 1,
                    "Campaign regenerated, skipped or double-stepped a persistent patch");
            require(patch.census(Side::Black).queenAlive && patch.census(Side::Red).queenAlive,
                    "A contested patch lost a live colony during the replay witness");
            require(patch.playerAlive() == isViewed, "Player ownership escaped the selected yard patch");
            witness[i].viewed |= isViewed;
            witness[i].offscreen |= !isViewed;
        }
    }
    require(std::ranges::all_of(witness, [](const auto &patch) { return patch.viewed && patch.offscreen; }),
            "The live replay did not witness every contested patch viewed and offscreen");
    std::cout << "native_yard_ticks=" << traceLength << " requested_workers=1,2," << many
              << " final_fnv64=" << std::hex << finalHash << std::dec << '\n';
}

std::unique_ptr<QuickGame> openSoak(const Resources &resources, const DosSimSave &dos,
                                    std::size_t workers) {
    auto game = QuickGame::fromDos(resources, dos, workers);
    prepareContestedColonies(*game);
    return game;
}

void soakTick(QuickGame &game, unsigned step) {
    traceAction(game, step);
    const auto previous = game.turns();
    game.update(tickLength);
    if (game.turns() != previous + 1)
        throw std::runtime_error("The soak campaign ended at tick " + std::to_string(previous));
}

void locateSoakDivergence(const Resources &resources, const DosSimSave &dos,
                          std::size_t workers, unsigned lastMatch, unsigned mismatch) {
    const auto expected = openSoak(resources, dos, 1);
    const auto actual = openSoak(resources, dos, workers);
    for (unsigned step = 0; step < mismatch; ++step) {
        soakTick(*expected, step);
        soakTick(*actual, step);
        if (step + 1 > lastMatch)
            expectSnapshot(expected->toNative(), actual->toNative(), expected->turns(), "Yard soak", workers);
    }
    throw std::runtime_error("Yard soak divergence at tick " + std::to_string(expected->turns()) +
                             " did not reproduce with per-tick verification, workers=" +
                             std::to_string(workers));
}
} // namespace

void checkNativeSession(const antcolonysim::Resources &resources) {
    checkPendingCommand(resources);
    checkTutorialDigAndTravel(resources);
    checkActiveRain(resources);
    checkCompetingFounders(resources);
    checkPatchedYard(resources);
}

void checkNativeEnvelope() {
    using namespace antcolonysim;
    const std::array<std::uint8_t, 2> sample{3, 17};
    const std::array sections{NativeSnapshot::Section{0, sample}};
    const auto file = NativeSnapshot::write(sample, sections);
    for (const auto offset : {std::size_t{0}, std::size_t{8}, std::size_t{10}, file.size() - 1}) {
        auto corrupt = file;
        corrupt[offset] ^= 0x40;
        try {
            (void)NativeSnapshot::read(corrupt);
        } catch (const SnapshotError &) {
            continue;
        }
        throw std::runtime_error("An invalid signature, version, or patch checksum was accepted");
    }
    PatchExecutor pool(4);
    bool raised = false;
    try {
        pool.run(32, [](std::size_t i) { if (i == 2) throw std::runtime_error("patch error"); });
    } catch (const std::runtime_error &) {
        raised = true;
    }
    std::array<unsigned, 32> visits{};
    pool.run(visits.size(), [&](std::size_t i) { ++visits[i]; });
    require(raised && std::ranges::all_of(visits, [](unsigned n) { return n == 1; }),
            "Patch executor lost a job, a failure, or its turn barrier");
}

void checkLongNativeSession(const antcolonysim::Resources &resources, unsigned ticks) {
    require(ticks > 0, "Soak ticks must be positive");
    constexpr auto interval = 64u;
    const auto dos = populatedYard(resources, true);
    const auto many = widestWorkerCount();
    std::vector<std::uint64_t> baseline;
    for (const auto workers : {std::size_t{1}, std::size_t{2}, many}) {
        auto game = openSoak(resources, dos, workers);
        unsigned lastMatch = 0;
        std::size_t checkpoint = 0;
        std::uint64_t hash = 0;
        for (unsigned step = 0; step < ticks; ++step) {
            soakTick(*game, step);
            const auto completed = step + 1;
            if (completed % interval && completed != ticks)
                continue;
            hash = snapshotHash(game->toNative());
            if (workers == 1) {
                baseline.push_back(hash);
            } else if (hash != baseline.at(checkpoint)) {
                game.reset();
                locateSoakDivergence(resources, dos, workers, lastMatch, completed);
            }
            lastMatch = completed;
            ++checkpoint;
        }
        std::cout << "soak_ticks=" << ticks << " requested_workers=" << workers
                  << " hash_checkpoints=" << checkpoint << " final_fnv64=" << std::hex << hash << std::dec
                  << '\n';
    }
}
