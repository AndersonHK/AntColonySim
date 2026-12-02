#include "SurfaceWorld.h"
#include "DistanceField.h"
#include "LocalTables.h"
#include "RoomScenes.h"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace antcolonysim {
namespace {
using Map = std::array<std::array<std::uint8_t, SurfaceWorld::height>, SurfaceWorld::width>;
using Tile = std::uint8_t;

// All painter coordinates are inclusive.
struct Area {
    int left, top, right, bottom;
};

struct Brush {
    Area area;
    Tile tile;
};

struct GridCell {
    Tile center, top, left, joint;
};

struct TileGrid {
    Area area;
    int pitch;
    std::array<GridCell, 2> phases;
};

constexpr GridCell wallCell{0x62, 0x68, 0x66, 0x67};
constexpr TileGrid wall{{0, 0, 127, 23}, 8, {wallCell, wallCell}};
constexpr GridCell darkCheck{0x01, 0x61, 0x5f, 0x5c};
constexpr GridCell lightCheck{0x00, 0x60, 0x5e, 0x5d};
constexpr TileGrid checks{{0, 0, 127, 63}, 16, {darkCheck, lightCheck}};

struct Carpet {
    Area pile;
    std::array<Brush, 3> trim;
};
constexpr Carpet westCarpet{
    {23, 0, 127, 63},
    {Brush{{0, 0, 20, 63}, 0x64}, Brush{{21, 0, 21, 63}, 0x7a}, Brush{{22, 0, 22, 63}, 0x7b}},
};
constexpr Carpet eastCarpet{
    {0, 0, 105, 63},
    {Brush{{104, 0, 104, 63}, 0x7b}, Brush{{105, 0, 105, 63}, 0x7b}, Brush{{106, 0, 127, 63}, 0x64}},
};

struct FrameTiles {
    Tile top, bottom, left, right;
    std::array<Tile, 4> corners;
};
constexpr FrameTiles raised{0x54, 0x51, 0x5a, 0x5b, {0x53, 0x55, 0x50, 0x52}};
constexpr FrameTiles recessed{0x51, 0x54, 0x5b, 0x5a, {0x56, 0x58, 0x57, 0x59}};

constexpr std::array<GridPoint, 4> corners(Area area) {
    const auto [left, top, right, bottom] = area;
    return {{{left, top}, {right, top}, {left, bottom}, {right, bottom}}};
}

const RoomScene &sceneAt(int layout) {
    const auto &scenes = localRoomScenes();
    if (layout < 0 || static_cast<std::size_t>(layout) >= scenes.size())
        throw std::runtime_error("No native room scene exists for this indoor patch.");
    return scenes[static_cast<std::size_t>(layout)];
}

class RoomCanvas {
  public:
    RoomCanvas(Map &map, GameRandom &rng) : tiles(map), random(rng), patterns(localTables().room) {}
    void compose(const RoomScene &scene);

  private:
    Map &tiles;
    GameRandom &random;
    const RoomTables &patterns;
    void fill(Area area, Tile tile) {
        for (int x = area.left; x <= area.right; ++x)
            std::fill(tiles[x].begin() + area.top, tiles[x].begin() + area.bottom + 1, tile);
    }
    template <std::size_t H, std::size_t W>
    void stamp(int x, int y, const std::array<std::array<Tile, W>, H> &object) {
        for (std::size_t row = 0; row < H; ++row)
            for (std::size_t col = 0; col < W; ++col)
                if (object[row][col])
                    tiles[x + col][y + row] = object[row][col];
    }
    void scatter(Area a, int frequency, int variants, int base) {
        // Draw for the entire region, including cells covered by later layers.
        for (int x = a.left; x <= a.right; ++x)
            for (int y = a.top; y <= a.bottom; ++y)
                if (random.draw(frequency) == 0)
                    tiles[x][y] = static_cast<Tile>(base + random.draw(variants));
    }
    void repeat(const TileGrid &grid);
    void frame(Area area, const FrameTiles &style);
    template <std::size_t H, std::size_t W>
    void fixture(int x, int y, GridPoint spacing, const std::array<std::array<Tile, W>, H> &pattern);
    void paintWall();
    void layCarpet(const Carpet &carpet);
    void paintTable(Area area);
};

void RoomCanvas::repeat(const TileGrid &grid) {
    const auto [left, top, right, bottom] = grid.area;
    const int last = grid.pitch - 1;
    for (int x = left, column = 0; x <= right; x += grid.pitch, ++column) {
        for (int y = top, row = 0; y <= bottom; y += grid.pitch, ++row) {
            const auto &cell = grid.phases[(row + column) % grid.phases.size()];
            fill({x + 1, y + 1, x + last, y + last}, cell.center);
            fill({x + 1, y, x + last, y}, cell.top);
            fill({x, y + 1, x, y + last}, cell.left);
            tiles[x][y] = cell.joint;
        }
    }
}

void RoomCanvas::frame(Area area, const FrameTiles &style) {
    const auto [left, top, right, bottom] = area;
    const std::array edges{
        Brush{{left, top, right, top}, style.top},
        Brush{{left, bottom, right, bottom}, style.bottom},
        Brush{{left, top, left, bottom}, style.left},
        Brush{{right, top, right, bottom}, style.right},
    };
    for (const auto &edge : edges)
        fill(edge.area, edge.tile);
    const auto points = corners(area);
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto [x, y] = points[i];
        tiles[x][y] = style.corners[i];
    }
}

template <std::size_t H, std::size_t W>
void RoomCanvas::fixture(int x, int y, GridPoint spacing,
                         const std::array<std::array<Tile, W>, H> &pattern) {
    constexpr int margin = 2;
    const int width = static_cast<int>(W) + spacing.x + 2 * margin;
    const int height = static_cast<int>(H) + spacing.y + 2 * margin;
    const Area panel{x, y, x + width - 1, y + height - 1};
    fill(panel, 0x63);
    frame(panel, raised);
    stamp(x + margin, y + margin, pattern);
    stamp(x + margin + spacing.x, y + margin + spacing.y, pattern);
    tiles[x + width / 2][y + height / 2] = 0x65;
}

void RoomCanvas::paintWall() {
    repeat(wall);
    const auto end = wall.area.bottom;
    fill({wall.area.left, end + 1, wall.area.right, SurfaceWorld::height - 1}, 0);
    fill({wall.area.left, end, wall.area.right, end}, wallCell.top);
    for (int x = wall.area.left; x <= wall.area.right; x += wall.pitch)
        tiles[x][end] = 0x69;
}

void RoomCanvas::layCarpet(const Carpet &carpet) {
    fill(carpet.pile, 3);
    scatter(carpet.pile, 200, 2, 0x3e);
    for (const auto &strip : carpet.trim)
        fill(strip.area, strip.tile);
}

void RoomCanvas::paintTable(Area area) {
    fill(area, 2);
    scatter(area, 20, 5, 0x38);
    constexpr int pad = 3;
    for (const auto [x, y] : corners({area.left, area.top, area.right - pad, area.bottom - pad}))
        fill({x, y, x + pad, y + pad}, 0xc0);
}

void RoomCanvas::compose(const RoomScene &scene) {
    for (const auto &command : scene.commands) {
        const Area area{command.left, command.top, command.right, command.bottom};
        const auto x = command.left, y = command.top;
        switch (command.drawing) {
        case RoomDraw::KitchenWall: paintWall(); break;
        case RoomDraw::Checker: repeat(checks); break;
        case RoomDraw::CarpetLeft: layCarpet(westCarpet); break;
        case RoomDraw::CarpetRight: layCarpet(eastCarpet); break;
        case RoomDraw::Fill: fill(area, command.value); break;
        case RoomDraw::Table: paintTable(area); break;
        case RoomDraw::OuterFrame: frame(area, raised); break;
        case RoomDraw::InnerFrame: frame(area, recessed); break;
        case RoomDraw::Knob: stamp(x, y, patterns.knob); break;
        case RoomDraw::Penny: stamp(x, y, patterns.penny); break;
        case RoomDraw::PaperClip: stamp(x, y, patterns.paperClip); break;
        case RoomDraw::Pixel: tiles[x][y] = command.value; break;
        case RoomDraw::OutletV: fixture(x, y, {0, 5}, patterns.verticalPlug); break;
        case RoomDraw::OutletH: fixture(x, y, {5, 0}, patterns.horizontalPlug); break;
        case RoomDraw::Lint: scatter(area, 200, 2, command.value); break;
        }
    }
}
} // namespace

int SurfaceWorld::houseDropDirection(int layout) {
    const auto &scenes = localRoomScenes();
    if (layout < 0 || static_cast<std::size_t>(layout) >= scenes.size())
        return 2; // Imported indoor terrain can be outside the generated house catalog.
    return scenes[static_cast<std::size_t>(layout)].dropDirection;
}

void SurfaceWorld::buildHouse(int layout) {
    RoomCanvas(ground_, random_).compose(sceneAt(layout));
}
} // namespace antcolonysim
