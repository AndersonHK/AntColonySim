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

struct SpriteTile {
    std::span<const std::uint8_t> bytes;
    unsigned xorPlanes{};
};

SpriteTile spriteTile(std::optional<TileSprite> sprite, std::span<const std::uint8_t> above,
                      std::span<const std::uint8_t> below) {
    if (!sprite)
        return {};
    if (sprite->index >= 128)
        throw std::out_of_range("Tile sprite index is outside its bank");
    const auto bank = sprite->bank == TileSprite::Bank::Nest ? below : above;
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

template <class Output>
void paintTileIndices(std::span<const std::uint8_t> ground, SpriteTile sprite, Output output) {
    for (std::size_t y = 0; y < tileArchive::side; ++y) {
        auto row = planeRows(ground.subspan(y * groundRowBytes, groundRowBytes));
        if (!sprite.bytes.empty()) {
            const auto lifeRow = sprite.bytes.subspan(y * lifeRowBytes, lifeRowBytes);
            const auto coverage = rowBits(lifeRow, 0);
            const auto invert = rowBits(lifeRow, 2);
            const auto life = planeRows(lifeRow.subspan(4));
            for (std::size_t plane = 0; plane < row.size(); ++plane) {
                row[plane] ^= (row[plane] ^ life[plane]) & coverage;
                if (sprite.xorPlanes & (1u << plane))
                    row[plane] ^= invert;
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
      nestLife_(loadTiles(resources, nestLife, lifeBytes * 128))
{
}

void Tiles::draw(std::span<std::uint32_t, pixelCount> destination, std::uint8_t groundTile) const
{
    compose(destination, groundTile, std::nullopt);
}

void Tiles::compose(std::span<std::uint32_t, pixelCount> destination, std::uint8_t groundTile,
                    std::optional<TileSprite> sprite) const
{
    const auto ground = std::span{terrain_}.subspan(static_cast<std::size_t>(groundTile) * groundBytes,
                                                   groundBytes);
    paintTileIndices(ground, spriteTile(sprite, surfaceLife_, nestLife_),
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
                     SurfaceScentField::Concentration concentration, std::optional<TileSprite> sprite) const {
    const std::uint32_t base = scentPixelFlag | std::min(concentration, SurfaceScentField::maximum);
    const auto life = spriteTile(sprite, surfaceLife_, nestLife_);
    if (life.bytes.empty()) {
        for (std::uint32_t pixel = 0; pixel < pixelCount; ++pixel)
            destination[pixel] = base | (pixel << 9);
        return;
    }

    for (std::size_t y = 0; y < tileArchive::side; ++y) {
        const auto row = life.bytes.subspan(y * lifeRowBytes, lifeRowBytes);
        const auto coverage = rowBits(row, 0);
        const auto invert = rowBits(row, 2);
        const auto colors = planeRows(row.subspan(4));
        for (std::size_t x = 0; x < tileArchive::side; ++x) {
            const auto mask = 0x8000u >> x;
            const auto pixel = static_cast<std::uint32_t>(y * tileArchive::side + x);
            const auto spriteIndex = pixelIndex(colors, mask);
            const auto xorMask = (invert & mask) ? life.xorPlanes : 0u;
            destination[pixel] = base | (pixel << 9) | (coverage & mask ? 1u << 17 : 0u) |
                                 (spriteIndex << 18) | (xorMask << 22);
        }
    }
}

} // namespace antcolonysim
