#include "../native/EventAnimation.h"

#include <array>
#include <stdexcept>

namespace {

using namespace antcolonysim;
using namespace std::chrono_literals;

void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

} // namespace

void checkEventAnimation() {
    constexpr std::uint32_t background = 0x193448;
    Palette palette{};
    palette[1] = 0xe96634;
    palette[2] = 0xf1ce44;
    palette[3] = 0x38b687;
    EventAnimation animation(palette, {
                                          {{2, 2, {1, 1, 1, 1}, {1, 0, 0, 1}}, 25ms},
                                          {{2, 2, {2, 2, 2, 2}, {0, 1, 1, 0}}, 50ms},
                                          {{2, 2, {3, 3, 3, 3}, {}}, 75ms},
                                      });

    const auto draw = [&]() {
        std::array<std::uint32_t, 16> image{};
        image.fill(background);
        animation.render(image, 4, 4);
        return image;
    };
    const auto before = draw();
    require(!animation.active() && before[5] == background, "Animation began without a start");
    animation.start();
    const auto first = draw();
    require(animation.active() && first[5] == palette[1] && first[6] == background &&
                first[9] == background && first[10] == palette[1] && first[0] == background,
            "Animation first frame lost its center or mask");
    animation.advance(24ms);
    animation.advance(-10ms);
    require(draw() == first, "Animation advanced before the end of the first frame");
    animation.advance(1ms);
    const auto second = draw();
    require(second[5] == background && second[6] == palette[2] && second[9] == palette[2] &&
                second[10] == background,
            "Animation second frame did not replace the first mask and colors");
    animation.advance(60ms);
    const auto third = draw();
    require(third[5] == palette[3] && third[6] == palette[3] && third[9] == palette[3] &&
                third[10] == palette[3],
            "Animation third frame failed to cover its full rectangle");
    animation.advance(64ms);
    require(draw() == third, "Animation lost elapsed time when crossing a frame boundary");
    animation.advance(1ms);
    require(!animation.active() && draw() == before, "Animation did not end on time");

    animation.start();
    animation.advance(75ms);
    require(draw() == third, "Animation did not cross several boundaries in one advance");
    animation.dismiss();
    animation.advance(500ms);
    require(!animation.active() && draw() == before, "Dismissed animation still painted");
    animation.start();
    require(draw() == first, "Animation did not restart on the first frame");

    animation.start(EventAnimation::Playback::Loop);
    animation.advance(75ms);
    animation.advance(150ms * 100'000 + 110ms);
    require(animation.active() && draw() == second, "Loop discarded elapsed time after wrap");
    animation.advance(39ms);
    require(draw() == second, "Loop lost the new frame's remaining time");
    animation.advance(1ms);
    require(draw() == third, "Loop missed the next frame boundary after wrapping");
    animation.dismiss();
    require(!animation.active() && draw() == before, "Dismissed loop still painted");
    animation.start();
    animation.advance(150ms);
    require(!animation.active(), "A new one-shot run inherited the previous loop mode");

    const auto longest = std::chrono::milliseconds::max();
    EventAnimation longLoop(palette, {{{1, 1, {1}, {}}, longest}, {{1, 1, {2}, {}}, 25ms}});
    longLoop.start(EventAnimation::Playback::Loop);
    longLoop.advance(longest);
    require(longLoop.picture() && longLoop.picture()->pixels[0] == 2,
            "A long loop did not reach its second frame");
    longLoop.advance(26ms);
    require(longLoop.picture() && longLoop.picture()->pixels[0] == 1,
            "A loop with a period beyond the clock range failed to wrap");

    EventAnimation clipped(palette,
                           {{{4, 4, {1, 1, 1, 1, 1, 2, 3, 1, 1, 3, 2, 1, 1, 1, 1, 1}, {}}, 1ms}});
    clipped.start();
    std::array<std::uint32_t, 5> smaller{};
    smaller.back() = background;
    clipped.render(smaller, 2, 2);
    require(smaller == std::array{palette[2], palette[3], palette[3], palette[2], background},
            "Animation clipping sampled the wrong area or wrote beyond the viewport");

    bool rejectedBuffer = false;
    try {
        clipped.render(smaller, 3, 2);
    } catch (const std::invalid_argument &) {
        rejectedBuffer = true;
    }
    require(rejectedBuffer, "Animation accepted an undersized framebuffer");

    const auto rejectsFrame = [&](EventAnimationFrame frame) {
        try {
            const EventAnimation malformed(palette, {frame});
        } catch (const std::invalid_argument &) {
            return true;
        }
        return false;
    };
    require(rejectsFrame({{2, 1, {1}, {}}, 1ms}) && rejectsFrame({{2, 1, {1, 1}, {1}}, 1ms}) &&
                rejectsFrame({{1, 1, {1}, {}}, 0ms}),
            "Animation accepted malformed frame data");
}
