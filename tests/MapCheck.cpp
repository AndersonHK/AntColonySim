#include "../foundation/MapProjection.h"
#include "../foundation/DosSimSave.h"
#include "../foundation/Resources.h"
#include "../foundation/SurfaceWorld.h"
#include "../native/GameDesktop.h"
#include "../native/GuiResources.h"
#include "../native/QuickGame.h"
#include "../native/YardView.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

using namespace antcolonysim;
using namespace std::chrono_literals;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

void checkProjection() {
    constexpr MapProjection map({10, 20, 15, 26}, 3, 4);
    static_assert(map.cellBounds({1, 1}) == std::array{11, 21, 13, 23});
    static_assert(map.cellAt({11, 21}) == GridPoint{1, 1});
    static_assert(map.cellAt({14, 25}) == GridPoint{2, 3});
    static_assert(!map.cellAt({15, 25}) && !map.cellAt({14, 26}));
    static_assert(map.regionBounds({-1, 1, 20, 3}) == std::array{10, 21, 15, 24});

    constexpr int low = std::numeric_limits<int>::min();
    constexpr int high = std::numeric_limits<int>::max();
    constexpr MapProjection wide({low, low, high, high}, high, high);
    static_assert(wide.cellAt({high - 1, high - 1}) == GridPoint{high - 1, high - 1});
    static_assert(wide.cellBounds({high - 1, high - 1})[2] == high);

    for (int pixelWidth = 1; pixelWidth <= 9; ++pixelWidth) {
        for (int pixelHeight = 1; pixelHeight <= 9; ++pixelHeight) {
            for (int columns = 1; columns <= 8; ++columns) {
                for (int rows = 1; rows <= 8; ++rows) {
                    const MapProjection scaled({-3, 4, pixelWidth - 3, pixelHeight + 4}, columns,
                                               rows);
                    for (int y = 4; y < pixelHeight + 4; ++y) {
                        for (int x = -3; x < pixelWidth - 3; ++x) {
                            const auto cell = scaled.cellAt({x, y});
                            require(cell.has_value(), "Projection rejected a pixel inside the map");
                            const auto rect = scaled.cellBounds(*cell);
                            require(rect[0] <= x && x < rect[2] && rect[1] <= y && y < rect[3],
                                    "Map hit testing did not invert the painted cell boundaries");
                        }
                    }
                }
            }
        }
    }
}

std::bitset<SurfaceWorld::width * SurfaceWorld::height> surfaceBlocked(const SurfaceWorld &world) {
    std::bitset<SurfaceWorld::width * SurfaceWorld::height> blocked;
    for (int y = 0; y < SurfaceWorld::height; ++y) {
        for (int x = 0; x < SurfaceWorld::width; ++x) {
            blocked[static_cast<std::size_t>(y * SurfaceWorld::width + x)] =
                world.tile(x, y) > 0x50;
        }
    }
    return blocked;
}

void checkSurfaceRevision() {
    SurfaceWorld world(0x3751);
    bool movedBlocker = false;
    for (int tick = 0; tick < 8; ++tick) {
        const auto initialBlocked = surfaceBlocked(world);
        const auto revision = world.terrainRevision();
        world.advanceSowBugs();
        if (initialBlocked != surfaceBlocked(world)) {
            movedBlocker = true;
            require(world.terrainRevision() != revision,
                    "A moving surface blocker did not invalidate cached routes");
        }
    }
    require(movedBlocker, "Surface revision test did not encounter a blocker movement");
    const auto revision = world.terrainRevision();
    require(world.placeStartingEntrance(false, 32) && world.terrainRevision() != revision,
            "Adding an entrance did not invalidate cached routes");
}

void checkInactiveCamera(const Resources &resources) {
    QuickGame game(resources, 0x3751);
    game.setViewport(5, 5);
    game.showPlane(false, Nest::Colony::Black);
    game.pan(1'000, 1'000);
    require(game.viewOrigin() == std::array{SurfaceWorld::width - 5, SurfaceWorld::height - 5},
            "Fixture did not reach the inactive camera's edge");
    game.showPlane(true, Nest::Colony::Black);
    game.setViewport(40, 30);
    game.showPlane(false, Nest::Colony::Black);
    require(game.viewOrigin() == std::array{SurfaceWorld::width - 40, SurfaceWorld::height - 30},
            "Resizing the active viewport left the inactive camera out of bounds");

    constexpr int low = std::numeric_limits<int>::min();
    constexpr int high = std::numeric_limits<int>::max();
    game.pan(high, high);
    require(game.viewOrigin() == std::array{SurfaceWorld::width - 40, SurfaceWorld::height - 30},
            "Panning at the upper edge overflowed a camera coordinate");
    game.centerAt(low, low);
    require(game.viewOrigin() == std::array{0, 0},
            "Centering far outside the map did not clamp the camera");
    std::vector<std::uint32_t> frame(QuickGame::width * QuickGame::height);
    game.render(frame);
}

void checkOppositeNestCamera(const Resources &resources) {
    QuickGame game(resources, 0x3751);
    game.setTracking(true);
    game.setViewport(5, 5);
    const auto ant = game.yellow();
    const auto [left, top] = game.viewOrigin();
    std::optional<GridPoint> target;
    constexpr std::array directions{GridPoint{-1, -1}, GridPoint{0, -1}, GridPoint{1, -1},
                                    GridPoint{-1, 0},  GridPoint{1, 0},  GridPoint{-1, 1},
                                    GridPoint{0, 1},   GridPoint{1, 1}};
    for (const auto delta : directions) {
        const GridPoint cell{ant.x + delta.x, ant.y + delta.y};
        if (cell.x > 0 && cell.x < Nest::width - 1 && cell.y > 0 && cell.y < Nest::height &&
            game.groundAt(cell.x, cell.y) < 0x10 && game.lifeAt(cell.x, cell.y) == 0) {
            target = cell;
            break;
        }
    }
    require(target.has_value(), "Fixture did not find a nearby open tile for a queued move");
    require(game.command((target->x - left) * 16 + 8, (target->y - top) * 16 + 8, false),
            "Fixture could not queue player movement before changing the viewed colony");
    game.showPlane(true, Nest::Colony::Red);
    game.pan(1'000, 1'000);
    const auto origin = game.viewOrigin();
    for (int tick = 0; tick < 8 && game.yellow().x == ant.x && game.yellow().y == ant.y; ++tick) {
        game.update(125ms);
    }
    require(game.yellow().x != ant.x || game.yellow().y != ant.y,
            "Fixture did not move the player ant");
    require(game.viewedColony() == Nest::Colony::Red && game.viewOrigin() == origin,
            "Player tracking recentered a different colony's view");

    game.setViewport(6, 6);
    require(game.viewOrigin() == std::array{Nest::width - 6, Nest::height - 6},
            "Resizing a different colony's view snapped to the player ant");
}

std::size_t overviewPixel(ui::Rect area, int columns, GridPoint at) {
    const int step =
        std::min((area.right() - area.left()) / columns, (area.bottom() - area.top()) / 64);
    const int left = (area.right() + area.left() - columns * step) / 2;
    const int top = (area.bottom() + area.top() - 64 * step) / 2;
    return ui::pixelOffset(left + at.x * step + step / 2, top + at.y * step + step / 2);
}

void checkOverviewTerrain(const Resources &resources) {
    QuickGame opening(resources, 0x3751);
    auto save = opening.toDos();
    constexpr GridPoint surface{112, 58};
    constexpr GridPoint houseOnly{113, 58};
    constexpr GridPoint nest{53, 58};
    save.set("MapA", 0, surface.x * SurfaceWorld::height + surface.y);
    save.set("MapB", 0x2e, nest.x * Nest::height + nest.y);
    auto yard = QuickGame::fromDos(resources, save);
    save.set("TERRAINset", 1);
    save.set("MapA", 0x9f, houseOnly.x * SurfaceWorld::height + houseOnly.y);
    auto house = QuickGame::fromDos(resources, save);
    require(!yard->houseTerrain() && house->houseTerrain(), "Overview terrain setup failed");

    const auto mapArea = ui::readWindow(resources, 1).at(2).rect;
    const auto edit = ui::readWindow(resources, 0);
    const auto miniButton = edit.at(5).rect;
    const int buttonX = (miniButton.left() + miniButton.right()) / 2;
    const int buttonY = (miniButton.top() + miniButton.bottom()) / 2;
    constexpr ui::Rect miniArea{{422, 77, 550, 141}};
    GameDesktop desktop(resources, 0);
    const auto showMap = [&](QuickGame &game) {
        desktop.begin(game);
        require(desktop.openMenu(L'W') && desktop.key(game, 40) && desktop.key(game, 13),
                "Could not open the Map window");
        return desktop.layers(game).ui;
    };
    const auto checkSurface = [&](QuickGame &game, std::uint8_t expected) {
        game.showPlane(false, Nest::Colony::Black);
        require(game.lifeAt(surface.x, surface.y) == 0, "Surface overview sample was occupied");
        const auto overview = showMap(game);
        require(overview[overviewPixel(mapArea, SurfaceWorld::width, surface)] == expected,
                "Map surface did not select the current terrain palette");
        if (game.houseTerrain()) {
            require(overview[overviewPixel(mapArea, SurfaceWorld::width, houseOnly)] == 0x05,
                    "Map surface did not paint a tile beyond the yard palette");
        }
        desktop.begin(game);
        const auto view = desktop.viewBounds();
        const int x = buttonX + view[0] - edit.at(4).rect.left();
        const int y = buttonY + view[1] - edit.at(4).rect.top();
        desktop.down(game, x, y, false);
        desktop.up(game, x, y);
        const auto mini = desktop.layers(game).ui;
        require(mini[overviewPixel(miniArea, SurfaceWorld::width, surface)] == expected,
                "Mini map surface did not select the current terrain palette");
        game.showPlane(true, Nest::Colony::Black);
        require(game.lifeAt(nest.x, nest.y) == 0, "Nest overview sample was occupied");
        const auto underground = showMap(game);
        require(underground[overviewPixel(mapArea, Nest::width, nest)] == 0x0a,
                "Surface terrain altered the underground overview palette");
    };
    checkSurface(*yard, 0x0b);
    checkSurface(*house, 0x07);
}

} // namespace

void checkMap(const antcolonysim::Resources &resources) {
    const GridPoint yardOrigin{64, 83};
    for (int y = 0; y < YardCampaign::height; ++y)
        for (int x = 0; x < YardCampaign::width; ++x) {
            const auto p = yardPatchOffset(yardOrigin, {x, y});
            require(yardPatchAt(yardOrigin, {p.x + 178, p.y + 70}) == GridPoint{x, y},
                    "Painted yard patch and placement hit map disagree");
        }
    require(!yardPatchAt(yardOrigin, {yardOrigin.x, yardOrigin.y}),
            "Yard background accepted a patch click");
    checkProjection();
    checkSurfaceRevision();
    checkInactiveCamera(resources);
    checkOppositeNestCamera(resources);
    checkOverviewTerrain(resources);
}
