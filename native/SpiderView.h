#pragma once

#include "../foundation/Resources.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace antcolonysim {

struct SpiderPoint {
    int x{};
    int y{};

    bool operator==(const SpiderPoint &) const = default;
};

struct SpiderLeg {
    SpiderPoint attachment;
    SpiderPoint joint;
    SpiderPoint foot;
};

using SpiderLegs = std::array<SpiderLeg, 8>;

struct SpiderViewport {
    int left{};
    int top{};
    int width{};
    int height{};
    SpiderPoint cameraTile;
    int tileSize = 16;
};

// The rest pose points north and lists four legs on each side.
// Heading runs clockwise from north. Phase repeats every eight steps.
[[nodiscard]] SpiderLegs articulateSpider(const SpiderLegs &rest, unsigned heading, unsigned phase,
                                          int stride = 4);

// World position is the body anchor in world pixels. Pose and body offset are relative to that
// anchor. Draw the articulated legs beneath the caller's masked, indexed body.
void drawSpider(std::span<std::uint32_t> frame, int frameWidth, int frameHeight,
                const SpiderViewport &viewport, SpiderPoint worldPixel, const IndexedPicture &body,
                SpiderPoint bodyOffset, const SpiderLegs &legs, const Palette &palette,
                std::uint32_t legColor, std::optional<std::uint8_t> transparentIndex = {});

} // namespace antcolonysim
