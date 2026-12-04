#include "Tiles.h"
#include "DosSimSave.h"
#include "EditionProfile.h"
#include "QuickGame.h"
#include "Resources.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using namespace antcolonysim;
using namespace std::chrono_literals;

void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct ActorWitness {
    std::optional<YardSprite> first;
    bool changedFrame{};
    bool moved{};

    void observe(const YardSprite &sprite) {
        if (!first) {
            first = sprite;
            return;
        }
        changedFrame |= sprite.picture != first->picture;
        moved |= sprite.at != first->at;
    }
};

void verifyPicture(const Resources &resources, int id) {
    require(std::in_range<std::int16_t>(id), "A yard sprite used an out-of-range bitmap ID");
    const auto art = resources.picture(static_cast<std::int16_t>(id));
    require(art.width > 0 && art.height > 0 && !art.pixels.empty(), "A yard picture is empty");
}

std::optional<GridPoint> findWetGround(const QuickGame &game) {
    const auto spider = game.simulation().spider().position;
    for (int y = 0; y < SurfaceWorld::height; ++y) {
        for (int x = 0; x < SurfaceWorld::width; ++x) {
            const auto wet = game.yardLife().surfaceTile(x, y, 0);
            if (wet != 0 && game.groundAt(x, y) == wet && game.lifeAt(x, y) == 0 &&
                std::max(std::abs(x - spider.x), std::abs(y - spider.y)) > 8) {
                return GridPoint{x, y};
            }
        }
    }
    return {};
}

void verifyTilePixels(const Tiles &tiles, QuickGame &game, GridPoint at, std::uint8_t graphic,
                      const char *message) {
    game.centerAt(at.x, at.y);
    const auto [left, top] = game.viewOrigin();
    constexpr int tileSize = 16;
    const int x = (at.x - left) * tileSize;
    const int y = (at.y - top) * tileSize;
    require(x >= 0 && y >= 0 && x + tileSize <= QuickGame::width &&
                y + tileSize <= QuickGame::height,
            "The test tile left the visible viewport");

    std::array<std::uint32_t, tileSize * tileSize> expected{};
    tiles.draw(expected, graphic);
    std::vector<std::uint32_t> frame(QuickGame::width * QuickGame::height);
    game.render(frame);
    for (int line = 0; line < tileSize; ++line) {
        const auto row =
            std::span(expected).subspan(static_cast<std::size_t>(line * tileSize), tileSize);
        const auto begin = frame.begin() + (y + line) * QuickGame::width + x;
        require(std::equal(row.begin(), row.end(), begin), message);
    }
}

void verifyWetPixels(const Resources &resources, QuickGame &game, GridPoint wet) {
    const Tiles tiles(resources);
    verifyTilePixels(tiles, game, wet, game.groundAt(wet.x, wet.y),
                     "The surface rendered a dry rain tile");
}

void verifyFloodArtwork(const Resources &resources) {
    constexpr int waterline = 50;
    constexpr GridPoint cavity{28, waterline}, submergedSoil{38, waterline};
    QuickGame game(resources, 13, GameMode::Experimental);
    game.setExperimentalTool(ExperimentalTool::Dig);
    for (const auto side : {Nest::Colony::Black, Nest::Colony::Red}) {
        require(game.commandWorld(cavity.x, cavity.y, false, true, side),
                "The flood-art fixture could not open a chamber");
    }
    for (unsigned turn = 0; turn < 800 && game.yardLife().waterTable() > waterline; ++turn) {
        game.update(125ms);
    }
    require(game.yardLife().waterTable() == waterline,
            "Natural weather did not reach the test chambers");

    const Tiles tiles(resources);
    for (const auto side : {Nest::Colony::Black, Nest::Colony::Red}) {
        game.showPlane(true, side);
        verifyTilePixels(tiles, game, cavity, 0xde,
                         "A flooded chamber did not render the installed water artwork");
        verifyTilePixels(tiles, game, submergedSoil, 0xed,
                         "Flooded soil did not render the installed water artwork");
        verifyTilePixels(tiles, game, {submergedSoil.x, submergedSoil.y - 1}, 0xbe,
                         "The flood artwork crossed above the waterline");
    }
}

void verifyDirectLoad(const Resources &resources, QuickGame &game) {
    const auto saved = game.toDos();
    const auto restored = QuickGame::fromDos(resources, saved);
    const auto &actual = restored->yardLife();
    const auto &expected = game.yardLife();
    require(actual.turn() == expected.turn() % 1024u && actual.raining() == expected.raining() &&
                actual.waterTable() == expected.waterTable(),
            "Direct DOS load changed the yard clock, rain or water table");
    for (const bool house : {false, true}) {
        require(std::ranges::equal(actual.sprites(house), expected.sprites(house),
                                   [](const YardSprite &a, const YardSprite &b) {
                                       return a.picture == b.picture && a.at == b.at;
                                   }),
                "Direct DOS load changed a yard actor's picture or position");
    }
    const bool below = game.underground();
    const auto side = game.viewedColony();
    game.showPlane(false, side);
    restored->showPlane(false, side);
    for (int y = 0; y < SurfaceWorld::height; ++y) {
        for (int x = 0; x < SurfaceWorld::width; ++x) {
            const auto visibleRain = [](int tile) { return tile >= 0x74 && tile <= 0x77 ? tile : 0; };
            require(visibleRain(restored->groundAt(x, y)) == visibleRain(game.groundAt(x, y)),
                    "Direct DOS load changed which surface tiles are visibly wet");
        }
    }
    game.showPlane(below, side);
}

void verifySavedActorPhases() {
    constexpr std::uint16_t seed = 13;
    SurfaceWorld surface(seed);
    Nest nest(surface, Nest::Start{0, 0, false});
    ColonySimulation ants(surface, nest, {}, GameMode::Experimental);
    YardCampaign campaign(seed);
    campaign.addFlight(16, 16);
    YardLife yard(seed);
    DosSimSave saved;
    yard.writeDos(saved);
    saved.set("TERRAINset", 1);
    saved.set("DogDir", 4);
    saved.set("DogFrame", 100);
    saved.set("CatOn", 2);
    saved.set("CatFrame", 11);
    saved.set("CatCycle", 29);
    saved.set("BirdOn", 1);
    saved.set("BirdX", 245);
    saved.set("BirdY", 117);
    saved.set("BirdGoalX", 260);
    saved.set("BirdGoalY", 121);
    yard.readDos(saved);
    const auto before = yard.sprites(true);
    require(before[1].picture == 8600 && before[2].picture == 1311 &&
                before[3].at == GridPoint{245, 117},
            "A saved yard actor lost its visible pose");

    yard.step({1, 1}, GameMode::Full, true, true, surface, ants, campaign);
    yard.writeDos(saved);
    const auto after = yard.sprites(false);
    require(after[1].picture == 0 && saved.get("DogFrame") == 100 &&
                saved.get("DogDir") == 4 && after[5].picture != 0,
            "The sale did not freeze the saved dog pose and show the sale sign");
    require(saved.get("CatOn") == 1 && saved.get("CatFrame") == 0 &&
                saved.get("CatCycle") == 0 && after[2].picture == 1300,
            "The saved watching cat did not resume its patrol");
    require(saved.get("BirdOn") == 2 && after[3].at == GridPoint{261, 121} &&
                campaign.flightSize() == 14 && campaign.queens() == 14,
            "The saved bird did not finish its approach and remove swarm members");
}

void verifyActorProfile(const Resources &resources, const QuickGame &game) {
    const auto profile = readEditionProfile(resources.dataDirectory() / editionProfileFilename);
    const auto saved = game.toDos();
    const auto mower = game.yardLife().sprites(true)[4];
    if (profile.yardActors) {
        const auto &actors = *profile.yardActors;
        require(saved.get("BoyX") == actors.start.child.x &&
                    saved.get("DogY") == actors.start.dog.y &&
                    saved.get("CatX") == actors.start.cat.x &&
                    mower.at == actors.art.parkedMower && mower.picture == actors.art.mowerPicture,
                "The session did not use the imported Yard actor profile");
    } else {
        const YardLife fallback(13);
        DosSimSave expected;
        fallback.writeDos(expected);
        require(saved.get("BoyX") == expected.get("BoyX") && saved.get("DogY") == expected.get("DogY") &&
                    mower.at == fallback.sprites(true)[4].at,
                "An older prepared directory did not use the native Yard fallback");
    }
}

void verifyLocalActorLayout() {
    constexpr std::array<int, yardActorBytes / 2> fields{
        11, 12, 13, 14, 15, 16, 0, 5, 1, 2, 6, 1,
        4, 11, 5, 6, 42, 80, 4, 12, 2, 3, 4, 5,
        36, 4, 1, 5, 2, 7, 8, 9, 10,
        46, 82, 73, 94, 8700, 1230, 100, 2, -8, -7, 108, 2, 6, -4,
        1, -1, 2, 0, -1, 1, -2, 0, 1, -3, 2, 0, -1, 3, -2, 0, 0, 0, 0, 0,
        1, 5, 1, 5, 1, 1, 1,
    };
    std::array<std::uint8_t, yardActorBytes> encoded{};
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const auto bits = static_cast<std::uint16_t>(fields[i]);
        encoded[2 * i] = static_cast<std::uint8_t>(bits);
        encoded[2 * i + 1] = static_cast<std::uint8_t>(bits >> 8);
    }
    const auto layout = decodeYardActorData(encoded);
    require(layout.childStride[3] == GridPoint{-2, 0} && layout.dogStride[2] == GridPoint{-1, 3} &&
                layout.route.next.mowerReached == YardActivity::Walk,
            "Signed Yard strides decoded incorrectly");
    YardLife yard(13, layout);
    const auto parked = yard.sprites(false)[4];
    require(parked.at == GridPoint{46, 82} && parked.picture == 8700,
            "The decoded mower anchor or picture changed");
    DosSimSave saved;
    yard.writeDos(saved);
    saved.set("BoyFrame", 108);
    saved.set("BoyHere", 3);
    saved.set("BoyIsMowing", 1);
    yard.readDos(saved);
    const auto moving = yard.sprites(true)[4];
    require(moving.at == GridPoint{17, 8} && moving.picture == 8702,
            "The moving mower did not use its selected decoded composite");

    // Place the child at the synthetic garage with an arrival edge that cancels mowing.
    saved.set("NodeNum", layout.doors.yardNode);
    saved.set("BoyX", 164);
    saved.set("BoyY", 148);
    saved.set("BoyHere", 2);
    saved.set("BoyIsMowing", 0);
    yard.readDos(saved);
    SurfaceWorld surface(13);
    Nest nest(surface, Nest::Start{0, 0, false});
    ColonySimulation ants(surface, nest, {}, GameMode::Experimental);
    YardCampaign campaign(13);
    yard.step({4, 11}, GameMode::Full, false, false, surface, ants, campaign);
    yard.writeDos(saved);
    require(saved.get("BoyHere") == 1 && saved.get("BoyIsMowing") == 0,
            "The Yard itinerary ignored the supplied garage transition");

    bool rejected = false;
    try {
        static_cast<void>(decodeYardActorData(std::span{encoded}.first(encoded.size() - 1)));
    } catch (const std::runtime_error &) {
        rejected = true;
    }
    require(rejected, "A truncated Yard actor record was accepted");
}

} // namespace

void checkYardLife(const antcolonysim::Resources &resources) {
    verifyLocalActorLayout();
    verifySavedActorPhases();
    constexpr std::uint16_t seed = 13;
    QuickGame game(resources, seed);
    verifyActorProfile(resources, game);
    game.showPlane(false, Nest::Colony::Black);
    const int dry = game.yardLife().waterTable();
    int minimum = dry;
    bool wetWitness = false;
    unsigned recovered = 0;
    std::set<int> pictures;
    using Sprites = decltype(game.yardLife().sprites(true));
    std::array<std::array<ActorWitness, std::tuple_size_v<Sprites>>, 2> actors{};

    require(!game.yardLife().raining(), "Fresh yard started with active weather");
    for (unsigned turn = 1; turn <= 1500; ++turn) {
        const bool beforeRain = game.yardLife().raining();
        const int beforeWater = game.yardLife().waterTable();
        game.update(125ms);
        game.showPlane(false, Nest::Colony::Black);
        const auto &yard = game.yardLife();

        for (const bool house : {false, true}) {
            const auto sprites = yard.sprites(house);
            for (std::size_t slot = 0; slot < sprites.size(); ++slot) {
                const auto &sprite = sprites[slot];
                if (sprite.picture == 0) {
                    continue;
                }
                if (pictures.insert(sprite.picture).second) {
                    verifyPicture(resources, sprite.picture);
                }
                actors[house][slot].observe(sprite);
            }
        }

        require(yard.waterTable() <= dry, "Weather raised the water-boundary depth beyond dry");
        if (beforeRain == yard.raining()) {
            require(yard.raining() ? yard.waterTable() <= beforeWater
                                   : yard.waterTable() >= beforeWater,
                    "The water boundary moved in the wrong direction for its weather state");
        }
        minimum = std::min(minimum, yard.waterTable());
        if (!wetWitness && yard.raining() && yard.waterTable() < dry) {
            if (const auto wet = findWetGround(game)) {
                require(yard.surfaceTile(wet->x, wet->y, 0x50) == 0x50,
                        "Wet ground replaced a protected entrance tile");
                verifyPicture(resources, 7005);
                verifyWetPixels(resources, game, *wet);
                verifyDirectLoad(resources, game);
                wetWitness = true;
            }
        }
        if (wetWitness && !yard.raining() && yard.waterTable() == dry) {
            recovered = turn;
            for (int y = 0; y < SurfaceWorld::height; ++y) {
                for (int x = 0; x < SurfaceWorld::width; ++x) {
                    require(yard.surfaceTile(x, y, 0) == 0,
                            "A surface tile remained visibly wet after recovery");
                }
            }
            verifyDirectLoad(resources, game);
            break;
        }
    }
    for (const auto &view : actors) {
        require(std::ranges::any_of(
                    view, [](const auto &actor) { return actor.changedFrame && actor.moved; }),
                "A yard view showed no moving actor with more than one decoded frame");
    }
    require(wetWitness && recovered && minimum < dry,
            "Seeded weather did not wet the surface, advance water and then recover");
    verifyFloodArtwork(resources);
    std::cout << "Yard seed " << seed << " resolved " << pictures.size() << " actor frames; water "
              << dry << " -> " << minimum << " -> " << dry << " by turn " << recovered << ".\n";
}
