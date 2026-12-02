#pragma once

#include "CardViewer.h"

#include <map>

namespace antcolonysim {

// Owns the open document, history, popup, and scroll state. The desktop owns focus
// and supplies the current content and window rectangles for each paint or click.
class InfoPanel {
  public:
    struct Colors {
        ui::Byte paper, ink, emphasis;
    };

    InfoPanel(const Resources &resources, const ui::BitmapFont &body, Colors colors);

    [[nodiscard]] std::optional<std::string_view> title();
    void draw(ui::Canvas &canvas, ui::Rect document, ui::Rect client);
    void click(ui::Rect document, ui::Rect client, int x, int y);
    bool scroll(int delta);
    bool key(int key);

  private:
    const Resources &resources_;
    const ui::BitmapFont &body_;
    ui::BitmapFont emphasis_;
    Colors colors_;
    std::vector<std::int16_t> history_{128};
    std::optional<InfoCard> card_;
    std::optional<CardText> popup_;
    int textOffset_{}, textLimit_{}, popupOffset_{}, popupLimit_{};
    std::map<std::int16_t, std::optional<IndexedPicture>> images_;
    std::map<std::int16_t, std::optional<IndexedPicture>> readableArt_;
    std::map<std::int16_t, std::optional<CardText>> text_;
    std::map<std::int16_t, std::string> linkTitles_;

    const IndexedPicture *picture(std::int16_t id);
    const CardText *text(std::int16_t id);
    std::string_view linkTitle(std::int16_t target);
    void drawMissingLinks(ui::Canvas &canvas, ui::Rect document, ui::Rect clip);
    void drawPopup(ui::Canvas &canvas, ui::Rect document, ui::Rect clip, const CardPaint &paint);
};

} // namespace antcolonysim
