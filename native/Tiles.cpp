#include "Tiles.h"
#include "TileArchiveFormat.h"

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
    std::span<const std::uint8_t> life;
    unsigned xorPlanes = 0;
    if (sprite) {
        if (sprite->index >= 128)
            throw std::out_of_range("Tile sprite index is outside its bank");
        const auto bank = std::span{sprite->bank == TileSprite::Bank::Nest ? nestLife_ : surfaceLife_};
        life = bank.subspan(sprite->index * lifeBytes, lifeBytes);
        using enum TileSprite::Inversion;
        switch (sprite->inversion) {
        case None: break;
        case SecondPlane: xorPlanes = 0x02; break;
        case AllPlanes: xorPlanes = 0x0f; break;
        }
    }

    for (std::size_t y = 0; y < tileArchive::side; ++y) {
        std::array<unsigned, planes> row{};
        const auto groundRow = ground.subspan(y * groundRowBytes, groundRowBytes);
        for (std::size_t plane = 0; plane < row.size(); ++plane) {
            row[plane] = rowBits(groundRow, plane * 2);
        }
        if (!life.empty()) {
            const auto spriteRow = life.subspan(y * lifeRowBytes, lifeRowBytes);
            const auto coverage = rowBits(spriteRow, 0);
            const auto invert = rowBits(spriteRow, 2);
            for (std::size_t plane = 0; plane < row.size(); ++plane) {
                const auto spriteBits = rowBits(spriteRow, 4 + plane * 2);
                row[plane] ^= (row[plane] ^ spriteBits) & coverage;
                if ((xorPlanes & (1u << plane)) != 0) {
                    row[plane] ^= invert;
                }
            }
        }
        for (std::size_t x = 0; x < tileArchive::side; ++x) {
            const auto mask = 0x8000u >> x;
            unsigned color = 0;
            for (std::size_t plane = 0; plane < row.size(); ++plane) {
                if ((row[plane] & mask) != 0) {
                    color |= 1u << plane;
                }
            }
            destination[y * tileArchive::side + x] = palette_[color];
        }
    }
}

} // namespace antcolonysim
