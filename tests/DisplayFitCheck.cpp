#include "../native/Display.h"

#include <array>
#include <stdexcept>

namespace {

using antcolonysim::fitIntegerFrame;
using antcolonysim::fitDisplayFrame;
using antcolonysim::FramePlacement;

constexpr bool matches(FramePlacement actual, int left, int top, int width, int height) {
    return actual.left == left && actual.top == top && actual.width == width &&
           actual.height == height;
}

static_assert(antcolonysim::pixelScale(96) == 1 && antcolonysim::pixelScale(144) == 2 &&
              antcolonysim::pixelScale(193) == 3);
static_assert(matches(fitIntegerFrame(640, 480, 640, 480), 0, 0, 640, 480));
static_assert(matches(fitIntegerFrame(1920, 1040, 640, 480), 320, 40, 1280, 960));
static_assert(matches(fitIntegerFrame(3840, 2080, 640, 480), 640, 80, 2560, 1920));
static_assert(matches(fitIntegerFrame(1280, 959, 640, 480), 320, 239, 640, 480));
static_assert(matches(fitIntegerFrame(1600, 1000, 640, 480), 160, 20, 1280, 960));
static_assert(matches(fitIntegerFrame(320, 240, 640, 480), -160, -120, 640, 480));
static_assert(matches(fitIntegerFrame(0, 480, 640, 480), 0, 0, 0, 0));
static_assert(matches(fitIntegerFrame(640, 480, 0, 480), 0, 0, 0, 0));

static_assert(antcolonysim::displayDpiPercent(120) == 125);
static_assert(antcolonysim::displayDpiPercent(144) == 150);
static_assert(antcolonysim::scaledDisplayLength(640, 125) == 800);
constexpr auto widescreen = fitDisplayFrame(1600, 900, 125, 320, 240, true);
static_assert(widescreen.width == 1280 && widescreen.height == 720 &&
              matches(widescreen.target, 0, 0, 1600, 900));
constexpr auto tall = fitDisplayFrame(480, 720, 150, 320, 240, true);
static_assert(tall.width == 320 && tall.height == 480 && matches(tall.target, 0, 0, 480, 720));
constexpr auto smallOpening = fitDisplayFrame(300, 500, 150, 640, 480, false);
static_assert(smallOpening.width == 640 && smallOpening.height == 480 &&
              matches(smallOpening.target, 0, 137, 300, 225));
constexpr auto narrow = fitDisplayFrame(300, 800, 150, 320, 240, true);
static_assert(narrow.width == 320 && narrow.height == 853 && matches(narrow.target, 0, 0, 300, 799));
constexpr auto fourK = fitDisplayFrame(3840, 2160, 75, 320, 240, true);
static_assert(fourK.width == 4096 && fourK.height == 2304 && matches(fourK.target, 0, 0, 3840, 2160));
constexpr auto ultrawide = fitDisplayFrame(5120, 1440, 100, 320, 240, true);
static_assert(ultrawide.width == 4096 && ultrawide.height == 1152 &&
              matches(ultrawide.target, 0, 0, 5120, 1440));
constexpr auto largePortrait = fitDisplayFrame(2160, 3840, 75, 320, 240, true);
static_assert(largePortrait.width == 2304 && largePortrait.height == 4096 &&
              matches(largePortrait.target, 0, 0, 2160, 3840));

} // namespace

void checkDisplayFit() {
    constexpr auto fitted = fitIntegerFrame(1920, 1040, 640, 480);
    int x = fitted.left - 1;
    int y = fitted.top;
    if (fitted.logicalPoint(x, y, 640, 480)) {
        throw std::runtime_error("Black margin was treated as a source pixel");
    }
    x = fitted.left + 2 * 639 + 1;
    y = fitted.top + 2 * 479 + 1;
    if (!fitted.logicalPoint(x, y, 640, 480) || x != 639 || y != 479) {
        throw std::runtime_error("Integer scale did not preserve edge pixel input");
    }

    constexpr auto cropped = fitIntegerFrame(320, 240, 640, 480);
    x = 0;
    y = 0;
    if (!cropped.logicalPoint(x, y, 640, 480) || x != 160 || y != 120) {
        throw std::runtime_error("Cropped presentation did not preserve the source grid");
    }

    x = 1599;
    y = 899;
    if (!widescreen.logicalPoint(x, y) || x != 1279 || y != 719)
        throw std::runtime_error("Fractional scale missed the far edge of the live desktop");
    x = 299;
    y = 799;
    if (narrow.logicalPoint(x, y))
        throw std::runtime_error("The remainder gutter in a narrow window accepted a click");

    const std::array<std::uint32_t, 4> source{0, 1, 2, 3};
    const std::array<std::uint32_t, 5> expected{0, 1, 2, 2, 3};
    antcolonysim::NearestDisplayBuffer nearest;
    const auto raster = nearest.raster(source, {4, 1, {0, 0, 5, 1}});
    if (raster.width != 5 || raster.height != 1 || !std::ranges::equal(raster.pixels, expected))
        throw std::runtime_error("Fractional software scaling disagreed with input on a texel tie");
}
