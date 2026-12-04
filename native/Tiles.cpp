#include "Tiles.h"
#include "TileArchiveFormat.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>

namespace antcolonysim {
namespace {

using namespace tileArchive;

std::vector<std::uint8_t> loadTiles(const Resources& resources, std::int16_t id, std::size_t size)
{
    auto bytes = resources.record(ResourceKind::TileSet, id);
    if (!bytes || bytes->size() != size) {
        throw std::runtime_error("Missing or invalid SimAnt tile bank " + std::to_string(id));
    }
    return std::move(*bytes);
}

unsigned rowBits(std::span<const std::uint8_t> bytes, std::size_t offset)
{
    return (static_cast<unsigned>(bytes[offset]) << 8) | bytes[offset + 1];
}

void storeRow(std::span<std::uint8_t> bytes, std::size_t offset, unsigned bits) {
    bytes[offset] = static_cast<std::uint8_t>(bits >> 8);
    bytes[offset + 1] = static_cast<std::uint8_t>(bits);
}

struct SpriteTile {
    std::span<const std::uint8_t> bytes;
    unsigned xorPlanes{};
};

SpriteTile spriteTile(std::optional<TileSprite> sprite, std::span<const std::uint8_t> above,
                      std::span<const std::uint8_t> below, std::span<const std::uint8_t> corpses) {
    if (!sprite)
        return {};
    auto bank = above;
    switch (sprite->bank) {
    case TileSprite::Bank::Surface: break;
    case TileSprite::Bank::Nest: bank = below; break;
    case TileSprite::Bank::Corpse: bank = corpses; break;
    }
    if (sprite->index >= bank.size() / lifeBytes)
        throw std::out_of_range("Tile sprite index is outside its bank");
    SpriteTile result{bank.subspan(sprite->index * lifeBytes, lifeBytes)};
    using enum TileSprite::Inversion;
    switch (sprite->inversion) {
    case None: break;
    case SecondPlane: result.xorPlanes = 0x02; break;
    case AllPlanes: result.xorPlanes = 0x0f; break;
    }
    return result;
}

std::array<unsigned, planes> planeRows(std::span<const std::uint8_t> bytes) {
    std::array<unsigned, planes> rows{};
    for (std::size_t plane = 0; plane < rows.size(); ++plane)
        rows[plane] = rowBits(bytes, 2 * plane);
    return rows;
}

unsigned pixelIndex(const std::array<unsigned, planes> &rows, unsigned mask) {
    unsigned index = 0;
    for (std::size_t plane = 0; plane < rows.size(); ++plane)
        if (rows[plane] & mask)
            index |= 1u << plane;
    return index;
}

std::vector<std::uint8_t> corpseTiles(std::span<const std::uint8_t> terrain) {
    constexpr unsigned black = 15, red = 3, yellow = 1;
    constexpr std::size_t firstGroundTile = 0x98, blackPoses = 4, colors = 3;
    std::vector<std::uint8_t> tiles(blackPoses * colors * lifeBytes);
    for (std::size_t tile = 0; tile < blackPoses * colors; ++tile) {
        // Both ground banks contain the same nest corpses baked into dirt.
        // Their black outlines and red highlights are distinct from all dirt colors.
        const auto tileSource = firstGroundTile + (tile < 2 * blackPoses ? tile : tile - blackPoses);
        const auto ground = terrain.subspan(tileSource * groundBytes, groundBytes);
        auto life = std::span{tiles}.subspan(tile * lifeBytes, lifeBytes);
        for (std::size_t y = 0; y < tileArchive::side; ++y) {
            const auto groundColors = planeRows(ground.subspan(y * groundRowBytes, groundRowBytes));
            unsigned coverage = 0;
            std::array<unsigned, planes> colorBits{};
            for (unsigned mask = 0x8000; mask; mask >>= 1) {
                const auto sourceColor = pixelIndex(groundColors, mask);
                if (sourceColor != black && sourceColor != red)
                    continue;
                coverage |= mask;
                const auto color = tile >= 2 * blackPoses && sourceColor == red ? yellow : sourceColor;
                for (std::size_t plane = 0; plane < colorBits.size(); ++plane)
                    if (color & (1u << plane))
                        colorBits[plane] |= mask;
            }
            auto row = life.subspan(y * lifeRowBytes, lifeRowBytes);
            storeRow(row, 0, coverage);
            for (std::size_t plane = 0; plane < colorBits.size(); ++plane)
                storeRow(row, 4 + 2 * plane, colorBits[plane]);
        }
    }
    return tiles;
}

struct SpriteRow {
    unsigned coverage{};
    std::array<unsigned, planes> colors{}, invert{};
};

SpriteRow spriteRow(SpriteTile tile, std::size_t y) {
    const auto bytes = tile.bytes.subspan(y * lifeRowBytes, lifeRowBytes);
    SpriteRow row{rowBits(bytes, 0), planeRows(bytes.subspan(4))};
    const auto invert = rowBits(bytes, 2);
    for (std::size_t plane = 0; plane < row.invert.size(); ++plane)
        if (tile.xorPlanes & (1u << plane))
            row.invert[plane] = invert;
    return row;
}

SpriteRow spriteRow(std::span<const SpriteTile> layers, std::size_t y) {
    SpriteRow composite;
    for (const auto &tile : layers) {
        if (tile.bytes.empty())
            continue;
        const auto row = spriteRow(tile, y);
        for (std::size_t plane = 0; plane < row.colors.size(); ++plane) {
            composite.colors[plane] ^= (composite.colors[plane] ^ row.colors[plane]) & row.coverage;
            composite.invert[plane] = (composite.invert[plane] & ~row.coverage) ^ row.invert[plane];
        }
        composite.coverage |= row.coverage;
    }
    return composite;
}

template <class Output>
void paintTileIndices(std::span<const std::uint8_t> ground, std::span<const SpriteTile> layers,
                      Output output) {
    const bool hasSprites = std::ranges::any_of(layers, [](const auto &tile) { return !tile.bytes.empty(); });
    for (std::size_t y = 0; y < tileArchive::side; ++y) {
        auto row = planeRows(ground.subspan(y * groundRowBytes, groundRowBytes));
        if (hasSprites) {
            const auto sprite = spriteRow(layers, y);
            for (std::size_t plane = 0; plane < row.size(); ++plane) {
                row[plane] ^= (row[plane] ^ sprite.colors[plane]) & sprite.coverage;
                row[plane] ^= sprite.invert[plane];
            }
        }
        for (std::size_t x = 0; x < tileArchive::side; ++x)
            output(y * tileArchive::side + x, pixelIndex(row, 0x8000u >> x));
    }
}

} // namespace

Tiles::Tiles(const Resources& resources, Terrain terrain)
    : palette_(resources.palette()),
      terrain_(loadTiles(resources, terrain == Terrain::Yard ? yardGround : houseGround,
                         groundBytes * 256)),
      surfaceLife_(loadTiles(resources, surfaceLife, lifeBytes * 128)),
      nestLife_(loadTiles(resources, nestLife, lifeBytes * 128)),
      corpseLife_(corpseTiles(terrain_))
{
}

void Tiles::draw(std::span<std::uint32_t, pixelCount> destination, std::uint8_t groundTile) const
{
    compose(destination, groundTile, std::nullopt);
}

void Tiles::compose(std::span<std::uint32_t, pixelCount> destination, std::uint8_t groundTile,
                    std::optional<TileSprite> front, std::optional<TileSprite> middle,
                    std::optional<TileSprite> back) const
{
    const auto ground = std::span{terrain_}.subspan(static_cast<std::size_t>(groundTile) * groundBytes,
                                                   groundBytes);
    const std::array layers{spriteTile(back, surfaceLife_, nestLife_, corpseLife_),
                            spriteTile(middle, surfaceLife_, nestLife_, corpseLife_),
                            spriteTile(front, surfaceLife_, nestLife_, corpseLife_)};
    paintTileIndices(ground, layers,
                     [&](std::size_t pixel, unsigned index) { destination[pixel] = palette_[index]; });
}

Tiles::HeatIndices Tiles::buildHeatIndices() const {
    HeatIndices result;
    for (std::size_t band = 0; band < result.size() / pixelCount; ++band) {
        const auto tile = band == 0 ? 0 : 240 + band;
        const auto ground = std::span{terrain_}.subspan(tile * groundBytes, groundBytes);
        paintTileIndices(ground, {}, [&](std::size_t pixel, unsigned index) {
            result[band * pixelCount + pixel] = static_cast<std::uint8_t>(index);
        });
    }
    return result;
}

void Tiles::packScent(std::span<std::uint32_t, pixelCount> destination,
                     SurfaceScentField::Concentration concentration,
                     std::optional<TileSprite> front, std::optional<TileSprite> middle,
                     std::optional<TileSprite> back) const {
    const std::uint32_t base = scentPixelFlag | std::min(concentration, SurfaceScentField::maximum);
    if (!front && !middle && !back) {
        for (std::uint32_t pixel = 0; pixel < pixelCount; ++pixel)
            destination[pixel] = base | (pixel << 9);
        return;
    }

    const std::array layers{spriteTile(back, surfaceLife_, nestLife_, corpseLife_),
                            spriteTile(middle, surfaceLife_, nestLife_, corpseLife_),
                            spriteTile(front, surfaceLife_, nestLife_, corpseLife_)};
    for (std::size_t y = 0; y < tileArchive::side; ++y) {
        const auto row = spriteRow(layers, y);
        for (std::size_t x = 0; x < tileArchive::side; ++x) {
            const auto mask = 0x8000u >> x;
            const auto pixel = static_cast<std::uint32_t>(y * tileArchive::side + x);
            const auto spriteIndex = pixelIndex(row.colors, mask);
            const auto xorMask = pixelIndex(row.invert, mask);
            destination[pixel] = base | (pixel << 9) | (row.coverage & mask ? 1u << 17 : 0u) |
                                 (spriteIndex << 18) | (xorMask << 22);
        }
    }
}

} // namespace antcolonysim
