#include "ColonyStatusPanel.h"
#include "QuickGame.h"

#include <algorithm>

namespace antcolonysim {
namespace {
using namespace ui;

constexpr std::string_view continueText = "Continue to scenarios";
constexpr std::string_view reimportText = "Reimport game data";
}

ColonyStatusPanel::ColonyStatusPanel(const Resources &resources, const BitmapFont &font, Colors colors)
    : font_(font), colors_(colors), scoreStrings_(stringList(resources, 1800)),
      ratings_(stringList(resources, 1900)) {}

ui::Rect ColonyStatusPanel::continueButton(View view, const Layout &layout) {
    if (view != View::FullResult)
        return layout.object(12);
    const auto r = layout.client;
    return {{r.left() + 42, r.bottom() - 32, r.right() - 42, r.bottom() - 9}};
}

ColonyStatusPanel::Intent ColonyStatusPanel::click(View view, const Layout &layout, int x, int y,
                                                   bool secondary) const {
    if (view == View::Status)
        return Intent::Close;
    if (view == View::FullResult ||
        (!secondary && (continueButton(view, layout).contains(x, y) || layout.close.contains(x, y))))
        return Intent::Continue;
    return Intent::None;
}

ColonyStatusPanel::Intent ColonyStatusPanel::key(View view, int key) const noexcept {
    if (view == View::FullResult || (view == View::QuickResult && (key == 13 || key == 27)))
        return Intent::Continue;
    return Intent::None;
}

void ColonyStatusPanel::centered(Canvas &canvas, Rect r, std::string_view text) const {
    font_.drawMenu(canvas,
                   std::max(r.left(), (r.left() + r.right() - static_cast<int>(text.size()) * 7) / 2),
                   (r.top() + r.bottom() - font_.height()) / 2, text, colors_.ink);
}

void ColonyStatusPanel::draw(Canvas &canvas, const QuickGame &game, View view, const Layout &layout,
                             const std::vector<std::string> &scenarioNames,
                             std::string_view dismissPrompt) const {
    const auto [scores, total] = game.statusScore();
    const bool full = game.mode() == GameMode::Full;
    const bool sandbox = game.mode() == GameMode::Experimental;
    const auto field = [&](int number, std::string_view value) {
        centered(canvas, layout.object(number), value);
    };

    if (view != View::FullResult) {
        for (std::size_t i = 0; i < scores.size(); ++i)
            field(static_cast<int>(i) + 2,
                  i < 4 || full ? std::to_string(scores[i] / Nourishment::unitsPerPoint) + "%" : scoreStrings_.at(16));
    }
    if (view != View::Status) {
        if (view == View::FullResult) {
            field(2, scenarioNames.at(2));
            if (total) {
                field(3, std::to_string(total->overall));
                field(4, ratings_.at(total->rating));
            } else
                field(4, reimportText);
            const auto button = continueButton(view, layout);
            canvas.fill(button, colors_.paper);
            canvas.outline(button, 1, colors_.ink);
            centered(canvas, button, continueText);
            return;
        }
        if (total)
            field(10, "Rating: " + ratings_.at(total->rating));
    } else {
        constexpr std::array<unsigned, 4> names{1, 0, 2, 3};
        field(10, sandbox ? scoreStrings_.at(17)
                          : scoreStrings_.at(13) +
                                scenarioNames.at(names.at(static_cast<unsigned>(game.mode()))) +
                                scoreStrings_.at(14));
    }
    if (sandbox)
        field(11, scoreStrings_.at(18));
    else if (total)
        field(11, std::to_string(total->overall));
    else
        field(11, reimportText);
    field(12, view == View::QuickResult ? continueText : dismissPrompt);
}

} // namespace antcolonysim
