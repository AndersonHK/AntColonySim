#include "YardPanel.h"
#include "QuickGame.h"
#include "../foundation/MapProjection.h"

#include <algorithm>

namespace antcolonysim {
namespace {
using namespace ui;
using Side = Nest::Colony;

enum Control : int {
    Viewport = 2, Background = 3, Footer = 4, Prompt = 5, Map = 7, AlternatePicture = 8,
    ColonyMap = 9, PopulationMap = 10, Mate = 11, QueenCount = 12, Automatic = 13,
    Manual = 14, Place = 16, Help = 17, BlackCount = 18, RedCount = 19, DiagramTop = 20
};

constexpr std::string_view siteInstructions =
    "Choose a patch without black ants within three rows and columns.";
constexpr int queenLift = 6;

void drawAutoMateLabel(Canvas &canvas, Rect button, Byte color, bool pressed) {
    using Glyph = std::array<unsigned, 7>;
    constexpr Glyph a{2, 5, 5, 7, 5, 5, 5}, u{5, 5, 5, 5, 5, 5, 7},
                    t{7, 2, 2, 2, 2, 2, 2}, o{7, 5, 5, 5, 5, 5, 7},
                    m{5, 7, 7, 5, 5, 5, 5}, e{7, 4, 4, 6, 4, 4, 7};
    constexpr std::array letters{a, u, t, o, m, a, t, e};
    constexpr int width = 33;
    int x = (button.left() + button.right() - width) / 2 + static_cast<int>(pressed);
    const int y = (button.top() + button.bottom() - static_cast<int>(a.size())) / 2 +
                  static_cast<int>(pressed);
    for (std::size_t i = 0; i < letters.size(); ++i) {
        if (i == 4) x += 2;
        for (std::size_t row = 0; row < letters[i].size(); ++row)
            for (int col = 0; col < 3; ++col)
                if (letters[i][row] & (4u >> col))
                    canvas.pixel(x + col, y + static_cast<int>(row), color);
        x += 4;
    }
}

constexpr YardArtLayout basicYardArt() {
    // The fallback functions on early prepared data. Size its marks from the hit grid.
    const auto [left, top] = YardProjection::patchInset();
    const auto [width, height] = YardProjection::patchExtent();
    const int margin = 2;
    const int markerWidth = width - margin * 2;
    const int markerHeight = height - margin * 2;
    const int x = left + margin;
    const int y = top + margin;
    const std::array<GridPoint, 4> marker{{{x, y}, {x + markerWidth, y},
                                          {x + markerWidth - markerHeight, y + markerHeight},
                                          {x - markerHeight, y + markerHeight}}};
    const int barWidth = markerWidth / 3;
    return {marker, {left + width / 2, top - height * 2},
            x, x + markerWidth / 2, top + height / 2, barWidth, barWidth,
            14, 0, Opening::width / 2, Opening::height / 3};
}
}

YardPanel::YardPanel(const ui::BitmapFont &font, Colors colors)
    : font_(font), colors_(colors), art_(basicYardArt()) {}

void YardPanel::setArtLayout(const std::optional<YardArtLayout> &art) noexcept {
    art_ = art.value_or(basicYardArt());
}

ui::Rect YardPanel::Layout::object(std::size_t number) const {
    const auto &frame = objects.front().rect;
    const auto &bounds = objects.at(number).rect;
    const int dx = windowOrigin.x - frame.left(), dy = windowOrigin.y - frame.top();
    return {{bounds.left() + dx, bounds.top() + dy, bounds.right() + dx, bounds.bottom() + dy}};
}

ui::Rect YardPanel::Layout::automaticMating() const {
    const auto count = object(QueenCount);
    const int top = count.bottom() - queenLift + 2;
    return {{count.left() - 2, top, count.right() + 2, top + 15}};
}

bool YardPanel::Layout::compact() const {
    const auto frame = object(0);
    return frame.right() > client.right() || frame.bottom() > client.bottom();
}

YardPanel::Layout YardPanel::Layout::archiveLayout() const {
    const auto frame = object(0);
    return {objects, {0, 0}, {{0, client.top() - frame.top(), frame.right() - frame.left(),
                               object(Footer).bottom() - frame.top()}}};
}

ui::Rect YardPanel::Layout::archiveDisplay() const {
    const auto archive = archiveLayout().client;
    constexpr int inset = 2;
    const int width = archive.right() - archive.left(), height = archive.bottom() - archive.top();
    const int availableWidth = client.right() - client.left() - 2 * inset;
    const int availableHeight = client.bottom() - client.top() - inset;
    const int projectedWidth = std::min(availableWidth, availableHeight * width / height);
    const int projectedHeight = projectedWidth * height / width;
    const int left = (client.left() + client.right() - projectedWidth) / 2;
    const int bottom = client.bottom() - inset;
    return {{left, bottom - projectedHeight, left + projectedWidth, bottom}};
}

void YardPanel::reset() noexcept {
    view_ = View::Outdoor;
    placingQueen_ = false;
    watchingFlight_ = false;
    message_ = {};
}

void YardPanel::setMode(int mode) noexcept {
    view_ = static_cast<View>(std::clamp(mode, 0, 3));
}

void YardPanel::action(QuickGame &game, int control) {
    watchingFlight_ = false;
    placingQueen_ = false;
    if (game.mode() != GameMode::Full) {
        message_ = "Mating flights and new colonies are available in Full Game.";
    } else if (control == Mate) {
        if (game.foundingQueen())
            message_ = "Found your nest and choose Start Brood first.";
        else if (!game.simulation().census(Side::Black).queenAlive)
            message_ = "The colony has lost its resident queen.";
        else if (game.yard().swarmTurns()) {
            watchingFlight_ = true;
            message_ = "Mating flight in progress. Watch the Queens counter.";
        } else if (game.mate()) {
            watchingFlight_ = true;
            message_ = "Mating flight started. Watch the Queens counter.";
        } else {
            message_ = "Open Window > Caste and raise Breeders before choosing Mate.";
        }
    } else if (control == Automatic || control == Manual) {
        game.setAutomaticPlacement(control == Automatic);
        message_ = control == Automatic ? "Stored queens will settle nearby patches automatically."
                                        : "Manual placement: when a queen is ready, choose Place.";
    } else if (!game.yard().queens()) {
        message_ = "No stored queens. Raise breeders and start a mating flight.";
    } else {
        game.setAutomaticPlacement(false);
        placingQueen_ = true;
        view_ = View::Colonies;
        message_ = siteInstructions;
    }
}

YardPanel::Intent YardPanel::selectPatch(QuickGame &game, GridPoint at) {
    if (placingQueen_) {
        if (game.placeQueen(at.x, at.y)) {
            placingQueen_ = false;
            message_ = "Colony founded. Transfer once it has black brood or workers.";
        } else if (!game.yard().queens()) {
            placingQueen_ = false;
            message_ = "There are no stored queens left to place.";
        } else {
            message_ = siteInstructions;
        }
        return Intent::None;
    }
    watchingFlight_ = false;
    if (game.transferPatch(at.x, at.y)) {
        message_ = {};
        return Intent::ShowEdit;
    }
    if (at == game.yard().current())
        message_ = "This is your current patch.";
    else if (game.yard().canTransfer(at.x, at.y))
        message_ = "No black egg or ant is available in that patch.";
    else
        message_ = "Transfer requires an established black colony.";
    return Intent::None;
}

YardPanel::Intent YardPanel::click(QuickGame &game, const Layout &layout, int x, int y) {
    if (layout.compact()) {
        const auto archive = layout.archiveLayout();
        const MapProjection projection(layout.archiveDisplay().edges, archive.client.right(),
                                       archive.client.bottom() - archive.client.top());
        if (const auto at = projection.cellAt({x, y}))
            return clickArchive(game, archive, at->x, at->y + archive.client.top());
        return Intent::None;
    }
    return clickArchive(game, layout, x, y);
}

YardPanel::Intent YardPanel::clickArchive(QuickGame &game, const Layout &layout, int x, int y) {
    if (game.mode() == GameMode::Full && layout.automaticMating().contains(x, y)) {
        game.setAutomaticMating(!game.automaticMating());
        return Intent::None;
    }
    int hit = -1;
    for (std::size_t i = layout.objects.size(); i-- > 2;) {
        if (layout.objects[i].selectable() && layout.object(i).contains(x, y)) {
            hit = static_cast<int>(i);
            break;
        }
    }

    if (hit == Mate || hit == Automatic || hit == Manual || hit == Place) {
        action(game, hit);
        return Intent::None;
    }
    const auto view = layout.object(Viewport);
    if (game.mode() == GameMode::Full && view.contains(x, y)) {
        const YardProjection grid({view.left(), view.top()});
        const auto selected = grid.pick({x, y});
        return selected ? selectPatch(game, *selected) : Intent::None;
    }
    switch (hit) {
    case Map: return Intent::ReturnToMap;
    case Help: return Intent::Help;
    case AlternatePicture: view_ = view_ == View::Outdoor ? View::Indoor : View::Outdoor; break;
    case ColonyMap: view_ = View::Colonies; break;
    case PopulationMap: view_ = View::Population; break;
    default: return Intent::ShowSurfaceMap;
    }
    return Intent::None;
}

void YardPanel::centered(Canvas &canvas, Rect r, std::string_view text) const {
    font_.drawMenu(canvas,
                   std::max(r.left(), (r.left() + r.right() - static_cast<int>(text.size()) * 7) / 2),
                   (r.top() + r.bottom() - font_.height()) / 2, text, colors_.ink);
}

void YardPanel::draw(Canvas &canvas, const QuickGame &game, const Layout &layout,
                     const Picture &image) const {
    if (layout.compact()) {
        const auto archive = layout.archiveLayout();
        Canvas source(colors_.grey, archive.client.right(), archive.client.bottom());
        drawArchive(source, game, archive, image);
        const auto display = layout.archiveDisplay();
        const MapProjection projection(display.edges, source.width(),
                                       source.height() - archive.client.top());
        for (int y = display.top(); y < display.bottom(); ++y) {
            for (int x = display.left(); x < display.right(); ++x) {
                const auto at = *projection.cellAt({x, y});
                const auto offset = static_cast<std::size_t>(at.y + archive.client.top()) *
                                    source.width() + at.x;
                canvas.pixel(x, y, source.data()[offset]);
            }
        }
    } else {
        drawArchive(canvas, game, layout, image);
    }
}

void YardPanel::drawMatingControls(Canvas &canvas, const QuickGame &game, const Layout &layout,
                                   const IndexedPicture &footer) const {
    constexpr Byte highlight = 0;
    constexpr auto lift = [](Rect rect) {
        rect.edges[1] -= queenLift;
        rect.edges[3] -= queenLift;
        return rect;
    };
    const auto count = layout.object(QueenCount);
    const auto bar = layout.object(Footer);
    const Rect heading{{count.left() - 2, count.top() - 13, count.right() + 2, count.top() - 5}};
    const Rect frame{{count.left() - 2, count.top() - 2, count.right() + 2, count.bottom() + 2}};
    for (const auto part : {heading, frame}) {
        canvas.fill(part, colors_.grey);
        canvas.picture(footer, bar.left(), bar.top() - queenLift, lift(part));
    }
    centered(canvas, lift(count), std::to_string(game.yard().queens()));

    const auto button = layout.automaticMating();
    const bool pressed = game.automaticMating();
    const auto upper = pressed ? colors_.ink : highlight;
    const auto lower = pressed ? highlight : colors_.ink;
    canvas.fill(button, colors_.grey);
    canvas.fill({{button.left(), button.top(), button.right(), button.top() + 2}}, upper);
    canvas.fill({{button.left(), button.top(), button.left() + 2, button.bottom()}}, upper);
    canvas.fill({{button.left(), button.bottom() - 2, button.right(), button.bottom()}}, lower);
    canvas.fill({{button.right() - 2, button.top(), button.right(), button.bottom()}}, lower);
    drawAutoMateLabel(canvas, button, colors_.ink, pressed);
}

void YardPanel::drawArchive(Canvas &canvas, const QuickGame &game, const Layout &layout,
                            const Picture &image) const {
    const auto [grey, ink, red, blue] = colors_;
    for (std::size_t i = 1; i < layout.objects.size(); ++i) {
        const auto &item = layout.objects[i];
        if (item.visible() && item.type == WindowObject::Type::Picture) {
            const auto bounds = layout.object(i);
            canvas.picture(image(item.pictureId), bounds.left(), bounds.top(), layout.client);
        }
    }
    const auto view = layout.object(Viewport);
    const YardProjection grid({view.left(), view.top()});
    const auto clip = intersect(view, layout.client);
    const auto &yard = game.yard();
    const auto &life = game.yardLife();
    const auto current = yard.current();
    if (view_ == View::Outdoor || view_ == View::Indoor) {
        const auto base = layout.object(Background);
        canvas.picture(image(7000 + mode()), base.left(), base.top(), layout.client);
        for (const auto &sprite : life.sprites(view_ == View::Indoor)) {
            if (sprite.picture)
                canvas.picture(image(sprite.picture), view.left() + sprite.at.x,
                               view.top() + sprite.at.y, clip);
        }
        for (const bool redSwarm : {false, true}) {
            const auto swarm = redSwarm ? yard.redFlightSize() : yard.flightSize();
            const auto reserve = redSwarm ? yard.redQueens() : yard.queens();
            const auto n = std::min({16u, reserve, swarm});
            const auto origin = grid.offset(current);
            for (unsigned i = 0; i < n; ++i) {
                const auto phase = life.turn() / 2 + i * 5 + (redSwarm ? 3 : 0);
                constexpr std::array<int, 8> wiggle{0, 1, 3, 4, 3, 1, 0, -1};
                canvas.picture(image(redSwarm ? 7007 : 7006),
                               origin.x + art_.swarm.x + wiggle[phase % 8] + int(i % 4) * 2,
                               origin.y + art_.swarm.y + wiggle[(phase + 2) % 8] + int(i / 4) * 2, clip);
            }
        }
        if (life.raining()) {
            const auto &drops = life.drops();
            const int xScale = art_.rainWidth / SurfaceWorld::width;
            const int yScale = art_.rainHeight / SurfaceWorld::height;
            const auto count = std::min(drops.size(), static_cast<std::size_t>(art_.rainCount));
            for (const auto &drop : std::span{drops}.first(count))
                canvas.picture(image(7005), view.left() + art_.rainLeft + drop.x * xScale,
                               view.top() + drop.y * yScale, clip);
        }
    } else {
        canvas.fill(view, grey);
        int top = layout.object(DiagramTop).bottom();
        // The archive stores the overview as three horizontal strips.
        for (const int id : {7020, 7021, 7022}) {
            const auto &strip = image(id);
            canvas.picture(strip, view.left(), top, clip);
            top += strip.height;
        }
    }

    int blackSites = 0, redSites = 0;
    const auto &black = game.simulation().census(Side::Black);
    const auto &reds = game.simulation().census(Side::Red);
    const auto [topLeft, topRight, bottomRight, bottomLeft] = art_.marker;
    const int markerHeight = bottomLeft.y - topLeft.y;
    for (int row = 0; row < YardCampaign::height; ++row) {
        for (int col = 0; col < YardCampaign::width; ++col) {
            const auto &patch = yard.patch(col, row);
            const bool active = current == GridPoint{col, row};
            const int b = active ? black.adults() : patch.black;
            const int r = active ? reds.adults() : patch.red;
            blackSites += b > 0;
            redSites += r > 0;
            const auto [dx, dy] = grid.offset({col, row});
            if (view_ == View::Colonies || active) {
                for (int scan = 0; scan <= markerHeight; ++scan) {
                    const int left = dx + topLeft.x + (bottomLeft.x - topLeft.x) * scan / markerHeight;
                    const int right = dx + topRight.x + (bottomRight.x - topRight.x) * scan / markerHeight;
                    const int y = dy + topLeft.y + scan;
                    if (view_ == View::Colonies)
                        canvas.fill({{left, y, right + 1, y + 1}}, b ? (r ? 13 : ink) : (r ? red : grey));
                    if (active) {
                        if (scan == 0 || scan == markerHeight)
                            canvas.fill({{left, y, right + 1, y + 1}}, 1);
                        else {
                            canvas.pixel(left, y, 1);
                            canvas.pixel(right, y, 1);
                        }
                    }
                }
            }
            if (view_ == View::Population) {
                constexpr int plotLimit = 250;
                const int bottom = dy + art_.barBottom;
                const int blackLeft = dx + art_.blackBarLeft;
                const int redLeft = dx + art_.redBarLeft;
                if (b)
                    canvas.fill({{blackLeft, bottom - (std::min(b, plotLimit) + 3) / 4,
                                  blackLeft + art_.blackBarWidth,
                                  bottom}}, ink);
                if (r)
                    canvas.fill({{redLeft, bottom - (std::min(r, plotLimit) + 3) / 4,
                                  redLeft + art_.redBarWidth,
                                  bottom}}, red);
            }
        }
    }

    auto feedback = message_;
    if (game.mode() == GameMode::Full && yard.outcome() != CampaignOutcome::InProgress)
        feedback = yard.outcome() == CampaignOutcome::Won ? "Full Game won" : "Colony lost";
    else if (watchingFlight_) {
        if (yard.queens())
            feedback = yard.automatic() ? "Queen ready for automatic placement."
                                        : "Queen ready. Click Place, then choose a nearby patch.";
        else if (!yard.swarmTurns())
            feedback = "Recruitment ended. Departing breeders may still produce a queen.";
    }
    if (!feedback.empty()) {
        const auto box = layout.object(Prompt);
        canvas.fill(box, grey);
        centered(canvas, box, feedback);
    }
    centered(canvas, layout.object(BlackCount), std::to_string(blackSites));
    centered(canvas, layout.object(RedCount), std::to_string(redSites));
    if (game.mode() == GameMode::Full) {
        drawMatingControls(canvas, game, layout, image(layout.objects.at(Footer).pictureId));
        canvas.outline(layout.object(yard.automatic() ? Automatic : Manual), 1, ink);
        if (placingQueen_)
            canvas.outline(layout.object(Place), 2, blue);
    } else {
        centered(canvas, layout.object(QueenCount), std::to_string(yard.queens()));
    }
}

} // namespace antcolonysim
