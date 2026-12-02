#include "EventPictures.h"
#include "EventPictureLayout.h"

#include <limits>
#include <utility>

namespace antcolonysim {
namespace {

std::vector<std::chrono::milliseconds> durations(std::span<const EventPictureFrame> frames) {
    std::vector<std::chrono::milliseconds> result;
    result.reserve(frames.size());
    for (const auto &frame : frames) {
        result.push_back(frame.duration);
    }
    return result;
}

constexpr int border = 2;
constexpr ui::Byte ink = 1;
constexpr ui::Byte paper = 0;

std::optional<ui::Rect> visibleBounds(const IndexedPicture &picture, std::int64_t x, std::int64_t y,
                                      ui::Rect clip) {
    const auto right = x + picture.width;
    const auto bottom = y + picture.height;
    if (x >= clip.right() || y >= clip.bottom() || right <= clip.left() || bottom <= clip.top()) {
        return {};
    }
    const auto width = static_cast<std::size_t>(picture.width);
    const auto height = static_cast<std::size_t>(picture.height);
    if (picture.width <= 0 || picture.height <= 0 || picture.pixels.size() != width * height ||
        (!picture.opaque.empty() && picture.opaque.size() != picture.pixels.size()) ||
        x < std::numeric_limits<int>::min() + border ||
        y < std::numeric_limits<int>::min() + border ||
        right > std::numeric_limits<int>::max() - border ||
        bottom > std::numeric_limits<int>::max() - border) {
        throw std::invalid_argument("Invalid event picture");
    }
    return ui::Rect{{static_cast<int>(x), static_cast<int>(y), static_cast<int>(right),
                     static_cast<int>(bottom)}};
}

void drawCaption(ui::Canvas &canvas, ui::Rect picture, int captionBottom, std::string_view text,
                 const ui::BitmapFont &font) {
    if (text.empty()) {
        return;
    }
    constexpr int glyphWidth = 7;
    constexpr int padding = 2;
    const auto desktop = canvas.bounds();
    const int leftEdge = desktop.left() + padding;
    const int rightEdge = desktop.right() - padding;
    const int topEdge = desktop.top() + padding;
    if (rightEdge - leftEdge < glyphWidth || desktop.bottom() - padding - font.height() < topEdge)
        return;
    text = text.substr(0, (rightEdge - leftEdge) / glyphWidth);
    const int textWidth = static_cast<int>(text.size()) * glyphWidth;
    const auto imageWidth = std::int64_t{picture.right()} - picture.left();
    const bool wider = textWidth > imageWidth;
    const auto nominalX = picture.left() + (imageWidth - textWidth) / 2;
    const int x =
        static_cast<int>(std::clamp<std::int64_t>(nominalX, leftEdge, rightEdge - textWidth));
    const int bottomEdge = desktop.bottom() - padding - font.height();
    auto nominalY = (std::int64_t{picture.top()} + captionBottom - font.height()) / 2;
    if (wider) {
        nominalY = std::int64_t{picture.bottom()} + border + padding;
        if (nominalY > bottomEdge) {
            nominalY = std::int64_t{picture.top()} - border - padding - font.height();
        }
    }
    if (bottomEdge < topEdge) {
        return;
    }
    const int y = static_cast<int>(std::clamp<std::int64_t>(nominalY, topEdge, bottomEdge));
    if (wider || x != nominalX || y != nominalY) {
        canvas.fill(
            {{x - padding, y - padding, x + textWidth + padding, y + font.height() + padding}},
            paper);
    }
    font.drawMenu(canvas, x, y, text, ink);
}

} // namespace

EventPictures::Entry::Entry(EventPictureSpec spec)
    : picture(std::move(spec)), playback(durations(picture.frames)) {
    playback.start(picture.finish == EventPictureFinish::Loop ? FramePlayback::Mode::Loop
                                                              : FramePlayback::Mode::Once);
}

EventPictures::Entry::~Entry() = default;

void EventPictures::enqueue(EventPictureSpec picture) {
    queue_.emplace_back(std::move(picture));
}

bool EventPictures::active() const noexcept {
    return !queue_.empty();
}

void EventPictures::advance(std::chrono::milliseconds elapsed) noexcept {
    while (active()) {
        auto &entry = queue_.front();
        elapsed = entry.playback.advance(elapsed);
        if (entry.playback.active() || entry.picture.finish == EventPictureFinish::Hold) {
            return;
        }
        queue_.pop_front();
    }
}

bool EventPictures::dismiss() noexcept {
    if (!active() || !queue_.front().picture.skippable) {
        return false;
    }
    queue_.pop_front();
    return true;
}

void EventPictures::clear() noexcept {
    queue_.clear();
}

void EventPictures::draw(ui::Canvas &canvas, const Resources &resources, int left, int top,
                         int captionBottom, const ui::BitmapFont &font,
                         const ui::BitmapFont &buttonFont, const PictureResolver &image) const {
    if (!active()) {
        return;
    }
    const auto &entry = queue_.front();
    const auto &base = image(entry.picture.base);
    if (entry.picture.pictureText &&
        (!entry.layout || entry.layout->width != canvas.width() || entry.layout->height != canvas.height())) {
        entry.layout = std::make_unique<PictureTextLayout>(
            resources, base, *entry.picture.pictureText, font, canvas.width(), canvas.height());
    }
    auto windowClip = canvas.bounds();
    if (entry.layout) {
        entry.layout->draw(canvas, resources, font, buttonFont);
        left = entry.layout->pictureOrigin.x;
        top = entry.layout->pictureOrigin.y;
        windowClip = entry.layout->clip;
    } else if (canvas.width() != Opening::width || canvas.height() != Opening::height) {
        const int offset = (canvas.height() - Opening::height) / 2;
        const int adjustedTop = std::clamp(top + offset, border,
                                           std::max(border, canvas.height() - base.height - border));
        captionBottom += adjustedTop - top;
        top = adjustedTop;
        left = std::clamp(left + (canvas.width() - Opening::width) / 2, border,
                          std::max(border, canvas.width() - base.width - border));
    }
    const auto bounds = visibleBounds(base, left, top, windowClip);
    if (!bounds) {
        return;
    }
    canvas.picture(base, left, top, windowClip);
    const auto &frame = entry.picture.frames[entry.playback.frame()];
    if (frame.overlay) {
        const auto &overlay = image(*frame.overlay);
        const auto clip = ui::intersect(*bounds, windowClip);
        const auto drawOverlay = [&](GridPoint offset) {
            if (const auto layer = visibleBounds(overlay, std::int64_t{left} + offset.x,
                                                 std::int64_t{top} + offset.y, clip)) {
                canvas.picture(overlay, layer->left(), layer->top(), clip);
            }
        };
        drawOverlay({frame.x, frame.y});
        for (const auto offset : frame.extraOffsets) {
            drawOverlay(offset);
        }
    }
    if (!entry.layout) {
        canvas.outline(
            {{left - border, top - border, bounds->right() + border, bounds->bottom() + border}},
            border, ink);
        drawCaption(canvas, *bounds, captionBottom, entry.picture.caption, font);
    }
}

} // namespace antcolonysim
