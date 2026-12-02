#pragma once

#include "GuiResources.h"

#include <functional>

namespace antcolonysim {

class QuickGame;

class ColonyStatusPanel {
  public:
    enum class View { Status, QuickResult, FullResult };
    enum class Intent { None, Close, Continue };

    struct Layout {
        ui::Rect client, close;
        std::function<ui::Rect(int)> object;
    };
    struct Colors { ui::Byte paper, ink; };

    ColonyStatusPanel(const Resources &resources, const ui::BitmapFont &font, Colors colors);
    void draw(ui::Canvas &canvas, const QuickGame &game, View view, const Layout &layout,
              const std::vector<std::string> &scenarioNames, std::string_view dismissPrompt) const;
    [[nodiscard]] Intent click(View view, const Layout &layout, int x, int y, bool secondary) const;
    [[nodiscard]] Intent key(View view, int key) const noexcept;

  private:
    const ui::BitmapFont &font_;
    Colors colors_;
    std::vector<std::string> scoreStrings_, ratings_;

    static ui::Rect continueButton(View view, const Layout &layout);
    void centered(ui::Canvas &canvas, ui::Rect rect, std::string_view text) const;
};

} // namespace antcolonysim
