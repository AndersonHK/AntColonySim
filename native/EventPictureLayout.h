#pragma once

#include "EventPictures.h"
#include "GuiResources.h"

namespace antcolonysim {

// Layout of the legacy picture-and-text archive window.
struct EventPictures::PictureTextLayout {
    PictureTextLayout(const Resources &resources, const IndexedPicture &picture,
                      const std::vector<std::string> &lines, const ui::BitmapFont &font,
                      int width, int height);
    void draw(ui::Canvas &canvas, const Resources &resources, const ui::BitmapFont &font,
              const ui::BitmapFont &buttonFont) const;

    std::vector<ui::WindowObject> objects;
    std::vector<ui::Byte> colors;
    struct CaptionRow {
        std::string_view label;
        int width;
    };
    std::vector<CaptionRow> captions;
    ui::Rect content;
    int firstCaptionY{};
    ui::WindowColor textColor{};
    ui::Rect clip{};
    GridPoint pictureOrigin{};
    int width, height;
};

inline EventPictures::PictureTextLayout::PictureTextLayout(const Resources &resources,
                                                           const IndexedPicture &picture,
                                                           const std::vector<std::string> &lines,
                                                           const ui::BitmapFont &font, int canvasWidth,
                                                           int canvasHeight)
    : width(canvasWidth), height(canvasHeight) {
    // The archive window expands the content box with its frame and button.
    // The caption column determines the width; a wider illustration may reach
    // beyond that column and is clipped to the archive's picture area.
    constexpr int gutter = 8, afterPicture = 2;
    int column = 50;
    captions.reserve(lines.size());
    for (const auto &line : lines) {
        const auto &row = captions.emplace_back(CaptionRow{line, font.width(line)});
        column = std::max(column, row.width);
    }
    const auto centeredExtent = [](int available, std::int64_t requested, int frameMargin) {
        const auto extent =
            static_cast<int>(std::min<std::int64_t>(requested, available - frameMargin));
        const auto start = (available - extent) / 2;
        return std::pair{start, start + extent};
    };
    const auto [left, right] =
        centeredExtent(width, std::int64_t{column} + gutter, 10);
    const auto [top, bottom] =
        centeredExtent(height,
                       std::int64_t{picture.height} + afterPicture + gutter +
                           static_cast<std::int64_t>(captions.size()) * font.height(),
                       8);
    content = {{left, top, right, bottom}};
    objects = ui::readWindow(resources, 30, content.edges);
    colors = ui::requiredRecord(resources, ResourceKind::Window, 0x81);

    const auto &body = objects.at(1).rect;
    textColor = ui::windowColor(colors, objects.at(1).color);
    clip = {{body.left(), body.top(), body.right(), objects.at(2).rect.top()}};
    pictureOrigin = {(left + right - picture.width) / 2, top};
    firstCaptionY = top + picture.height + afterPicture;
}

inline void EventPictures::PictureTextLayout::draw(ui::Canvas &canvas, const Resources &resources,
                                                   const ui::BitmapFont &font,
                                                   const ui::BitmapFont &buttonFont) const {
    ui::drawWindow(canvas, resources, objects, colors, buttonFont);
    auto y = firstCaptionY;
    for (const auto &row : captions) {
        if (y >= clip.bottom())
            break;
        const int x = std::max(content.left(), (content.left() + content.right() - row.width) / 2);
        font.draw(canvas, x, y, row.label, textColor.foreground, textColor.background,
                  objects.at(1).rect);
        y += font.height();
    }
}

} // namespace antcolonysim
