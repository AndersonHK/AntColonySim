#include "WindowStack.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace antcolonysim {
namespace {

constexpr int defaultGripSize = 16;

constexpr int gripDimension(int specified) noexcept {
    return specified == 0 ? defaultGripSize : specified;
}

constexpr std::int64_t width(WindowRect bounds) noexcept {
    return static_cast<std::int64_t>(bounds.right) - bounds.left;
}

constexpr std::int64_t height(WindowRect bounds) noexcept {
    return static_cast<std::int64_t>(bounds.bottom) - bounds.top;
}

constexpr int buttonCount(const WindowState &window) noexcept {
    return static_cast<int>(window.closable) + static_cast<int>(window.maximizable) +
           static_cast<int>(window.lowerable && !window.modal);
}

} // namespace

WindowStack::WindowStack(WindowRect desktop, int titleHeight, int buttonWidth, int minTitleVisible)
    : desktop_(desktop), originalDesktop_(desktop), titleHeight_(titleHeight), buttonWidth_(buttonWidth),
      minTitleVisible_(minTitleVisible) {
    constexpr auto largest = std::numeric_limits<int>::max();
    if (width(desktop_) <= 0 || width(desktop_) > largest || height(desktop_) <= 0 ||
        height(desktop_) > largest || titleHeight_ <= 0 || buttonWidth_ <= 0 ||
        minTitleVisible_ <= 0) {
        throw std::invalid_argument("Invalid desktop or title dimensions");
    }
}

bool WindowStack::add(WindowSpec spec) {
    if (window(spec.id) || width(spec.bounds) <= 0 || height(spec.bounds) <= 0 ||
        spec.controlSize.width < 0 || spec.controlSize.height < 0 ||
        spec.resizeGripSize.width < 0 || spec.resizeGripSize.height < 0 ||
        spec.minimumResizeSize.width < 0 || spec.minimumResizeSize.height < 0) {
        return false;
    }
    WindowState state;
    static_cast<WindowSpec &>(state) = std::move(spec);
    state.bounds = constrain(state, state.bounds.left, state.bounds.top);
    state.preferredBounds_ = state.normalBounds_ = state.bounds;
    windows_.push_back(std::move(state));
    raiseInGroup(windows_.end() - 1);
    cancelBlockedCapture();
    return true;
}

WindowStack::Iterator WindowStack::find(WindowId id) noexcept {
    return std::ranges::find(windows_, id, &WindowState::id);
}

const WindowState *WindowStack::window(WindowId id) const noexcept {
    const auto found = std::ranges::find(windows_, id, &WindowState::id);
    return found == windows_.end() ? nullptr : &*found;
}

std::optional<WindowId> WindowStack::front() const noexcept {
    for (auto window = windows_.rbegin(); window != windows_.rend(); ++window) {
        if (window->visible) {
            return window->id;
        }
    }
    return std::nullopt;
}

bool WindowStack::show(WindowId id) noexcept {
    const auto window = find(id);
    if (window == windows_.end()) {
        return false;
    }
    window->visible = true;
    raiseInGroup(window);
    cancelBlockedCapture();
    return true;
}

bool WindowStack::hide(WindowId id) noexcept {
    const auto window = find(id);
    if (window == windows_.end()) {
        return false;
    }
    window->visible = false;
    cancelBlockedCapture();
    return true;
}

bool WindowStack::raise(WindowId id) noexcept {
    const auto window = find(id);
    if (window == windows_.end() || !window->visible) {
        return false;
    }
    raiseInGroup(window);
    cancelBlockedCapture();
    return true;
}

bool WindowStack::lower(WindowId id) noexcept {
    const auto window = find(id);
    if (window == windows_.end() || !window->visible || window->modal || !window->lowerable)
        return false;
    std::rotate(windows_.begin(), window, window + 1);
    if (capture_ && capture_->hit.id == id)
        capture_.reset();
    return true;
}

bool WindowStack::setModal(WindowId id, bool modal) noexcept {
    const auto window = find(id);
    if (window == windows_.end()) {
        return false;
    }
    if (window->modal != modal) {
        window->modal = modal;
        if (desktop_ != originalDesktop_ && !window->manuallyPlaced_) {
            window->normalBounds_ = fit(*window);
        } else if (window->lowerable && !window->maximized) {
            window->normalBounds_ = constrain(*window, window->normalBounds_.left,
                                               window->normalBounds_.top);
        }
        if (!window->maximized)
            window->bounds = window->normalBounds_;
        raiseInGroup(window);
        cancelBlockedCapture();
    }
    return true;
}

void WindowStack::raiseInGroup(Iterator window) noexcept {
    if (window->modal) {
        std::rotate(window, window + 1, windows_.end());
        return;
    }
    const auto firstModal = std::ranges::find(windows_, true, &WindowState::modal);
    if (window < firstModal) {
        std::rotate(window, window + 1, firstModal);
    } else {
        std::rotate(firstModal, window, window + 1);
    }
}

bool WindowStack::toggleMaximize(WindowId id) noexcept {
    const auto window = find(id);
    if (window == windows_.end() || !window->visible || !window->maximizable) {
        return false;
    }
    if (capture_ && capture_->hit.id == id) {
        capture_.reset();
    }
    if (window->maximized) {
        window->bounds = window->normalBounds_;
    } else {
        window->bounds = desktop_;
    }
    window->maximized = !window->maximized;
    raiseInGroup(window);
    cancelBlockedCapture();
    return true;
}

void WindowStack::resizeDesktop(WindowRect desktop) noexcept {
    constexpr auto largest = std::numeric_limits<int>::max();
    if (desktop == desktop_ || width(desktop) <= 0 || width(desktop) > largest ||
        height(desktop) <= 0 || height(desktop) > largest)
        return;
    desktop_ = desktop;
    cancelPointer();
    for (auto &window : windows_) {
        window.normalBounds_ = fit(window);
        window.bounds = window.maximized ? desktop_ : window.normalBounds_;
    }
}

WindowRect WindowStack::fit(const WindowState &window) const noexcept {
    const auto desired = window.preferredBounds_;
    const auto widthChange = width(desktop_) - width(originalDesktop_);
    const auto heightChange = height(desktop_) - height(originalDesktop_);
    // Keep the stock Local View's margins when a larger desktop becomes available.
    const auto extraWidth = window.growWithDesktop ? std::max<std::int64_t>(0, widthChange) : 0;
    const auto extraHeight = window.growWithDesktop ? std::max<std::int64_t>(0, heightChange) : 0;
    const auto fittedWidth = std::min(width(desired) + extraWidth, width(desktop_));
    const auto fittedHeight = std::min(height(desired) + extraHeight, height(desktop_));
    const bool center = window.modal && !window.manuallyPlaced_;
    const auto x = std::int64_t{desired.left} + (center ? widthChange / 2 : 0);
    const auto y = std::int64_t{desired.top} + (center ? heightChange / 2 : 0);
    const auto left = std::clamp(x, std::int64_t{desktop_.left},
                                 desktop_.right - fittedWidth);
    const auto top = std::clamp(y, std::int64_t{desktop_.top},
                                desktop_.bottom - fittedHeight);
    return {static_cast<int>(left), static_cast<int>(top), static_cast<int>(left + fittedWidth),
            static_cast<int>(top + fittedHeight)};
}

int WindowStack::chromeButtonWidth(const WindowState &window,
                                   std::int64_t windowWidth) const noexcept {
    const int count = buttonCount(window);
    if (count == 0) {
        return 0;
    }
    // Even a narrow window retains at least one pixel of draggable title bar.
    const int nominal = window.controlSize.width ? window.controlSize.width : buttonWidth_;
    return static_cast<int>(std::min<std::int64_t>(nominal, (windowWidth - 1) / count));
}

WindowRect WindowStack::constrain(const WindowState &window, std::int64_t x,
                                  std::int64_t y) const noexcept {
    const auto windowWidth = std::min(width(window.bounds), width(desktop_));
    const auto windowHeight = std::min(height(window.bounds), height(desktop_));
    if (window.keepInsideDesktop) {
        const auto left = std::clamp(x, std::int64_t{desktop_.left}, desktop_.right - windowWidth);
        const auto top = std::clamp(y, std::int64_t{desktop_.top}, desktop_.bottom - windowHeight);
        return {static_cast<int>(left), static_cast<int>(top), static_cast<int>(left + windowWidth),
                static_cast<int>(top + windowHeight)};
    }
    const auto titleSize = std::min<std::int64_t>(titleHeight_, windowHeight);
    const auto button = chromeButtonWidth(window, windowWidth);
    const auto draggableLeft = window.closable && window.closeOnLeft ? button : 0;
    const auto draggableWidth =
        windowWidth - static_cast<std::int64_t>(buttonCount(window)) * button;
    const auto draggableRight = draggableLeft + draggableWidth;
    const auto exposed = std::min<std::int64_t>(minTitleVisible_, draggableWidth);
    const auto minX = std::max<std::int64_t>(std::numeric_limits<int>::min(),
                                             desktop_.left - draggableRight + exposed);
    const auto maxX = std::min<std::int64_t>(std::numeric_limits<int>::max() - windowWidth,
                                             desktop_.right - exposed - draggableLeft);
    const auto left = std::clamp(x, minX, maxX);
    const auto top =
        std::clamp(y, static_cast<std::int64_t>(desktop_.top),
                   std::min<std::int64_t>(std::numeric_limits<int>::max() - windowHeight,
                                          desktop_.bottom - titleSize));
    return {static_cast<int>(left), static_cast<int>(top), static_cast<int>(left + windowWidth),
            static_cast<int>(top + windowHeight)};
}

WindowRect WindowStack::resize(const WindowState &window, WindowRect start, std::int64_t dx,
                               std::int64_t dy) const noexcept {
    const auto maxRight = std::min<std::int64_t>(desktop_.right, start.left + width(desktop_));
    const auto maxBottom = std::min<std::int64_t>(desktop_.bottom, start.top + height(desktop_));
    const auto minimumWidth =
        std::max(window.minimumResizeSize.width, gripDimension(window.resizeGripSize.width));
    const auto minimumHeight = std::max<std::int64_t>(
        window.minimumResizeSize.height,
        std::int64_t{titleHeight_} + gripDimension(window.resizeGripSize.height));
    auto minRight = std::int64_t{start.left} + minimumWidth;
    if (start.left < desktop_.left) {
        const int buttons = buttonCount(window);
        const auto button = chromeButtonWidth(window, width(start));
        const int rightButtons = buttons - static_cast<int>(window.closable && window.closeOnLeft);
        const auto captionWidth = width(start) - std::int64_t{buttons} * button;
        const auto visible = std::min<std::int64_t>(minTitleVisible_, captionWidth);
        minRight =
            std::max(minRight, desktop_.left + visible + std::int64_t{rightButtons} * button);
    }
    const auto minBottom = std::int64_t{start.top} + minimumHeight;
    if (dx != 0) {
        start.right =
            static_cast<int>(std::clamp(start.right + dx, std::min(minRight, maxRight), maxRight));
    }
    if (dy != 0) {
        start.bottom = static_cast<int>(
            std::clamp(start.bottom + dy, std::min(minBottom, maxBottom), maxBottom));
    }
    return start;
}

WindowChrome WindowStack::chromeFor(const WindowState &window) const noexcept {
    const auto bounds = window.bounds;
    const int inset = std::clamp(window.frameInset, 0,
                                 static_cast<int>(std::min(width(bounds), height(bounds)) / 2));
    const int titleHeight = static_cast<int>(std::min<std::int64_t>(titleHeight_, height(bounds)));
    const int titleBottom = bounds.top + titleHeight;
    WindowChrome chrome{};
    chrome.title = chrome.caption = {bounds.left, bounds.top, bounds.right, titleBottom};
    chrome.caption.left += inset;
    chrome.caption.right -= inset;
    chrome.client = {bounds.left, titleBottom, bounds.right, bounds.bottom};
    if (window.resizable && !window.maximized && titleBottom < bounds.bottom) {
        const auto gripWidth =
            std::min<std::int64_t>(width(bounds), gripDimension(window.resizeGripSize.width));
        const auto gripHeight = std::min<std::int64_t>(height(chrome.client),
                                                       gripDimension(window.resizeGripSize.height));
        chrome.resizeGrip = {static_cast<int>(bounds.right - inset - gripWidth),
                             static_cast<int>(bounds.bottom - inset - gripHeight),
                             bounds.right - inset, bounds.bottom - inset};
    }
    const int button = chromeButtonWidth(window, width(bounds));
    if (!button)
        return chrome;
    const int buttonHeight =
        window.controlSize.height ? std::min(window.controlSize.height, titleHeight) : titleHeight;
    const int buttonTop = bounds.top + (inset ? inset : (titleHeight - buttonHeight) / 2);
    const int buttonBottom = buttonTop + buttonHeight;
    const auto rightButton = [&] {
        const int right = chrome.caption.right;
        chrome.caption.right -= button;
        return WindowRect{chrome.caption.right, buttonTop, right, buttonBottom};
    };
    if (window.closable) {
        if (window.closeOnLeft) {
            chrome.caption.left += button;
            chrome.close = {bounds.left + inset, buttonTop, chrome.caption.left, buttonBottom};
        } else {
            chrome.close = rightButton();
        }
    }
    if (window.maximizable)
        chrome.maximize = rightButton();
    if (window.lowerable && !window.modal)
        chrome.lower = rightButton();
    return chrome;
}

std::optional<WindowChrome> WindowStack::chrome(WindowId id) const noexcept {
    if (const auto *found = window(id)) {
        return chromeFor(*found);
    }
    return std::nullopt;
}

WindowHit WindowStack::hitWindow(const WindowState &window, int x, int y) const noexcept {
    const auto chrome = chromeFor(window);
    if (chrome.close.contains(x, y))
        return {window.id, WindowPart::Close};
    if (chrome.maximize.contains(x, y))
        return {window.id, WindowPart::Maximize};
    if (chrome.lower.contains(x, y))
        return {window.id, WindowPart::Lower};
    if (chrome.title.contains(x, y))
        return {window.id, WindowPart::TitleBar};
    if (chrome.resizeGrip.contains(x, y))
        return {window.id, WindowPart::ResizeGrip};
    return {window.id, WindowPart::Client};
}

const WindowState *WindowStack::frontModal() const noexcept {
    for (auto window = windows_.rbegin(); window != windows_.rend() && window->modal; ++window) {
        if (window->visible) {
            return &*window;
        }
    }
    return nullptr;
}

WindowHit WindowStack::hitTest(int x, int y) const noexcept {
    if (!desktop_.contains(x, y)) {
        return {};
    }
    if (const auto *modal = frontModal()) {
        return modal->bounds.contains(x, y) ? hitWindow(*modal, x, y)
                                            : WindowHit{modal->id, WindowPart::Blocked};
    }
    for (auto window = windows_.rbegin(); window != windows_.rend(); ++window) {
        if (window->visible && window->bounds.contains(x, y)) {
            return hitWindow(*window, x, y);
        }
    }
    return {};
}

void WindowStack::cancelBlockedCapture() noexcept {
    if (!capture_) {
        return;
    }
    const auto *held = window(capture_->hit.id);
    const auto *modal = frontModal();
    if (!held || !held->visible || (modal && modal->id != held->id)) {
        capture_.reset();
    }
}

WindowHit WindowStack::pointerDown(int x, int y) noexcept {
    capture_.reset();
    const auto hit = hitTest(x, y);
    if (hit.part != WindowPart::None && hit.part != WindowPart::Blocked) {
        if (hit.part != WindowPart::Lower)
            raise(hit.id);
        capture_ = PointerCapture{hit, x, y, window(hit.id)->bounds};
    }
    return hit;
}

bool WindowStack::pointerMove(int x, int y) noexcept {
    if (!capture_ || (capture_->hit.part != WindowPart::TitleBar &&
                      capture_->hit.part != WindowPart::ResizeGrip)) {
        return false;
    }
    const auto window = find(capture_->hit.id);
    if (window == windows_.end() || window->maximized) {
        return false;
    }
    const auto dx = std::int64_t{x} - capture_->x;
    const auto dy = std::int64_t{y} - capture_->y;
    const auto bounds =
        capture_->hit.part == WindowPart::ResizeGrip
            ? resize(*window, capture_->bounds, dx, dy)
            : constrain(*window, capture_->bounds.left + dx, capture_->bounds.top + dy);
    if (bounds == window->bounds) {
        return false;
    }
    window->bounds = bounds;
    window->preferredBounds_ = window->normalBounds_ = bounds;
    window->growWithDesktop = false;
    window->manuallyPlaced_ = true;
    return true;
}

WindowHit WindowStack::pointerUp(int x, int y) noexcept {
    // Some hosts receive the release at a new coordinate without a recent move event.
    pointerMove(x, y);
    const auto capture = std::exchange(capture_, std::nullopt);
    if (!capture || capture->hit.part == WindowPart::TitleBar ||
        capture->hit.part == WindowPart::ResizeGrip || hitTest(x, y) != capture->hit) {
        return {};
    }
    const auto released = capture->hit;
    if (released.part == WindowPart::Close) {
        hide(released.id);
    } else if (released.part == WindowPart::Maximize) {
        toggleMaximize(released.id);
    } else if (released.part == WindowPart::Lower) {
        lower(released.id);
    }
    return released;
}

} // namespace antcolonysim
