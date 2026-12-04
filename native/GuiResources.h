#pragma once
#include "IndexedCompositeFrame.h"

#include "../foundation/Resources.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace antcolonysim::ui {
using Byte = std::uint8_t;
using Bytes = std::span<const Byte>;
constexpr std::size_t pixelCount = Opening::width * Opening::height;
constexpr Byte desktopBackground = 7;
constexpr Byte menuBackground = 14;
constexpr Byte menuForeground = 7;
constexpr Byte menuDisabledForeground = 12;

[[noreturn]] inline void invalidResource(const char *detail) {
    throw std::runtime_error(detail);
}

inline unsigned littleWord(Bytes bytes, std::size_t offset) {
    if (offset > bytes.size() || bytes.size() - offset < 2) {
        invalidResource("Truncated opening resource word");
    }
    return bytes[offset] | (static_cast<unsigned>(bytes[offset + 1]) << 8U);
}

inline unsigned bigWord(Bytes bytes, std::size_t offset) {
    const unsigned value = littleWord(bytes, offset);
    return (value >> 8U) | ((value & 0xffU) << 8U);
}

inline std::string nullTerminatedText(Bytes bytes) {
    const auto end = std::ranges::find(bytes, Byte{0});
    if (end == bytes.end()) {
        invalidResource("Unterminated opening resource text");
    }
    return {reinterpret_cast<const char *>(bytes.data()),
            static_cast<std::size_t>(end - bytes.begin())};
}

inline std::vector<Byte> requiredRecord(const Resources &resources, ResourceKind kind, int id) {
    auto record = resources.record(kind, static_cast<std::int16_t>(id));
    if (!record) {
        invalidResource("Missing SimAnt opening resource");
    }
    return std::move(*record);
}

struct Rect {
    std::array<int, 4> edges{};

    int left() const noexcept {
        return edges[0];
    }
    int top() const noexcept {
        return edges[1];
    }
    int right() const noexcept {
        return edges[2];
    }
    int bottom() const noexcept {
        return edges[3];
    }
    bool contains(int x, int y) const noexcept {
        return left() <= x && x < right() && top() <= y && y < bottom();
    }
};

inline std::size_t pixelOffset(int x, int y) {
    return static_cast<std::size_t>(y) * Opening::width + static_cast<std::size_t>(x);
}

inline Rect intersect(Rect a, Rect b) {
    return {{std::max(a.left(), b.left()), std::max(a.top(), b.top()),
             std::min(a.right(), b.right()), std::min(a.bottom(), b.bottom())}};
}

constexpr Rect screen{{0, 0, Opening::width, Opening::height}};

class Canvas {
  public:
    explicit Canvas(Byte background, int width = Opening::width, int height = Opening::height)
        : width_(width), height_(height),
          pixels_(IndexedCompositeFrame::pixelsFor(width, height), background) {
        if (pixels_.empty())
            throw std::invalid_argument("Invalid indexed canvas dimensions.");
    }

    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int height() const noexcept { return height_; }
    [[nodiscard]] Rect bounds() const noexcept { return {{0, 0, width_, height_}}; }
    [[nodiscard]] std::span<const std::uint16_t> displayData() const noexcept { return displayPixels_; }

    void fillDisplay(Rect rectangle, std::uint16_t sample, Byte base) {
        rectangle = intersect(rectangle, bounds());
        if (rectangle.left() >= rectangle.right() || rectangle.top() >= rectangle.bottom())
            return;
        if (displayPixels_.empty())
            displayPixels_.assign(pixels_.begin(), pixels_.end());
        for (int y = rectangle.top(); y < rectangle.bottom(); ++y) {
            const auto at = pixelOffset(rectangle.left(), y);
            const auto length = rectangle.right() - rectangle.left();
            std::fill_n(pixels_.data() + at, length, base);
            std::fill_n(displayPixels_.data() + at, length, sample);
        }
    }

    void fill(Rect rectangle, Byte color, Byte alternate) {
        rectangle = intersect(rectangle, bounds());
        for (int y = rectangle.top(); y < rectangle.bottom(); ++y) {
            for (int x = rectangle.left(); x < rectangle.right(); ++x) {
                write(x, y, ((x ^ y) & 1) == 0 ? color : alternate);
            }
        }
    }

    void fill(Rect rectangle, Byte color) {
        rectangle = intersect(rectangle, bounds());
        if (rectangle.left() >= rectangle.right())
            return;
        for (int y = rectangle.top(); y < rectangle.bottom(); ++y) {
            const auto at = pixelOffset(rectangle.left(), y);
            const auto length = rectangle.right() - rectangle.left();
            std::fill_n(pixels_.data() + at, length, color);
            if (!displayPixels_.empty())
                std::fill_n(displayPixels_.data() + at, length, color);
        }
    }

    void outline(Rect r, int width, Byte color) {
        fill({{r.left(), r.top(), r.right(), r.top() + width}}, color);
        fill({{r.left(), r.bottom() - width, r.right(), r.bottom()}}, color);
        fill({{r.left(), r.top(), r.left() + width, r.bottom()}}, color);
        fill({{r.right() - width, r.top(), r.right(), r.bottom()}}, color);
    }

    void picture(const IndexedPicture &image, int x, int y) { picture(image, x, y, bounds()); }

    void picture(const IndexedPicture &image, int x, int y, Rect clip) {
        const Rect bounds =
            intersect({{x, y, x + image.width, y + image.height}}, intersect(clip, this->bounds()));
        for (int row = bounds.top(); row < bounds.bottom(); ++row) {
            for (int column = bounds.left(); column < bounds.right(); ++column) {
                const auto source =
                    static_cast<std::size_t>(row - y) * static_cast<std::size_t>(image.width) +
                    static_cast<std::size_t>(column - x);
                if (image.opaque.empty() || image.opaque[source] != 0) {
                    write(column, row, image.pixels[source]);
                }
            }
        }
    }

    void pixel(int x, int y, Byte color) {
        if (bounds().contains(x, y)) {
            write(x, y, color);
        }
    }

    const std::vector<Byte> &data() const noexcept {
        return pixels_;
    }
    std::vector<Byte> release() && {
        return std::move(pixels_);
    }

  private:
    void write(int x, int y, Byte color) {
        const auto at = pixelOffset(x, y);
        pixels_[at] = color;
        if (!displayPixels_.empty())
            displayPixels_[at] = color;
    }
    std::size_t pixelOffset(int x, int y) const noexcept {
        return static_cast<std::size_t>(y) * width_ + static_cast<std::size_t>(x);
    }
    int width_, height_;
    std::vector<Byte> pixels_;
    std::vector<std::uint16_t> displayPixels_;
};

// The supplied fonts are Macintosh bitmap strikes. DOS starts drawing at the
// second strike row and uses the low byte of each offset/width word for advance.
class BitmapFont {
  public:
    explicit BitmapFont(std::vector<Byte> bytes) : bytes_(std::move(bytes)) {
        const unsigned fontType = bigWord(bytes_, 0);
        first_ = bigWord(bytes_, 2);
        const unsigned last = bigWord(bytes_, 4);
        maxWidth_ = static_cast<int>(bigWord(bytes_, 6));
        kern_ = static_cast<std::int16_t>(bigWord(bytes_, 8));
        const unsigned rows = bigWord(bytes_, 14);
        rowBytes_ = bigWord(bytes_, 24) * 2U;
        if (last < first_ || last > 255 || rows < 2 || rows > 16 || rowBytes_ == 0 ||
            maxWidth_ == 0) {
            invalidResource("Invalid SimAnt bitmap font header");
        }
        height_ = static_cast<int>(rows) - 1;
        proportional_ = (fontType & 0x2000U) == 0;
        missing_ = last - first_ + 1U;
        const std::size_t count = missing_ + 2U;
        const std::size_t tableOffset = headerSize + rowBytes_ * rows;
        offsets_.reserve(count);
        widths_.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            offsets_.push_back(bigWord(bytes_, tableOffset + i * 2U));
            widths_.push_back(bigWord(bytes_, tableOffset + (count + i) * 2U));
        }
        if (!std::ranges::is_sorted(offsets_) || offsets_.back() > rowBytes_ * 8U ||
            widths_[missing_] == 0xffffU) {
            invalidResource("Invalid SimAnt bitmap font glyph table");
        }
    }

    int height() const noexcept {
        return height_;
    }

    int width(std::string_view text) const {
        int result = 0;
        for (const char character : text) {
            result += advance(glyph(static_cast<Byte>(character)));
        }
        return result;
    }

    void draw(Canvas &canvas, int x, int y, std::string_view text, Byte foreground,
              std::optional<Byte> background) const {
        draw(canvas, x, y, text, foreground, background, canvas.bounds());
    }

    void draw(Canvas &canvas, int x, int y, std::string_view text, Byte foreground,
              std::optional<Byte> background, Rect clip) const {
        const int right = x + width(text);
        clip = intersect(clip, canvas.bounds());
        if (background)
            canvas.fill(intersect({{x, y, right, y + height_}}, clip), *background);
        for (const char character : text) {
            const auto index = glyph(static_cast<Byte>(character));
            const int pen = x + (kern_ < 0 ? 0 : kern_ + static_cast<int>(widths_[index] >> 8U));
            const auto origin = offsets_[index];
            for (unsigned column = origin; column < offsets_[index + 1]; ++column) {
                const int destination = pen + static_cast<int>(column - origin);
                if (destination >= right || destination >= clip.right()) {
                    break;
                }
                for (int row = 0; row < height_; ++row) {
                    if (clip.contains(destination, y + row) && ink(column, row)) {
                        canvas.pixel(destination, y + row, foreground);
                    }
                }
            }
            x += advance(index);
        }
    }

    void drawMenu(Canvas &canvas, int x, int y, std::string_view text, Byte color) const {
        constexpr int cellWidth = 7;
        for (const char character : text) {
            const auto index = glyph(static_cast<Byte>(character));
            const auto origin = offsets_[index];
            const int glyphWidth = static_cast<int>(offsets_[index + 1] - origin);
            const int displayWidth = std::min(cellWidth, glyphWidth);
            for (int column = 0; column < displayWidth; ++column) {
                const auto sample =
                    origin + static_cast<unsigned>(column * glyphWidth / displayWidth);
                for (int row = 0; row < height_; ++row) {
                    if (ink(sample, row)) {
                        canvas.pixel(x + (cellWidth - displayWidth) / 2 + column, y + row, color);
                    }
                }
            }
            x += cellWidth;
        }
    }

  private:
    static constexpr std::size_t headerSize = 26;
    std::vector<Byte> bytes_;
    std::vector<unsigned> offsets_;
    std::vector<unsigned> widths_;
    std::size_t rowBytes_ = 0;
    unsigned first_ = 0;
    unsigned missing_ = 0;
    int height_ = 0;
    int maxWidth_ = 0;
    int kern_ = 0;
    bool proportional_ = false;

    std::size_t glyph(Byte character) const {
        const unsigned index = static_cast<unsigned>(character) - first_;
        return index < missing_ && widths_[index] != 0xffffU ? index : missing_;
    }

    int advance(std::size_t index) const {
        return (proportional_ ? static_cast<int>(widths_[index] & 0xffU) : maxWidth_) +
               (kern_ < 0 ? 1 : 0);
    }

    bool ink(unsigned column, int row) const {
        const auto source =
            headerSize + static_cast<std::size_t>(row + 1) * rowBytes_ + column / 8U;
        return (bytes_[source] & (0x80U >> (column % 8U))) != 0;
    }
};

struct WindowObject {
    enum class Type : Byte {
        FilledOutline = 0,
        Hotspot = 1,
        Fill = 2,
        Picture = 6,
        Text = 9,
        Label = 12,
        Outline = 15,
        Title = 18
    };
    Type type{};
    unsigned flags = 0;
    Byte color = 0;
    std::array<int, 4> offsets{};
    std::array<unsigned, 4> references{};
    std::array<unsigned, 4> anchors{};
    unsigned borderWidth = 0;
    std::int16_t pictureId = 0;
    std::string text;
    Rect rect;

    bool visible() const noexcept {
        return (flags & 0x1U) != 0;
    }
    bool selectable() const noexcept {
        return (flags & 0x2U) != 0;
    }
};

namespace detail {

inline std::vector<WindowObject> decodeWindow(Bytes bytes, int id,
                                              const std::array<int, 4> &arguments) {
    constexpr std::size_t headerSize = 44;
    constexpr std::size_t objectHeaderSize = 40;
    const auto count = littleWord(bytes, 12);
    std::size_t cursor = headerSize + count * 4U;
    if (count == 0 || count > 255 || cursor > bytes.size()) {
        invalidResource("Invalid SimAnt opening window header");
    }

    std::vector<WindowObject> objects(count);
    for (auto &object : objects) {
        if (bytes.size() - cursor < objectHeaderSize) {
            invalidResource("Truncated SimAnt opening window object");
        }
        const auto size = littleWord(bytes, cursor + 34);
        if (size < objectHeaderSize || size > bytes.size() - cursor) {
            invalidResource("Invalid SimAnt opening window object size");
        }
        const auto wire = bytes.subspan(cursor, size);
        object.type = static_cast<WindowObject::Type>(wire[33]);
        object.flags = littleWord(wire, 36);
        object.color = wire[38];
        for (std::size_t edge = 0; edge < 4; ++edge) {
            object.offsets[edge] = static_cast<std::int16_t>(littleWord(wire, 8 + edge * 2));
            object.references[edge] = littleWord(wire, 16 + edge * 2);
            object.anchors[edge] = littleWord(wire, 24 + edge * 2);
        }
        switch (object.type) {
        case WindowObject::Type::FilledOutline:
        case WindowObject::Type::Outline:
            if (wire.size() < objectHeaderSize + 1) {
                invalidResource("Missing SimAnt opening border width");
            }
            object.borderWidth = wire[40];
            break;
        case WindowObject::Type::Picture:
            object.pictureId = static_cast<std::int16_t>(littleWord(wire, 40));
            break;
        case WindowObject::Type::Text:
            if (wire.size() < 43) {
                invalidResource("Unsupported SimAnt opening text font");
            }
            object.text = nullTerminatedText(wire.subspan(42));
            break;
        case WindowObject::Type::Title:
            if (wire.size() < 47) {
                invalidResource("Truncated SimAnt window title");
            }
            object.text = nullTerminatedText(wire.subspan(46));
            break;
        case WindowObject::Type::Hotspot:
        case WindowObject::Type::Fill:
            break;
        default:
            break; // Content-specific handlers own the other object types.
        }
        cursor += size;
    }

    constexpr std::size_t edgesPerObject = 4;
    const auto edgeCount = count * edgesPerObject;
    struct AnchorLinks {
        std::size_t firstDependent;
        std::size_t nextDependent;
    };
    std::vector<AnchorLinks> links(edgeCount, {edgeCount, edgeCount});
    std::vector<std::size_t> ready;
    ready.reserve(edgeCount);
    const auto resolve = [&](std::size_t slot, int base) {
        auto &object = objects[slot / edgesPerObject];
        const auto edge = slot % edgesPerObject;
        const auto value = std::int64_t{base} + object.offsets[edge];
        if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max()) {
            invalidResource("SimAnt opening window coordinate out of range");
        }
        object.rect.edges[edge] = static_cast<int>(value);
        ready.push_back(slot);
    };

    for (std::size_t slot = 0; slot < edgeCount; ++slot) {
        const auto &object = objects[slot / edgesPerObject];
        const auto edge = slot % edgesPerObject;
        const auto mode = object.anchors[edge];
        const auto reference = object.references[edge];
        const auto target = reference & 0xffU;
        if (mode == 0) {
            resolve(slot, 0);
        } else if (mode == 5 && reference < arguments.size()) {
            resolve(slot, arguments[reference]);
        } else if (mode >= 1 && mode <= edgesPerObject && static_cast<int>(reference >> 8U) == id &&
                   target < objects.size()) {
            const auto source = target * edgesPerObject + mode - 1U;
            links[slot].nextDependent = std::exchange(links[source].firstDependent, slot);
        } else {
            invalidResource("Invalid SimAnt opening window anchor");
        }
    }

    // Resolve each edge from its raw source coordinate before normalizing any rectangle.
    for (std::size_t index = 0; index < ready.size(); ++index) {
        const auto slot = ready[index];
        const auto base = objects[slot / edgesPerObject].rect.edges[slot % edgesPerObject];
        for (auto dependent = links[slot].firstDependent; dependent != edgeCount;
             dependent = links[dependent].nextDependent) {
            resolve(dependent, base);
        }
    }
    if (ready.size() != edgeCount) {
        invalidResource("Cyclic SimAnt opening window anchors");
    }
    for (auto &object : objects) {
        auto &r = object.rect.edges;
        if (r[0] > r[2]) {
            std::swap(r[0], r[2]);
        }
        if (r[1] > r[3]) {
            std::swap(r[1], r[3]);
        }
    }
    return objects;
}

} // namespace detail

inline std::vector<WindowObject> readWindow(const Resources &resources, int id,
                                            std::array<int, 4> arguments = {}) {
    const auto bytes = requiredRecord(resources, ResourceKind::Window, id);
    return detail::decodeWindow(bytes, id, arguments);
}

struct WindowColor {
    Byte foreground;
    Byte background;
    Byte alternate;
};

inline WindowColor windowColor(Bytes colors, Byte row) {
    const auto offset = static_cast<std::size_t>(row) * 6;
    if (offset >= colors.size() || colors.size() - offset < 6) {
        invalidResource("Invalid SimAnt opening window color");
    }
    return {colors[offset], colors[offset + 2], colors[offset + 3]};
}

inline void drawWindow(Canvas &canvas, const Resources &resources,
                       const std::vector<WindowObject> &objects, Bytes colors,
                       const BitmapFont &dialogFont) {
    for (const auto &object : objects) {
        if (!object.visible()) {
            continue;
        }
        const auto color = windowColor(colors, object.color);
        switch (object.type) {
        case WindowObject::Type::FilledOutline:
        case WindowObject::Type::Fill:
            canvas.fill(object.rect, color.background, color.alternate);
            if (object.type == WindowObject::Type::Fill) {
                break;
            }
            [[fallthrough]];
        case WindowObject::Type::Outline:
            canvas.outline(object.rect, static_cast<int>(object.borderWidth), color.foreground);
            break;
        case WindowObject::Type::Picture:
            canvas.picture(resources.picture(object.pictureId), object.rect.left(),
                           object.rect.top(), objects.front().rect);
            break;
        case WindowObject::Type::Text: {
            const int x = std::max(
                object.rect.left(),
                (object.rect.left() + object.rect.right() - dialogFont.width(object.text)) / 2);
            const int y = (object.rect.top() + object.rect.bottom() - dialogFont.height()) / 2;
            dialogFont.draw(canvas, x, y, object.text, color.foreground, color.background);
            break;
        }
        default:
            break;
        }
    }
}

inline std::vector<std::string> stringList(const Resources &resources, int id) {
    const auto bytes = requiredRecord(resources, ResourceKind::Strings, id);
    const auto count = bigWord(bytes, 0);
    std::vector<std::string> values;
    std::size_t pos = 2;
    for (unsigned i = 0; i < count; ++i) {
        if (pos >= bytes.size())
            invalidResource("Truncated SimAnt string list");
        const auto length = bytes[pos++];
        if (length > bytes.size() - pos)
            invalidResource("Truncated SimAnt string");
        values.emplace_back(reinterpret_cast<const char *>(bytes.data() + pos), length);
        pos += length;
    }
    return values;
}

inline std::size_t menuPointer(Bytes menu, std::size_t offset) {
    const auto value = littleWord(menu, offset) | (littleWord(menu, offset + 2U) << 16U);
    if (value >= menu.size()) {
        invalidResource("Invalid SimAnt opening menu pointer");
    }
    return value;
}

inline Canvas desktop(const Resources &resources, const BitmapFont &menuFont) {
    constexpr int menuHeight = 17;
    constexpr int characterWidth = 7;
    constexpr int spacing = 3;
    Canvas canvas(desktopBackground);
    canvas.fill({{0, 0, Opening::width, menuHeight}}, menuBackground);
    const auto menu = requiredRecord(resources, ResourceKind::Menu, 0);
    int x = 0;
    for (std::size_t entry = menuPointer(menu, 0); entry != 0 && entry < menu.size(); entry += 4) {
        const auto offset = menuPointer(menu, entry);
        if (offset == 0) {
            break;
        }
        auto name = nullTerminatedText(Bytes(menu).subspan(offset));
        if (name.empty()) {
            invalidResource("Empty SimAnt opening menu title");
        }
        const auto state = static_cast<Byte>(name.front());
        name.front() = static_cast<char>(state & 0x7fU);
        menuFont.drawMenu(canvas, x, 1, name,
                          (state & 0x80U) == 0 ? menuForeground : menuDisabledForeground);
        x += (static_cast<int>(name.size()) + spacing) * characterWidth;
    }
    return canvas;
}

} // namespace antcolonysim::ui
