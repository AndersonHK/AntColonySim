#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace antcolonysim {

using WindowId = std::uint32_t;

// Half-open bounds in logical desktop coordinates.
struct WindowRect {
    int left{};
    int top{};
    int right{};
    int bottom{};

    [[nodiscard]] constexpr bool contains(int x, int y) const noexcept {
        return left <= x && x < right && top <= y && y < bottom;
    }

    bool operator==(const WindowRect &) const = default;
};

struct WindowControlSize {
    // Zero uses the stack's default size for that dimension.
    int width{};
    int height{};
};

struct WindowSpec {
    WindowId id{};
    WindowRect bounds;
    std::string title;
    bool visible = true;
    bool closable = true;
    bool maximizable = true;
    bool modal = false;
    bool closeOnLeft = false;
    bool lowerable = false;
    WindowControlSize controlSize{};
    int frameInset{};
    bool resizable = false;
    WindowControlSize resizeGripSize{16, 16};
    WindowControlSize minimumResizeSize{};
    bool keepInsideDesktop = false;
    bool growWithDesktop = false;
};

struct WindowState : WindowSpec {
    bool maximized = false;

  private:
    friend class WindowStack;
    WindowRect preferredBounds_;
    WindowRect normalBounds_;
    bool manuallyPlaced_ = false;
};

struct WindowChrome {
    WindowRect title;
    WindowRect client;
    WindowRect close;
    WindowRect maximize;
    WindowRect lower;
    WindowRect caption;
    WindowRect resizeGrip;
};

enum class WindowPart { None, Client, TitleBar, Close, Maximize, Lower, Blocked, ResizeGrip };

struct WindowHit {
    WindowId id{};
    WindowPart part = WindowPart::None;
    bool operator==(const WindowHit &) const = default;
};

class WindowStack {
  public:
    explicit WindowStack(WindowRect desktop = {0, 0, 640, 480}, int titleHeight = 18,
                         int buttonWidth = 18, int minTitleVisible = 32);

    bool add(WindowSpec spec);
    bool show(WindowId id) noexcept;
    bool hide(WindowId id) noexcept;
    bool raise(WindowId id) noexcept;
    bool lower(WindowId id) noexcept;
    bool setModal(WindowId id, bool modal) noexcept;
    bool toggleMaximize(WindowId id) noexcept;
    void resizeDesktop(WindowRect desktop) noexcept;

    // Back to front. Hidden windows remain in the stack and are skipped by input.
    // This span and lookup pointers are usable until the next stack mutation.
    [[nodiscard]] std::span<const WindowState> windows() const noexcept {
        return windows_;
    }
    [[nodiscard]] const WindowState *window(WindowId id) const noexcept;
    [[nodiscard]] std::optional<WindowId> front() const noexcept;
    [[nodiscard]] std::optional<WindowChrome> chrome(WindowId id) const noexcept;
    [[nodiscard]] WindowHit hitTest(int x, int y) const noexcept;

    WindowHit pointerDown(int x, int y) noexcept;
    // While captured, motion continues outside the desktop. Returns whether bounds changed.
    bool pointerMove(int x, int y) noexcept;
    // Returns a completed client/chrome click only when released on the same part.
    WindowHit pointerUp(int x, int y) noexcept;
    void cancelPointer() noexcept {
        capture_.reset();
    }

  private:
    using Iterator = std::vector<WindowState>::iterator;
    struct PointerCapture {
        WindowHit hit;
        int x;
        int y;
        WindowRect bounds;
    };

    WindowRect desktop_;
    WindowRect originalDesktop_;
    int titleHeight_;
    int buttonWidth_;
    int minTitleVisible_;
    std::vector<WindowState> windows_;
    std::optional<PointerCapture> capture_;

    [[nodiscard]] Iterator find(WindowId id) noexcept;
    [[nodiscard]] const WindowState *frontModal() const noexcept;
    [[nodiscard]] WindowRect fit(const WindowState &window) const noexcept;
    [[nodiscard]] WindowRect constrain(const WindowState &window, std::int64_t x,
                                       std::int64_t y) const noexcept;
    [[nodiscard]] WindowRect resize(const WindowState &window, WindowRect start, std::int64_t dx,
                                    std::int64_t dy) const noexcept;
    [[nodiscard]] WindowChrome chromeFor(const WindowState &window) const noexcept;
    [[nodiscard]] WindowHit hitWindow(const WindowState &window, int x, int y) const noexcept;
    [[nodiscard]] int chromeButtonWidth(const WindowState &window,
                                        std::int64_t windowWidth) const noexcept;
    void raiseInGroup(Iterator window) noexcept;
    void cancelBlockedCapture() noexcept;
};

} // namespace antcolonysim
