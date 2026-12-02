#pragma once

#include "GuiResources.h"
#include "YardView.h"
#include "../foundation/YardArtLayout.h"

#include <functional>

namespace antcolonysim {

class QuickGame;

class YardPanel {
  public:
    enum class Intent { None, ShowEdit, ReturnToMap, ShowSurfaceMap, Help };

    struct Layout {
        const std::vector<ui::WindowObject> &objects;
        GridPoint windowOrigin;
        ui::Rect client;
        [[nodiscard]] ui::Rect object(std::size_t number) const;
        [[nodiscard]] bool compact() const;
        [[nodiscard]] Layout archiveLayout() const;
        [[nodiscard]] ui::Rect archiveDisplay() const;
        [[nodiscard]] ui::Rect automaticMating() const;
    };
    struct Colors {
        ui::Byte grey, ink, red, blue;
    };
    using Picture = std::function<const IndexedPicture &(int)>;

    YardPanel(const ui::BitmapFont &font, Colors colors);
    void setArtLayout(const std::optional<YardArtLayout> &art) noexcept;
    void reset() noexcept;
    void setMode(int mode) noexcept;
    [[nodiscard]] int mode() const noexcept { return static_cast<int>(view_); }
    [[nodiscard]] Intent click(QuickGame &game, const Layout &layout, int x, int y);
    void draw(ui::Canvas &canvas, const QuickGame &game, const Layout &layout,
              const Picture &image) const;

  private:
    enum class View { Outdoor, Indoor, Colonies, Population };
    const ui::BitmapFont &font_;
    Colors colors_;
    YardArtLayout art_;
    View view_{};
    bool placingQueen_{}, watchingFlight_{};
    std::string_view message_;

    void centered(ui::Canvas &canvas, ui::Rect rect, std::string_view text) const;
    void drawMatingControls(ui::Canvas &canvas, const QuickGame &game, const Layout &layout,
                            const IndexedPicture &footer) const;
    void drawArchive(ui::Canvas &canvas, const QuickGame &game, const Layout &layout,
                     const Picture &image) const;
    [[nodiscard]] Intent clickArchive(QuickGame &game, const Layout &layout, int x, int y);
    void action(QuickGame &game, int control);
    [[nodiscard]] Intent selectPatch(QuickGame &game, GridPoint at);
};

} // namespace antcolonysim
