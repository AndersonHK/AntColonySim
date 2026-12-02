#include "../native/Tiles.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {

void checkTile(const antcolonysim::Tiles& tiles, std::uint8_t ground, std::optional<antcolonysim::TileSprite> life,
               std::uint64_t expected, const char* label)
{
    std::array<std::uint32_t, 256> pixels{};
    tiles.compose(pixels, ground, life);
    std::uint64_t hash = 14695981039346656037ull;
    for (const auto color : pixels) {
        for (const unsigned shift : {16u, 8u, 0u}) {
            hash = (hash ^ ((color >> shift) & 0xff)) * 1099511628211ull;
        }
    }
    if (hash != expected) {
        throw std::runtime_error(label);
    }
}

} // namespace

void checkTiles(const antcolonysim::Resources& resources)
{
    using antcolonysim::TileSprite;
    using enum TileSprite::Bank;
    using enum TileSprite::Inversion;
    const antcolonysim::Tiles yard(resources);
    checkTile(yard, 0x01, {}, 0x578026230c35c6b9ull, "Yard ground tile differs");
    checkTile(yard, 0xa8, {}, 0xf92bcad35abe3345ull, "Nest entrance tile differs");
    checkTile(yard, 0xbe, {}, 0x38d7218da9be1451ull, "Solid nest soil differs");
    checkTile(yard, 0x90, TileSprite{0x12, Nest, None}, 0x3dfd12633768416dull, "Nest yellow worker differs");
    checkTile(yard, 0x90, TileSprite{0x62, Nest, AllPlanes}, 0xe2e30d11a1a9f644ull, "Black queen head differs");
    checkTile(yard, 0x90, TileSprite{0x6a, Nest, AllPlanes}, 0xa3f13331458e1064ull, "Black queen tail differs");
    checkTile(yard, 0x90, TileSprite{0x12, Nest, SecondPlane}, 0xfe1660f787ed85c4ull, "Plane-one XOR mask differs");
    checkTile(yard, 0x90, TileSprite{0x70, Nest, AllPlanes}, 0xb6de359ccf5f8cd6ull, "Battle sprite XOR mask differs");
    checkTile(yard, 0x03, TileSprite{0x12, Surface, None}, 0x8e9a53912e42656cull, "Surface yellow worker differs");
    checkTile(yard, 0x03, TileSprite{0x42, Surface, None}, 0x4e9d5477b7636d64ull, "Winged surface yellow ant differs");
    const antcolonysim::Tiles house(resources, antcolonysim::Tiles::Terrain::House);
    checkTile(house, 0x01, {}, 0xe99ec967ceb97125ull, "House ground tile differs");
    std::cout << "Verified yard and nest ground, 3 sprite mask modes and house tiles.\n";
}

