#include "../native/SpiderView.h"

#include <limits>
#include <stdexcept>
#include <vector>

namespace {

using namespace antcolonysim;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

} // namespace

void checkSpiderView() {
    constexpr int width = 30;
    constexpr int height = 20;
    constexpr std::uint32_t background = 0x00333333;
    constexpr std::uint32_t bodyColor = 0x006635df;
    constexpr std::uint32_t lineColor = 0x00010101;
    Palette palette{};
    palette[2] = bodyColor;
    const IndexedPicture body{3, 3, {2, 2, 2, 2, 2, 2, 2, 2, 2}, {1, 0, 1, 1, 1, 1, 1, 1, 1}};
    const SpiderViewport viewport{5, 4, 20, 12, {2, 3}};
    constexpr SpiderPoint center{42, 55};
    const SpiderLeg leg{{-1, 0}, {-3, 0}, {-16, 0}};
    SpiderLegs rig{};
    rig.fill(leg);

    const auto standing = articulateSpider(rig, 0, 0);
    const auto walking = articulateSpider(rig, 0, 2);
    const auto east = articulateSpider(rig, 2, 0);
    for (std::size_t i = 0; i < rig.size(); ++i) {
        require(standing[i].attachment == rig[i].attachment &&
                    walking[i].attachment == rig[i].attachment,
                "Gait moved a leg attachment off the body");
        require(east[i].attachment == SpiderPoint{0, -1}, "Pose did not rotate with heading");
    }
    require(walking[0].foot == SpiderPoint{-16, 4} && walking[1].foot == SpiderPoint{-16, -4} &&
                walking[0].joint == SpiderPoint{-3, 2},
            "Gait did not move opposite articulated leg groups");
    require(articulateSpider(rig, 0, 8)[0].foot == standing[0].foot, "The gait did not repeat");

    std::vector<std::uint32_t> frame(width * height, background);
    drawSpider(frame, width, height, viewport, center, body, {-1, -1}, standing, palette,
               lineColor);
    const auto pixel = [&](std::size_t x, std::size_t y) { return frame[y * width + x]; };
    require(pixel(14, 10) == bodyColor && pixel(15, 10) == background && pixel(15, 11) == bodyColor,
            "Body mask or camera-relative anchor differs");
    require(pixel(5, 11) == lineColor && pixel(12, 11) == lineColor && pixel(4, 11) == background,
            "The leg did not remain connected after clipping");
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            if (x < 5 || x >= 25 || y < 4 || y >= 16) {
                require(pixel(x, y) == background, "A leg or body pixel escaped the viewport");
            }
        }
    }

    const auto standingFrame = frame;
    frame.assign(frame.size(), background);
    drawSpider(frame, width, height, viewport, center, body, {-1, -1}, walking, palette, lineColor);
    require(frame != standingFrame && pixel(14, 10) == bodyColor,
            "Gait failed to visibly change around a steady body");
    const auto walkingFrame = frame;
    drawSpider(frame, width, height, viewport, {(std::numeric_limits<int>::max)(), 0}, body, {},
               walking, palette, lineColor);
    require(frame == walkingFrame, "Offscreen spider changed the framebuffer");

    auto keyBody = body;
    keyBody.opaque.clear();
    keyBody.pixels[1] = 0;
    frame.assign(frame.size(), background);
    drawSpider(frame, width, height, viewport, center, keyBody, {-1, -1}, standing, palette,
               lineColor, std::uint8_t{0});
    require(pixel(15, 10) == background && pixel(14, 10) == bodyColor,
            "Transparent index was drawn");
}
