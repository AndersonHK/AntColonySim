#pragma once

#include "EventAnimation.h"
#include "../foundation/DistanceField.h"

#include <deque>
#include <functional>
#include <memory>
#include <string>

namespace antcolonysim {

namespace ui {
class BitmapFont;
class Canvas;
} // namespace ui

struct EventPictureFrame {
    std::chrono::milliseconds duration;
    std::optional<int> overlay{};
    int x{}, y{};
    std::vector<GridPoint> extraOffsets{};
};

enum class EventPictureFinish { Timed, Hold, Loop };

struct EventPictureSpec {
    std::int16_t base;
    std::vector<EventPictureFrame> frames;
    std::string caption;
    EventPictureFinish finish = EventPictureFinish::Timed;
    bool skippable = true;
    // DOS PictureDialog uses screen-centered lines below its art. A caption belongs to window 26.
    std::optional<std::vector<std::string>> pictureText{};
};

class EventPictures {
  public:
    using PictureResolver = std::function<const IndexedPicture &(int)>;

    void enqueue(EventPictureSpec picture);
    [[nodiscard]] bool active() const noexcept;
    void advance(std::chrono::milliseconds elapsed) noexcept;
    bool dismiss() noexcept;
    void clear() noexcept;
    void draw(ui::Canvas &canvas, const Resources &resources, int left, int top, int captionBottom,
              const ui::BitmapFont &font, const ui::BitmapFont &buttonFont,
              const PictureResolver &image) const;

  private:
    struct PictureTextLayout;
    struct Entry {
        explicit Entry(EventPictureSpec picture);
        ~Entry();
        EventPictureSpec picture;
        FramePlayback playback;
        mutable std::unique_ptr<const PictureTextLayout> layout;
    };
    std::deque<Entry> queue_;
};

} // namespace antcolonysim
