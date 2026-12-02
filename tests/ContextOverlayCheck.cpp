#include "../native/ContextOverlay.h"

#include <stdexcept>

namespace {

using namespace antcolonysim;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

void checkOwnerComposite() {
    constexpr WindowId owner = 1;
    WindowStack stack({0, 0, 80, 60}, 8, 6, 12);
    require(stack.add({owner, {10, 12, 38, 40}, "Owner"}),
            "Could not create overlay's owning window");
    ContextOverlay overlay;
    overlay.show({owner, 12, 34});
    const IndexedPicture bitmap{3, 3, {1, 2, 3, 4, 5, 6, 7, 8, 9}, {1, 0, 1, 1, 1, 0, 1, 1, 1}};

    const auto verify = [&] {
        const auto chrome = stack.chrome(owner);
        require(chrome.has_value(), "Overlay owner lost its chrome");
        const auto r = chrome->client;
        const ui::Rect clip{{r.left, r.top, r.right, r.bottom}};
        const int x = r.right - 2, y = r.bottom - 2;
        const ui::Rect anchor{{x, y, x + bitmap.width, y + bitmap.height}};
        ui::Canvas canvas(10);
        canvas.fill(clip, 14);
        const auto baseline = canvas.data();
        overlay.draw(canvas, owner + 1, bitmap, anchor, clip);
        require(canvas.data() == baseline, "Overlay painted over another window");
        overlay.draw(canvas, owner, bitmap, anchor, clip);
        auto expected = baseline;
        expected[ui::pixelOffset(x, y)] = 1;
        expected[ui::pixelOffset(x, y + 1)] = 4;
        expected[ui::pixelOffset(x + 1, y + 1)] = 5;
        require(canvas.data() == expected, "Overlay changed a transparent or clipped pixel");
        return r;
    };

    const auto initial = verify();
    const auto title = stack.chrome(owner)->title;
    const int x = (title.left + title.right) / 2, y = (title.top + title.bottom) / 2;
    require(stack.pointerDown(x, y).part == WindowPart::TitleBar &&
                stack.pointerMove(x + 11, y + 6),
            "Fixture could not drag the owner window");
    static_cast<void>(stack.pointerUp(x + 11, y + 6));
    const auto moved = verify();
    require(moved.left == initial.left + 11 && moved.top == initial.top + 6,
            "Overlay owner did not move to the expected position");
    require(stack.toggleMaximize(owner) && verify() != moved, "Overlay owner could not maximize");
    require(stack.toggleMaximize(owner) && verify() == moved,
            "Restored owner did not restore overlay position");
}

void checkDismissal() {
    ContextOverlay overlay;
    overlay.show({1, 8, 12});
    require(overlay.blocksPointerMotion() && !overlay.pointerUp() && overlay.target().has_value(),
            "Releasing the opening click dismissed the overlay");
    require(overlay.pointerDown() && !overlay.target() && overlay.blocksPointerMotion() &&
                overlay.pointerDown(),
            "The dismissing press was not consumed for its full duration");
    require(overlay.pointerUp() && !overlay.blocksPointerMotion() && !overlay.pointerUp() &&
                !overlay.pointerDown(),
            "The dismissing release either leaked or blocked the next input");

    overlay.show({2, 1, 19});
    require(overlay.dismiss() && !overlay.dismiss() && !overlay.blocksPointerMotion(),
            "Key dismissal did not clear overlay state");
    overlay.show({2, 1, 19});
    require(overlay.pointerDown(), "Could not enter dismissing press state");
    overlay.cancelPointer();
    require(!overlay.pointerUp() && !overlay.blocksPointerMotion(),
            "Capture loss left a stale press");
}

} // namespace

void checkContextOverlay() {
    checkOwnerComposite();
    checkDismissal();
}
