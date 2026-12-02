#include "SpiderView.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace antcolonysim {
namespace {

struct WidePoint {
    std::int64_t x;
    std::int64_t y;
};

struct Clip {
    int left;
    int top;
    int right;
    int bottom;
};

WidePoint translated(WidePoint origin, SpiderPoint offset) noexcept {
    return {origin.x + offset.x, origin.y + offset.y};
}

void segment(std::span<std::uint32_t> frame, std::size_t stride, const Clip &clip, WidePoint from,
             WidePoint to, std::uint32_t color) {
    double enter = 0;
    double exit = 1;
    const auto limit = [&](std::int64_t start, std::int64_t delta, int minimum, int maximum) {
        if (delta == 0)
            return start >= minimum && start <= maximum;
        const auto a = static_cast<double>(minimum - start) / static_cast<double>(delta);
        const auto b = static_cast<double>(maximum - start) / static_cast<double>(delta);
        enter = std::max(enter, std::min(a, b));
        exit = std::min(exit, std::max(a, b));
        return enter <= exit;
    };
    const auto dx = to.x - from.x;
    const auto dy = to.y - from.y;
    if (!limit(from.x, dx, clip.left, clip.right - 1) ||
        !limit(from.y, dy, clip.top, clip.bottom - 1))
        return;
    const auto coordinate = [](std::int64_t start, std::int64_t delta, double t, int low,
                               int high) {
        const auto clipped =
            std::llround(static_cast<double>(start) + t * static_cast<double>(delta));
        return std::clamp<std::int64_t>(clipped, low, high);
    };
    auto x = coordinate(from.x, dx, enter, clip.left, clip.right - 1);
    auto y = coordinate(from.y, dy, enter, clip.top, clip.bottom - 1);
    const auto endX = coordinate(from.x, dx, exit, clip.left, clip.right - 1);
    const auto endY = coordinate(from.y, dy, exit, clip.top, clip.bottom - 1);
    const auto width = std::abs(endX - x);
    const auto height = -std::abs(endY - y);
    const int stepX = x < endX ? 1 : -1;
    const int stepY = y < endY ? 1 : -1;
    auto error = width + height;
    for (;;) {
        frame[static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x)] = color;
        if (x == endX && y == endY)
            break;
        const auto doubled = 2 * error;
        if (doubled >= height) {
            error += height;
            x += stepX;
        }
        if (doubled <= width) {
            error += width;
            y += stepY;
        }
    }
}

} // namespace

SpiderLegs articulateSpider(const SpiderLegs &rest, unsigned heading, unsigned phase, int stride) {
    if (stride < 0)
        throw std::invalid_argument("The spider stride must be nonnegative.");
    constexpr double diagonal = 0.70710678118654752440;
    constexpr std::array cosine{1.0, diagonal, 0.0, -diagonal, -1.0, -diagonal, 0.0, diagonal};
    constexpr std::array sine{0.0, diagonal, 1.0, diagonal, 0.0, -diagonal, -1.0, -diagonal};
    constexpr std::array gait{0, 1, 2, 1, 0, -1, -2, -1};
    const double c = cosine[heading % cosine.size()];
    const double s = sine[heading % sine.size()];
    const auto movement = static_cast<std::int64_t>(stride) * gait[phase % gait.size()] / 2;
    const auto signedCoordinate = [](double value) {
        return static_cast<int>(std::clamp<std::int64_t>(std::llround(value),
                                                         (std::numeric_limits<int>::min)(),
                                                         (std::numeric_limits<int>::max)()));
    };
    const auto rotated = [&](SpiderPoint point, std::int64_t step) {
        const auto x = static_cast<double>(point.x);
        const auto y = static_cast<double>(point.y + step);
        return SpiderPoint{signedCoordinate(c * x - s * y), signedCoordinate(s * x + c * y)};
    };

    SpiderLegs result{};
    for (std::size_t i = 0; i < rest.size(); ++i) {
        const bool alternate = (i % 2 != 0) != (i >= rest.size() / 2);
        const auto step = alternate ? -movement : movement;
        result[i] = {rotated(rest[i].attachment, 0), rotated(rest[i].joint, step / 2),
                     rotated(rest[i].foot, step)};
    }
    return result;
}

void drawSpider(std::span<std::uint32_t> frame, int frameWidth, int frameHeight,
                const SpiderViewport &viewport, SpiderPoint worldPixel, const IndexedPicture &body,
                SpiderPoint bodyOffset, const SpiderLegs &legs, const Palette &palette,
                std::uint32_t legColor, std::optional<std::uint8_t> transparentIndex) {
    if (frameWidth <= 0 || frameHeight <= 0 || viewport.tileSize <= 0 ||
        frame.size() !=
            static_cast<std::size_t>(frameWidth) * static_cast<std::size_t>(frameHeight)) {
        throw std::invalid_argument("Invalid spider frame or viewport tile size.");
    }
    if (body.width <= 0 || body.height <= 0 ||
        body.pixels.size() !=
            static_cast<std::size_t>(body.width) * static_cast<std::size_t>(body.height) ||
        (!body.opaque.empty() && body.opaque.size() != body.pixels.size())) {
        throw std::invalid_argument("Invalid spider body bitmap or mask.");
    }

    const auto left = std::max(0, viewport.left);
    const auto top = std::max(0, viewport.top);
    const auto right =
        std::min<std::int64_t>(frameWidth, std::int64_t{viewport.left} + viewport.width);
    const auto bottom =
        std::min<std::int64_t>(frameHeight, std::int64_t{viewport.top} + viewport.height);
    if (right <= left || bottom <= top)
        return;
    const Clip clip{left, top, static_cast<int>(right), static_cast<int>(bottom)};
    const WidePoint anchor{
        std::int64_t{viewport.left} + worldPixel.x -
            std::int64_t{viewport.cameraTile.x} * viewport.tileSize,
        std::int64_t{viewport.top} + worldPixel.y -
            std::int64_t{viewport.cameraTile.y} * viewport.tileSize,
    };
    const auto rowWidth = static_cast<std::size_t>(frameWidth);
    for (const auto &leg : legs) {
        const auto joint = translated(anchor, leg.joint);
        segment(frame, rowWidth, clip, translated(anchor, leg.attachment), joint, legColor);
        segment(frame, rowWidth, clip, joint, translated(anchor, leg.foot), legColor);
    }

    const auto origin = translated(anchor, bodyOffset);
    const auto sourceWidth = static_cast<std::size_t>(body.width);
    const auto lastX = std::min<std::int64_t>(clip.right, origin.x + body.width);
    const auto lastY = std::min<std::int64_t>(clip.bottom, origin.y + body.height);
    for (auto y = std::max<std::int64_t>(clip.top, origin.y); y < lastY; ++y) {
        const auto sourceRow = static_cast<std::size_t>(y - origin.y) * sourceWidth;
        const auto targetRow = static_cast<std::size_t>(y) * rowWidth;
        for (auto x = std::max<std::int64_t>(clip.left, origin.x); x < lastX; ++x) {
            const auto source = sourceRow + static_cast<std::size_t>(x - origin.x);
            const auto color = body.pixels[source];
            if ((body.opaque.empty() || body.opaque[source] != 0) &&
                (!transparentIndex || color != *transparentIndex)) {
                frame[targetRow + static_cast<std::size_t>(x)] = palette[color];
            }
        }
    }
}

} // namespace antcolonysim
