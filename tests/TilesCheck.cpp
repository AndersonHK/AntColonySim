#include "../native/Tiles.h"
#include "../native/TileArchiveFormat.h"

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

void checkPackedScent(const antcolonysim::Tiles &tiles, const antcolonysim::Palette &palette) {
    using antcolonysim::SurfaceScentField;
    using antcolonysim::Tiles;
    using antcolonysim::TileSprite;
    using enum TileSprite::Bank;
    using enum TileSprite::Inversion;
    const auto atlas = tiles.buildHeatIndices();
    const std::array<std::optional<TileSprite>, 4> sprites{{
        std::nullopt, TileSprite{0x12, Surface, None}, TileSprite{0x12, Surface, SecondPlane},
        TileSprite{0x70, Nest, AllPlanes},
    }};
    std::array<std::uint32_t, Tiles::pixelCount> expected{}, packed{};
    for (const auto sprite : sprites) {
        for (int underlays = 0; underlays <= 2; ++underlays) {
            const auto corpse = underlays > 0 ? std::optional{TileSprite{4, Corpse, None}} : std::nullopt;
            const auto egg = underlays > 1 ? std::optional{TileSprite{2, Surface, AllPlanes}} : std::nullopt;
            for (SurfaceScentField::Concentration scent = 0; scent <= SurfaceScentField::maximum; ++scent) {
                const auto band = scent < 34 ? 0 : scent / 32;
                const auto ground = static_cast<std::uint8_t>(band == 0 ? 0 : 240 + band);
                tiles.compose(expected, ground, sprite, egg, corpse);
                tiles.packScent(packed, scent, sprite, egg, corpse);
                for (std::size_t pixel = 0; pixel < packed.size(); ++pixel) {
                    const auto value = packed[pixel];
                    const bool covers = value & (1u << 17);
                    const auto color = covers ? (value >> 18) & 15u : atlas[band * Tiles::pixelCount + pixel];
                    const auto invert = (value >> 22) & 15u;
                    if (!(value & Tiles::scentPixelFlag) || (value & 511u) != scent ||
                        ((value >> 9) & 255u) != pixel || palette[color ^ invert] != expected[pixel])
                        throw std::runtime_error("Packed native scent or the heat tile's sprite masks differ");
                }
            }
        }
    }
}

void checkCorpsePixels(const antcolonysim::Tiles &tiles, const antcolonysim::Palette &palette) {
    using antcolonysim::TileSprite;
    using enum TileSprite::Bank;
    using enum TileSprite::Inversion;
    constexpr std::uint8_t foodGround = 0x48;
    std::array<std::uint32_t, 256> expected{}, food{}, corpse{}, ant{}, both{};
    tiles.draw(food, foodGround);
    const TileSprite worker{0x12, Surface, None};
    tiles.compose(ant, foodGround, worker);
    for (unsigned pose = 0; pose < 12; ++pose) {
        const TileSprite remains{static_cast<std::uint8_t>(pose), Corpse, None};
        tiles.draw(expected, static_cast<std::uint8_t>(0x98 + (pose < 8 ? pose : pose - 4)));
        tiles.compose(corpse, foodGround, {}, remains);
        tiles.compose(both, foodGround, worker, remains);
        bool showsCorpse = false, showsAnt = false;
        for (std::size_t pixel = 0; pixel < corpse.size(); ++pixel) {
            const auto source = expected[pixel];
            const auto color = source == palette[15] ? palette[15] : source == palette[3]
                ? palette[pose < 8 ? 3 : 1] : food[pixel];
            if (corpse[pixel] != color)
                throw std::runtime_error("A corpse imported DOS ground pixels or lost its body color");
            showsCorpse |= both[pixel] == corpse[pixel] && corpse[pixel] != food[pixel];
            showsAnt |= both[pixel] == ant[pixel] && ant[pixel] != food[pixel];
        }
        if (!showsCorpse || !showsAnt)
            throw std::runtime_error("The foreground ant cannot share its tile with a visible corpse");
    }
}

void checkEggPixels(const antcolonysim::Resources &resources, const antcolonysim::Tiles &tiles) {
    using namespace antcolonysim;
    using namespace tileArchive;
    using enum TileSprite::Bank;
    using enum TileSprite::Inversion;
    const TileSprite remains{0, Corpse, None};
    for (const auto bank : {Surface, Nest}) {
        const auto art = resources.record(ResourceKind::TileSet, bank == Surface ? surfaceLife : nestLife);
        const std::uint8_t foodTile = bank == Surface ? 0x48 : 0xa1;
        const TileSprite egg{2, bank, AllPlanes};
        const TileSprite worker{0x12, bank, SecondPlane};
        std::array<std::uint32_t, Tiles::pixelCount> food{}, corpse{}, brood{}, ant{}, layers{};
        tiles.draw(food, foodTile);
        tiles.compose(corpse, foodTile, remains);
        tiles.compose(brood, foodTile, egg);
        tiles.compose(ant, foodTile, worker);
        tiles.compose(layers, foodTile, worker, egg, remains);

        const auto covers = [&](TileSprite sprite, std::size_t pixel) {
            const auto row = sprite.index * lifeBytes + pixel / side * lifeRowBytes;
            return (art->at(row + pixel % side / 8) & (0x80u >> (pixel % 8))) != 0;
        };
        bool showsFood = false, showsCorpse = false, showsEgg = false, showsAnt = false;
        for (std::size_t pixel = 0; pixel < layers.size(); ++pixel) {
            const bool onAnt = covers(worker, pixel);
            const bool onEgg = covers(egg, pixel);
            const auto belowAnt = onEgg ? brood[pixel] : corpse[pixel];
            if (layers[pixel] != (onAnt ? ant[pixel] : belowAnt))
                throw std::runtime_error("An overlapping egg, adult or corpse painted outside its archive mask");
            showsFood |= !onAnt && !onEgg && corpse[pixel] == food[pixel] && food[pixel] != food.front();
            showsCorpse |= !onAnt && !onEgg && corpse[pixel] != food[pixel];
            showsEgg |= !onAnt && onEgg && layers[pixel] != corpse[pixel];
            showsAnt |= onAnt && onEgg && layers[pixel] != belowAnt;
        }
        if (!showsFood || !showsCorpse || !showsEgg || !showsAnt)
            throw std::runtime_error("The shared food tile did not show all four layers");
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
    checkPackedScent(yard, resources.palette());
    checkPackedScent(house, resources.palette());
    checkCorpsePixels(yard, resources.palette());
    checkCorpsePixels(house, resources.palette());
    checkEggPixels(resources, yard);
    checkEggPixels(resources, house);
    std::cout << "Verified yard and nest ground, 3 sprite mask modes, and shared egg, ant, corpse and food tiles.\n";
}

