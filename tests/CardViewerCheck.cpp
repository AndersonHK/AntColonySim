#include "../native/CardViewer.h"

#include <array>
#include <stdexcept>

namespace {

using namespace antcolonysim;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

ui::BitmapFont font(unsigned advance) {
    std::vector<ui::Byte> bytes(42);
    const auto word = [&](std::size_t offset, unsigned value) {
        bytes[offset] = static_cast<ui::Byte>(value >> 8);
        bytes[offset + 1] = static_cast<ui::Byte>(value);
    };
    word(0, 0x2000);
    word(2, 'A');
    word(4, 'A');
    word(6, advance);
    word(14, 2);
    word(24, 1);
    bytes[28] = 0x80;
    word(32, 1);
    word(34, 2);
    word(36, advance);
    word(38, advance);
    return ui::BitmapFont(std::move(bytes));
}

ui::Byte pixelAt(const ui::Canvas &canvas, int x, int y) {
    return canvas.data()[ui::pixelOffset(x, y)];
}

} // namespace

void checkCardViewer() {
    using namespace antcolonysim;
    const auto body = font(2);
    const auto emphasis = font(3);
    constexpr std::uint16_t emphasisFace = 0x100;
    const CardPaint paint{body, &emphasis, emphasisFace, 8, 12, std::nullopt};

    CardStyleRun normal{};
    CardStyleRun highlighted{};
    highlighted.offset = 1;
    highlighted.face = emphasisFace;
    CardStyleRun reset{};
    reset.offset = 2;
    const CardText paragraph{"AA A\r\nA", {normal, highlighted, reset}};
    ui::Canvas textCanvas(3);
    const int end =
        drawCardText(textCanvas, paragraph, {{10, 20, 15, 25}}, {{11, 20, 15, 25}}, paint);
    require(end == 23 && pixelAt(textCanvas, 12, 20) == 12 && pixelAt(textCanvas, 10, 20) == 3 &&
                pixelAt(textCanvas, 11, 21) == 3 && pixelAt(textCanvas, 10, 23) == 3,
            "Viewer wrapping, emphasis or text clipping failed");

    ui::Canvas fullyVisible(3);
    const int wrapped =
        drawCardText(fullyVisible, {"AA  \r\nA", {}}, {{10, 20, 14, 25}}, ui::screen, paint);
    require(wrapped == 22 && pixelAt(fullyVisible, 10, 20) == 8 &&
                pixelAt(fullyVisible, 12, 20) == 8 && pixelAt(fullyVisible, 10, 21) == 8 &&
                pixelAt(fullyVisible, 10, 22) == 3,
            "Whitespace wrapping added a blank line before CRLF");

    const IndexedPicture bitmap{3, 2, {1, 2, 4, 5, 6, 7}, {1, 0, 1, 1, 1, 1}};
    const CardText text{"A", {}};
    const std::array<CardEntry, 4> entries{
        CardImage{7, {0, 0, 3, 2}, {{{0, 0, 3, 2}, 10}}},
        CardImage{8, {1, 0, 4, 2}, {{{1, 0, 3, 1}, -11}}},
        CardTextFrame{{1, 1, 3, 3}, {123, 123}},
        CardTextFrame{{1, 5, 3, 7}, {456}},
    };
    const CardViewport viewport{100, 40, {{101, 40, 103, 43}}};
    ui::Canvas canvas(3);
    drawCardContent(
        canvas, entries, viewport, paint,
        [&](std::int16_t id) { return id == 7 ? &bitmap : nullptr; },
        [&](std::int16_t id) { return id == 123 ? &text : nullptr; });
    require(pixelAt(canvas, 100, 40) == 3 && pixelAt(canvas, 101, 40) == 3 &&
                pixelAt(canvas, 102, 40) == 4 && pixelAt(canvas, 101, 41) == 8 &&
                pixelAt(canvas, 102, 41) == 7 && pixelAt(canvas, 101, 42) == 8,
            "Viewer image mask, caller clip or text frame paint order failed");
    require(
        !cardLinkAt(entries, viewport, 100, 40) && cardLinkAt(entries, viewport, 101, 40) == -11 &&
            cardLinkAt(entries, viewport, 101, 41) == 10 && !cardLinkAt(entries, viewport, 103, 40),
        "Viewer hit testing lost clip ownership, entry order or signed target ID");

    const CardText normalLines{"AAA\nA", {}};
    const CardText emphasizedLine{"A", {{0, 0, 0, 0, emphasisFace}}};
    const std::array<CardEntry, 2> scrollable{
        CardImage{7, {0, 0, 3, 1}, {{{0, 0, 3, 1}, 10}}},
        CardTextFrame{{1, 1, 7, 3}, {20, 21}},
    };
    const auto imageResolver = [&](std::int16_t) { return &bitmap; };
    const auto textResolver = [&](std::int16_t id) {
        return id == 20 ? &normalLines : &emphasizedLine;
    };
    CardViewport region{100, 40, {{100, 40, 110, 45}}};
    ui::Canvas top(3), bottom(3);
    require(cardTextHeight(normalLines, 6, paint) == 2 &&
                drawCardContent(top, scrollable, region, paint, imageResolver, textResolver) == 1,
            "Text layout height did not include all blocks in the scroll range");
    region.textOffset = 99;
    require(drawCardContent(bottom, scrollable, region, paint, imageResolver, textResolver) == 1 &&
                pixelAt(top, 103, 41) == 8 && pixelAt(bottom, 103, 41) == 3 &&
                pixelAt(bottom, 101, 42) == 12 && pixelAt(bottom, 101, 43) == 3 &&
                pixelAt(bottom, 100, 40) == pixelAt(top, 100, 40) &&
                cardLinkAt(scrollable, region, 101, 40) == 10,
            "Clamped scroll failed to reveal styled overflow or moved the card link");
}
