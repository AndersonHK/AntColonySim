#pragma once

#include "QuickGame.h"
#include "Replay.h"
#include "tests/FoundingSiteFixture.h"

#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <stdexcept>

namespace antcolonysim::headless {

inline constexpr auto tickLength = std::chrono::milliseconds{125};
inline constexpr std::uint16_t campaignSeed = 14161;
inline constexpr GridPoint firstContested{10, 8}, secondContested{10, 9};

inline void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

inline std::unique_ptr<QuickGame> foundCampaign(const Resources &resources, std::size_t workers) {
    using Side = Nest::Colony;
    auto game = std::make_unique<QuickGame>(resources, campaignSeed, GameMode::Full, workers);
    const auto advanceUntil = [&](unsigned limit, auto ready, const char *message) {
        for (unsigned i = 0; i < limit && !ready(); ++i)
            game->update(tickLength);
        require(ready(), message);
    };
    const auto site = test::nearbyFoundingSite(*game);
    require(site && game->submit(WorldOrder{*site, true, false, Side::Black}).accepted(),
            "Headless campaign could not order a founding dig");
    advanceUntil(96, [&] { return game->yellow().underground; }, "Headless queen did not dig an entrance");
    const int shaft = game->yellow().x;
    require(game->submit(WorldOrder{{shaft, 8}, true, true, Side::Black}).accepted(),
            "Headless campaign could not order a founding shaft");
    advanceUntil(28, [&] { return game->yellow().y == 8; }, "Headless queen did not dig the shaft");
    require(game->submit(WorldOrder{{shaft, 6}, false, true, Side::Black}).accepted(),
            "Headless campaign could not order the queen into the chamber");
    advanceUntil(8, [&] { return game->yellow().y == 6; }, "Headless queen did not reach the chamber");
    require(game->submit(FounderOrder::StartBrood).accepted(), "Headless queen did not start brood");
    return game;
}

// The DOS yard contains population summaries for offscreen sites. Importing those
// summaries lets the live engine initialize mature populations from known seeds.
inline DosSimSave populatedYard(const Resources &resources, bool contested) {
    auto save = foundCampaign(resources, 1)->toDos();
    for (int x = 8; x <= 10; ++x) {
        for (int y = 6; y <= 9; ++y) {
            const GridPoint patch{x, y};
            const bool reserved = contested && (patch == firstContested || patch == secondContested);
            const auto dosIndex = static_cast<std::size_t>(x * YardCampaign::height + y);
            save.set("YMapPopB", reserved ? 0 : 48 + x - y, dosIndex);
            save.set("YMapPopR", contested ? 32 + y - x : 0, dosIndex);
        }
    }
    save.set("QueenStorageB", contested ? 2 : 0);
    return save;
}

inline void growPatchBrood(QuickGame &game, std::initializer_list<GridPoint> patches) {
    const auto ready = [&] {
        for (const auto patch : patches)
            if (!game.simulationAt(patch.x, patch.y).census(Nest::Colony::Black).eggs)
                return false;
        return true;
    };
    for (unsigned turn = 0; turn < 512 && !ready(); ++turn)
        game.update(tickLength);
    require(ready(), "Founding queens did not lay black brood in the selected patches");
}

inline void prepareContestedColonies(QuickGame &game) {
    for (const auto patch : {firstContested, secondContested}) {
        require(game.placeQueen(patch.x, patch.y), "Campaign rejected placement on a red colony");
        const auto &site = game.simulationAt(patch.x, patch.y);
        require(site.census(Nest::Colony::Black).queenAlive && site.census(Nest::Colony::Red).queenAlive,
                "Player placement did not create a live black colony beside the existing red colony");
    }
    growPatchBrood(game, {firstContested, secondContested});
}

} // namespace antcolonysim::headless
