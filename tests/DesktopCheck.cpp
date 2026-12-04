#include "CardViewer.h"
#include "GameDesktop.h"
#include "IndexedFrameOracle.h"
#include "GuiResources.h"
#include "InfoCard.h"
#include "MenuBar.h"
#include "QuickGame.h"
#include "Resources.h"
#include "DosSimSave.h"
#include "WindowStack.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace {

using namespace antcolonysim;
using namespace std::chrono_literals;
using Frame = std::vector<std::uint32_t>;
using Side = Nest::Colony;
constexpr std::uint16_t testSeed = 14161;
constexpr int fileMenu = 20, windowMenu = 65, viewMenu = 112, optionsMenu = 160, speedMenu = 218;
constexpr int menuBarY = 8;
constexpr std::array sides{Side::Black, Side::Red};

void require(bool condition, const char *reason) {
    if (!condition)
        throw std::runtime_error(reason);
}

void checkWindowAnchorDecoding() {
    constexpr int windowId = 7;
    constexpr unsigned objectBytes = 40;
    constexpr std::size_t first = 44 + 2 * 4;
    constexpr auto second = first + objectBytes;
    std::array<ui::Byte, second + objectBytes> packed{};
    const auto word = [&](std::size_t offset, unsigned value) {
        packed[offset] = static_cast<ui::Byte>(value);
        packed[offset + 1] = static_cast<ui::Byte>(value >> 8);
    };
    word(12, 2);
    for (const auto object : {first, second}) {
        packed[object + 33] = static_cast<ui::Byte>(ui::WindowObject::Type::Hotspot);
        word(object + 34, objectBytes);
    }

    // The first object's left edge depends on the raw right edge of the second.
    word(first + 8, 3);
    word(first + 12, 90);
    word(first + 16, (windowId << 8) + 1);
    word(first + 24, 3);
    word(second + 8, 80);
    word(second + 12, 20);
    const auto objects = ui::detail::decodeWindow(packed, windowId, {});
    require(objects[0].rect.left() == 23 && objects[1].rect.left() == 20 &&
                objects[1].rect.right() == 80,
            "Anchor dependencies must use raw edges before normalizing rectangles");

    const auto rejected = [&](const std::array<int, 4> &arguments, std::string_view diagnostic) {
        try {
            static_cast<void>(ui::detail::decodeWindow(packed, windowId, arguments));
        } catch (const std::runtime_error &error) {
            return std::string_view(error.what()).find(diagnostic) != std::string_view::npos;
        }
        return false;
    };
    word(second + 20, windowId << 8);
    word(second + 28, 1);
    require(rejected({}, "Cyclic"), "A cycle between window edges was accepted");

    word(second + 28, 0);
    word(first + 16, 0);
    word(first + 24, 5);
    require(rejected({std::numeric_limits<int>::max(), 0, 0, 0}, "out of range"),
            "An argument-based window edge overflowed its coordinate");
}

void click(GameDesktop &desktop, QuickGame &game, int x, int y, bool alternate = false) {
    desktop.down(game, x, y, alternate);
    desktop.up(game, x, y);
}

void menu(GameDesktop &desktop, QuickGame &game, int titleX, int item) {
    click(desktop, game, titleX, menuBarY);
    click(desktop, game, titleX, 25 + item * 15);
}

constexpr int archiveCloseInset = 7;

void restoreEdit(GameDesktop &desktop, QuickGame &game) {
    click(desktop, game, desktop.width() - archiveCloseInset, MenuBar::barHeight + 8);
    desktop.observe(game);
}

ui::Rect windowBounds(const Resources &resources, int id) {
    return ui::readWindow(resources, id).front().rect;
}

void closeArchiveWindow(const Resources &resources, GameDesktop &desktop, QuickGame &game, int id) {
    const auto window = windowBounds(resources, id);
    if (id == 24) {
        click(desktop, game, window.left() + 28, window.top() + 30);
        return;
    }
    click(desktop, game, window.left() + archiveCloseInset, window.top() + 9);
}

Frame draw(GameDesktop &desktop, QuickGame &game) {
    Frame result(QuickGame::width * QuickGame::height, 0xfefefefeU);
    desktop.observe(game);
    antcolonysim::test::renderDesktop(desktop, game, result);
    require(std::ranges::all_of(result, [](auto pixel) { return pixel <= 0xffffffU; }),
            "Desktop did not fill the 640x480 RGB frame");
    return result;
}

void checkArchiveTitles(const Resources &resources) {
    QuickGame game(resources, testSeed);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    game.showPlane(true, Side::Red);
    const ui::BitmapFont font(resources.fontFile(3));
    const auto palette = resources.palette();
    const auto close = resources.picture(100);
    unsigned menuItem = 2;
    for (const WindowId id : {18u, 19u, 21u}) {
        const auto wire = ui::requiredRecord(resources, ResourceKind::Window, id);
        const std::size_t first = 44 + ui::littleWord(wire, 12) * 4;
        const std::size_t title = first + ui::littleWord(wire, first + 34);
        require(wire.at(title + 33) == 18, "The archive fixture has no window title");
        const auto archiveCaption = ui::nullTerminatedText(ui::Bytes(wire).subspan(title + 46));
        const auto captionText = id == 19 ? std::string_view{"Black Caste"} : std::string_view{archiveCaption};
        const auto frame = ui::readWindow(resources, id).front();
        const auto flags = ui::littleWord(wire, 28);
        WindowStack stack({0, 17, 640, 480}, 18, 14);
        WindowSpec panel{id, {frame.rect.left(), frame.rect.top(), frame.rect.right(), frame.rect.bottom()},
                         {}, true, (flags & 4) != 0, (flags & 0x100) != 0, false, true};
        panel.lowerable = (flags & 0x400) != 0;
        panel.frameInset = static_cast<int>(frame.borderWidth);
        panel.controlSize = {close.width, close.height};
        require(stack.add(std::move(panel)), "Could not prepare reference caption geometry");
        const auto caption = stack.chrome(id)->caption;
        const ui::Rect clip{{caption.left, caption.top, caption.right, caption.bottom}};
        if (id == 19)
            require(font.width(captionText) + 4 <= clip.right() - clip.left(),
                    "Black caste title does not fit the archive caption");
        const auto x = std::max(caption.left + 2,
                                (caption.left + caption.right - font.width(captionText)) / 2);
        const auto y = (caption.top + caption.bottom - font.height()) / 2;
        ui::Canvas expected(0);
        font.draw(expected, x, y, captionText, ui::menuForeground, std::nullopt, clip);

        menu(desktop, game, windowMenu, static_cast<int>(menuItem++));
        const auto pixels = draw(desktop, game);
        unsigned checked{};
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            if (expected.data()[i] != ui::menuForeground)
                continue;
            require(pixels[i] == palette[ui::menuForeground], "Desktop caption glyph is missing");
            ++checked;
        }
        require(checked != 0, "The archive caption fixture drew no glyphs");
    }
}

std::uint64_t worldClicks(const QuickGame &game) {
    return game.actionCount();
}

void requireEvent(GameDesktop &desktop, DesktopAction action, unsigned value = 0) {
    const auto event = desktop.takeEvent();
    require(event && event->action == action && event->value == value && !desktop.takeEvent(),
            "Desktop did not deliver the requested event once");
}

void advanceFromClock(GameDesktop &desktop, QuickGame &game, std::chrono::milliseconds elapsed) {
    game.update(elapsed * desktop.speedFactor() / 2);
}

void walkPlane(GameDesktop &desktop, QuickGame &game, bool below) {
    for (int tick = 0; tick < 128 && game.yellow().underground != below; ++tick) {
        advanceFromClock(desktop, game, 125ms);
    }
    require(game.underground() == below && game.yellow().underground == below,
            "Desktop viewport command did not cross planes and follow the player");
}

void clickWorld(GameDesktop &desktop, QuickGame &game, GridPoint target) {
    const auto [left, top] = game.viewOrigin();
    const auto [viewLeft, viewTop, viewRight, viewBottom] = desktop.viewBounds();
    const int x = viewLeft + (target.x - left) * 16 + 8;
    const int y = viewTop + (target.y - top) * 16 + 8;
    require(x >= viewLeft && x < viewRight && y >= viewTop && y < viewBottom,
            "A desktop test targeted an offscreen map tile");
    click(desktop, game, x, y);
}

void clickSurfaceEntrance(GameDesktop &desktop, QuickGame &game, int column) {
    const auto mouth = game.surfaceEntrance(Side::Black, column);
    require(mouth.has_value(), "The desktop entrance fixture lacked its paired surface mouth");
    clickWorld(desktop, game, *mouth);
}

void requireMaximizedEdit(const Resources &resources, const GameDesktop &desktop) {
    const auto layout = ui::readWindow(resources, 0);
    const auto &frame = layout.front().rect;
    const auto &map = layout.at(4).rect;
    const int left = map.left() - frame.left();
    const int top = MenuBar::barHeight + map.top() - frame.top();
    const int right = left + (desktop.width() - 2 - left) / 16 * 16;
    const int bottom = top + (desktop.height() - 17 - top) / 16 * 16;
    require(desktop.viewBounds() == std::array{left, top, right, bottom},
            "Edit did not fill the desktop under the menu bar");
}

void checkDefaultViewport(const Resources &resources) {
    QuickGame game(resources, testSeed);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    requireMaximizedEdit(resources, desktop);
    const auto start = draw(desktop, game);
    const int column = game.lastEntranceColumn(Side::Black);
    clickWorld(desktop, game, {column, 0});
    require(worldClicks(game) == 1, "Default nest exit click did not issue a world command");
    walkPlane(desktop, game, false);
    const auto surface = draw(desktop, game);
    const auto landing = game.yellow();
    require(surface != start && game.viewOrigin() == std::array{
                std::clamp(landing.x - game.viewColumns() / 2, 0, SurfaceWorld::width - game.viewColumns()),
                std::clamp(landing.y - game.viewRows() / 2, 0, SurfaceWorld::height - game.viewRows())},
            "Surface Edit rendering or tracking failed");
    clickSurfaceEntrance(desktop, game, column);
    require(worldClicks(game) == 2, "The surface entrance click did not issue a world command");
    walkPlane(desktop, game, true);
    const auto player = game.yellow();
    require(player.colony == Side::Black && player.x == column && player.y == 1 &&
                draw(desktop, game) != surface,
            "Returning to the black nest did not reach the expected landing and render it");
}

void checkResponsiveViewport(const Resources &resources) {
    QuickGame game(resources, testSeed, GameMode::Experimental);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    requireMaximizedEdit(resources, desktop);
    restoreEdit(desktop, game);
    const auto classic = desktop.viewBounds();
    require(classic == std::array{64, 41, 416, 361}, "Edit did not restore the original viewport");
    desktop.resize(1440, 768);
    game.showPlane(false, Side::Black);
    desktop.observe(game);
    const auto [left, top, right, bottom] = desktop.viewBounds();
    require(game.viewColumns() > 40 && game.viewRows() > 30 &&
                game.viewColumns() * 16 == right - left && game.viewRows() * 16 == bottom - top,
            "A wide desktop did not expose more native-size map tiles");

    game.pan(std::numeric_limits<int>::max(), std::numeric_limits<int>::max());
    const auto [worldLeft, worldTop] = game.viewOrigin();
    require(worldLeft + game.viewColumns() == SurfaceWorld::width &&
                worldTop + game.viewRows() == SurfaceWorld::height,
            "The enlarged camera lost the right or bottom map edge");
    const auto snapshot = desktop.snapshot(game);
    const auto layers = snapshot.view();
    Frame pixels(layers.ui.size(), 0xfefefefeU);
    antcolonysim::test::composeFrame(layers, pixels);
    const auto shown = static_cast<std::size_t>(top + 9) * 1440 + left + 800;
    require(layers.valid() && layers.frameWidth == 1440 && layers.frameHeight == 768 &&
                layers.ui[shown] == layers.worldIndex && pixels[shown] == layers.world[9 * 1440 + 800] &&
                std::ranges::all_of(pixels, [](auto pixel) { return pixel <= 0xffffffU; }),
            "Wide composition changed tile scale, stride or desktop coverage");

    game.setExperimentalTool(ExperimentalTool::Food);
    bool painted = false;
    for (int col = 42; col < game.viewColumns() - 1 && !painted; ++col) {
        const int x = worldLeft + col;
        const int y = worldTop + 2;
        if (game.groundAt(x, y) < 16 && !game.lifeAt(x, y)) {
            click(desktop, game, left + col * 16 + 8, top + 2 * 16 + 8);
            painted = game.groundAt(x, y) == 0x48;
        }
    }
    require(painted, "Pointer on a world tile past the classic desktop edge missed its map cell");

    const auto stock = windowBounds(resources, 0);
    click(desktop, game, stock.right() + (1440 - Opening::width) - archiveCloseInset,
          stock.top() + 8);
    desktop.observe(game);
    const auto maximized = desktop.viewBounds();
    requireMaximizedEdit(resources, desktop);
    require(maximized[2] > right && maximized[3] > bottom && game.viewColumns() > (right - left) / 16,
            "Maximizing Local View did not use the enlarged desktop work area");
    restoreEdit(desktop, game);
    require(desktop.viewBounds() == std::array{left, top, right, bottom},
            "Restoring Local View on a wide desktop lost the responsive layout");

    game.showPlane(true, Side::Red);
    desktop.observe(game);
    require(game.viewColumns() == Nest::width && game.viewOrigin()[0] == 0,
            "Camera overflowed the narrower underground plane");

    desktop.resize(320, 240);
    desktop.observe(game);
    const auto compact = desktop.layers(game);
    require(compact.valid() && compact.frameWidth == 320 && compact.frameHeight == 240 &&
                game.viewColumns() < 22 && game.viewRows() < 20,
            "Compact desktop did not shrink its tile and composite extents");
    desktop.resize(420, 992);
    desktop.observe(game);
    const auto portrait = desktop.layers(game);
    require(portrait.valid() && portrait.frameWidth == 420 && portrait.frameHeight == 992 &&
                game.viewRows() > 45 && game.viewColumns() <= 22,
            "Portrait desktop did not extend the map vertically without stretching it");
    desktop.resize(640, 480);
    desktop.observe(game);
    require(desktop.viewBounds() == classic && game.viewColumns() == 22 && game.viewRows() == 20,
            "Returning to the classic desktop did not restore original Local View geometry");
}

void checkPrecisionDisplayInputs(const Resources &resources) {
    QuickGame game(resources, testSeed);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    game.update(125ms);
    const auto raw = game.yellowHealth();
    require(raw % Nourishment::unitsPerPoint != 0, "HUD fixture did not consume fractional nourishment");
    const auto snapshot = desktop.snapshot(game);
    const auto frame = snapshot.view();
    require(frame.display && frame.display->meters[0].level == raw &&
                std::ranges::find(frame.displayUi, meterTag) != frame.displayUi.end(),
            "Local View did not submit the raw player reserve for a visible meter");
    const auto &sim = game.simulation();
    require(frame.display->meters[1].level == sim.census(Side::Black).queenReserve &&
                frame.display->meters[2].level == sim.census(Side::Red).queenReserve,
            "Local View did not submit the two raw queen reserves");

    require(desktop.openMenu(L'W') && desktop.key(game, 40) && desktop.key(game, 13),
            "Could not open the overview for its raw nourishment meters");
    const auto overview = desktop.layers(game);
    require(overview.display->meters[3].level == sim.census(Side::Black).queenReserve &&
                overview.display->meters[4].level == sim.census(Side::Red).queenReserve,
            "Overview window did not submit the raw queen reserves");
    require(snapshot.view().display->meters[0].level == raw,
            "Repainting desktop input invalidated an owned Vulkan snapshot");

    ui::Canvas canvas(1, 10, 8);
    canvas.fillDisplay({{2, 2, 6, 6}}, static_cast<std::uint16_t>(overviewScentTag | 257), 1);
    canvas.fill({{3, 2, 5, 5}}, 1);
    canvas.pixel(5, 4, 1);
    const auto samples = canvas.displayData();
    require(samples[22] == (overviewScentTag | 257) && samples[23] == 1 && samples[45] == 1,
            "Opaque painting did not clear obscured scent tags of matching background color");
}

void checkWindowCommands(const Resources &resources) {
    QuickGame game(resources, testSeed);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    const auto initial = draw(desktop, game);
    click(desktop, game, windowMenu, menuBarY);
    require(draw(desktop, game) != initial, "Window menu did not open as a rendered popup");
    require(desktop.key(game, 27) && draw(desktop, game) == initial,
            "Escape did not cancel the popup");

    // Hide the initial Edit window before testing the seven open commands in isolation.
    const auto closeEdit = [&] {
        click(desktop, game, archiveCloseInset, MenuBar::barHeight + 9);
    };
    closeEdit();
    const auto background = draw(desktop, game);
    const auto desktopPixels = std::span{background}.subspan(17 * QuickGame::width);
    require(background != initial &&
                std::ranges::all_of(desktopPixels,
                                    [&](auto pixel) { return pixel == desktopPixels.front(); }),
            "Closing the initial Edit window left another panel visible");

    constexpr std::array windowIds{0, 1, 18, 19, 21, 5, 24};
    for (std::size_t i = 0; i < windowIds.size(); ++i) {
        menu(desktop, game, windowMenu, static_cast<int>(i));
        require(draw(desktop, game) != background, "A Window menu command did not show its panel");
        if (windowIds[i] == 0)
            closeEdit();
        else
            closeArchiveWindow(resources, desktop, game, windowIds[i]);
        require(draw(desktop, game) == background,
                "A Window menu command opened the wrong panel or its close button failed");
    }
    menu(desktop, game, viewMenu, 0);
    require(draw(desktop, game) != background, "The View menu did not open the yard panel");
    closeArchiveWindow(resources, desktop, game, 25);
    require(draw(desktop, game) == background, "The yard panel did not close at its title button");
    require(worldClicks(game) == 0 && !desktop.takeEvent(),
            "A menu or window chrome click leaked a gameplay or file command");
}

void checkLowerPanel(const Resources &resources) {
    QuickGame game(resources, testSeed);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    restoreEdit(desktop, game);
    const auto localOnly = draw(desktop, game);
    menu(desktop, game, windowMenu, 1);
    const auto mapFront = draw(desktop, game);
    const auto map = windowBounds(resources, 1);
    const int buttonX = map.right() - 7;
    const int buttonY = map.top() + 9;
    require(mapFront != localOnly, "Map did not open before lowering");
    const auto lower = resources.picture(105);
    const auto palette = resources.palette();
    for (int y = 0; y < lower.height; ++y)
        for (int x = 0; x < lower.width; ++x) {
            const int at = y * lower.width + x;
            if (lower.opaque.empty() || lower.opaque[at])
                require(mapFront[ui::pixelOffset(map.right() - 2 - lower.width + x,
                                                 map.top() + 2 + y)] == palette[lower.pixels[at]],
                        "Lower control pixels differ from the supplied archive button");
        }
    desktop.down(game, buttonX, buttonY, false);
    desktop.up(game, buttonX - 14, buttonY);
    require(draw(desktop, game) == mapFront, "Canceling a lower click changed the desktop");
    click(desktop, game, buttonX, buttonY);
    const auto mapBehind = draw(desktop, game);
    require(mapBehind != mapFront && mapBehind != localOnly,
            "The desktop lower control did not send the visible Map behind Edit");
    const auto overlap = ui::intersect(map, ui::Rect{desktop.viewBounds()});
    require(overlap.right() > overlap.left() && overlap.bottom() > overlap.top(),
            "Lowering fixture did not overlap the local viewport");
    click(desktop, game, (overlap.left() + overlap.right()) / 2,
          (overlap.top() + overlap.bottom()) / 2);
    require(worldClicks(game) == 1, "The newly exposed local view did not receive input");
}

void checkNestedHitsAndDrag(const Resources &resources) {
    QuickGame game(resources, testSeed);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    restoreEdit(desktop, game);
    const auto initial = draw(desktop, game);
    require(desktop.key(game, 'M') && draw(desktop, game) != initial,
            "M did not open the mini map");
    require(desktop.key(game, 'M') && draw(desktop, game) == initial,
            "M did not close the mini map");
    click(desktop, game, 35, 49);
    require(draw(desktop, game) != initial,
            "The Edit panel's map control did not open the mini map");
    const auto origin = game.viewOrigin();
    click(desktop, game, 438, 117);
    require(game.viewOrigin() == origin, "Mini map padding accepted a world coordinate");
    click(desktop, game, 484, 117);
    require(game.viewOrigin() == std::array{19, 30},
            "Mini map click did not center the Edit viewport on world tile (30,40)");
    click(desktop, game, 545, 66);
    const auto tools = ui::readWindow(resources, 0).at(7).rect;
    for (const auto side : {Side::Red, Side::Black}) {
        click(desktop, game, (tools.left() + tools.right()) / 2,
              (tools.top() + tools.bottom()) / 2);
        click(desktop, game, 110, side == Side::Black ? 88 : 110);
        require(game.underground() && game.viewedColony() == side,
                "Tools did not show the queen selected in its first two rows");
    }
    menu(desktop, game, windowMenu, 1);
    click(desktop, game, 251, 317);
    require(game.underground() && game.viewedColony() == Side::Red,
            "Map red-nest control did not change the observed colony");
    click(desktop, game, 222, 317);
    require(game.viewedColony() == Side::Black,
            "Map black-nest control did not restore the observed colony");
    click(desktop, game, 370, 206);
    require(game.viewOrigin() == std::array{19, 30},
            "Overview click did not center the Edit viewport on world tile (30,40)");
    require(worldClicks(game) == 0, "Overview or window controls sent a command to the ant");

    require(desktop.key(game, 8), "Backspace did not center the ant's view");
    const auto before = draw(desktop, game);
    desktop.down(game, 110, 30, false);
    desktop.move(game, 137, 50);
    desktop.up(game, 137, 50);
    const auto dragged = draw(desktop, game);
    const auto draggedBounds = desktop.viewBounds();
    require(dragged != before && draggedBounds == std::array{91, 61, 443, 381} &&
                worldClicks(game) == 0,
            "Title drag did not move the window or leaked a world click");

    click(desktop, game, windowBounds(resources, 0).right() + 27 - archiveCloseInset, 50);
    require(draw(desktop, game) != dragged,
            "Translated maximize button did not maximize the dragged window");
    click(desktop, game, QuickGame::width - archiveCloseInset, 25);
    const auto restored = draw(desktop, game);
    bool restoredTitle = true;
    for (int y = 42; y < 60; ++y) {
        const auto offset = static_cast<std::size_t>(y * QuickGame::width + 41);
        restoredTitle &= std::equal(dragged.begin() + offset, dragged.begin() + offset + 404,
                                    restored.begin() + offset);
    }
    require(restoredTitle && desktop.viewBounds() == draggedBounds && worldClicks(game) == 0,
            "Restoring the maximized window lost the dragged layout or leaked a world command");

    // The row-zero mouth moved by the same amount as the title bar.
    clickWorld(desktop, game, {game.lastEntranceColumn(Side::Black), 0});
    require(worldClicks(game) == 1,
            "Moving and restoring a window changed its nested world hit mapping");
}

void checkClockAndVolume(const Resources &resources) {
    QuickGame game(resources, testSeed);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    draw(desktop, game);
    require(desktop.speedFactor() == 2 && desktop.soundEnabled(),
            "Default clock or sound state differs");
    menu(desktop, game, speedMenu, 0);
    require(desktop.speedFactor() == 0, "Pause menu item did not stop the clock");
    advanceFromClock(desktop, game, 1s);
    require(game.simulation().turns() == 0, "Autonomous simulation advanced while paused");
    require(desktop.key(game, 32) && desktop.speedFactor() == 2, "Space did not resume the clock");
    menu(desktop, game, speedMenu, 4);
    require(desktop.speedFactor() == 4, "Fast speed menu item did not change the clock rate");
    advanceFromClock(desktop, game, 125ms);
    require(game.simulation().turns() == 2,
            "Fast speed did not advance two turns in a normal interval");

    const auto baseline = draw(desktop, game);
    menu(desktop, game, optionsMenu, 7);
    const auto dialog = draw(desktop, game);
    require(dialog != baseline && desktop.key(game, 39),
            "Master Volume did not open or accept a right-arrow input");
    requireEvent(desktop, DesktopAction::Volume, 35);
    desktop.down(game, 319, 240, false);
    requireEvent(desktop, DesktopAction::Volume, 50);
    desktop.move(game, 381, 240);
    requireEvent(desktop, DesktopAction::Volume, 74);
    desktop.up(game, 381, 240);
    require(draw(desktop, game) != dialog, "Volume changes did not repaint the slider");
    click(desktop, game, 120, 90);
    require(worldClicks(game) == 0 && desktop.key(game, 27),
            "Volume modal leaked a world click or did not consume Escape");
    const auto dismissed = draw(desktop, game);
    constexpr int belowMenu = 17 * QuickGame::width;
    require(std::equal(baseline.begin() + belowMenu, baseline.end(), dismissed.begin() + belowMenu),
            "Escape left the volume dialog over the desktop");

    menu(desktop, game, fileMenu, 5);
    requireEvent(desktop, DesktopAction::SaveAs);
    menu(desktop, game, fileMenu, 3);
    requireEvent(desktop, DesktopAction::Load);
}

void checkOpeningControls(const Resources &resources) {
    using Phase = DesktopPointerPhase;
    constexpr std::uint32_t background = 0x123456;
    GameDesktop desktop(resources, 42);
    const auto drawOpening = [&] {
        Frame frame(QuickGame::width * QuickGame::height, background);
        desktop.renderOpening(frame);
        return frame;
    };
    const auto closed = drawOpening();
    require(closed[8 * QuickGame::width + 590] == closed[8 * QuickGame::width + 615] &&
                closed[100 * QuickGame::width + 200] == background,
            "Startup menu bar must leave its unused right side clear");
    for (const auto mnemonic : std::wstring_view(L"fwvos")) {
        require(desktop.openMenu(mnemonic) && drawOpening() != closed && desktop.openingKey(27),
                "Startup did not support every supplied menu heading by mnemonic");
    }
    require(!desktop.openingPointer(Phase::Down, 370, 165) && !desktop.openingKey(13),
            "A closed startup menu intercepted the underlying opening choice");

    require(desktop.openingPointer(Phase::Down, fileMenu, menuBarY) &&
                desktop.openingPointer(Phase::Move, fileMenu, 70) && !desktop.takeEvent() &&
                desktop.openingPointer(Phase::Up, fileMenu, 70),
            "Startup File menu did not support press, drag and release");
    requireEvent(desktop, DesktopAction::Load);
    require(desktop.openingPointer(Phase::Down, fileMenu, menuBarY) &&
                desktop.openingPointer(Phase::Up, fileMenu, 85) && !desktop.takeEvent(),
            "Startup dispatched a Save action before a session existed");
    require(desktop.openingKey(27), "Disabled startup row closed its menu unexpectedly");
    require(desktop.openMenu(L'F') && desktop.openingKey(38) && desktop.openingKey(13),
            "The chooser could not activate Prepare Game Data from the File menu");
    requireEvent(desktop, DesktopAction::PrepareData);

    require(desktop.openMenu(L'O') && desktop.openingKey(40) && desktop.openingKey(13) &&
                !desktop.musicEnabled(),
            "Startup Options did not update the shared music preference");
    require(desktop.openMenu(L'S') && desktop.openingKey(13) && desktop.speedFactor() == 1,
            "Startup Speed did not select the first enabled preset");

    require(desktop.openingKey(0x77) && desktop.openingKey(39),
            "Startup Master Volume shortcut did not accept keyboard input");
    requireEvent(desktop, DesktopAction::Volume, 47);
    require(desktop.openingPointer(Phase::Down, 319, 240), "Startup slider did not capture");
    requireEvent(desktop, DesktopAction::Volume, 50);
    require(desktop.openingPointer(Phase::Move, 381, 240), "Startup slider did not drag");
    requireEvent(desktop, DesktopAction::Volume, 74);
    require(desktop.openingPointer(Phase::Up, -1, -1) && !desktop.takeEvent() &&
                desktop.openingKey(27),
            "Releasing outside the startup frame changed the volume or leaked input");

    QuickGame game(resources, testSeed);
    desktop.begin(game);
    require(desktop.openMenu(L'F') && desktop.key(game, 38) && desktop.key(game, 13),
            "A running session could not activate Prepare Game Data from the File menu");
    requireEvent(desktop, DesktopAction::PrepareData);
    require(!desktop.musicEnabled() && desktop.speedFactor() == 1 && desktop.key(game, 0x77) &&
                desktop.key(game, 37),
            "Entering the game did not retain the startup preferences or volume control");
    requireEvent(desktop, DesktopAction::Volume, 69);
    static_cast<void>(drawOpening());
    require(desktop.openingKey(0x77) && desktop.openingKey(39),
            "Returning to the chooser did not retain the shared volume control");
    requireEvent(desktop, DesktopAction::Volume, 74);
}

void checkDisplayScaleControls(const Resources &resources) {
    using Phase = DesktopPointerPhase;
    constexpr int scaleMenuRow = 8;
    constexpr int scaleMenuY = 25 + scaleMenuRow * 15;
    GameDesktop desktop(resources, 30);
    desktop.setSystemDisplayScale(150);
    const auto drawOpening = [&] {
        Frame frame(QuickGame::width * QuickGame::height, 0x123456U);
        desktop.renderOpening(frame);
        return frame;
    };
    const auto opening = drawOpening();
    const auto openScaleWithKeys = [&] {
        require(desktop.openMenu(L'O') && desktop.openingKey(38) && desktop.openingKey(13) &&
                    drawOpening() != opening && !desktop.takeEvent(),
                "Opening Options did not expose Display Scale to the keyboard");
    };
    openScaleWithKeys();
    require(desktop.openingKey(36) && desktop.openingKey(39) && desktop.openingKey(39) &&
                desktop.openingKey(39) && desktop.openingKey(13),
            "Display Scale did not accept keyboard selection in the chooser");
    requireEvent(desktop, DesktopAction::DisplayScale, 125);
    require(desktop.displayScalePercent() == 125 && drawOpening() == opening,
            "The chosen scale did not restore the chooser after keyboard selection");

    openScaleWithKeys();
    require(desktop.openingKey(35) && desktop.openingKey(27) && !desktop.takeEvent() &&
                desktop.displayScalePercent() == 125 && drawOpening() == opening,
            "Canceling the chooser's scale dialog changed the selected preference");

    require(desktop.openingPointer(Phase::Down, optionsMenu, menuBarY) &&
                desktop.openingPointer(Phase::Up, optionsMenu, scaleMenuY) &&
                drawOpening() != opening && !desktop.takeEvent(),
            "Opening Options did not expose Display Scale to the pointer");
    require(desktop.openingPointer(Phase::Down, 320, 265),
            "The chooser scale dialog did not accept a button click");
    static_cast<void>(desktop.openingPointer(Phase::Up, 320, 265));
    requireEvent(desktop, DesktopAction::DisplayScale, 300);
    require(desktop.displayScalePercent() == 300 && drawOpening() == opening,
            "The chooser did not keep the scale picked with the mouse");

    QuickGame game(resources, testSeed);
    desktop.begin(game);
    const auto originalActions = game.actionCount();
    require(desktop.displayScalePercent() == 300, "Starting a game lost the chosen display scale");
    const auto play = draw(desktop, game);
    menu(desktop, game, optionsMenu, scaleMenuRow);
    require(draw(desktop, game) != play && !desktop.takeEvent(),
            "Gameplay Options did not show Display Scale before applying a choice");
    click(desktop, game, 320, 185);
    requireEvent(desktop, DesktopAction::DisplayScale, 0);
    require(desktop.displayScalePercent() == 0 && draw(desktop, game) == play,
            "Clicking System did not return the game to its normal view");

    require(desktop.openMenu(L'O') && desktop.key(game, 38) && desktop.key(game, 13) &&
                desktop.key(game, 35) && desktop.key(game, 37) && desktop.key(game, 13),
            "Gameplay Options did not support a keyboard scale selection");
    requireEvent(desktop, DesktopAction::DisplayScale, 300);
    require(desktop.displayScalePercent() == 300, "The gameplay scale selection did not persist");

    menu(desktop, game, optionsMenu, scaleMenuRow);
    require(draw(desktop, game) != play && desktop.key(game, 36),
            "The gameplay scale dialog did not accept focus movement before canceling");
    click(desktop, game, 425, 160);
    require(!desktop.takeEvent() && desktop.displayScalePercent() == 300 &&
                draw(desktop, game) == play && game.actionCount() == originalActions,
            "Closing the scale dialog changed the scale or let input reach the game");

    menu(desktop, game, optionsMenu, scaleMenuRow);
    require(desktop.key(game, 35), "Display Scale did not focus the last choice before resizing");
    desktop.resize(320, 240);
    desktop.observe(game);
    const auto compactFrame = [&] {
        Frame frame(static_cast<std::size_t>(desktop.width()) * desktop.height());
        antcolonysim::test::renderDesktop(desktop, game, frame);
        return frame;
    };
    const auto previousSystem = compactFrame();
    desktop.setSystemDisplayScale(200);
    require(compactFrame() != previousSystem && desktop.displayScalePercent() == 300 &&
                !desktop.takeEvent(),
            "An open compact dialog did not refresh the System label independently of the choice");
    require(desktop.key(game, 13), "The resized display scale dialog lost keyboard focus");
    requireEvent(desktop, DesktopAction::DisplayScale, 400);

    struct CompactChoice { int x, y, percent; };
    constexpr std::array compactChoices{
        CompactChoice{160, 66, 0}, CompactChoice{90, 93, 75}, CompactChoice{160, 93, 100},
        CompactChoice{230, 93, 125}, CompactChoice{90, 119, 150}, CompactChoice{160, 119, 175},
        CompactChoice{230, 119, 200}, CompactChoice{90, 145, 250}, CompactChoice{160, 145, 300},
        CompactChoice{230, 145, 400},
    };
    for (const auto [x, y, percent] : compactChoices) {
        menu(desktop, game, optionsMenu, scaleMenuRow);
        click(desktop, game, x, y);
        requireEvent(desktop, DesktopAction::DisplayScale, static_cast<unsigned>(percent));
    }
    require(game.actionCount() == originalActions, "Compact Display Scale sent input to the simulation");
}

void checkAboutCredits(const Resources &resources) {
    using Phase = DesktopPointerPhase;
    GameDesktop desktop(resources, 30);
    desktop.setAboutCredits({"First project credit", "Second project credit",
                             "A third project credit", "A fourth project credit"});
    const auto openingFrame = [&] {
        Frame frame(QuickGame::width * QuickGame::height, 0x123456U);
        desktop.renderOpening(frame);
        return frame;
    };
    const auto verifyScroll = [&](const auto &paint, const auto &advance) {
        desktop.setBuildLabel({});
        const auto withoutLabel = paint();
        desktop.setBuildLabel("Release x64   0123456789ab");
        const auto first = paint();
        require(advance(300ms), "The About panel did not own the presentation clock");
        const auto second = paint();
        require(advance(400ms), "The About scroll stopped before its next frame");
        const auto third = paint();
        require(first != second && second != third && first != third,
                "The About panel did not draw distinct credit frames");
        std::size_t labelPixels = 0;
        for (std::size_t i = 0; i < first.size(); ++i) {
            if (first[i] == withoutLabel[i]) {
                continue;
            }
            ++labelPixels;
            require(first[i] == second[i] && first[i] == third[i],
                    "Scrolling credits changed a visible build ID pixel");
        }
        require(labelPixels > 0, "The About panel hid the build ID");
    };

    const auto closed = openingFrame();
    require(desktop.openingPointer(Phase::Down, fileMenu, menuBarY) &&
                desktop.openingPointer(Phase::Up, fileMenu, 25),
            "Opening File did not show its About action");
    verifyScroll(openingFrame, [&](auto elapsed) { return desktop.advanceAbout(elapsed); });
    require(desktop.openingKey(13) && !desktop.advanceAbout(1s) && openingFrame() == closed,
            "Opening About dismissal leaked into the chooser");

    QuickGame game(resources, testSeed);
    desktop.begin(game);
    const auto previousActions = game.actionCount();
    const auto gameFrame = [&] { return draw(desktop, game); };
    const auto withoutAbout = gameFrame();
    menu(desktop, game, fileMenu, 0);
    verifyScroll(gameFrame, [&](auto elapsed) { return desktop.advancePresentation(elapsed); });
    require(desktop.key(game, 27) && !desktop.advancePresentation(1s) &&
                gameFrame() == withoutAbout && game.actionCount() == previousActions,
            "In-game About dismissal changed the world or left the panel visible");
}

void checkStatusAndInfo(const Resources &resources) {
    QuickGame game(resources, testSeed);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    const auto palette = resources.palette();
    const auto pixel = [](const Frame &frame, int x, int y) {
        return frame[static_cast<std::size_t>(y * QuickGame::width + x)];
    };
    const auto score = ui::readWindow(resources, 24);
    const auto art = resources.picture(score.at(1).pictureId);
    const auto background = score.at(1).rect;
    menu(desktop, game, windowMenu, 6);
    const auto status = draw(desktop, game);
    int labels = 0;
    for (int y = score.at(2).rect.top(); y < score.at(5).rect.bottom(); ++y) {
        for (int x = background.left(); x < score.at(2).rect.left() - 3; ++x) {
            const auto at = static_cast<std::size_t>((y - background.top()) * art.width + x -
                                                     background.left());
            if (art.pixels[at] == 15 && pixel(status, x, y) == palette[15]) {
                ++labels;
            }
        }
    }
    require(labels > 200, "Status failed to paint its declared label illustration");
    click(desktop, game, background.left() + art.width / 2, background.bottom() - 4);

    menu(desktop, game, windowMenu, 5);
    const auto top = draw(desktop, game);
    const auto content = ui::readWindow(resources, 5).at(2).rect;
    const auto follow = [&](int cardId, int target) {
        const auto card = loadInfoCard(resources, static_cast<std::int16_t>(cardId));
        require(card.has_value(), "Info navigation witness could not resolve its card");
        for (const auto &entry : card->entries) {
            if (const auto *image = std::get_if<CardImage>(&entry)) {
                for (const auto &link : image->links) {
                    if (link.targetId == target) {
                        click(desktop, game,
                              content.left() + (link.bounds.left + link.bounds.right) / 2,
                              content.top() + (link.bounds.top + link.bounds.bottom) / 2);
                        return link.bounds;
                    }
                }
            }
        }
        throw std::runtime_error("Info navigation witness could not find its link");
    };
    const auto behaviorLink = follow(128, 146);
    const auto behavior = draw(desktop, game);
    int dark = 0, yellow = 0;
    for (int y = behaviorLink.top; y < behaviorLink.bottom; ++y) {
        for (int x = behaviorLink.left; x < behaviorLink.right; ++x) {
            const auto color = pixel(top, content.left() + x, content.top() + y);
            dark += color == palette[6];
            yellow += color == palette[1];
        }
    }
    require(behavior != top && dark > 50 && yellow == 0,
            "Info lost readable contrast or failed to open the Behavior card");

    static_cast<void>(follow(146, 1));
    require(draw(desktop, game) == top, "Info Previous lost the top card");
    static_cast<void>(follow(128, 171));
    const auto strategy = draw(desktop, game);
    require(strategy != top && strategy != behavior, "Strategy panel failed to paint");
    static_cast<void>(follow(171, 174));
    const auto shortcuts = draw(desktop, game);
    const auto previousActions = game.actionCount();
    require(desktop.scrollInfo(content.left() + 150, content.top() + 100, 30),
            "The Info viewport rejected scrolling an overflowing article");
    require(draw(desktop, game) != shortcuts && desktop.key(game, 33) &&
                draw(desktop, game) == shortcuts && game.actionCount() == previousActions,
            "Info scrolling failed to reveal text, return, or isolate gameplay");
    static_cast<void>(follow(174, 1));
    require(draw(desktop, game) == strategy, "Scrolled Info repositioned a navigation control");
}

std::optional<GridPoint> clickablePoint(const InfoCard &card, const CardLink &link) {
    const CardViewport local{0, 0, {{0, 0, card.width, card.height}}};
    for (int y = std::max(0, link.bounds.top); y < std::min(card.height, link.bounds.bottom); ++y) {
        for (int x = std::max(0, link.bounds.left); x < std::min(card.width, link.bounds.right);
             ++x) {
            if (cardLinkAt(card.entries, local, x, y) == link.targetId)
                return GridPoint{x, y};
        }
    }
    return std::nullopt;
}

bool scoreText(const Frame &frame, ui::Rect slot, std::string_view text, const ui::BitmapFont &font,
               std::uint32_t ink) {
    ui::Canvas mask(0);
    font.drawMenu(mask, 0, 0, text, 1);
    const int width = static_cast<int>(text.size()) * 7;
    std::vector<GridPoint> points;
    for (int y = 0; y < font.height(); ++y)
        for (int x = 0; x < width; ++x)
            if (mask.data()[ui::pixelOffset(x, y)])
                points.push_back({x, y});
    if (points.empty())
        return false;
    const auto bounds = std::ranges::minmax(points, std::ranges::less{}, &GridPoint::y);
    for (int y = slot.top() - bounds.min.y; y + bounds.max.y < slot.bottom(); ++y)
        for (int x = slot.left(); x + width <= slot.right(); ++x)
            if (std::ranges::all_of(points, [&](GridPoint point) {
                    return frame[ui::pixelOffset(x + point.x, y + point.y)] == ink;
                }))
                return true;
    return false;
}

void checkStatusValues(const Resources &resources) {
    const auto layout = ui::readWindow(resources, 24);
    const auto names = ui::stringList(resources, 1001);
    const auto prompts = ui::stringList(resources, 1010);
    const auto captions = ui::stringList(resources, 1800);
    const ui::BitmapFont font(resources.fontFile(3));
    const auto ink = resources.palette()[15];
    const std::array modes{std::pair{GameMode::Quick, 1u}, std::pair{GameMode::Tutorial, 0u},
                           std::pair{GameMode::Full, 2u}, std::pair{GameMode::Experimental, 3u}};
    for (const auto &[mode, name] : modes) {
        QuickGame game(resources, testSeed, mode);
        GameDesktop desktop(resources, 30);
        desktop.begin(game);
        const auto behind = draw(desktop, game);
        menu(desktop, game, windowMenu, 6);
        const auto frame = draw(desktop, game);
        for (std::size_t i = 2; i <= 5; ++i)
            require(scoreText(frame, layout.at(i).rect, "%", font, ink),
                    "Status omitted a local percentage inside its slot");
        const std::string_view strategic = mode == GameMode::Full ? std::string_view{"%"}
                                                                  : std::string_view{captions.at(16)};
        for (std::size_t i = 6; i <= 9; ++i)
            require(scoreText(frame, layout.at(i).rect, strategic, font, ink),
                    "Status rendered the wrong strategic field for its current mode");
        const auto title = mode == GameMode::Experimental
                               ? captions.at(17)
                               : captions.at(13) + names.at(name) + captions.at(14);
        require(scoreText(frame, layout.at(10).rect, title, font, ink),
                "The mode caption did not fit its Status field");
        auto footer = layout.at(12).rect;
        footer.edges[1] = layout.at(11).rect.bottom();
        require(scoreText(frame, footer, prompts.at(14), font, ink),
                "The dismiss prompt overlapped a Status value or the window border");
        const auto continueArea = layout.at(12).rect;
        click(desktop, game, (continueArea.left() + continueArea.right()) / 2,
              (continueArea.top() + continueArea.bottom()) / 2);
        require(draw(desktop, game) == behind && worldClicks(game) == 0,
                "Clicking Status did not dismiss it cleanly");
    }
}

void checkInfoCatalogThroughDesktop(const Resources &resources) {
    constexpr std::int16_t topCard = 128;
    std::map<std::int16_t, InfoCard> cards;
    for (std::int16_t id = 127; id <= 179; ++id) {
        auto card = loadInfoCard(resources, id);
        require(card.has_value(), "The installed Info catalog did not decode");
        cards.emplace(id, std::move(*card));
    }
    std::map<std::int16_t, std::vector<GridPoint>> routes{{topCard, {}}};
    std::vector<std::int16_t> pending{topCard};
    for (std::size_t next = 0; next < pending.size(); ++next) {
        const auto id = pending[next];
        const auto &card = cards.at(id);
        for (const auto &entry : card.entries) {
            const auto *image = std::get_if<CardImage>(&entry);
            if (!image)
                continue;
            for (const auto &link : image->links) {
                if (link.targetId <= 1 || routes.contains(link.targetId))
                    continue;
                const auto hit = clickablePoint(card, link);
                require(cards.contains(link.targetId) && hit.has_value(),
                        "A forward card link did not resolve to visible input");
                auto route = routes.at(id);
                route.push_back(*hit);
                routes.emplace(link.targetId, std::move(route));
                pending.push_back(link.targetId);
            }
        }
    }
    require(routes.size() == 51 && !routes.contains(127) && !routes.contains(129),
            "The installed catalog's clickable routes changed");

    QuickGame game(resources, testSeed);
    const auto previousActions = game.actionCount();
    const auto panel = ui::readWindow(resources, 5).at(2).rect;
    const auto palette = resources.palette();
    std::set<std::int16_t> popupTexts;
    std::set<std::uint64_t> rendered;
    std::map<std::int16_t, std::optional<IndexedPicture>> linkArt;
    std::set<std::int16_t> contrastSeen;
    for (const auto &[id, route] : routes) {
        GameDesktop desktop(resources, 30);
        desktop.begin(game);
        menu(desktop, game, windowMenu, 5);
        auto frame = draw(desktop, game);
        const auto clickCard = [&](GridPoint at) {
            click(desktop, game, panel.left() + at.x, panel.top() + at.y);
        };
        for (const auto at : route) {
            clickCard(at);
            auto changed = draw(desktop, game);
            require(changed != frame, "Clicking a card link left the previous page in place");
            frame = std::move(changed);
        }

        std::uint64_t signature = 14695981039346656037ULL;
        for (const auto pixel : frame)
            signature = (signature ^ pixel) * 1099511628211ULL;
        require(rendered.insert(signature).second, "Two Info routes rendered the same page");
        const auto &card = cards.at(id);
        for (const auto &entry : card.entries) {
            const auto *image = std::get_if<CardImage>(&entry);
            if (!image || image->links.empty())
                continue;
            for (const auto &link : image->links) {
                if (link.targetId >= 0 || !popupTexts.insert(link.targetId).second)
                    continue;
                const auto hit = clickablePoint(card, link);
                require(hit.has_value(), "A linked text popup had no visible click region");
                clickCard(*hit);
                require(draw(desktop, game) != frame && desktop.key(game, 27) &&
                            draw(desktop, game) == frame,
                        "A linked text popup did not paint and return to its card");
            }
            if (contrastSeen.contains(image->imageId))
                continue;
            auto [at, added] = linkArt.try_emplace(image->imageId);
            if (added && resources.record(ResourceKind::Bitmap, image->imageId)) {
                auto bitmap = resources.picture(image->imageId);
                if (std::ranges::all_of(bitmap.pixels, [](auto color) { return color <= 1; }))
                    at->second = std::move(bitmap);
            }
            if (!at->second)
                continue;
            const auto &bitmap = *at->second;
            bool readable = false;
            for (int y = std::max(0, image->bounds.top);
                 !readable && y < std::min({card.height, image->bounds.bottom,
                                            image->bounds.top + bitmap.height});
                 ++y) {
                for (int x = std::max(0, image->bounds.left);
                     x <
                     std::min({card.width, image->bounds.right, image->bounds.left + bitmap.width});
                     ++x) {
                    const auto source = static_cast<std::size_t>(
                        (y - image->bounds.top) * bitmap.width + x - image->bounds.left);
                    if (bitmap.pixels[source] != 1 ||
                        (!bitmap.opaque.empty() && bitmap.opaque[source] == 0))
                        continue;
                    const auto destination = ui::pixelOffset(panel.left() + x, panel.top() + y);
                    if (frame[destination] == palette[6]) {
                        readable = true;
                        break;
                    }
                }
            }
            if (readable)
                contrastSeen.insert(image->imageId);
        }
    }
    require(game.actionCount() == previousActions && popupTexts.size() == 28 &&
                contrastSeen.size() == 20,
            "Info catalog lost popup, high-contrast control, or input isolation coverage");
    std::cout << "Info desktop rendered " << rendered.size() << " reachable cards, "
              << popupTexts.size() << " popups and " << contrastSeen.size()
              << " high-contrast controls.\n";
}

class SaveFixture {
  public:
    SaveFixture() {
        const auto serial = std::chrono::steady_clock::now().time_since_epoch().count();
        directory_ =
            std::filesystem::temp_directory_path() / ("desktop-dos-save-" + std::to_string(serial));
        if (!std::filesystem::create_directory(directory_))
            throw std::runtime_error("Temporary DOS save directory already exists");
    }
    ~SaveFixture() {
        std::error_code ignored;
        std::filesystem::remove(path(), ignored);
        std::filesystem::remove(directory_, ignored);
    }
    [[nodiscard]] std::filesystem::path path() const {
        return directory_ / L"desktop.ant";
    }

  private:
    std::filesystem::path directory_;
};

auto censusFields(const ColonyCensus &census) {
    return std::tuple{census.workers, census.soldiers, census.breeders, census.eggs,
                      census.food, census.queenAlive, census.pickedUp, census.delivered,
                      census.eaten, census.laid, census.hatched};
}

void requireSameWorld(QuickGame &first, QuickGame &second) {
    const auto a = first.yellow(), b = second.yellow();
    require(a.x == b.x && a.y == b.y && a.direction == b.direction && a.colony == b.colony &&
                a.underground == b.underground && a.carryingFood == b.carryingFood,
            "State restore reconstructed a different yellow ant");
    require(first.simulation().turns() == second.simulation().turns() &&

                first.simulation().allocation(false) == second.simulation().allocation(false) &&
                first.simulation().allocation(true) == second.simulation().allocation(true),
            "State restore reconstructed a different clock, history, or allocation");
    for (const bool below : {false, true}) {
        for (const auto side : sides) {
            first.showPlane(below, side);
            second.showPlane(below, side);
            const auto &original = first.simulation().census(side);
            const auto &restored = second.simulation().census(side);
            require(censusFields(original) == censusFields(restored), "The DOS restore changed a colony census");
            require(restored.queenReserve == decodeDOSHealth(encodeDOSHealth(original.queenReserve)),
                    "The DOS restore did not apply the queen reserve's whole-point wire projection");
            const int width = below ? Nest::width : SurfaceWorld::width;
            for (int x = 0; x < width; ++x) {
                for (int y = 0; y < Nest::height; ++y) {
                    require(first.groundAt(x, y) == second.groundAt(x, y) &&
                                first.lifeAt(x, y) == second.lifeAt(x, y),
                            "State restore reconstructed different terrain or life tiles");
                }
            }
        }
    }
    first.showPlane(a.underground, a.colony);
    second.showPlane(b.underground, b.colony);
}

void checkStateSave(const Resources &resources) {
    QuickGame source(resources, testSeed);
    GameDesktop desktop(resources, 30);
    desktop.begin(source);
    draw(desktop, source);
    menu(desktop, source, windowMenu, 2);
    const auto initialActivity = source.simulation().allocation(false);
    desktop.down(source, 190, 350, false);
    desktop.move(source, 230, 429);
    desktop.up(source, 230, 429);
    require(source.simulation().allocation(false) != initialActivity,
            "Activity control did not change allocation");
    menu(desktop, source, windowMenu, 3);
    const auto initialCaste = source.simulation().allocation(true);
    click(desktop, source, 445, 350);
    require(source.simulation().allocation(true) != initialCaste,
            "Caste control did not change allocation");
    menu(desktop, source, windowMenu, 0);
    const int column = source.lastEntranceColumn(Side::Black);
    clickWorld(desktop, source, {column, 0});
    walkPlane(desktop, source, false);
    draw(desktop, source);
    clickSurfaceEntrance(desktop, source, column);
    walkPlane(desktop, source, true);
    clickWorld(desktop, source, {column, 0});
    const SaveFixture fixture;
    auto save = source.toDos();
    desktop.writeDosOptions(save);
    saveDosSimSave(fixture.path(), save);
    const auto file = loadDosSimSave(fixture.path());
    require(file == save && std::filesystem::file_size(fixture.path()) == DosSimSave::wireSize,
            "The fixed-size DOS game did not round-trip on disk");
    auto restored = QuickGame::fromDos(resources, file);
    requireSameWorld(source, *restored);
    GameDesktop ui(resources, 30);
    ui.begin(*restored);
    ui.readDosOptions(*restored, file);
    requireMaximizedEdit(resources, ui);
    walkPlane(ui, *restored, false);
    require(restored->turns() >= source.turns(),
            "Restoring a pending movement order reset game time");
}

} // namespace

void checkDesktop(const antcolonysim::Resources &resources) {
    checkWindowAnchorDecoding();
    checkDefaultViewport(resources);
    checkResponsiveViewport(resources);
    checkPrecisionDisplayInputs(resources);
    checkWindowCommands(resources);
    {
        QuickGame editor(resources, testSeed, GameMode::Experimental);
        GameDesktop desk(resources, 30);
        desk.begin(editor);
        const auto map = ui::readWindow(resources, 1).at(2).rect;
        const int cell = std::max(
            1, std::min((map.right() - map.left()) / 128, (map.bottom() - map.top()) / 64));
        const int left = (map.left() + map.right() - 128 * cell) / 2;
        const int top = (map.top() + map.bottom() - 64 * cell) / 2;
        menu(desk, editor, windowMenu, 1);
        editor.setExperimentalTool(ExperimentalTool::Food);
        bool painted = false;
        for (int y = 2; y < 60 && !painted; ++y)
            for (int x = 2; x < 125 && !painted; ++x) {
                if (editor.groundAt(x, y) >= 16 || editor.lifeAt(x, y))
                    continue;
                click(desk, editor, left + x * cell, top + y * cell);
                painted = editor.groundAt(x, y) == 0x48;
                if (painted) {
                    click(desk, editor, left + x * cell, top + y * cell, true);
                    require(editor.groundAt(x, y) < 16,
                            "Map brush could not erase its own food pile");
                }
            }
        require(painted, "Experimental overview clicks failed to apply the selected tool");
    }
    for (const auto mode :
         {GameMode::Quick, GameMode::Tutorial, GameMode::Full, GameMode::Experimental}) {
        QuickGame game(resources, testSeed, mode);
        GameDesktop desktop(resources, 30);
        desktop.begin(game);
        requireMaximizedEdit(resources, desktop);
        auto saved = game.toDos();
        desktop.writeDosOptions(saved);
        auto loaded = QuickGame::fromDos(resources, saved);
        desktop.begin(*loaded);
        desktop.readDosOptions(*loaded, saved);
        require(!desktop.yardInFront() && loaded->mode() == mode,
                "The local save did not restore its gameplay mode and view");
        requireMaximizedEdit(resources, desktop);
        desktop.begin(game);
        for (int pass = 0; pass < 2; ++pass) {
            for (int item = 0; item < 7; ++item) {
                menu(desktop, game, windowMenu, item);
                draw(desktop, game);
            }
            Frame strategic;
            for (int item = 0; item < 8; ++item) {
                if (item == 4)
                    continue; // Menu separator.
                menu(desktop, game, viewMenu, item);
                auto frame = draw(desktop, game);
                if (item < 4)
                    require(desktop.yardInFront(), "View menu did not activate the yard");
                if (item == 2)
                    strategic = frame;
                if (item == 3)
                    require(frame != strategic, "Strategic and Graphic drew the same diagram");
            }
            for (int i = 0; i < 32; ++i)
                game.update(125ms);
        }
    }

    checkLowerPanel(resources);
    checkNestedHitsAndDrag(resources);
    checkClockAndVolume(resources);
    checkOpeningControls(resources);
    checkDisplayScaleControls(resources);
    checkArchiveTitles(resources);
    checkAboutCredits(resources);
    checkStatusAndInfo(resources);
    checkStatusValues(resources);
    checkInfoCatalogThroughDesktop(resources);
    checkStateSave(resources);
    std::cout << "Desktop seed 14161: paired nest and surface entrances, controls and "
                 "DOS state restore verified.\n";
}
