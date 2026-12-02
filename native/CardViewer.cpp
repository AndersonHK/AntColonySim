#include "CardViewer.h"

#include <limits>

namespace antcolonysim {
namespace {

constexpr bool empty(ui::Rect rectangle) noexcept {
    return rectangle.edges[0] >= rectangle.edges[2] || rectangle.edges[1] >= rectangle.edges[3];
}

int translated(int coordinate, int origin) noexcept {
    return static_cast<int>(std::clamp(std::int64_t{coordinate} + origin,
                                       std::int64_t{std::numeric_limits<int>::min()},
                                       std::int64_t{std::numeric_limits<int>::max()}));
}

ui::Rect translate(const CardRect &bounds, CardViewport viewport) noexcept {
    return {{translated(bounds.left, viewport.originX), translated(bounds.top, viewport.originY),
             translated(bounds.right, viewport.originX),
             translated(bounds.bottom, viewport.originY)}};
}

constexpr bool lineBreak(char byte) noexcept {
    return byte == '\r' || byte == '\n';
}

constexpr bool spacing(char byte) noexcept {
    return byte == ' ' || byte == '\t';
}

constexpr char visibleByte(char byte) noexcept {
    return byte == '\t' ? ' ' : byte;
}

std::size_t afterLineBreak(std::string_view text, std::size_t position) noexcept {
    const bool pair =
        text[position] == '\r' && position + 1 < text.size() && text[position + 1] == '\n';
    return position + (pair ? 2U : 1U);
}

struct GlyphPaint {
    const ui::BitmapFont &font;
    ui::Byte color;
};

struct TextLayout {
    std::string_view text;
    std::span<const CardStyleRun> runs;
    const CardPaint &paint;

    GlyphPaint at(std::size_t offset) const {
        const auto next = std::ranges::upper_bound(runs, offset, {}, &CardStyleRun::offset);
        if (next != runs.begin() && (next - 1)->face == paint.emphasisFace) {
            return {paint.emphasisFont ? *paint.emphasisFont : paint.bodyFont,
                    paint.emphasisForeground};
        }
        return {paint.bodyFont, paint.foreground};
    }
};

struct WrappedLine {
    std::size_t end;
    std::size_t next;
};

WrappedLine wrap(const TextLayout &layout, std::size_t start, std::int64_t width) {
    const auto text = layout.text;
    std::size_t end = start;
    std::size_t lastSpace = std::string_view::npos;
    std::int64_t used = 0;
    while (end < text.size() && !lineBreak(text[end])) {
        const char source = text[end];
        if (end != start && spacing(source))
            lastSpace = end;
        const char glyph = visibleByte(source);
        const int advance = layout.at(end).font.width(std::string_view(&glyph, 1));
        if (end != start && used + advance > width)
            break;
        used += advance;
        ++end;
    }
    if (end == text.size())
        return {end, end};
    if (lineBreak(text[end]))
        return {end, afterLineBreak(text, end)};
    if (lastSpace != std::string_view::npos)
        end = lastSpace;
    auto next = end;
    while (next < text.size() && spacing(text[next]))
        ++next;
    if (next < text.size() && lineBreak(text[next]))
        next = afterLineBreak(text, next);
    return {end, next};
}

void drawLine(ui::Canvas &canvas, const TextLayout &layout, std::size_t start, std::size_t end,
              int left, int y, ui::Rect clip) {
    std::int64_t x = left;
    for (auto index = start; index < end && x < clip.right(); ++index) {
        const char glyph = visibleByte(layout.text[index]);
        const auto glyphPaint = layout.at(index);
        const std::string_view character(&glyph, 1);
        const int advance = glyphPaint.font.width(character);
        if (x + advance > clip.left()) {
            glyphPaint.font.draw(canvas, static_cast<int>(x), y, character, glyphPaint.color,
                                 layout.paint.background, clip);
        }
        x += advance;
    }
}

bool validPicture(const IndexedPicture &image) noexcept {
    if (image.width <= 0 || image.height <= 0)
        return false;
    const auto area =
        std::uint64_t{static_cast<unsigned>(image.width)} * static_cast<unsigned>(image.height);
    return area == image.pixels.size() && (image.opaque.empty() || image.opaque.size() == area);
}

std::int64_t layoutText(const CardText &text, std::int64_t width, const CardPaint &paint,
                        ui::Canvas *canvas, int left, std::int64_t y, ui::Rect clip) {
    std::span<const CardStyleRun> runs{text.styles};
    if (!std::ranges::is_sorted(runs, {}, &CardStyleRun::offset))
        runs = {};
    const TextLayout layout{text.text, runs, paint};
    const int height =
        std::max(paint.bodyFont.height(), paint.emphasisFont ? paint.emphasisFont->height() : 0);
    for (std::size_t start = 0; start < text.text.size() && (!canvas || y < clip.bottom());) {
        const auto line = wrap(layout, start, width);
        if (canvas && y + height > clip.top()) {
            drawLine(*canvas, layout, start, line.end, left, static_cast<int>(y), clip);
        }
        y += height;
        start = line.next;
    }
    return y;
}

int scrollRange(std::int64_t textHeight, ui::Rect frame) {
    return static_cast<int>(
        std::clamp<std::int64_t>(textHeight - (std::int64_t{frame.bottom()} - frame.top()), 0,
                                 std::numeric_limits<int>::max()));
}

} // namespace

int drawCardText(ui::Canvas &canvas, const CardText &text, ui::Rect frame, ui::Rect clip,
                 const CardPaint &paint, int textOffset) {
    clip = ui::intersect(frame, ui::intersect(clip, ui::screen));
    if (empty(clip))
        return frame.top();
    const auto width = std::int64_t{frame.right()} - frame.left();
    auto visibleFrame = frame;
    visibleFrame.edges[3] = clip.bottom();
    const auto offset =
        textOffset <= 0
            ? 0
            : std::min(textOffset, scrollRange(cardTextHeight(text, width, paint), visibleFrame));
    const auto y = layoutText(text, width, paint, &canvas, frame.left(),
                              std::int64_t{frame.top()} - offset, clip);
    return static_cast<int>(std::clamp(y, std::int64_t{frame.top()}, std::int64_t{frame.bottom()}));
}

int cardTextHeight(const CardText &text, std::int64_t width, const CardPaint &paint) {
    if (width <= 0)
        return 0;
    const auto height = layoutText(text, width, paint, nullptr, 0, 0, {});
    return static_cast<int>(std::min<std::int64_t>(height, std::numeric_limits<int>::max()));
}

int drawCardContent(ui::Canvas &canvas, std::span<const CardEntry> entries, CardViewport viewport,
                    const CardPaint &paint, const CardImageResolver &image,
                    const CardTextResolver &text) {
    const auto clip = ui::intersect(viewport.clip, ui::screen);
    if (empty(clip))
        return 0;
    int maxScroll = 0;
    for (const auto &entry : entries) {
        if (const auto *picture = std::get_if<CardImage>(&entry)) {
            const auto bounds = translate(picture->bounds, viewport);
            const auto pictureClip = ui::intersect(bounds, clip);
            if (empty(pictureClip) || !image)
                continue;
            if (const auto *bitmap = image(picture->imageId);
                bitmap && validPicture(*bitmap) &&
                std::int64_t{bounds.left()} + bitmap->width <= std::numeric_limits<int>::max() &&
                std::int64_t{bounds.top()} + bitmap->height <= std::numeric_limits<int>::max()) {
                canvas.picture(*bitmap, bounds.left(), bounds.top(), pictureClip);
            }
        } else if (text) {
            const auto &block = std::get<CardTextFrame>(entry);
            const auto frame = translate(block.bounds, viewport);
            const auto frameClip = ui::intersect(frame, clip);
            if (empty(frameClip))
                continue;
            const auto width = std::int64_t{frame.right()} - frame.left();
            std::vector<std::pair<const CardText *, int>> blocks;
            blocks.reserve(block.textIds.size());
            std::int64_t measured = 0;
            for (const auto id : block.textIds) {
                if (const auto *content = text(id)) {
                    const int height = cardTextHeight(*content, width, paint);
                    blocks.emplace_back(content, height);
                    measured += height;
                }
            }
            auto visibleFrame = frame;
            visibleFrame.edges[3] = frameClip.bottom();
            const int range = scrollRange(measured, visibleFrame);
            maxScroll = std::max(maxScroll, range);
            auto y = std::int64_t{frame.top()} - std::clamp(viewport.textOffset, 0, range);
            for (const auto &[content, height] : blocks) {
                if (y >= frameClip.bottom())
                    break;
                if (y + height > frameClip.top())
                    layoutText(*content, width, paint, &canvas, frame.left(), y, frameClip);
                y += height;
            }
        }
    }
    return maxScroll;
}

std::optional<std::int16_t> cardLinkAt(std::span<const CardEntry> entries, CardViewport viewport,
                                       int x, int y) noexcept {
    if (!ui::intersect(viewport.clip, ui::screen).contains(x, y))
        return std::nullopt;
    for (auto entry = entries.rbegin(); entry != entries.rend(); ++entry) {
        if (const auto *picture = std::get_if<CardImage>(&*entry)) {
            for (const auto &link : picture->links) {
                if (translate(link.bounds, viewport).contains(x, y))
                    return link.targetId;
            }
        }
    }
    return std::nullopt;
}

} // namespace antcolonysim
