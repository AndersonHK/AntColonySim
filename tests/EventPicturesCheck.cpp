#include "IndexedFrameOracle.h"
#include "../native/EventPictures.h"
#include "../native/GameDesktop.h"
#include "../native/GuiResources.h"
#include "../native/LocalWorldScene.h"
#include "../native/MenuBar.h"
#include "../native/QuickGame.h"
#include "../foundation/DosSimSave.h"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>

namespace {

using namespace antcolonysim;
using namespace std::chrono_literals;

void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

ui::BitmapFont testFont() {
    std::vector<ui::Byte> bytes(42);
    const auto word = [&](std::size_t offset, unsigned value) {
        bytes[offset] = static_cast<ui::Byte>(value >> 8);
        bytes[offset + 1] = static_cast<ui::Byte>(value);
    };
    word(0, 0x2000);
    word(2, 'A');
    word(4, 'A');
    word(6, 2);
    word(14, 2);
    word(24, 1);
    bytes[28] = 0x80;
    word(32, 1);
    word(34, 2);
    word(36, 2);
    word(38, 2);
    return ui::BitmapFont(std::move(bytes));
}

ui::Byte pixel(const ui::Canvas &canvas, int x, int y) {
    return canvas.data()[ui::pixelOffset(x, y)];
}

bool showsArtwork(std::span<const std::uint32_t> frame, const Palette &palette,
                  const IndexedPicture &picture, GridPoint at, int firstRow = 0) {
    for (int y = firstRow; y < picture.height; ++y)
        for (int x = 0; x < picture.width; ++x) {
            const auto index = static_cast<std::size_t>(y * picture.width + x);
            if ((picture.opaque.empty() || picture.opaque[index]) &&
                frame[ui::pixelOffset(at.x + x, at.y + y)] != palette[picture.pixels[index]])
                return false;
        }
    return true;
}

void checkDesktopDialogLocations(const Resources &resources) {
    QuickGame fixture(resources, 16);
    auto save = fixture.toDos();
    const auto initial = fixture.yellow();
    const auto broodSlot = save.get("ListIndexB");
    save.set("BlistX", initial.x, broodSlot);
    save.set("BlistY", initial.y, broodSlot);
    save.set("BlistT", 1, broodSlot);
    save.set("BlistM", 8, broodSlot);
    save.set("ListIndexB", broodSlot + 1);
    save.set("MeHealth", 0);
    save.set("SpidOn", 0);
    auto game = QuickGame::fromDos(resources, save);
    const auto deathSite = game->yellow();
    GameDesktop normal(resources, 30), moved(resources, 30), maximized(resources, 30);
    for (auto *desktop : {&normal, &moved, &maximized})
        desktop->begin(*game);
    for (auto *desktop : {&normal, &moved}) {
        desktop->down(*game, desktop->width() - 7, MenuBar::barHeight + 8, DesktopClick::Primary);
        desktop->up(*game, desktop->width() - 7, MenuBar::barHeight + 8);
    }
    const auto edit = ui::readWindow(resources, 0).front().rect;
    const GridPoint title{(edit.left() + edit.right()) / 2, edit.top() + 8};
    moved.down(*game, title.x, title.y, DesktopClick::Primary);
    moved.move(*game, title.x + 53, title.y + 33);
    moved.up(*game, title.x + 53, title.y + 33);
    require(moved.viewBounds()[0] == normal.viewBounds()[0] + 53 &&
                maximized.viewBounds()[2] > moved.viewBounds()[2],
            "The event placement fixture did not move and maximize the local view");

    for (int turn = 0; turn < 120 && !game->simulation().encounters().playerStarvations; ++turn)
        game->update(125ms);
    const auto plane = !deathSite.underground ? CombatPlane::Surface
        : deathSite.colony == Nest::Colony::Black ? CombatPlane::BlackNest : CombatPlane::RedNest;
    const CombatPosition deathAt{deathSite.x, deathSite.y, plane};
    require(game->simulation().encounters().playerStarvations == 1 &&
                game->simulation().rebornFromBrood() &&
                game->simulation().corpseAt(deathAt) == AntCorpse::Yellow,
            "The centered dialog fixture did not leave a corpse at the player's starvation site");

    const auto replacement = game->yellow();
    game->showPlane(true, Nest::Colony::Black);
    require(game->adultAt(replacement.x, replacement.y) == 0xff,
            "The death rendering fixture did not have a replacement adult marker");
    std::vector<LocalWorldCell> cells(Nest::width * Nest::height);
    LocalWorldScene scene{{0, 0}, Nest::width, Nest::height, cells, {}};
    const auto &corpseCell = cells[deathAt.y * Nest::width + deathAt.x];
    const auto countYellow = [&] {
        return std::ranges::count_if(cells, [](const LocalWorldCell &cell) {
            return cell.sprite && cell.sprite->inversion == TileSprite::Inversion::None;
        });
    };
    const auto originalBody = game->simulation().latestPlayerDeath()->bodyType;
    const YellowPose dancing{{deathAt.x > 0 ? deathAt.x - 1 : deathAt.x + 1, deathAt.y, plane},
                             deathSite.direction, originalBody, false};
    describeLocalWorld(*game, scene, -1, -1, &dancing, false, &deathAt);
    require(countYellow() == 1 && !corpseCell.corpse,
            "The death dance drew both the controlled replacement or corpse and the dying pose");
    describeLocalWorld(*game, scene, -1, -1, nullptr, false, &deathAt);
    require(countYellow() == 0 && corpseCell.corpse,
            "The death card exposed the replacement or hid the fallen ant");

    const auto palette = resources.palette();
    const auto starved = resources.picture(9154);
    const auto generic = resources.picture(9100);
    const auto anchor = ui::readWindow(resources, 26).at(1).rect;
    const auto causeLines = ui::stringList(resources, 0x2738);
    const auto genericCaption = ui::stringList(resources, 1010).at(23);
    const ui::BitmapFont font(resources.fontFile(3));
    const auto colors = ui::requiredRecord(resources, ResourceKind::Window, 0x81);
    const auto original = ui::readWindow(resources, 30, {207, 198, 432, 282});
    const auto borderIndex = ui::windowColor(colors, original.front().color).foreground;
    const auto textIndex = ui::windowColor(colors, original.at(1).color).foreground;
    ui::Canvas glyphMask(0);
    int lineTop = 232;
    for (const auto &line : causeLines) {
        const int x = (207 + 432 - font.width(line)) / 2;
        font.draw(glyphMask, x, lineTop, line, 1, std::nullopt);
        lineTop += font.height();
    }
    std::vector<std::uint32_t> frame(QuickGame::width * QuickGame::height);
    for (auto *desktop : {&normal, &moved, &maximized}) {
        desktop->observe(*game);
        antcolonysim::test::renderDesktop(*desktop, *game, frame);
        for (int step = 0; step < 50 && !showsArtwork(frame, palette, starved, {303, 198}); ++step) {
            desktop->advancePresentation(50ms);
            antcolonysim::test::renderDesktop(*desktop, *game, frame);
        }
        require(showsArtwork(frame, palette, starved, {303, 198}) &&
                    frame[ui::pixelOffset(202, 194)] == palette[borderIndex],
                "The original screen-centered starvation window moved with Edit");
        for (int y = 232; y < lineTop; ++y)
            for (int x = 207; x < 432; ++x) {
                const auto at = ui::pixelOffset(x, y);
                if (glyphMask.data()[at])
                    require(frame[at] == palette[textIndex],
                            "The starvation dialog omitted its original cause text");
            }
        require(desktop->key(*game, 13) && !desktop->eventPictureActive(),
                "The centered cause dialog failed to dismiss");
        desktop->showEventPicture({9100, {{1ms}}, genericCaption, EventPictureFinish::Hold});
        antcolonysim::test::renderDesktop(*desktop, *game, frame);
        require(showsArtwork(frame, palette, generic, {anchor.left(), anchor.top()}, 20),
                "The generic death illustration did not retain the original window 26 anchor");
    }
}

} // namespace

void checkEventPictures(const Resources &resources) {
    constexpr int left = 10, top = 20;
    constexpr ui::Byte background = 7;
    const auto font = testFont();
    const std::array art{
        IndexedPicture{12, 5, std::vector<std::uint8_t>(60, 2), {}},
        IndexedPicture{12, 5, std::vector<std::uint8_t>(60, 3), {}},
        IndexedPicture{4, 2, {4, 4, 4, 4, 5, 5, 5, 5}, {1, 0, 1, 1, 1, 0, 1, 1}},
    };
    const auto resolve = [&](int id) -> const IndexedPicture & {
        return art.at(static_cast<std::size_t>(id));
    };
    EventPictures pictures;
    const auto draw = [&]() {
        ui::Canvas canvas(background);
        pictures.draw(canvas, resources, left, top, 27, font, font, resolve);
        return canvas;
    };

    pictures.enqueue({0,
                      {{30ms, 2, 10, 2, {{1, 1}, {-2, 3}, {std::numeric_limits<int>::min(), 1}}}},
                      {},
                      EventPictureFinish::Timed,
                      false});
    pictures.enqueue({1, {{10ms}, {20ms, 2, 1, 1}}, "A", EventPictureFinish::Hold});
    pictures.enqueue({0,
                      {{10ms, 2, std::numeric_limits<int>::max(), 0}, {20ms, 2, 1, 1}},
                      {},
                      EventPictureFinish::Loop});
    require(pictures.active() && !pictures.dismiss(), "An unskippable card allowed dismissal");
    const auto initial = draw();
    require(pixel(initial, 11, 21) == 4 && pixel(initial, 12, 21) == 2 &&
                pixel(initial, 10, 23) == 4 && pixel(initial, 9, 23) == 1 &&
                pixel(initial, 20, 22) == 4 && pixel(initial, 21, 22) == 2 &&
                pixel(initial, 20, 23) == 5 && pixel(initial, 22, 22) == 1 &&
                pixel(initial, 24, 22) == background,
            "The composited card misplaced an overlay, mask or clipped edge");

    pictures.advance(35ms);
    const auto next = draw();
    require(pixel(next, 11, 21) == 3 && pixel(next, 15, 23) == 1,
            "The next base and its centered caption did not appear in queue order");
    pictures.advance(5ms);
    require(pixel(draw(), 11, 21) == 4, "Expiry lost elapsed time between queued cards");
    pictures.advance(25ms);
    require(pictures.active() && pixel(draw(), 11, 21) == 4,
            "A held event failed to retain its last overlay");
    require(pictures.dismiss() && pixel(draw(), 11, 21) == 2,
            "Dismissal did not start the next card at its first frame");
    pictures.advance(30ms * 10'000 + 10ms);
    require(pictures.active() && pixel(draw(), 11, 21) == 4,
            "Looping event lost its phase on a long update");
    require(pictures.dismiss() && !pictures.active() && pixel(draw(), 11, 21) == background,
            "Dismissing the final event left pixels or pending state");

    pictures.enqueue({0, {{10ms}}, {}});
    bool rejected = false;
    try {
        pictures.enqueue({1, {{0ms}}, {}});
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    require(rejected && pixel(draw(), 11, 21) == 2,
            "Adding an invalid event disturbed the active queue");
    pictures.clear();
    require(!pictures.active(), "Clearing the queue retained an event");

    pictures.enqueue({0, {{10ms}}, "AAAAAA"});
    ui::Canvas upperLeft(background);
    ui::Canvas lowerRight(background);
    pictures.draw(upperLeft, resources, 0, -2, 4, font, font, resolve);
    pictures.draw(lowerRight, resources, ui::screen.right() - 6, ui::screen.bottom() - 2,
                  ui::screen.bottom(), font, font, resolve);
    for (int glyph = 0; glyph < 6; ++glyph) {
        require(pixel(upperLeft, 5 + 7 * glyph, 7) == 1 &&
                    pixel(lowerRight, 599 + 7 * glyph, 473) == 1,
                "A small card clipped its caption at the screen edge");
    }
    require(pixel(upperLeft, 0, 7) == 0 && pixel(lowerRight, 639, 473) == 0,
            "An extended caption had no readable backing at the screen edge");
    pictures.clear();
    EventPictureSpec oversized{0, {{10ms}}, {}};
    oversized.pictureText = std::vector<std::string>{"AAA"};
    pictures.enqueue(std::move(oversized));
    const IndexedPicture large{720, 600, std::vector<std::uint8_t>(720 * 600, 2), {}};
    const auto largeImage = [&](int) -> const IndexedPicture & { return large; };
    ui::Canvas clipped(background);
    pictures.draw(clipped, resources, left, top, 27, font, font, largeImage);
    require(pixel(clipped, 320, 100) == 2 && pixel(clipped, 0, 100) == background &&
                pixel(clipped, 639, 100) == background && pixel(clipped, 320, 479) != 2,
            "An oversized centered picture escaped the original dialog clipping");
    checkDesktopDialogLocations(resources);

    QuickGame game(resources, 16);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    const auto before = game.actionCount();
    const auto speed = desktop.speedFactor();
    desktop.showEventPicture({12000, {{25ms}}, {}, EventPictureFinish::Timed, false});
    desktop.showEventPicture({12000, {{1ms, 12001, 46, 77}}, {}, EventPictureFinish::Hold});
    desktop.down(game, 50, 45, false);
    desktop.up(game, 50, 45);
    require(desktop.eventPictureActive() && desktop.key(game, ' ') &&
                desktop.eventPictureActive() && desktop.speedFactor() == speed,
            "Desktop input dismissed an unskippable card or leaked to gameplay");
    require(desktop.advancePresentation(1s) && desktop.eventPictureActive(),
            "Desktop timing did not advance from a timed card to a held card");
    require(desktop.key(game, ' ') && !desktop.eventPictureActive() &&
                desktop.speedFactor() == speed && game.actionCount() == before,
            "Dismissing a queued desktop card leaked input into gameplay");
    desktop.showEventPicture({12000, {{1ms}}, {}, EventPictureFinish::Hold});
    desktop.begin(game);
    require(!desktop.eventPictureActive(), "A new session inherited a queued desktop card");
}
