#pragma once

#include "../foundation/Resources.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace antcolonysim {

struct TileSprite {
    enum class Bank { Surface, Nest };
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

    explicit Tiles(const Resources& resources, Terrain terrain = Terrain::Yard);

    void draw(std::span<std::uint32_t, pixelCount> destination, std::uint8_t groundTile) const;
    void compose(std::span<std::uint32_t, pixelCount> destination, std::uint8_t groundTile,
                 std::optional<TileSprite> sprite) const;

private:
    Palette palette_;
    std::vector<std::uint8_t> terrain_;
    std::vector<std::uint8_t> surfaceLife_;
    std::vector<std::uint8_t> nestLife_;
};

} // namespace antcolonysim
