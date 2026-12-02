#include "../native/Display.h"

#include <stdexcept>

namespace {

using antcolonysim::fitIntegerFrame;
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
}
