#pragma once

#include "GuiResources.h"
#include "../foundation/InfoCard.h"

#include <functional>

namespace antcolonysim {

struct CardViewport {
    int originX{}, originY{};
    ui::Rect clip = ui::screen;
    int textOffset{};
};

struct CardPaint {
    const ui::BitmapFont &bodyFont;
    const ui::BitmapFont *emphasisFont = nullptr;
    std::uint16_t emphasisFace = 0x100;
    ui::Byte foreground{}, emphasisForeground{};
    std::optional<ui::Byte> background;
};

// Resolved values must remain valid for the paint operation. A null pointer skips an entry.
using CardImageResolver = std::function<const IndexedPicture *(std::int16_t)>;
using CardTextResolver = std::function<const CardText *(std::int16_t)>;

// Returns the largest scroll range among the card's text frames.
int drawCardContent(ui::Canvas &canvas, std::span<const CardEntry> entries, CardViewport viewport,
                    const CardPaint &paint, const CardImageResolver &image,
                    const CardTextResolver &text);

// Return the first line position after the painted text, bounded by the frame's bottom.
int drawCardText(ui::Canvas &canvas, const CardText &text, ui::Rect frame, ui::Rect clip,
                 const CardPaint &paint, int textOffset = 0);

[[nodiscard]] int cardTextHeight(const CardText &text, std::int64_t width, const CardPaint &paint);

[[nodiscard]] std::optional<std::int16_t> cardLinkAt(std::span<const CardEntry> entries,
                                                     CardViewport viewport, int x, int y) noexcept;

} // namespace antcolonysim
