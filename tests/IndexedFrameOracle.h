#pragma once

#include "GameDesktop.h"

#include <algorithm>
#include <cstdlib>
#include <span>
#include <stdexcept>

namespace antcolonysim::test {

inline std::uint32_t worldColor(const IndexedCompositeFrame &frame, std::uint32_t value) {
    if ((value & worldScentTag) == 0)
        return value;
    const unsigned scent = value & 511;
    const unsigned band = scent < 34 ? 0 : scent / 32;
    const unsigned local = (value >> 9) & 255;
    const unsigned ground = frame.display->heatTiles[band * 256 + local];
    const unsigned sprite = (value >> 18) & 15;
    const unsigned invert = (value >> 22) & 15;
    return frame.palette[((value & (1u << 17)) ? sprite : ground) ^ invert];
}

inline void composeFrame(const IndexedCompositeFrame &frame, std::span<std::uint32_t> output) {
    if (!frame.valid() || output.size() != frame.ui.size())
        throw std::invalid_argument("Invalid indexed frame to compare");
    const int width = frame.frameWidth, height = frame.frameHeight;
    const auto tokenAt = [&](std::size_t pixel) -> unsigned {
        return frame.displayUi.empty() ? frame.ui[pixel] : frame.displayUi[pixel];
    };
    const auto at = [width](int x, int y) { return static_cast<std::size_t>(y) * width + x; };
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto pixel = at(x, y);
            const auto token = tokenAt(pixel);
            if (token < 256) {
                const int worldX = x - frame.clippedWorldLeft(), worldY = y - frame.clippedWorldTop();
                output[pixel] = token == frame.worldIndex && worldX >= 0 && worldX < width &&
                                    worldY >= 0 && worldY < height
                                    ? worldColor(frame, frame.world[at(worldX, worldY)])
                                    : frame.palette[token];
            } else if ((token & overviewScentTag) != 0) {
                const auto scent = token & 511;
                output[pixel] = frame.palette[scent >= 258 ? 8 : scent >= 2 ? 2 : 15];
            } else if (token >= meterTag && token < meterTag + IndexedDisplayData::meterCount) {
                const auto &meter = frame.display->meters[token - meterTag];
                const int distance = (meter.style & 0x10000u) ? meter.origin - y : x - meter.origin;
                const auto filled = std::min(meter.level, 25'600u) * meter.length / 25'600u;
                const auto shift = distance >= 0 && static_cast<unsigned>(distance) < filled ? 0 : 8;
                output[pixel] = frame.palette[(meter.style >> shift) & 255];
            } else {
                output[pixel] = frame.palette[frame.display->history.paper];
            }
        }
    }
    if (!frame.display || frame.displayUi.empty())
        return;
    const auto &plot = frame.display->history;
    const auto draw = [&](int x, int y, int endX, int endY, std::uint32_t color) {
        const int dx = endX - x, dy = -std::abs(endY - y), sy = y < endY ? 1 : -1;
        int error = dx + dy;
        for (;;) {
            if (x >= 0 && y >= 0 && x < width && y < height && tokenAt(at(x, y)) == historyTag)
                output[at(x, y)] = color;
            if (x == endX && y == endY)
                break;
            const auto twice = 2 * error;
            if (twice >= dy) {
                error += dy;
                ++x;
            }
            if (twice <= dx) {
                error += dx;
                y += sy;
            }
        }
    };
    for (unsigned series = 0; series < plot.seriesCount; ++series) {
        const auto project = [&](unsigned n) {
            return plot.baseline - static_cast<int>(plot.values[series][n] * plot.height / plot.upperBound);
        };
        for (unsigned i = 1; i < plot.samples; ++i) {
            constexpr auto denominator = DisplayHistory::sampleLimit - 1;
            const auto x = plot.left + static_cast<int>((i - 1) * plot.width / denominator);
            const auto end = plot.left + static_cast<int>(i * plot.width / denominator);
            draw(x, project(i - 1), end, project(i), frame.palette[plot.colors[series]]);
        }
    }
}

inline void renderDesktop(GameDesktop &desktop, const QuickGame &game, std::span<std::uint32_t> output) {
    composeFrame(desktop.layers(game), output);
}

} // namespace antcolonysim::test
