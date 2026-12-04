#include "SurfaceWorld.h"
#include "DistanceField.h"
#include "Footprint.h"
#include "LocalTables.h"

#include <algorithm>

namespace antcolonysim {
namespace {
using Tile = std::uint8_t;

struct DecorationLayer {
    int attempts;
    int rowWidth;
    int cellsPerStamp;
    std::span<const Tile> variants;
};

constexpr std::array<Tile, 4> squareDecoration{0x20, 0x21, 0x22, 0x23};
constexpr std::array<Tile, 4> pairedDecorations{0x24, 0x25, 0x26, 0x27};
constexpr std::array<Tile, 1> smallDecoration{0x28};
constexpr std::array<Tile, 1> pebbleDecoration{0x51};
constexpr std::array decorationLayers{
    DecorationLayer{20, 2, 4, squareDecoration},
    DecorationLayer{30, 2, 2, pairedDecorations},
    DecorationLayer{100, 1, 1, smallDecoration},
    DecorationLayer{128, 1, 1, pebbleDecoration},
};
} // namespace

class SurfaceWorld::YardBuilder {
  public:
    explicit YardBuilder(SurfaceWorld &world) : world_(world), content_(localTables()) {}
    void layGrass();
    void layStone();
    void addPits();
    void settleSowBugs();
    void layDecorations();

  private:
    SurfaceWorld &world_;
    const LocalTables &content_;

    bool fits(const Footprint &footprint, std::span<const Tile> tiles, Tile ceiling) const;
    void place(const Footprint &footprint, std::span<const Tile> tiles);
    void layRockLayer(int passes, int size, std::span<const Tile> atlas);
};

void SurfaceWorld::YardBuilder::layGrass() {
    for (auto &column : world_.ground_)
        std::ranges::generate(column, [&] { return static_cast<Tile>(world_.draw(16)); });
}

bool SurfaceWorld::YardBuilder::fits(const Footprint &footprint, std::span<const Tile> tiles,
                                    Tile ceiling) const {
    return !footprint.collidesWith([&](GridPoint cell) {
        return tiles[footprint.indexOf(cell)] && world_.ground_[cell.x][cell.y] > ceiling;
    });
}

void SurfaceWorld::YardBuilder::place(const Footprint &footprint, std::span<const Tile> tiles) {
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        if (const Tile tile = tiles[i]) {
            const auto [x, y] = footprint.cellAt(i);
            world_.ground_[x][y] = tile;
        }
    }
}

void SurfaceWorld::YardBuilder::layRockLayer(int passes, int size, std::span<const Tile> atlas) {
    const auto stampArea = static_cast<std::size_t>(size * size);
    for (int pass = 0; pass < passes; ++pass) {
        for (std::size_t start = 0; start < atlas.size(); start += stampArea) {
            // This phase samples the row before the column.
            const int y = world_.draw(height - size - 1);
            const int x = world_.draw(width - size - 1);
            const Footprint footprint({x, y}, size, size);
            const auto tiles = atlas.subspan(start, stampArea);
            if (fits(footprint, tiles, 0x10))
                place(footprint, tiles);
        }
    }
}

void SurfaceWorld::YardBuilder::layStone() {
    const int passes = 2 + world_.draw(3);
    layRockLayer(passes, 5, content_.rock.large);
    layRockLayer(passes * 2, 3, content_.rock.small);
}

void SurfaceWorld::YardBuilder::addPits() {
    const int count = world_.draw(4) + 1;
    for (int pit = 0; pit < count; ++pit) {
        constexpr int placementAttempts = 200;
        for (int attempt = 0; attempt < placementAttempts; ++attempt) {
            const int broadX = world_.draw(width / 2 + 1);
            const int x = broadX + world_.draw(width / 2);
            const int broadY = world_.draw(height / 2 + 1);
            const int y = broadY + world_.draw(height / 2);
            const auto footprint = Footprint::centeredSquare({x, y}, 1);
            const bool blocked = footprint.collidesWith(
                [&](GridPoint cell) { return !world_.clear({cell.x, cell.y}); });
            if (blocked)
                continue;

            world_.ground_[x][y] = 0x38;
            for (std::size_t d = 0; d < clockwiseDirections.size(); ++d) {
                const auto [rimX, rimY] = gridNeighbor({x, y}, clockwiseDirections[d]);
                world_.ground_[rimX][rimY] = static_cast<Tile>(0x30 + content_.rules.pitRing[d]);
            }
            break;
        }
    }
}

void SurfaceWorld::YardBuilder::settleSowBugs() {
    // The starting fixture fills slots 2 and 1. The update loop also sees slot 0.
    for (auto slot = world_.bugs_.size() - 1; slot > 0; --slot) {
        Position at;
        do {
            at = {world_.draw(width), world_.draw(height)};
        } while (!world_.clear(at));
        const int direction = world_.draw(8);
        auto &cell = world_.ground_[at.x][at.y];
        world_.bugs_[slot] = {at, direction, cell};
        cell = content_.rules.sowTiles[direction];
    }
}

void SurfaceWorld::YardBuilder::layDecorations() {
    for (const auto &layer : decorationLayers) {
        const auto area = static_cast<std::size_t>(layer.cellsPerStamp);
        const int count = static_cast<int>(layer.variants.size() / area);
        const int stampHeight = layer.cellsPerStamp / layer.rowWidth;
        const auto firstVariant = layer.variants.first(area);
        for (int attempt = 0; attempt < layer.attempts; ++attempt) {
            const GridPoint at{1 + world_.draw(width - 3), 1 + world_.draw(height - 3)};
            const Footprint footprint(at, layer.rowWidth, stampHeight);
            if (!fits(footprint, firstVariant, 0x17))
                continue;
            // Draw a variant only after its shared footprint is available.
            const auto index = count == 1 ? 0u : static_cast<std::size_t>(world_.draw(count));
            place(footprint, layer.variants.subspan(index * area, area));
        }
    }
}

void SurfaceWorld::buildYard() {
    YardBuilder yard(*this);
    yard.layGrass();
    yard.layStone();
    yard.addPits();
    yard.settleSowBugs();
    yard.layDecorations();
}
} // namespace antcolonysim
