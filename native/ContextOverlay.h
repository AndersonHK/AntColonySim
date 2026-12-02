#pragma once

#include "GuiResources.h"
#include "WindowStack.h"

#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

namespace antcolonysim {

struct ContextOverlayTarget {
    WindowId owner;
    int anchorObject;
    int pictureId;
};

class ContextOverlay final {
  public:
    void show(ContextOverlayTarget target) noexcept {
        target_ = target;
    }
    [[nodiscard]] std::optional<ContextOverlayTarget> target() const noexcept {
        return target_;
    }

    [[nodiscard]] bool dismiss() noexcept {
        return std::exchange(target_, std::nullopt).has_value();
    }

    [[nodiscard]] bool pointerDown() noexcept {
        if (dismissedPress_)
            return true;
        dismissedPress_ = dismiss();
        return dismissedPress_;
    }

    [[nodiscard]] bool blocksPointerMotion() const noexcept {
        return target_.has_value() || dismissedPress_;
    }
    [[nodiscard]] bool pointerUp() noexcept {
        return std::exchange(dismissedPress_, false);
    }
    void cancelPointer() noexcept {
        dismissedPress_ = false;
    }

    void draw(ui::Canvas &canvas, WindowId owner, const IndexedPicture &bitmap, ui::Rect anchor,
              ui::Rect content) const {
        if (!target_ || target_->owner != owner || bitmap.width <= 0 || bitmap.height <= 0)
            return;
        const auto pixels =
            static_cast<std::uint64_t>(bitmap.width) * static_cast<unsigned>(bitmap.height);
        if (pixels != bitmap.pixels.size() ||
            (!bitmap.opaque.empty() && bitmap.opaque.size() != pixels) ||
            std::int64_t{anchor.left()} + bitmap.width > std::numeric_limits<int>::max() ||
            std::int64_t{anchor.top()} + bitmap.height > std::numeric_limits<int>::max())
            return;
        canvas.picture(bitmap, anchor.left(), anchor.top(), content);
    }

  private:
    std::optional<ContextOverlayTarget> target_;
    bool dismissedPress_ = false;
};

} // namespace antcolonysim
