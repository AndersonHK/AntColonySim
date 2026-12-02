#pragma once
#include "GuiResources.h"

namespace antcolonysim::ui {
// DOS proximity menus select the hotspot under the pointer when the button is released.
class ProximityMenu {
  public:
    explicit ProximityMenu(const Resources &resources, int id)
        : layout_(readWindow(resources, id)), picture_(resources.picture(layout_.at(1).pictureId)) {
    }
    void press(int x, int y, Rect desktop = screen) {
        move(x, y);
        left_ = std::clamp(x, desktop.left(), std::max(desktop.left(), desktop.right() - picture_.width));
        top_ = std::clamp(y, desktop.top(), std::max(desktop.top(), desktop.bottom() - picture_.height));
        held_ = std::chrono::milliseconds::zero();
    }
    void move(int x, int y) {
        x_ = x;
        y_ = y;
    }
    void cancel() {
        held_.reset();
    }
    bool tracking() const {
        return held_.has_value();
    }
    bool advance(std::chrono::milliseconds elapsed) {
        if (!held_)
            return false;
        *held_ = std::min(openDelay, *held_ + elapsed);
        return true;
    }
    int release(int x, int y) {
        move(x, y);
        const int choice = highlighted();
        cancel();
        return choice;
    }
    void draw(Canvas &canvas) const {
        if (held_ != openDelay)
            return;
        canvas.picture(picture_, left_, top_);
        if (int choice = highlighted(); choice >= 0)
            canvas.outline(bounds(static_cast<std::size_t>(choice) + 2), 1, 1);
    }

  private:
    static constexpr std::chrono::milliseconds openDelay{330}; // Six DOS clock ticks.
    std::vector<WindowObject> layout_;
    IndexedPicture picture_;
    std::optional<std::chrono::milliseconds> held_;
    int left_{}, top_{}, x_{}, y_{};
    Rect bounds(std::size_t index) const {
        const auto &r = layout_[index].rect;
        return {{left_ + r.left(), top_ + r.top(), left_ + r.right(), top_ + r.bottom()}};
    }
    int highlighted() const {
        if (held_ == openDelay)
            for (std::size_t i = 2; i < layout_.size(); ++i)
                if (bounds(i).contains(x_, y_))
                    return static_cast<int>(i - 2);
        return -1;
    }
};
} // namespace antcolonysim::ui
