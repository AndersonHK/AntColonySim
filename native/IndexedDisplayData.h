#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace antcolonysim {

// Values above the byte palette are owned by the visible UI painter at each pixel.
inline constexpr std::uint16_t overviewScentTag = 0x0200;
inline constexpr std::uint16_t meterTag = 0x0400;
inline constexpr std::uint16_t historyTag = 0x0800;
inline constexpr std::uint32_t worldScentTag = 0x80000000;

// These records match IndexedPixels.glsl. Positions are uncut logical coordinates.
struct DisplayMeter {
    std::uint32_t level{};
    std::int32_t origin{};
    std::uint32_t length{}, style{}; // foreground byte, background byte, vertical flag
};

struct DisplayHistory {
    static constexpr std::size_t sampleLimit = 120;
    static constexpr std::size_t seriesLimit = 4;
    std::int32_t left{}, baseline{};
    std::uint32_t width{}, height{}, samples{}, upperBound{1}, seriesCount{}, paper{};
    std::array<std::uint32_t, seriesLimit> colors{};
    std::array<std::array<std::uint32_t, sampleLimit>, seriesLimit> values{};
};

struct IndexedDisplayData {
    static constexpr std::size_t meterCount = 5;
    static constexpr std::size_t heatTileBytes = 16 * 16 * 16;
    std::array<DisplayMeter, meterCount> meters{};
    DisplayHistory history{};
    std::array<std::uint8_t, heatTileBytes> heatTiles{};
};

static_assert(sizeof(DisplayMeter) == 4 * sizeof(std::uint32_t));
static_assert(sizeof(DisplayHistory) == (8 + 4 + 4 * 120) * sizeof(std::uint32_t));
static_assert(offsetof(IndexedDisplayData, history) == 20 * sizeof(std::uint32_t));
static_assert(offsetof(IndexedDisplayData, heatTiles) == 512 * sizeof(std::uint32_t));
static_assert(sizeof(IndexedDisplayData) == 512 * sizeof(std::uint32_t) + IndexedDisplayData::heatTileBytes);

} // namespace antcolonysim
