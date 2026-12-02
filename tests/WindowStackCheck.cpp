#include "WindowStack.h"

#include <limits>
#include <stdexcept>

namespace {

using namespace antcolonysim;

void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void checkOrderAndClose() {
    WindowStack stack;
    require(!stack.front() && stack.hitTest(0, 0).part == WindowPart::None,
            "Empty stack intercepts hits");
    require(stack.add({1, {100, 100, 280, 240}, "First"}), "First window failed to open");
    require(stack.add({2, {170, 130, 350, 270}, "Second"}), "Second window failed to open");
    require(!stack.add({1, {0, 0, 10, 10}, "Duplicate"}), "Duplicate window ID was accepted");
    require(!stack.add({3, {0, 0, 0, 10}, "Empty"}), "Empty window bounds were accepted");

    require(stack.front() == 2u && stack.hitTest(200, 160) == WindowHit{2, WindowPart::Client},
            "Topmost window lost overlapping client hit");
    require(stack.pointerDown(150, 160) == WindowHit{1, WindowPart::Client},
            "Exposed rear client was not hittable");
    require(stack.front() == 1u && stack.windows().back().id == 1,
            "Exposed client click did not raise its window");
    require(stack.pointerUp(150, 160) == WindowHit{1, WindowPart::Client},
            "Client release lost the captured hit");
    require(stack.hitTest(200, 160) == WindowHit{1, WindowPart::Client},
            "Raised window still loses overlap");

    const auto chrome = stack.chrome(1).value();
    require(chrome.title == WindowRect{100, 100, 280, 118} &&
                chrome.client == WindowRect{100, 118, 280, 240} &&
                chrome.close == WindowRect{262, 100, 280, 118} &&
                chrome.maximize == WindowRect{244, 100, 262, 118},
            "Title, client, or button geometry differs from hit geometry");
    require(stack.hitTest(262, 100).part == WindowPart::Close &&
                stack.hitTest(261, 100).part == WindowPart::Maximize &&
                stack.hitTest(243, 100).part == WindowPart::TitleBar &&
                stack.hitTest(262, 118).part == WindowPart::Client,
            "Chrome rectangles do not use half-open boundaries");

    require(stack.pointerDown(270, 105) == WindowHit{1, WindowPart::Close},
            "Close button did not capture");
    require(stack.pointerUp(280, 105).part == WindowPart::None && stack.window(1)->visible,
            "Releasing outside the close button dismissed the window");
    stack.pointerDown(270, 105);
    require(stack.pointerUp(270, 105) == WindowHit{1, WindowPart::Close} &&
                !stack.window(1)->visible && stack.front() == 2u,
            "Completed close click failed to hide the window");
    require(!stack.raise(1) && stack.show(1) && stack.front() == 1u &&
                stack.window(1)->bounds == WindowRect{100, 100, 280, 240},
            "Showing a hidden window did not preserve its placement and raise it");
}

void checkDraggingAndMaximize() {
    WindowStack stack;
    require(stack.add({5, {100, 100, 280, 240}, "Draggable"}), "Draggable window failed to open");
    require(stack.pointerDown(112, 105) == WindowHit{5, WindowPart::TitleBar},
            "Title bar did not start dragging");
    constexpr auto low = std::numeric_limits<int>::min();
    constexpr auto high = std::numeric_limits<int>::max();
    require(stack.pointerMove(low, low), "Captured drag did not continue outside the desktop");
    require(stack.window(5)->bounds == WindowRect{-112, 0, 68, 140},
            "Left clamp lost visible title or changed size");
    require(stack.hitTest(0, 0) == WindowHit{5, WindowPart::TitleBar},
            "Clamped title is no longer draggable");
    require(stack.pointerUp(high, high).part == WindowPart::None,
            "Title drag was misreported as a click");
    const WindowRect moved{608, 462, 788, 602};
    require(stack.window(5)->bounds == moved &&
                stack.hitTest(639, 479) == WindowHit{5, WindowPart::TitleBar},
            "Right and bottom clamp left an inaccessible title");
    require(stack.hitTest(640, 479).part == WindowPart::None && !stack.pointerMove(0, 0),
            "Outside hit or release left a captured drag");

    require(stack.toggleMaximize(5) && stack.window(5)->maximized &&
                stack.window(5)->bounds == WindowRect{0, 0, 640, 480},
            "Maximize did not fill the desktop");
    stack.pointerDown(50, 5);
    require(!stack.pointerMove(100, 200), "The maximized window moved on drag");
    stack.cancelPointer();
    require(stack.pointerDown(610, 5) == WindowHit{5, WindowPart::Maximize} &&
                stack.pointerUp(610, 5) == WindowHit{5, WindowPart::Maximize} &&
                !stack.window(5)->maximized && stack.window(5)->bounds == moved,
            "Restore button failed to recover prior bounds");
}

void checkLeftClose() {
    WindowStack stack;
    require(stack.add({5, {100, 100, 280, 240}, "Left close", true, true, true, false, true}),
            "Left-close window failed to open");
    const auto chrome = stack.chrome(5).value();
    require(chrome.close == WindowRect{100, 100, 118, 118} &&
                chrome.maximize == WindowRect{262, 100, 280, 118} &&
                stack.hitTest(118, 100) == WindowHit{5, WindowPart::TitleBar},
            "Left close displaced the right maximize or reduced the draggable title");
    require(stack.pointerDown(105, 108) == WindowHit{5, WindowPart::Close} &&
                !stack.pointerMove(123, 108) &&
                stack.pointerUp(123, 108).part == WindowPart::None && stack.window(5)->visible,
            "Releasing a left-close drag on the title dismissed or moved the window");
    require(stack.pointerDown(123, 108) == WindowHit{5, WindowPart::TitleBar} &&
                stack.pointerMove(639, 108) && stack.window(5)->bounds.left == 590 &&
                stack.hitTest(639, 108) == WindowHit{5, WindowPart::TitleBar},
            "Right clamp did not expose enough title beyond the left close");
    stack.cancelPointer();
    require(stack.pointerDown(601, 108) == WindowHit{5, WindowPart::Close},
            "Left close did not move with the title bar");
    require(stack.add({6, {140, 130, 260, 220}, "Native modal", true, true, false, true}) &&
                stack.pointerUp(601, 108).part == WindowPart::None && stack.window(5)->visible &&
                stack.chrome(6)->close == WindowRect{242, 130, 260, 148},
            "A native modal changed close sides or failed to block a pending close");
    require(stack.hide(6) && stack.toggleMaximize(5) &&
                stack.chrome(5)->maximize == WindowRect{622, 0, 640, 18} &&
                stack.pointerDown(631, 9) == WindowHit{5, WindowPart::Maximize} &&
                stack.pointerUp(631, 9) == WindowHit{5, WindowPart::Maximize} &&
                stack.window(5)->bounds.left == 590,
            "Right maximize did not restore a left-close window after dragging");
    require(stack.pointerDown(601, 108) == WindowHit{5, WindowPart::Close} &&
                stack.pointerUp(601, 108) == WindowHit{5, WindowPart::Close} &&
                !stack.window(5)->visible,
            "Left-close button did not hide its window on release");
}

void checkLower() {
    WindowStack stack;
    require(
        stack.add({1, {100, 100, 280, 240}, "Back"}) &&
            stack.add(
                {2, {170, 130, 350, 270}, "Front", true, true, true, false, true, true, {12, 10}}),
        "The lower-capable window did not open");
    const auto chrome = stack.chrome(2).value();
    require(chrome.close == WindowRect{170, 134, 182, 144} &&
                chrome.maximize == WindowRect{338, 134, 350, 144} &&
                chrome.lower == WindowRect{326, 134, 338, 144} &&
                chrome.caption == WindowRect{182, 130, 326, 148} &&
                stack.hitTest(331, 133) == WindowHit{2, WindowPart::TitleBar},
            "Custom title-control metrics split drawing and hit geometry");
    require(stack.pointerDown(331, 140) == WindowHit{2, WindowPart::Lower} &&
                !stack.pointerMove(318, 140) &&
                stack.pointerUp(318, 140).part == WindowPart::None && stack.front() == 2u,
            "Releasing outside the lower button moved or lowered a window");
    require(stack.pointerDown(331, 140) == WindowHit{2, WindowPart::Lower} &&
                stack.pointerUp(331, 140) == WindowHit{2, WindowPart::Lower} &&
                stack.window(2)->visible && stack.front() == 1u &&
                stack.hitTest(190, 190) == WindowHit{1, WindowPart::Client},
            "Lowering did not keep the panel open and expose the other window");
    require(stack.pointerDown(331, 140) == WindowHit{2, WindowPart::Lower} && stack.front() == 1u,
            "Pressing lower on an exposed rear window unexpectedly raised it");
    require(stack.setModal(2, true) && stack.front() == 2u && !stack.lower(2) &&
                stack.chrome(2)->lower == WindowRect{} &&
                stack.pointerUp(331, 140).part == WindowPart::None &&
                stack.hitTest(130, 160) == WindowHit{2, WindowPart::Blocked},
            "A lowerable window retained its lower action in a modal state");
}

void checkModalPrecedence() {
    WindowStack stack;
    require(stack.add({1, {10, 20, 130, 140}, "Background"}), "Background window failed to open");
    stack.pointerDown(15, 25);
    require(stack.add({2, {140, 30, 220, 120}, "Modal", true, true, false, true}),
            "Modal failed to open");
    require(!stack.pointerMove(100, 100), "Opening a modal did not cancel the background drag");
    require(stack.add({3, {140, 30, 220, 120}, "Under modal"}) && stack.raise(3) &&
                stack.front() == 2u,
            "Nonmodal window rose above a modal");
    require(stack.hitTest(20, 60) == WindowHit{2, WindowPart::Blocked} &&
                stack.pointerDown(20, 60) == WindowHit{2, WindowPart::Blocked} &&
                stack.pointerUp(20, 60).part == WindowPart::None,
            "Click outside a modal reached another window");
    require(!stack.toggleMaximize(2) && !stack.chrome(2)->maximize.contains(180, 35),
            "Nonmaximizable modal exposes a maximize control");

    require(stack.add({4, {250, 30, 330, 120}, "Nested", true, true, true, true}) &&
                stack.front() == 4u && stack.hitTest(160, 60) == WindowHit{4, WindowPart::Blocked},
            "Nested modal did not take precedence");
    require(stack.setModal(4, false) && stack.front() == 2u &&
                stack.hitTest(270, 60) == WindowHit{2, WindowPart::Blocked},
            "Demoting the nested modal did not restore the lower modal");
    require(stack.hide(2) && stack.front() == 4u &&
                stack.hitTest(270, 60) == WindowHit{4, WindowPart::Client},
            "Hiding the modal did not unblock the regular desktop");
    require(stack.show(2) && stack.setModal(4, true) && stack.front() == 4u,
            "Raising a new modal did not take focus");
    require(stack.hide(4) && stack.front() == 2u,
            "Previous modal did not resume beneath a hidden nested modal");
}

void checkCustomBounds() {
    constexpr WindowRect desktop{10, 25, 110, 100};
    WindowStack stack(desktop, 8, 8, 12);
    require(stack.add({0, {10, 25, 510, 525}, "Large", true, false, false}),
            "Large window failed to open");
    require(stack.window(0)->bounds == desktop &&
                stack.hitTest(10, 25) == WindowHit{0, WindowPart::TitleBar},
            "Oversized window or window ID zero did not fit the custom viewport");
    require(!stack.toggleMaximize(0) && stack.hitTest(9, 25).part == WindowPart::None,
            "Unavailable maximize or out-of-viewport hit was accepted");
    require(stack.add({2, {30, 40, 31, 41}, "Tiny"}) &&
                stack.hitTest(30, 40) == WindowHit{2, WindowPart::TitleBar},
            "A narrow window lost its entire draggable title to chrome");

    bool invalid = false;
    try {
        static_cast<void>(WindowStack({0, 0, 0, 100}));
    } catch (const std::invalid_argument &) {
        invalid = true;
    }
    require(invalid, "Invalid desktop dimensions were accepted");
}

void checkResizeGrip() {
    constexpr WindowRect desktop{10, 25, 310, 225};
    WindowStack stack(desktop);
    WindowSpec panel{1, {60, 70, 220, 165}, "Resizable"};
    panel.resizable = true;
    panel.minimumResizeSize = {94, 74};
    require(stack.add(panel) && stack.chrome(1)->resizeGrip == WindowRect{204, 149, 220, 165} &&
                stack.chrome(1)->client == WindowRect{60, 88, 220, 165},
            "The default grip did not occupy the 16-pixel client corner");
    require(stack.hitTest(203, 149) == WindowHit{1, WindowPart::Client} &&
                stack.hitTest(204, 148) == WindowHit{1, WindowPart::Client} &&
                stack.hitTest(204, 149) == WindowHit{1, WindowPart::ResizeGrip} &&
                stack.hitTest(220, 149).part == WindowPart::None,
            "Resize grip hit geometry did not match its half-open rectangle");

    constexpr auto low = std::numeric_limits<int>::min();
    constexpr auto high = std::numeric_limits<int>::max();
    require(stack.pointerDown(210, 155) == WindowHit{1, WindowPart::ResizeGrip} &&
                stack.pointerMove(low, low) &&
                stack.window(1)->bounds == WindowRect{60, 70, 154, 144},
            "Shrinking the grip changed the anchor or bypassed the size minimum");
    require(stack.pointerMove(high, high) &&
                stack.window(1)->bounds == WindowRect{60, 70, 310, 225},
            "Growing the grip crossed the usable desktop");
    constexpr WindowRect resized{60, 70, 235, 180};
    require(stack.pointerUp(225, 170).part == WindowPart::None &&
                stack.window(1)->bounds == resized && !stack.pointerMove(0, 0),
            "Releasing applied the wrong size or reported a client click");

    require(stack.toggleMaximize(1) && stack.window(1)->bounds == desktop &&
                stack.chrome(1)->resizeGrip == WindowRect{} &&
                stack.hitTest(309, 224) == WindowHit{1, WindowPart::Client} &&
                stack.toggleMaximize(1) && stack.window(1)->bounds == resized,
            "Maximize exposed a grip or lost the restored size");
    require(stack.pointerDown(92, 78) == WindowHit{1, WindowPart::TitleBar} &&
                stack.pointerMove(112, 93),
            "Resizable window no longer moved from its title bar");
    stack.cancelPointer();
    constexpr WindowRect moved{80, 85, 255, 195};
    require(stack.window(1)->bounds == moved &&
                stack.chrome(1)->resizeGrip == WindowRect{239, 179, 255, 195},
            "Title drag failed to preserve resized bounds or move the grip");

    require(stack.pointerDown(249, 190) == WindowHit{1, WindowPart::ResizeGrip} &&
                stack.pointerMove(260, 193),
            "Second resize did not capture");
    const auto beforeCancel = stack.window(1)->bounds;
    stack.cancelPointer();
    require(!stack.pointerMove(high, high) &&
                stack.pointerUp(high, high).part == WindowPart::None &&
                stack.window(1)->bounds == beforeCancel,
            "Capture loss applied more resize motion");

    WindowSpec custom{2, {130, 84, 182, 130}, "Custom grip"};
    custom.resizable = true;
    custom.resizeGripSize = {12, 8};
    require(stack.add(custom) && stack.chrome(2)->resizeGrip == WindowRect{170, 122, 182, 130} &&
                stack.pointerDown(180, 125) == WindowHit{2, WindowPart::ResizeGrip},
            "Custom grip dimensions did not control drawing and input");
    require(stack.add({3, {180, 100, 240, 160}, "Modal", true, true, false, true}) &&
                !stack.pointerMove(250, 220) && stack.window(2)->bounds == custom.bounds,
            "A modal window failed to cancel a resize behind it");
}

void checkResizeKeepsTitleVisible() {
    WindowStack stack;
    WindowSpec panel{1, {100, 100, 280, 240}, "Partially offscreen"};
    panel.resizable = true;
    require(stack.add(panel) && stack.pointerDown(112, 105).part == WindowPart::TitleBar &&
                stack.pointerMove(std::numeric_limits<int>::min(), 105),
            "Could not position a window partially beyond the left desktop boundary");
    stack.cancelPointer();
    require(stack.pointerDown(53, 225).part == WindowPart::ResizeGrip &&
                stack.pointerMove(std::numeric_limits<int>::min(), 245) &&
                stack.window(1)->bounds == WindowRect{-112, 100, 68, 260} &&
                stack.hitTest(0, 100) == WindowHit{1, WindowPart::TitleBar},
            "Resizing an offscreen panel allowed its draggable caption to disappear");
}

void checkDesktopResize() {
    WindowStack stack({0, 17, 640, 480});
    WindowSpec local{1, {20, 20, 420, 380}, "Local"};
    local.resizable = true;
    local.growWithDesktop = true;
    require(stack.add(local) && stack.add({2, {410, 230, 610, 430}, "Auxiliary"}),
            "Could not prepare responsive window stack");

    stack.resizeDesktop({0, 17, 1240, 560});
    require(stack.window(1)->bounds == WindowRect{20, 20, 1020, 460} &&
                stack.window(2)->bounds == WindowRect{410, 230, 610, 430},
            "Wider desktop did not grow stock Local View or repositioned a fitting auxiliary");
    require(stack.toggleMaximize(1), "Could not maximize Local View");
    stack.resizeDesktop({0, 17, 320, 240});
    require(stack.window(1)->bounds == WindowRect{0, 17, 320, 240} &&
                stack.hitTest(319, 239) == WindowHit{1, WindowPart::Client} &&
                stack.hitTest(320, 239).part == WindowPart::None &&
                stack.window(2)->bounds == WindowRect{120, 40, 320, 240},
            "Narrow desktop and maximized window did not share clipping and hit geometry");
    require(stack.toggleMaximize(1) && stack.window(1)->bounds == WindowRect{0, 17, 320, 240},
            "Restoring in a smaller desktop exposed offscreen chrome");
    stack.resizeDesktop({0, 17, 640, 900});
    require(stack.window(1)->bounds == WindowRect{20, 20, 420, 800} &&
                stack.window(2)->bounds == WindowRect{410, 230, 610, 430},
            "Tall desktop did not restore preferred auxiliary placement and extend Local View");
    const auto grip = stack.chrome(1)->resizeGrip;
    require(stack.pointerDown(grip.left, grip.top) == WindowHit{1, WindowPart::ResizeGrip} &&
                stack.pointerMove(grip.left, grip.top - 100),
            "Local View could not be manually sized on a taller desktop");
    const auto preferred = stack.window(1)->bounds;
    stack.resizeDesktop({0, 17, 1560, 950});
    require(stack.window(1)->bounds == preferred && !stack.pointerMove(1000, 940),
            "Desktop resize changed explicit Local View dimensions or kept stale capture");
}

} // namespace

void checkWindowStack() {
    checkOrderAndClose();
    checkDraggingAndMaximize();
    checkLeftClose();
    checkLower();
    checkModalPrecedence();
    checkCustomBounds();
    checkResizeGrip();
    checkResizeKeepsTitleVisible();
    checkDesktopResize();
}
