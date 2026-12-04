#pragma once

#include "../foundation/Resources.h"
#include "../foundation/SurfaceScentField.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace antcolonysim {

struct TileSprite {
    enum class Bank { Surface, Nest, Corpse };
    enum class Inversion { None, SecondPlane, AllPlanes };

    std::uint8_t index;
    Bank bank;
    Inversion inversion;
};

class Tiles {
public:
    enum class Terrain { Yard, House };
    static constexpr int side = 16;
    static constexpr std::size_t pixelCount = side * side;
    static constexpr std::size_t heatIndexCount = 16 * pixelCount;
    static constexpr std::uint32_t scentPixelFlag = 0x80000000u;
    using HeatIndices = std::array<std::uint8_t, heatIndexCount>;

    explicit Tiles(const Resources& resources, Terrain terrain = Terrain::Yard);

    void draw(std::span<std::uint32_t, pixelCount> destination, std::uint8_t groundTile) const;
    void compose(std::span<std::uint32_t, pixelCount> destination, std::uint8_t groundTile,
                 std::optional<TileSprite> front, std::optional<TileSprite> middle = {},
                 std::optional<TileSprite> back = {}) const;
    [[nodiscard]] HeatIndices buildHeatIndices() const;
    void packScent(std::span<std::uint32_t, pixelCount> destination,
                   SurfaceScentField::Concentration concentration,
                   std::optional<TileSprite> front, std::optional<TileSprite> middle = {},
                   std::optional<TileSprite> back = {}) const;

private:
    Palette palette_;
    std::vector<std::uint8_t> terrain_;
    std::vector<std::uint8_t> surfaceLife_;
    std::vector<std::uint8_t> nestLife_;
    std::vector<std::uint8_t> corpseLife_;
};

} // namespace antcolonysim
