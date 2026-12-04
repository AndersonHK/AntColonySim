#include "GameDesktop.h"
#include "IndexedFrameOracle.h"
#include "GameAudio.h"
#include "FoundingSiteFixture.h"
#include "GuiResources.h"
#include "MenuBar.h"
#include "Opening.h"
#include "QuickGame.h"
#include "Resources.h"
#include "SessionFiles.h"
#include "DosSimSave.h"
#include "Tiles.h"
#include "YardPanel.h"
#include "YardView.h"

#include "../foundation/MapProjection.h"
#include "../foundation/SnapshotFiles.h"
#include "../platform/SaveFiles.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <optional>
#include <stdexcept>

antcolonysim::DosSimSave persistScenarioSave(const antcolonysim::DosSimSave &save);

namespace {
using namespace antcolonysim;
using namespace std::chrono_literals;
using Side = Nest::Colony;
using Frame = std::vector<std::uint32_t>;

constexpr std::uint16_t seed = 0x3751;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

class SaveFixture {
  public:
    SaveFixture() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        dir_ = std::filesystem::temp_directory_path() /
               ("scenario-desktop-" + std::to_string(storage::processId()) + "-" +
                std::to_string(stamp));
        if (!std::filesystem::create_directory(dir_))
            throw std::runtime_error("Scenario test directory already exists");
    }
    ~SaveFixture() {
        std::error_code error;
        std::filesystem::remove(path(), error);
        std::filesystem::remove(nativePath(), error);
        std::filesystem::remove(previousNativePath(), error);
        std::filesystem::remove(previousDosPath(), error);
        std::filesystem::remove(dir_, error);
    }
    SaveFixture(const SaveFixture &) = delete;
    SaveFixture &operator=(const SaveFixture &) = delete;
    [[nodiscard]] std::filesystem::path path() const {
        return dir_ / L"scenario.ant";
    }
    [[nodiscard]] std::filesystem::path nativePath() const {
        return dir_ / L"scenario.antx";
    }
    [[nodiscard]] std::filesystem::path previousNativePath() const {
        return dir_ / L"scenario.colony";
    }
    [[nodiscard]] std::filesystem::path previousDosPath() const {
        return dir_ / L"scenario.SIM";
    }

  private:
    std::filesystem::path dir_;
};

void click(GameDesktop &desktop, QuickGame &game, int x, int y, bool alternate = false) {
    desktop.down(game, x, y, alternate);
    desktop.up(game, x, y);
}

GridPoint center(ui::Rect box) {
    return {(box.left() + box.right()) / 2, (box.top() + box.bottom()) / 2};
}

void clickTools(const Resources &resources, GameDesktop &desktop, QuickGame &game, int row = 0) {
    const auto layout = ui::readWindow(resources, 0);
    const auto button = center(layout.at(7).rect);
    const auto view = desktop.viewBounds();
    click(desktop, game, button.x + view[0] - layout.at(4).rect.left(),
          button.y + view[1] - layout.at(4).rect.top());
    click(desktop, game, 110, 88 + 20 * row);
}

GridPoint screenPoint(GameDesktop &desktop, QuickGame &game, GridPoint at) {
    const auto [left, top, right, bottom] = desktop.viewBounds();
    const auto [worldX, worldY] = game.viewOrigin();
    const auto x = left + 16 * (at.x - worldX) + 8;
    const auto y = top + 16 * (at.y - worldY) + 8;
    require(x >= left && x < right && y >= top && y < bottom,
            "Scenario desktop fixture targeted an offscreen tile");
    return {x, y};
}

void clickWorld(GameDesktop &desktop, QuickGame &game, GridPoint at, bool alternate) {
    const auto point = screenPoint(desktop, game, at);
    click(desktop, game, point.x, point.y, alternate);
}

std::unique_ptr<QuickGame> choose(const Resources &resources, GameDesktop &desktop,
                                  Opening &opening, std::size_t object, OpeningChoice expected,
                                  GameMode mode) {
    opening.resetChooser();
    const auto button = center(ui::readWindow(resources, 2).at(object).rect);
    using Phase = DesktopPointerPhase;
    require(!desktop.openingPointer(Phase::Down, button.x, button.y),
            "Desktop intercepted the scenario chooser button");
    opening.click(button.x, button.y);
    require(!desktop.openingPointer(Phase::Up, button.x, button.y),
            "Desktop intercepted the release of a scenario chooser button");
    opening.update(300ms);
    require(opening.takeChoice() == expected && !opening.takeChoice(),
            "Opening selected the wrong scenario or dispatched it twice");
    auto game = std::make_unique<QuickGame>(resources, seed, mode);
    desktop.begin(*game);
    return game;
}

void fileEvent(GameDesktop &desktop, QuickGame &game, int row, DesktopAction action) {
    click(desktop, game, 20, 8);
    click(desktop, game, 20, 25 + row * 15);
    const auto event = desktop.takeEvent();
    require(event && event->action == action && !desktop.takeEvent(),
            "Scenario desktop did not dispatch the requested file action");
}

void checkSaveExtensions(const Resources &resources) {
    const SaveFixture files;
    QuickGame game(resources, seed, GameMode::Quick);
    game.update(125ms);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    const auto native = game.toNative(desktop.nativeOptions());
    require(storage::create(files.previousNativePath(), native), "Could not create an earlier native save");
    const auto previous = loadSessionFile(resources, files.previousNativePath());
    require(!previous.imported && previous.game->toNative(previous.options) == native,
            "The session loader changed the state of an earlier native save");
    saveNativeFile(files.nativePath(), previous.game->toNative(previous.options));
    const auto current = loadSessionFile(resources, files.nativePath());
    require(!current.imported && current.game->toNative(current.options) == native &&
                loadNativeFile(files.previousNativePath()) == native,
            "Resaving as .antx changed the earlier native save or the resumed session");

    const auto dos = game.toDos();
    for (const auto &path : {files.path(), files.previousDosPath()}) {
        saveDosSimSave(path, dos);
        const auto imported = loadSessionFile(resources, path);
        require(imported.imported && *imported.imported == dos && imported.game->turns() == game.turns(),
                "The session loader did not import a supported DOS save");
    }
}

std::unique_ptr<QuickGame> roundTrip(const Resources &resources, GameDesktop &desktop,
                                     QuickGame &game, const std::filesystem::path &path) {
    fileEvent(desktop, game, 5, DesktopAction::SaveAs);
    const auto written = game.toDos();
    saveDosSimSave(path, written);
    require(std::filesystem::file_size(path) == DosSimSave::wireSize,
            "A scenario save did not use the DOS record lengths");
    fileEvent(desktop, game, 3, DesktopAction::Load);
    const auto saved = loadDosSimSave(path);
    require(saved == written, "A scenario save did not round-trip on disk");
    auto restored = QuickGame::fromDos(resources, saved);
    require(restored->mode() == game.mode() && restored->turns() == game.turns(),
            "A loaded scenario changed its mode or completed turns");
    desktop.begin(*restored);
    return restored;
}

void checkDesktopTutorial(const Resources &resources, GameDesktop &desktop, Opening &opening,
                          const std::filesystem::path &path) {
    auto game = choose(resources, desktop, opening, 6, OpeningChoice::Tutorial, GameMode::Tutorial);
    Frame welcome(QuickGame::width * QuickGame::height), next(welcome.size());
    antcolonysim::test::renderDesktop(desktop, *game, welcome);
    require(game->mode() == GameMode::Tutorial &&
                game->tutorial().lesson() == TutorialLesson::Welcome,
            "The Tutorial desktop started beyond the welcome lesson");
    const auto view = desktop.viewBounds();
    click(desktop, *game, view[0] + 6, view[3] + 3);
    require(game->tutorial().lesson() == TutorialLesson::Dig,
            "Clicking the maximized Tutorial ribbon did not advance the lesson");
    antcolonysim::test::renderDesktop(desktop, *game, next);
    require(welcome != next, "Tutorial did not redraw guidance after acknowledgment");
    const auto player = game->yellow();
    clickWorld(desktop, *game, {player.x, player.y + 2}, true);
    for (int t = 0; t < 24 && game->tutorial().lesson() == TutorialLesson::Dig; ++t)
        game->update(125ms);
    require(game->tutorial().lesson() == TutorialLesson::GoOutside,
            "A desktop excavation did not advance the tutorial");
    const auto restored = roundTrip(resources, desktop, *game, path);
    require(restored->mode() == GameMode::Tutorial &&
                restored->tutorial().lesson() == TutorialLesson::GoOutside,
            "Loaded Tutorial lost the lesson advanced from the desktop");
}

void moveDesktopFounderToSite(GameDesktop &desktop, QuickGame &game) {
    require(game.foundingQueen() && !game.underground(),
            "Full Game did not show the surface founder");
    const auto site = test::nearbyFoundingSite(game);
    require(site.has_value(), "The desktop Full Game fixture had no clear founding footprint");
    const auto reachedSite = [&] { return GridPoint{game.yellow().x, game.yellow().y} == *site; };
    if (!reachedSite()) {
        game.centerAt(site->x, site->y);
        clickWorld(desktop, game, *site, false);
        for (int turn = 0; turn < 64 && !reachedSite(); ++turn)
            game.update(125ms);
        require(reachedSite(), "The queen could not reach a clear footprint for the Dig Hole tool");
    }
}

void digDesktopChamber(GameDesktop &desktop, QuickGame &game, int depth) {
    for (int t = 0; t < 8 && !game.underground(); ++t)
        game.update(125ms);
    require(game.foundingQueen() && game.yellow().underground,
            "The desktop Dig Hole tool did not take the queen underground");
    const int shaft = game.yellow().x;
    clickWorld(desktop, game, {shaft, depth}, true);
    for (int t = 0; t < 24 && game.yellow().y != depth; ++t)
        game.update(125ms);
    require(game.yellow().y == depth, "The founder could not excavate the starting chamber");
    clickWorld(desktop, game, {shaft, 6}, false);
    for (int t = 0; t < 8 && game.yellow().y != 6; ++t)
        game.update(125ms);
    require(game.yellow().y == 6, "The founder could not return to the chamber for Start Brood");
}

void establishDesktopColony(const Resources &resources, GameDesktop &desktop, QuickGame &game) {
    moveDesktopFounderToSite(desktop, game);
    clickTools(resources, desktop, game);
    digDesktopChamber(desktop, game, 8);
    clickTools(resources, desktop, game);
    require(!game.foundingQueen() && game.simulation().census(Side::Black).queenAlive,
            "The desktop Start Brood tool did not establish the black queen");
}

using TilePixels = std::array<std::uint32_t, 16 * 16>;

TilePixels visibleTile(const Frame &frame, const GameDesktop &desktop, const QuickGame &game,
                       GridPoint at) {
    const auto [left, top, right, bottom] = desktop.viewBounds();
    const auto [x, y] = game.viewOrigin();
    const auto pixelX = left + (at.x - x) * 16;
    const auto pixelY = top + (at.y - y) * 16;
    require(pixelX >= left && pixelX + 16 <= right && pixelY >= top && pixelY + 16 <= bottom,
            "The tested player sprite fell outside the local viewport");
    TilePixels result{};
    for (int row = 0; row < 16; ++row)
        std::copy_n(frame.begin() + (pixelY + row) * QuickGame::width + pixelX, 16,
                    result.begin() + row * 16);
    return result;
}

TilePixels originalSprite(const Tiles &tiles, const QuickGame &game, GridPoint at,
                          std::optional<TileSprite> sprite = {}) {
    TilePixels expected{};
    const auto ground =
        static_cast<std::uint8_t>(game.groundAt(at.x, at.y) + (game.underground() ? 0x90 : 0));
    tiles.compose(expected, ground, sprite);
    return expected;
}

bool matchesPicture(const Resources &resources, const Frame &frame, const IndexedPicture &picture,
                    GridPoint origin) {
    const auto palette = resources.palette();
    // The birth caption is drawn over the picture's top rows.
    for (int row = picture.height / 3; row < picture.height * 2 / 3; ++row)
        for (int col = 0; col < picture.width; ++col) {
            const auto pixel = static_cast<std::size_t>(row * picture.width + col);
            if (frame[ui::pixelOffset(origin.x + col, origin.y + row)] !=
                palette[picture.pixels[pixel]])
                return false;
        }
    return true;
}

void requireFullOpeningPanels(const Resources &resources, const Frame &frame) {
    const auto map = ui::readWindow(resources, 1).front().rect;
    const auto yard = ui::readWindow(resources, 25).front().rect;
    const ui::Rect startingMap{{yard.left(), yard.top(), yard.left() + (map.right() - map.left()),
                                yard.top() + (map.bottom() - map.top())}};
    // The foremost window is first. Test only the visible part of each underlying window.
    const std::array windows{ui::readWindow(resources, 0).front().rect, startingMap,
                             ui::readWindow(resources, 18).front().rect,
                             ui::readWindow(resources, 19).front().rect};
    const auto background = frame.back();
    const int mapTopX = (windows.front().right() + startingMap.right()) / 2;
    const int mapRightY = startingMap.top() + 3;
    require(frame[ui::pixelOffset(mapTopX, startingMap.top() - 1)] == background &&
                frame[ui::pixelOffset(mapTopX, startingMap.top())] != background &&
                frame[ui::pixelOffset(startingMap.right() - 1, mapRightY)] != background &&
                frame[ui::pixelOffset(startingMap.right(), mapRightY)] == background,
            "The startup Map did not inherit the Yard's original window origin");
    for (std::size_t index = 1; index < windows.size(); ++index) {
        const auto visible = ui::intersect(windows[index], ui::screen);
        int exposed = 0, drawn = 0;
        const auto above = std::span{windows}.first(index);
        for (int y = visible.top(); y < visible.bottom(); ++y)
            for (int x = visible.left(); x < visible.right(); ++x) {
                if (std::ranges::any_of(above,
                                        [&](ui::Rect window) { return window.contains(x, y); }))
                    continue;
                ++exposed;
                drawn += frame[ui::pixelOffset(x, y)] != background;
            }
        require(exposed > 0 && drawn > exposed / 2,
                "Full Game did not open Map, Behavior and Caste behind the local view");
    }
}

void requireFullOpeningReminder(const Resources &resources, const GameDesktop &desktop,
                                const Frame &frame) {
    const auto warnings = ui::stringList(resources, 1020);
    const auto &prompt = warnings.at(3);
    const ui::BitmapFont font(resources.fontFile(1));
    const auto [left, top, right, bottom] = desktop.viewBounds();
    const int width = font.width(prompt);
    const int x = (left + right - width) / 2;
    const int y = top + 3;
    const auto palette = resources.palette();
    ui::Canvas expected(0);
    font.draw(expected, x, y, prompt, 15, std::nullopt);
    for (int row = y; row < y + font.height(); ++row)
        for (int col = x; col < x + width; ++col) {
            const auto at = ui::pixelOffset(col, row);
            require(frame[at] == palette[expected.data()[at]],
                    "The DOS founder reminder was missing from the top of the local view");
        }
}

void chooseFounderDig(const Resources &resources, GameDesktop &desktop, QuickGame &game) {
    const auto ant = game.yellow();
    game.centerAt(ant.x, ant.y);
    const auto point = screenPoint(desktop, game, {ant.x, ant.y});
    desktop.down(game, point.x, point.y, DesktopClick::Primary);
    const auto objects = ui::readWindow(resources, 8, {point.x, point.y});
    const auto picture = resources.picture(4502);
    Frame frame(QuickGame::width * QuickGame::height);
    desktop.advancePresentation(329ms);
    antcolonysim::test::renderDesktop(desktop, game, frame);
    require(!matchesPicture(resources, frame, picture, point),
            "A short primary press opened the founder menu before six DOS ticks");
    desktop.advancePresentation(1ms);
    antcolonysim::test::renderDesktop(desktop, game, frame);
    require(matchesPicture(resources, frame, picture, point),
            "The founder menu did not draw its installed Dig Hole, Start Brood and Help artwork");
    const auto dig = center(objects.at(2).rect);
    desktop.move(game, dig.x, dig.y);
    desktop.up(game, dig.x, dig.y);
}

void checkDesktopFounderHandoff(const Resources &resources, const std::filesystem::path &path) {
    using enum TileSprite::Bank;
    using enum TileSprite::Inversion;
    GameDesktop desktop(resources, 30);
    Opening opening(resources);
    auto game = choose(resources, desktop, opening, 3, OpeningChoice::FullGame, GameMode::Full);
    const Tiles tiles(resources);
    const auto initial = game->yellow();
    const auto start = game->toDos();
    require(
        game->foundingQueen() && !initial.underground && start.get("MeType") == 0x40 &&
            start.get("MeNestStarted") == 0 && !game->simulation().census(Side::Black).queenAlive,
        "Full Game did not begin with a controllable winged founder and no resident black queen");
    Frame frame(QuickGame::width * QuickGame::height);
    antcolonysim::test::renderDesktop(desktop, *game, frame);
    requireFullOpeningReminder(resources, desktop, frame);
    const auto startup = desktop.snapshot(*game);
    const GridPoint initialAt{initial.x, initial.y};
    require(visibleTile(frame, desktop, *game, initialAt) ==
                originalSprite(tiles, *game, initialAt,
                               TileSprite{static_cast<std::uint8_t>(0x40 + initial.direction),
                                          Surface, None}),
            "The fresh Full Game rendered a worker in place of the original surface founder");

    constexpr int titleButtonInset = 7;
    click(desktop, *game, desktop.width() - titleButtonInset, MenuBar::barHeight + 8);
    desktop.observe(*game);
    antcolonysim::test::renderDesktop(desktop, *game, frame);
    requireFullOpeningPanels(resources, frame);
    const auto edit = ui::readWindow(resources, 0).front().rect;
    click(desktop, *game, edit.right() - titleButtonInset, edit.top() + 8);
    desktop.observe(*game);

    moveDesktopFounderToSite(desktop, *game);
    chooseFounderDig(resources, desktop, *game);
    digDesktopChamber(desktop, *game, 9);
    const auto founder = game->yellow();
    const GridPoint oldHead{founder.x, founder.y};
    const int workerDirection = founder.direction ^ 4;
    const auto opposite = clockwiseDirections[static_cast<std::size_t>(workerDirection)];
    const auto birth = gridNeighbor(gridNeighbor(oldHead, opposite), opposite);
    antcolonysim::test::renderDesktop(desktop, *game, frame);
    require(game->toDos().get("MeType") == 0x40 &&
                visibleTile(frame, desktop, *game, oldHead) ==
                    originalSprite(tiles, *game, oldHead,
                                   TileSprite{static_cast<std::uint8_t>(0x40 + founder.direction),
                                              Nest, None}),
            "Entering the nest changed the controlled founder's original underground art");

    GameDesktop withoutFrames(resources, 0);
    withoutFrames.begin(*game);
    GameDesktop audioOnly(resources, 0);
    GameAudio offlineAudio(resources, AudioOutput::Offline);
    audioOnly.begin(*game);
    offlineAudio.beginSession(*game);
    require(desktop.key(*game, '2'), "Start Brood keyboard command was unavailable");
    desktop.observe(*game);
    withoutFrames.observe(*game);
    require(withoutFrames.advancePresentation(10s) &&
                withoutFrames.takeCues() ==
                    std::vector{TimedDesktopCue{DesktopCue::FirstWorkerEgg, 0ms},
                                TimedDesktopCue{DesktopCue::FirstWorkerHatch, 2144ms}} &&
                !withoutFrames.advancePresentation(16ms) && withoutFrames.takeCues().empty(),
            "A dropped sequence lost, repeated, or reordered a first-worker audio cue");
    if (resources.hasSoundArchive()) {
        audioOnly.observe(*game);
        require(audioOnly.advancePresentation(10s),
                "Audio-only presentation failed to advance the birth");
        offlineAudio.update(10s, 10s, game.get(), audioOnly, false);
        require(offlineAudio.waitIdle(5s), "The first-worker audio worker did not drain");
        const auto music = offlineAudio.player().evidence(AudioChannel::Music);
        const auto effects = offlineAudio.player().evidence(AudioChannel::Effects);
        constexpr std::uint64_t hatch = 2144 * (PcmPlayer::sampleClockRate / 1000);
        require(music.acceptedClips == 2 && effects.acceptedClips == 2 &&
                    music.offlineStartSample == hatch && effects.offlineStartSample == hatch &&
                    offlineAudio.player().offlineSampleCursor() == 10 * PcmPlayer::sampleClockRate &&
                    offlineAudio.player().deviceOpenAttempts() == 0,
                "A whole skipped first-worker animation collapsed the sample-time cue interval");
    }
    const auto worker = game->yellow();
    const auto savedBirth = game->toDos();
    require(
        !game->foundingQueen() && game->simulation().census(Side::Black).queenAlive &&
            game->simulation().queen(Side::Black) == oldHead && worker.underground &&
            GridPoint{worker.x, worker.y} == birth && worker.direction == workerDirection &&
            game->yellowHealth() == Nourishment::maximumReserve && savedBirth.get("MeType") == 0x10 &&
            savedBirth.get("MeNestStarted") == 1,
        "Start Brood did not keep the established queen and hand control to its separate worker");

    const auto dialog = resources.picture(9101);
    const auto anchor = ui::readWindow(resources, 26).at(1).rect;
    const GridPoint origin{anchor.left(), anchor.top()};
    int eggStage = 0;
    bool showedBirth = false;
    for (int t = 0; t < 120 && !showedBirth; ++t) {
        antcolonysim::test::renderDesktop(desktop, *game, frame);
        showedBirth = matchesPicture(resources, frame, dialog, origin);
        if (!showedBirth) {
            const auto sprite = visibleTile(frame, desktop, *game, birth);
            for (int stage = 1; stage <= 7; ++stage) {
                if (sprite != originalSprite(tiles, *game, birth,
                                             TileSprite{static_cast<std::uint8_t>(stage),
                                                        Nest, AllPlanes}))
                    continue;
                require(stage == eggStage || stage == eggStage + 1,
                        "First worker birth skipped or reversed an original egg stage");
                eggStage = stage;
                require(visibleTile(frame, desktop, *game, oldHead) ==
                            originalSprite(tiles, *game, oldHead,
                                           TileSprite{static_cast<std::uint8_t>(0x60 + founder.direction),
                                                      Nest, None}),
                        "The founder did not stay visible beside the growing worker egg");
                break;
            }
            desktop.advancePresentation(50ms);
        }
    }
    require(
        eggStage == 7 && showedBirth,
        "First worker birth did not render all seven original egg stages and the birth picture");
    Frame retained(frame.size());
    antcolonysim::test::composeFrame(startup.view(), retained);
    requireFullOpeningReminder(resources, desktop, retained);
    require(desktop.key(*game, 13), "The first worker birth picture could not be dismissed");
    antcolonysim::test::renderDesktop(desktop, *game, frame);
    require(visibleTile(frame, desktop, *game, birth) ==
                originalSprite(tiles, *game, birth,
                               TileSprite{static_cast<std::uint8_t>(0x10 + worker.direction),
                                          Nest, None}),
            "After dismissal the local view did not draw the original worker art");
    const auto step = gridNeighbor(birth, opposite);
    clickWorld(desktop, *game, step, false);
    for (int t = 0; t < 8 && GridPoint{game->yellow().x, game->yellow().y} != step; ++t)
        game->update(125ms);
    require(GridPoint{game->yellow().x, game->yellow().y} == step,
            "The worker could not move under desktop control after the birth sequence");

    const auto restored = roundTrip(resources, desktop, *game, path);
    antcolonysim::test::renderDesktop(desktop, *restored, frame);
    require(
        restored->toDos().get("MeType") == 0x10 && restored->yellow().y == step.y &&
            restored->simulation().queen(Side::Black) == oldHead,
        "Loading immediately after the handoff lost its controlled worker or established queen");
}

void checkDesktopFull(const Resources &resources, GameDesktop &desktop, Opening &opening,
                      const std::filesystem::path &path) {
    auto game = choose(resources, desktop, opening, 3, OpeningChoice::FullGame, GameMode::Full);
    establishDesktopColony(resources, desktop, *game);
    const auto restored = roundTrip(resources, desktop, *game, path);
    require(restored->mode() == GameMode::Full && !restored->foundingQueen() &&
                restored->simulation().census(Side::Black).queenAlive,
            "Loaded Full Game lost the queen established from the desktop");
}

void openYard(GameDesktop &desktop, QuickGame &game) {
    click(desktop, game, 112, 8);
    click(desktop, game, 112, 25);
    require(desktop.yardInFront(), "View did not open the Yard panel");
}

void checkYardViews(const Resources &resources) {
    QuickGame game(resources, seed, GameMode::Full);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    openYard(desktop, game);
    const auto layout = ui::readWindow(resources, 25);
    Frame previous(QuickGame::width * QuickGame::height), current(previous.size());
    antcolonysim::test::renderDesktop(desktop, game, previous);
    constexpr std::array controls{std::pair{8, 1}, std::pair{9, 2}, std::pair{10, 3}, std::pair{8, 0}};
    for (const auto [control, mode] : controls) {
        const auto at = center(layout.at(control).rect);
        click(desktop, game, at.x, at.y);
        antcolonysim::test::renderDesktop(desktop, game, current);
        require(desktop.visibleYardMode() == mode && current != previous,
                "A Yard view hotspot did not update the selected view and artwork");

        auto saved = game.toDos();
        desktop.writeDosOptions(saved);
        require(saved.get("MapMode") == 0 && saved.get("YardMode") == mode,
                "A visible Yard mode was missing from the DOS options");
        GameDesktop restored(resources, 30);
        restored.begin(game);
        restored.readDosOptions(game, saved);
        require(restored.visibleYardMode() == mode, "DOS options did not reopen the selected Yard view");
        current.swap(previous);
    }
}

void selectStrategicPatch(const Resources &resources, GameDesktop &desktop, QuickGame &game,
                          GridPoint target) {
    click(desktop, game, 112, 8);
    click(desktop, game, 112, 55);
    require(desktop.visibleYardMode() == 2, "View > Strategic did not open the strategic yard");
    Frame frame(QuickGame::width * QuickGame::height);
    antcolonysim::test::renderDesktop(desktop, game, frame);
    const auto view = ui::readWindow(resources, 25).at(2).rect;
    const GridPoint origin{view.left(), view.top()};
    const auto offset = yardPatchOffset(origin, target);
    const GridPoint pixel{offset.x + 178, offset.y + 70};
    require(yardPatchAt(origin, pixel) == target, "Strategic patch fixture missed its target");
    click(desktop, game, pixel.x, pixel.y);
    require(game.yard().current() == target && !desktop.yardInFront(),
            "The strategic patch click did not reopen the selected local view");
}

void requireSeededRocks(QuickGame &game, std::uint16_t worldSeed) {
    const SurfaceWorld seeded(worldSeed);
    game.showPlane(false, Side::Black);
    int rocks = 0;
    for (int x = 0; x < SurfaceWorld::width; ++x)
        for (int y = 0; y < SurfaceWorld::height; ++y) {
            const auto actual = game.groundAt(x, y);
            const auto original = seeded.tile(x, y);
            if (test::rockTile(actual) || test::rockTile(original)) {
                require(actual == original, "A strategic transfer used a different surface seed");
                ++rocks;
            }
        }
    require(rocks > 0, "The terrain seed witness had no rocks");
}

void requireYardPrompt(const Resources &resources, GameDesktop &desktop, QuickGame &game,
                       ui::Rect box, std::string_view message) {
    Frame frame(static_cast<std::size_t>(desktop.width()) * desktop.height());
    antcolonysim::test::renderDesktop(desktop, game, frame);
    const ui::BitmapFont font(resources.fontFile(3));
    ui::Canvas textMask(0, desktop.width(), desktop.height());
    const int x =
        std::max(box.left(), (box.left() + box.right() - static_cast<int>(message.size()) * 7) / 2);
    const int y = (box.top() + box.bottom() - font.height()) / 2;
    font.drawMenu(textMask, x, y, message, 1);
    const auto palette = resources.palette();
    int tested = 0;
    // Compare the entire text band, including blanks between glyphs, inside the window border.
    for (int row = y; row < y + font.height(); ++row)
        for (int col = box.left() + 3; col < box.right() - 3; ++col) {
            const auto pixel = static_cast<std::size_t>(row) * desktop.width() + col;
            const bool glyph = textMask.data()[pixel] != 0;
            require(frame[pixel] == palette[glyph ? 15 : 12],
                    "The Yard status line contains missing or overlapping text");
            tested += glyph;
        }
    require(tested > 0, "Yard feedback did not fit its message area");
}

void checkYardMatingControls(const Resources &resources) {
    QuickGame game(resources, seed, GameMode::Full);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    openYard(desktop, game);

    const auto objects = ui::readWindow(resources, 25);
    const auto frame = objects.front().rect;
    const YardPanel::Layout layout{objects, {frame.left(), frame.top()}, ui::screen};
    const auto mating = layout.automaticMating();
    require(mating.left() >= layout.object(11).right() && mating.right() <= layout.object(13).left() &&
                mating.bottom() <= frame.bottom() && !game.automaticMating(),
            "AUTO MATE overlapped the Yard controls or started enabled");
    const auto palette = resources.palette();
    const auto requireBevel = [&](QuickGame &session, ui::Rect button, bool pressed) {
        Frame picture(static_cast<std::size_t>(desktop.width()) * desktop.height());
        antcolonysim::test::renderDesktop(desktop, session, picture);
        const int x = center(button).x;
        const auto pixel = [&](int row) { return picture[static_cast<std::size_t>(row) * desktop.width() + x]; };
        require(pixel(button.top()) == palette[pressed ? 15 : 0] &&
                    pixel(button.bottom() - 1) == palette[pressed ? 0 : 15],
                "The AUTO MATE bevel did not show its selected state");
    };
    requireBevel(game, mating, false);

    const bool priorPlacement = game.yard().automatic();
    const auto toggle = center(mating);
    click(desktop, game, toggle.x, toggle.y);
    require(game.automaticMating() && game.yard().automatic() == priorPlacement &&
                !game.yard().swarmTurns(),
            "Enabling Auto-mate changed placement or started a flight before founding");
    requireBevel(game, mating, true);

    const auto placement = center(layout.object(priorPlacement ? 14 : 13));
    click(desktop, game, placement.x, placement.y);
    require(game.yard().automatic() != priorPlacement && game.automaticMating(),
            "Changing placement switched off Auto-mate");

    const auto title = center(layout.object(1));
    desktop.down(game, title.x, title.y, false);
    desktop.move(game, ui::screen.right() - 1, ui::screen.bottom() - 1);
    desktop.up(game, ui::screen.right() - 1, ui::screen.bottom() - 1);
    const GridPoint lastOrigin{ui::screen.right() - (frame.right() - frame.left()),
                               ui::screen.bottom() - (frame.bottom() - frame.top())};
    const YardPanel::Layout moved{objects, lastOrigin, ui::screen};
    const auto movedMating = moved.automaticMating();
    requireBevel(game, movedMating, true);
    const auto movedToggle = center(movedMating);
    click(desktop, game, movedToggle.x, movedToggle.y);
    require(!game.automaticMating() && game.yard().automatic() != priorPlacement,
            "Auto-mate became unreachable when the Yard reached the desktop edge");
    requireBevel(game, movedMating, false);

    constexpr GridPoint destination{0, 15};
    auto saved = game.toDos();
    saved.set("MeNestStarted", 1);
    saved.set("YMapPopB", 2, destination.x * YardCampaign::height + destination.y);
    auto established = QuickGame::fromDos(resources, saved);
    desktop.begin(*established);
    click(desktop, *established, 112, 8);
    click(desktop, *established, 112, 55);
    require(desktop.visibleYardMode() == 2, "The compact fixture did not open Strategic View");
    desktop.resize(320, 240);
    desktop.observe(*established);
    const YardPanel::Layout compact{objects, {0, MenuBar::barHeight},
                                   {{0, MenuBar::barHeight + 18, 320, 240}}};
    const auto display = compact.archiveDisplay();
    const auto archive = compact.archiveLayout();
    require(display.bottom() == 238 && archive.client.bottom() == archive.object(4).bottom(),
            "The compact Yard left a gap below the toolbar");
    const auto viewport = archive.object(2);
    const MapProjection projection(display.edges, archive.client.right(),
                                   archive.client.bottom() - archive.client.top());
    const auto rawButton = archive.automaticMating();
    const ui::Rect smallButton{projection.regionBounds({rawButton.left(), rawButton.top() - archive.client.top(),
                                                       rawButton.right(), rawButton.bottom() - archive.client.top()})};
    require(rawButton.top() >= viewport.bottom() && display.contains(center(smallButton).x, center(smallButton).y),
            "The compact Yard hid the AUTO MATE control or put it over the map");
    requireBevel(*established, smallButton, false);
    const auto compactToggle = center(smallButton);
    click(desktop, *established, compactToggle.x, compactToggle.y);
    require(established->automaticMating(), "The Auto-mate control was inaccessible at 320 x 240");
    requireBevel(*established, smallButton, true);
    std::array<std::optional<GridPoint>, YardCampaign::width * YardCampaign::height> hits;
    for (int y = display.top(); y < display.bottom(); ++y) {
        for (int x = display.left(); x < display.right(); ++x) {
            const auto source = *projection.cellAt({x, y});
            if (const auto patch = yardPatchAt({viewport.left(), viewport.top()},
                                               {source.x, source.y + archive.client.top()}))
                hits[patch->x * YardCampaign::height + patch->y] = GridPoint{x, y};
        }
    }
    require(std::ranges::all_of(hits, [](const auto &hit) { return hit.has_value(); }),
            "The compact Yard lost access to a strategic patch");
    const auto farPatch = *hits[destination.x * YardCampaign::height + destination.y];
    click(desktop, *established, farPatch.x, farPatch.y);
    require(established->yard().current() == destination && !desktop.yardInFront(),
            "Selecting a far patch on the compact Yard did not transfer");
}

void checkFinishedYardPrompt(const Resources &resources) {
    QuickGame initial(resources, seed);
    auto save = initial.toDos();
    save.set("CurGameType", 2);
    save.set("MeNestStarted", 1);
    save.set("QueenStorageB", 0);
    save.set("FlyAwayB", 0);
    const auto layout = ui::readWindow(resources, 25);
    const auto mate = center(layout.at(11).rect);
    // Between the sale of the house and the next strategic victory check.
    save.set("ForSaleState", 1);
    std::ranges::fill(save.record("YMapPopR"), std::uint8_t{0});
    save.set("ListIndexR", 0);
    save.set("RpopT", 0);
    for (auto &type : save.record("AlistT"))
        if (type & 0x80)
            type = 0;
    auto game = QuickGame::fromDos(resources, save);
    GameDesktop desktop(resources, 30);
    desktop.begin(*game);
    click(desktop, *game, 112, 8);
    click(desktop, *game, 112, 55);
    require(desktop.visibleYardMode() == 2 && game->yard().queens() == 0,
            "Expected Strategic View with an empty queen reserve");
    click(desktop, *game, mate.x, mate.y);
    requireYardPrompt(resources, desktop, *game, layout.at(5).rect,
                      "Open Window > Caste and raise Breeders before choosing Mate.");
    game->update(1500ms);
    require(game->yard().outcome() == CampaignOutcome::Won, "Expected a Full Game victory");
    requireYardPrompt(resources, desktop, *game, layout.at(5).rect, "Full Game won");
}

void checkRestoredFullResult(const Resources &resources) {
    QuickGame initial(resources, seed);
    auto save = initial.toDos();
    save.set("CurGameType", 2);
    save.set("MeNestStarted", 1);
    save.set("MapMode", 0);
    save.set("YardMode", 2);
    const auto result = ui::readWindow(resources, 4);
    const auto artwork = resources.picture(result.at(1).pictureId);
    const auto origin = result.at(1).rect;
    const auto outer = result.at(0).rect;
    for (const bool won : {true, false}) {
        save.set("IsGameOver", 1);
        save.set("BlackWon", won);
        const auto original = persistScenarioSave(save);
        auto game = QuickGame::fromDos(resources, original);
        GameDesktop desktop(resources, 30);
        desktop.begin(*game);
        desktop.readDosOptions(*game, original);
        const auto before = game->turns();
        game->update(10s);
        desktop.observe(*game);
        const auto frame = desktop.layers(*game);
        require(game->turns() == before && !desktop.eventPictureActive() &&
                    desktop.advancePresentation(100ms) && !desktop.yardInFront() &&
                    game->outcome() == (won ? CampaignOutcome::Won : CampaignOutcome::Lost),
                "A restored Full Game result resumed play or replayed the payoff");
        for (int y = 5; y < 25; ++y)
            for (int x = 6; x < 32; ++x) {
                const auto at = static_cast<std::size_t>(y * artwork.width + x);
                if (artwork.opaque.empty() || artwork.opaque[at])
                    require(frame.ui[ui::pixelOffset(origin.left() + x, origin.top() + 18 + y)] ==
                                artwork.pixels[at],
                            "The Full Game result overlooked its installed window artwork");
            }
        if (won)
            click(desktop, *game, (outer.left() + outer.right()) / 2, outer.bottom() + 36);
        else
            require(desktop.key(*game, 13), "Restored Full Game loss did not accept Enter");
        const auto next = desktop.takeEvent();
        require(next && next->action == DesktopAction::NewGame && !desktop.takeEvent(),
                "Restored Full Game result did not return to the scenario chooser");
    }
}

void checkDesktopYardFlight(const Resources &resources, const std::filesystem::path &path) {
    constexpr std::uint16_t initialSeed = 2;
    QuickGame game(resources, initialSeed, GameMode::Full);
    const auto originalHome = game.yard().current();
    require(game.yard().seedAt(originalHome.x, originalHome.y) == initialSeed,
            "A fresh campaign did not register the seed used to generate its starting patch");
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    const auto objects = ui::readWindow(resources, 25);
    const auto control = [&](GameDesktop &host, QuickGame &session, std::size_t id,
                             GridPoint delta) {
        const auto point = center(objects.at(id).rect);
        click(host, session, point.x + delta.x, point.y + delta.y);
    };
    const auto messageArea = objects.at(5).rect;
    openYard(desktop, game);
    control(desktop, game, 11, {0, 0});
    require(!game.yard().swarmTurns(), "Mate before founding started a premature flight");
    requireYardPrompt(resources, desktop, game, messageArea,
                      "Found your nest and choose Start Brood first.");
    control(desktop, game, 13, {0, 0});
    const auto priorMode = desktop.visibleYardMode();
    control(desktop, game, 16, {0, 0});
    require(game.yard().automatic() && desktop.visibleYardMode() == priorMode,
            "Place with an empty reserve changed the automatic setting or view");
    requireYardPrompt(resources, desktop, game, messageArea,
                      "No stored queens. Raise breeders and start a mating flight.");
    control(desktop, game, 14, {0, 0});
    require(desktop.key(game, 8), "Could not return to the local view to found the nest");
    establishDesktopColony(resources, desktop, game);
    game.setAllocation(true, {0, 0, 100});
    for (int t = 0; t < 1900 && !game.simulation().census(Side::Black).breeders; ++t)
        game.update(125ms);
    require(game.simulation().census(Side::Black).breeders > 0,
            "The desktop flight fixture never raised breeders");

    desktop.begin(game);
    click(desktop, game, 65, 8);
    click(desktop, game, 65, 115);
    const auto score = center(ui::readWindow(resources, 24).at(12).rect);
    click(desktop, game, score.x, score.y);
    require(!game.yard().swarmTurns(), "Viewing Status affected reproduction");
    openYard(desktop, game);
    control(desktop, game, 11, {0, 0});
    require(!game.automaticMating() && game.yard().swarmTurns() == YardCampaign::matingTurns,
            "The default-position Yard Mate button did not start a flight");
    requireYardPrompt(resources, desktop, game, messageArea,
                      "Mating flight started. Watch the Queens counter.");
    for (unsigned t = 0;
         t < YardCampaign::matingTurns + 260 && (!game.yard().queens() || game.yard().swarmTurns());
         ++t)
        game.update(125ms);
    require(game.yard().queens() > 0, "The desktop flight did not produce a stored queen");
    requireYardPrompt(resources, desktop, game, messageArea,
                      "Queen ready. Click Place, then choose a nearby patch.");
    const auto restored = roundTrip(resources, desktop, game, path);
    require(restored->yard().queens() == game.yard().queens(),
            "Restoring the campaign lost the ready-to-place queen");

    const auto placeAndTransfer = [&](GameDesktop &host, QuickGame &session, GridPoint delta) {
        constexpr GridPoint target{8, 8};
        auto view = objects.at(2).rect;
        const GridPoint origin{view.left() + delta.x, view.top() + delta.y};
        const auto patch = yardPatchOffset(origin, target);
        const GridPoint pixel{patch.x + 178, patch.y + 70};
        require(yardPatchAt(origin, pixel) == target,
                "No stable hit point inside the selected patch");
        const auto home = session.yard().current();
        const auto reserve = session.yard().queens();
        control(host, session, 16, delta);
        click(host, session, pixel.x, pixel.y);
        require(session.yard().patch(target.x, target.y).black > 0 &&
                    session.yard().queens() + 1 == reserve && session.yard().current() == home,
                "The Yard placement did not spend a queen at the clicked patch");
        click(host, session, pixel.x, pixel.y);
        require(session.yard().current() == home && host.yardInFront(),
                "Clicking the new patch switched away before it had black brood or a mobile ant");
        const auto &colony = session.simulationAt(target.x, target.y);
        const auto &black = colony.census(Side::Black);
        for (int t = 0; t < 512 && !black.eggs; ++t)
            session.update(125ms);
        require(black.eggs > 0, "The new desktop colony never laid brood for transfer");
        const auto eggs = black.eggs;
        const auto hatches = black.hatched;
        click(host, session, pixel.x, pixel.y);
        require(session.yard().current() == target && !host.yardInFront(),
                "Clicking the black patch with brood did not transfer and reopen the local view");
        require(colony.playerAlive() && black.eggs == eggs - 1 && black.hatched == hatches + 1,
                "The desktop transfer did not hatch an existing local egg");
    };

    constexpr GridPoint delta{24, 18};
    desktop.begin(game);
    openYard(desktop, game);
    const auto frame = objects.front().rect;
    const GridPoint title{center(frame).x, frame.top() + 9};
    desktop.down(game, title.x, title.y, false);
    desktop.move(game, title.x + delta.x, title.y + delta.y);
    desktop.up(game, title.x + delta.x, title.y + delta.y);
    placeAndTransfer(desktop, game, delta);

    GameDesktop defaultPosition(resources, 30);
    defaultPosition.begin(*restored);
    openYard(defaultPosition, *restored);
    placeAndTransfer(defaultPosition, *restored, {0, 0});
    require(restored->yard().current() == game.yard().current() &&
                restored->yard().queens() == game.yard().queens() &&
                restored->yard().history() == game.yard().history(),
            "The restored and moved Yard windows produced different campaign results");

    // The original session was never replaced by the loaded copy.
    desktop.begin(game);
    selectStrategicPatch(resources, desktop, game, originalHome);
    requireSeededRocks(game, initialSeed);
}

using SurfaceSnapshot = std::array<std::uint8_t, SurfaceWorld::width * SurfaceWorld::height>;

constexpr GridPoint strategicDestination{8, 8};
constexpr std::uint16_t strategicDestinationSeed = 0x9187;
constexpr int homeBlackPopulation = 72;
constexpr int homeRedPopulation = 40;

DosSimSave matureHome(QuickGame &game) {
    auto save = game.toDos();
    int next = save.get("ListIndexA");
    constexpr std::array castes{0x10, 0x10, 0x30, 0x20, 0x40};
    const auto home = game.yard().current();
    const auto yardIndex = [](GridPoint p) { return p.x * YardCampaign::height + p.y; };
    for (const auto side : {Side::Black, Side::Red}) {
        const bool red = side == Side::Red;
        const int expected = red ? homeRedPopulation : homeBlackPopulation;
        const auto &census = game.simulation().census(side);
        const int start = next;
        const int count = expected - census.adults();
        game.showPlane(false, side);
        const int half = SurfaceWorld::width / 2;
        for (int y = 16; y < 48 && next < start + count; ++y)
            for (int x = red ? half : 0; x < (red ? half * 2 : half) && next < start + count; ++x) {
                if (game.groundAt(x, y) >= 0x10 || game.lifeAt(x, y))
                    continue;
                save.set("AlistX", x, next);
                save.set("AlistY", y, next);
                const auto caste = castes[static_cast<std::size_t>(next - start) % castes.size()];
                save.set("AlistT", (red ? 0x80 : 0) + caste, next);
                save.set("AlistM", 0, next);
                save.set("AlistS", 0, next);
                ++next;
            }
        require(next == start + count, "The strategic fixture lacked open ground for mature ants");
        // Project the initial census alongside the detailed imported home patch.
        save.set(red ? "YMapPopR" : "YMapPopB", expected, yardIndex(home));
        save.set(red ? "RpopT" : "BpopT", expected);
        // A marked tunnel, stock and brood distinguish this nest from a seeded replacement.
        const auto map = red ? "MapR" : "MapB";
        for (int y = 8; y <= 18; ++y)
            save.set(map, y == 18 ? 0x13 : 0x14, 32 * Nest::height + y);
        save.set(red ? "TilesDugR" : "TilesDugB", 11);
        const auto list = red ? "ListIndexR" : "ListIndexB";
        auto brood = save.get(list);
        for (int y = red ? 17 : 16; y <= 17; ++y, ++brood) {
            save.set(red ? "RlistX" : "BlistX", 32, brood);
            save.set(red ? "RlistY" : "BlistY", y, brood);
            save.set(red ? "RlistT" : "BlistT", red ? 0x81 : 1, brood);
            save.set(red ? "RlistM" : "BlistM", 8, brood);
            save.set(red ? "RlistS" : "BlistS", 0, brood);
        }
        save.set(list, brood);
    }
    save.set("ListIndexA", next);
    save.set("YMapPopB", 2, yardIndex(strategicDestination));
    save.set("YMapPopR", 0, yardIndex(strategicDestination));
    save.set("BColoniesStarted", 2);
    save.set("ColonyTotalBlack", 2);
    save.set("YMapSeeds", strategicDestinationSeed,
             strategicDestination.y * YardCampaign::width + strategicDestination.x);
    return save;
}

void requireMatureReturn(QuickGame &game) {
    const auto save = game.toDos();
    const auto ant = game.yellow();
    require(save.get("FoodA") > 0 && ant.underground && ant.colony == Side::Black &&
                game.underground() && game.lifeAt(ant.x, ant.y) == 0xff && !game.foundingQueen(),
                "The persistent patch lacked starting food or a visible controlled black ant");
    for (const auto side : {Side::Black, Side::Red}) {
        const bool red = side == Side::Red;
        const auto &census = game.simulation().census(side);
        const int yardPopulation = red ? homeRedPopulation : homeBlackPopulation;
        const int regulars = census.workers + census.soldiers + census.breeders;
        require(census.queenAlive && census.workers > 0 && census.soldiers > 0 &&
                    regulars >= yardPopulation / 2 && regulars <= yardPopulation * 5 / 4,
                "Returning to the patch lost one of its mature populations");
        game.showPlane(true, side);
        int open = 0;
        for (int x = 0; x < Nest::width; ++x)
            for (int y = 1; y < Nest::height; ++y)
                open += game.groundAt(x, y) < 0x20;
        require(open > 16, "Returning to the patch lost its excavated nest");
        const int entrance = game.lastEntranceColumn(side);
        require(game.groundAt(entrance, 0) == 0x18 && game.surfaceEntrance(side, entrance),
                "The persistent nest entrance was disconnected from the surface");
        require(census.food >= 4 && census.eggs > 0 && game.groundAt(32, 18) == 0x13,
                "Returning to the patch lost the marked tunnel, stored food or brood");
        require(save.get(red ? "ListIndexR" : "ListIndexB") >= 3,
                "The persistent nest lost its saved underground roster");
    }
    require(game.simulation().census(Side::Black).adults() >
                game.simulation().census(Side::Red).adults(),
            "Strategic return did not distinguish the two sides' yard totals");
    requireSeededRocks(game, seed);
}

void checkDesktopPersistentReturn(const Resources &resources, const std::filesystem::path &path) {
    QuickGame starting(resources, seed, GameMode::Full);
    GameDesktop desktop(resources, 30);
    desktop.begin(starting);
    establishDesktopColony(resources, desktop, starting);
    const auto home = starting.yard().current();
    const auto fixture = matureHome(starting);
    auto game = QuickGame::fromDos(resources, fixture);
    desktop.begin(*game);
    for (const auto side : {Side::Black, Side::Red}) {
        const auto &census = game->simulation().census(side);
        const int expected = side == Side::Black ? homeBlackPopulation : homeRedPopulation;
        game->showPlane(true, side);
        require(census.queenAlive && census.adults() == expected && census.food >= 4 &&
                    census.eggs && game->groundAt(32, 18) == 0x13,
                "The departure fixture did not load both mature, stocked colonies");
    }

    selectStrategicPatch(resources, desktop, *game, strategicDestination);
    require(game->yard().seedAt(strategicDestination.x, strategicDestination.y) ==
                    strategicDestinationSeed &&
                game->simulation().census(Side::Black).queenAlive &&
                game->simulation().census(Side::Red).adults() == 0 &&
                game->lastEntranceColumn(Side::Red) == 0,
            "The destination did not use its own seed and colony demographics");
    requireSeededRocks(*game, strategicDestinationSeed);
    const auto &offscreenHome = game->simulationAt(home.x, home.y);
    const auto departureTurn = offscreenHome.turns();
    fileEvent(desktop, *game, 5, DesktopAction::SaveAs);
    saveNativeFile(path, game->toNative(desktop.nativeOptions()));
    fileEvent(desktop, *game, 3, DesktopAction::Load);
    auto loaded = loadSessionFile(resources, path);
    auto restored = std::move(loaded.game);
    desktop.begin(*restored, true);
    loaded.applyOptions(desktop, *restored);
    require(restored->yard().current() == strategicDestination &&
                restored->yard().patch(home.x, home.y).black == homeBlackPopulation &&
                restored->yard().patch(home.x, home.y).red == homeRedPopulation &&
                restored->yard().seedAt(home.x, home.y) == seed,
            "The away save lost the home patch's population or terrain seed");
    game->update(125ms);
    restored->update(125ms);
    require(offscreenHome.turns() == departureTurn + 1 &&
                restored->simulationAt(home.x, home.y).turns() == offscreenHome.turns(),
            "The home patch did not simulate identically while the player was away");
    selectStrategicPatch(resources, desktop, *restored, home);
    requireMatureReturn(*restored);

    desktop.begin(*game);
    selectStrategicPatch(resources, desktop, *game, home);
    requireMatureReturn(*game);
    for (const auto side : {Side::Black, Side::Red}) {
        const auto &direct = game->simulation().census(side);
        const auto &afterLoad = restored->simulation().census(side);
        require(direct.workers == afterLoad.workers && direct.soldiers == afterLoad.soldiers &&
                    direct.breeders == afterLoad.breeders,
                "Saving away changed the persistent roster at home");
    }
}

SurfaceSnapshot surfaceSnapshot(const QuickGame &game) {
    SurfaceSnapshot result{};
    for (int y = 0; y < SurfaceWorld::height; ++y)
        for (int x = 0; x < SurfaceWorld::width; ++x)
            result[y * SurfaceWorld::width + x] = game.groundAt(x, y);
    return result;
}

constexpr GridPoint kitchenPatch{0, 0};
constexpr GridPoint checkerPatch{0, 2};
constexpr GridPoint carpetPatch{0, 4};

std::unique_ptr<QuickGame> houseCampaign(const Resources &resources, GameDesktop &desktop) {
    QuickGame home(resources, seed, GameMode::Full);
    desktop.begin(home);
    establishDesktopColony(resources, desktop, home);
    auto save = home.toDos();
    for (const auto patch : {home.yard().current(), kitchenPatch})
        save.set("YMapPopB", 1, patch.x * YardCampaign::height + patch.y);
    for (const auto patch : {checkerPatch, carpetPatch})
        save.set("YMapPopB", 2, patch.x * YardCampaign::height + patch.y);
    save.set("BColoniesStarted", 4);
    save.set("ColonyTotalBlack", 4);
    auto game = QuickGame::fromDos(resources, save);
    const auto &kitchen = game->simulationAt(kitchenPatch.x, kitchenPatch.y).census(Side::Black);
    for (int t = 0; t < 512 && !kitchen.eggs; ++t)
        game->update(125ms);
    require(kitchen.eggs > 0, "The kitchen colony did not raise brood for transfer");
    desktop.begin(*game);
    return game;
}

using GroundTile = std::pair<GridPoint, std::uint8_t>;

void checkGroundArtwork(GameDesktop &desktop, QuickGame &game, const Tiles &bank,
                        GridPoint centerAt, std::initializer_list<GroundTile> expectedTiles) {
    game.centerAt(centerAt.x, centerAt.y);
    Frame frame(QuickGame::width * QuickGame::height);
    antcolonysim::test::renderDesktop(desktop, game, frame);
    for (const auto &[at, tile] : expectedTiles) {
        if (game.groundAt(at.x, at.y) != tile || game.lifeAt(at.x, at.y) != 0)
            throw std::runtime_error("A room fixture did not expose its source-layout ground tile at (" +
                                     std::to_string(at.x) + "," + std::to_string(at.y) + ")");
        require(visibleTile(frame, desktop, game, at) == originalSprite(bank, game, at),
                "The local view drew different pixels from the installed ground artwork");
    }
}

void checkKitchenForaging(const Resources &resources, QuickGame &source) {
    // Use the reloaded kitchen so the exercise also checks its restored movement rules.
    GameDesktop desktop(resources, 30);
    desktop.begin(source);
    const int entrance = source.lastEntranceColumn(Side::Black);
    const auto pairedMouth = source.surfaceEntrance(Side::Black, entrance);
    require(pairedMouth.has_value(), "The regenerated kitchen lacked a paired surface entrance");
    const auto mouth = *pairedMouth;
    const auto holeTile = source.groundAt(mouth.x, mouth.y);
    require(holeTile >= 0x80 && holeTile <= 0x8f,
            "The regenerated kitchen entrance did not use an indoor hole tile");
    source.showPlane(true, Side::Black);
    source.centerAt(entrance, 0);
    clickWorld(desktop, source, {entrance, 0}, false);
    for (int t = 0; t < 40 && source.yellow().underground; ++t)
        source.update(125ms);
    const auto outside = source.yellow();
    require(!outside.underground && std::abs(outside.x - mouth.x) <= 1 &&
                std::abs(outside.y - mouth.y) <= 1,
            "The yellow ant did not emerge through the kitchen entrance");

    constexpr int width = SurfaceWorld::width;
    constexpr int height = SurfaceWorld::height;
    std::array<std::uint8_t, width * height> passable{};
    const std::array start{GridPoint{outside.x, outside.y}};
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            passable[y * width + x] = source.groundAt(x, y) <= 0x90 &&
                                       (!source.lifeAt(x, y) || GridPoint{x, y} == start.front());
        }
    }
    DistanceField routes(width, height);
    routes.rebuild(passable, start);
    std::optional<GroundTile> ration;
    int distance = width * height;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int candidate = routes.distance({x, y});
            const auto tile = source.groundAt(x, y);
            if (candidate > 0 && candidate < distance && tile < 4) {
                ration = GroundTile{{x, y}, tile};
                distance = candidate;
            }
        }
    }
    require(ration.has_value(), "The indoor food fixture found no floor reachable from the entrance");
    const auto [foodAt, floor] = *ration;
    auto save = source.toDos();
    // In DOS the first food tile in each four-tile family encodes one ration over that floor.
    save.set("MapA", 0x18 + floor * 4, foodAt.x * SurfaceWorld::height + foodAt.y);
    save.set("FoodA", save.get("FoodA") + 1);
    auto game = QuickGame::fromDos(resources, save);
    desktop.begin(*game);
    game->centerAt(foodAt.x, foodAt.y);
    clickWorld(desktop, *game, foodAt, true);
    for (int t = 0; t < distance + 8 && !game->yellow().carryingFood; ++t)
        game->update(125ms);
    require(game->yellow().carryingFood && game->groundAt(foodAt.x, foodAt.y) == floor,
            "The yellow ant could not pick up indoor food or restore the original floor");

    game->centerAt(mouth.x, mouth.y);
    clickWorld(desktop, *game, mouth, false);
    for (int t = 0; t < distance + 16 && !game->yellow().underground; ++t)
        game->update(125ms);
    const auto inside = game->yellow();
    require(inside.underground && inside.colony == Side::Black && inside.x == entrance && inside.y == 1 &&
                inside.carryingFood,
            "The yellow ant did not re-enter through the same kitchen entrance with the ration");
    game->centerAt(inside.x, inside.y);
    const auto stock = game->simulation().census(Side::Black).food;
    clickWorld(desktop, *game, {inside.x, inside.y}, true);
    game->update(125ms);
    require(!game->yellow().carryingFood &&
                game->simulation().census(Side::Black).food == stock + 1,
            "The ration carried through the kitchen entrance was not deposited in the nest");
}

void checkDesktopHouseArtwork(const Resources &resources, const std::filesystem::path &path) {
    GameDesktop desktop(resources, 30);
    auto game = houseCampaign(resources, desktop);
    const auto home = game->yard().current();
    const Tiles house(resources, Tiles::Terrain::House);
    const Tiles yard(resources, Tiles::Terrain::Yard);

    // MakeKitchenWall + MakeSink, FloorTiles, and CarpetFloorL in the DOS room switch.
    selectStrategicPatch(resources, desktop, *game, kitchenPatch);
    require(game->toDos().get("TERRAINset") == 1 && game->underground(),
            "A strategic kitchen transfer did not activate the indoor terrain");
    checkGroundArtwork(desktop, *game, house, {16, 9}, {{{4, 0}, 0x1e}, {{6, 10}, 0x2e}});
    game->showPlane(false, Side::Black);
    checkGroundArtwork(desktop, *game, house, {47, 26}, {{{45, 18}, 0x62}, {{45, 35}, 0xc1}});
    const auto kitchenGround = surfaceSnapshot(*game);
    game = roundTrip(resources, desktop, *game, path);
    require(game->yard().current() == kitchenPatch && game->toDos().get("TERRAINset") == 1 &&
                !game->underground() && surfaceSnapshot(*game) == kitchenGround,
            "Loading a kitchen save changed its patch, active bank, surface or displayed plane");
    checkGroundArtwork(desktop, *game, house, {47, 26}, {{{45, 18}, 0x62}, {{45, 35}, 0xc1}});
    auto foraging = QuickGame::fromDos(resources, game->toDos());
    checkKitchenForaging(resources, *foraging);

    selectStrategicPatch(resources, desktop, *game, checkerPatch);
    game->showPlane(false, Side::Black);
    checkGroundArtwork(desktop, *game, house, {16, 12},
                       {{{10, 10}, 1}, {{23, 10}, 0}, {{16, 10}, 0x5e}, {{10, 16}, 0x60}});

    selectStrategicPatch(resources, desktop, *game, carpetPatch);
    game->showPlane(false, Side::Black);
    checkGroundArtwork(desktop, *game, house, {22, 12},
                       {{{12, 12}, 0x64}, {{21, 12}, 0x7a}, {{22, 12}, 0x7b}, {{27, 12}, 3}});

    selectStrategicPatch(resources, desktop, *game, home);
    require(game->toDos().get("TERRAINset") == 0,
            "An outdoor transfer retained the indoor terrain bank");
    game->showPlane(true, Side::Black);
    checkGroundArtwork(desktop, *game, yard, {23, 9}, {{{19, 10}, 0x2e}});
    requireSeededRocks(*game, seed);
    constexpr GridPoint outdoor{45, 20};
    const SurfaceWorld seeded(seed);
    checkGroundArtwork(desktop, *game, yard, outdoor,
                       {{outdoor, seeded.tile(outdoor.x, outdoor.y)}});
}

GridPoint emptyStroke(const QuickGame &game) {
    const auto empty = [&](int x, int y) { return game.groundAt(x, y) < 16 && !game.lifeAt(x, y); };
    for (int y = 8; y < SurfaceWorld::height - 8; ++y)
        for (int x = 8; x < SurfaceWorld::width - 8; ++x) {
            bool clear = true;
            for (int dx = 0; dx <= 4; ++dx)
                clear = clear && empty(x + dx, y);
            for (int dy = 1; dy <= 3; ++dy)
                clear = clear && empty(x + 4, y + dy);
            if (clear)
                return {x, y};
        }
    throw std::runtime_error("Experimental fixture had no clear connected wall stroke");
}

void checkWallDrag(const Resources &resources, GameDesktop &desktop, QuickGame &game) {
    clickTools(resources, desktop, game);
    const auto start = emptyStroke(game);
    const GridPoint end{start.x + 4, start.y + 3};
    game.centerAt(start.x + 2, start.y + 1);
    const auto beginPixel = screenPoint(desktop, game, start);
    const auto endPixel = screenPoint(desktop, game, end);
    desktop.down(game, beginPixel.x, beginPixel.y, false);
    desktop.move(game, endPixel.x, endPixel.y);
    desktop.up(game, endPixel.x, endPixel.y);
    require(
        game.groundAt(start.x + 1, start.y) == 0x60 && game.groundAt(end.x, start.y + 1) == 0x61 &&
            game.groundAt(end.x, start.y) == 0x67,
        "Wall stroke did not use horizontal, vertical and corner tiles from the DOS shape table");
    for (int x = start.x; x <= end.x; ++x)
        require(game.groundAt(x, start.y) > 0x53, "A wall drag left a gap on its horizontal leg");
    for (int y = start.y; y <= end.y; ++y)
        require(game.groundAt(end.x, y) > 0x53, "A wall drag left a gap on its vertical leg");
    require(game.groundAt(start.x + 2, start.y) != game.groundAt(end.x, start.y + 2),
            "Connected horizontal and vertical wall segments have the same terrain state");
}

void checkScatterAndPebbles(const Resources &resources, GameDesktop &desktop, QuickGame &game) {
    clickTools(resources, desktop, game, static_cast<int>(ExperimentalTool::Pebbles));
    require(game.experimentalTool() == ExperimentalTool::Pebbles,
            "The Pebbles tool was unreachable");
    const auto pebble = emptyStroke(game);
    game.centerAt(pebble.x, pebble.y);
    const auto soil = game.groundAt(pebble.x, pebble.y);
    clickWorld(desktop, game, pebble, false);
    require(game.groundAt(pebble.x, pebble.y) != soil && game.groundAt(pebble.x, pebble.y) <= 0x53,
            "The Pebbles tool did not place traversable terrain");

    clickTools(resources, desktop, game, static_cast<int>(ExperimentalTool::FoodPatch));
    require(game.experimentalTool() == ExperimentalTool::FoodPatch,
            "The scatter food tool was unreachable");
    game.showPlane(true, Side::Black);
    constexpr GridPoint dirt{53, 53};
    game.centerAt(dirt.x, dirt.y);
    const auto commandsBefore = game.actionCount();
    clickWorld(desktop, game, dirt, false);
    require(game.actionCount() == commandsBefore,
            "A scatter brush on undug dirt recorded a successful edit");

    game.showPlane(false, Side::Black);
    constexpr GridPoint surface{70, 40};
    game.centerAt(surface.x, surface.y);
    const auto before = surfaceSnapshot(game);
    clickWorld(desktop, game, surface, false);
    const auto after = surfaceSnapshot(game);
    int changedFood = 0;
    for (std::size_t i = 0; i < after.size(); ++i)
        if (after[i] >= 0x48 && after[i] <= 0x4b && after[i] != before[i])
            ++changedFood;
    require(changedFood > 1, "The scatter food brush did not edit multiple surface cells");
}

void checkDesktopExperimental(const Resources &resources, GameDesktop &desktop, Opening &opening,
                              const std::filesystem::path &path) {
    auto game =
        choose(resources, desktop, opening, 4, OpeningChoice::Experimental, GameMode::Experimental);
    clickTools(resources, desktop, *game);
    require(game->experimentalTool() == ExperimentalTool::Barrier && !game->underground(),
            "The desktop did not choose the Experimental barrier tool");
    const auto [worldX, worldY] = game->viewOrigin();
    GridPoint at{worldX + 1, worldY + 1};
    while (at.x < worldX + 8 && (game->groundAt(at.x, at.y) >= 16 || game->lifeAt(at.x, at.y)))
        ++at.x;
    require(at.x < worldX + 8, "No exposed ground in the Experimental desktop fixture");
    const auto edit = [&](GridPoint cell, DesktopClick gesture) {
        clickWorld(desktop, *game, cell, alternateWorldAction(gesture, true));
    };
    const auto ground = game->groundAt(at.x, at.y);
    edit(at, DesktopClick::Primary);
    const auto barrier = game->groundAt(at.x, at.y);
    edit(at, DesktopClick::DoublePrimary);
    require(barrier >= 0x54 && game->groundAt(at.x, at.y) == barrier,
            "An Experimental double-left click erased the barrier it just painted");
    edit(at, DesktopClick::Secondary);
    require(game->groundAt(at.x, at.y) == ground,
            "The Experimental secondary click did not restore the barrier's terrain");
    edit(at, DesktopClick::Primary);
    GridPoint food{at.x + 1, at.y};
    while (food.x < worldX + 12 &&
           (game->groundAt(food.x, food.y) >= 16 || game->lifeAt(food.x, food.y)))
        ++food.x;
    require(food.x < worldX + 12, "Experimental fixture had no free ground for food");
    clickTools(resources, desktop, *game, 4);
    require(game->experimentalTool() == ExperimentalTool::Food,
            "The Experimental desktop did not choose the food tool");
    edit(food, DesktopClick::Primary);
    edit(food, DesktopClick::DoublePrimary);
    require(game->groundAt(food.x, food.y) == 0x49,
            "A double-left food click did not add two distinct pieces");
    edit(food, DesktopClick::Secondary);
    require(game->groundAt(food.x, food.y) < 16,
            "The Experimental secondary click did not remove the whole pile");
    checkWallDrag(resources, desktop, *game);
    checkScatterAndPebbles(resources, desktop, *game);
    game->update(250ms);
    const auto expected = surfaceSnapshot(*game);
    const auto restored = roundTrip(resources, desktop, *game, path);
    require(
        restored->mode() == GameMode::Experimental && surfaceSnapshot(*restored) == expected,
        "Loaded Experimental game changed wall connectivity, scattered food, or pebble terrain");
}

void checkRockAdjacentFounding(const Resources &resources) {
    QuickGame game(resources, seed, GameMode::Full);
    GameDesktop desktop(resources, 30);
    desktop.begin(game);
    constexpr GridPoint blocked{21, 11};
    const auto previous = surfaceSnapshot(game);
    const auto queen = game.yellow();
    require(game.groundAt(blocked.x, blocked.y) < 16 &&
                test::rockTile(game.groundAt(blocked.x + 1, blocked.y)) &&
                !game.commandWorld(blocked.x, blocked.y, true, false, Side::Black) &&
                game.yellow().x == queen.x && game.yellow().y == queen.y &&
                game.lifeAt(queen.x, queen.y) == 0xff && surfaceSnapshot(game) == previous,
            "Blocked founding modified the surface or moved the controlled queen");
    const auto clearNearRock = test::nearbyFoundingSite(game, true);
    require(clearNearRock.has_value(), "The Full Game fixture lacked a clear footprint near rock");
    const auto site = *clearNearRock;
    game.centerAt(site.x, site.y);
    clickWorld(desktop, game, site, alternateWorldAction(DesktopClick::DoublePrimary, false));
    for (int turn = 0; turn < 96 && !game.yellow().underground; ++turn)
        game.update(125ms);
    const int shaft = site.x;
    require(game.yellow().underground && game.yellow().x == shaft &&
                game.groundAt(shaft, 0) == 0x18 && game.surfaceEntrance(Side::Black, shaft) == site,
            "The founding queen could not enter the shaft beside the rock");
    game.showPlane(false, Side::Black);
    require(game.groundAt(site.x, site.y) == 0x50, "The new shaft lacked its surface link");
    const auto afterFounding = surfaceSnapshot(game);
    for (std::size_t i = 0; i < previous.size(); ++i)
        if (test::rockTile(previous[i]))
            require(afterFounding[i] == previous[i], "Founding changed a seeded rock footprint");
    game.showPlane(true, Side::Black);
    game.centerAt(shaft, 0);
    clickWorld(desktop, game, {shaft, 0}, false);
    for (int turn = 0; turn < 32 && game.yellow().underground; ++turn)
        game.update(125ms);
    require(!game.yellow().underground && game.groundAt(site.x, site.y) == 0x50,
            "The rock-adjacent shaft did not give the queen a usable surface exit");
}

} // namespace

antcolonysim::DosSimSave persistScenarioSave(const antcolonysim::DosSimSave &save) {
    const SaveFixture fixture;
    saveDosSimSave(fixture.path(), save);
    const auto restored = loadDosSimSave(fixture.path());
    require(restored == save, "The scenario changed during the DOS file round-trip");
    return restored;
}

void checkScenarioDesktop(const antcolonysim::Resources &resources) {
    checkSaveExtensions(resources);
    SaveFixture fixture;
    Opening opening(resources);
    GameDesktop desktop(resources, 30);
    checkDesktopTutorial(resources, desktop, opening, fixture.path());
    checkDesktopFounderHandoff(resources, fixture.path());
    checkDesktopFull(resources, desktop, opening, fixture.path());
    checkYardViews(resources);
    checkYardMatingControls(resources);
    checkFinishedYardPrompt(resources);
    checkRestoredFullResult(resources);
    checkDesktopYardFlight(resources, fixture.path());
    checkDesktopPersistentReturn(resources, fixture.nativePath());
    checkDesktopHouseArtwork(resources, fixture.path());
    checkRockAdjacentFounding(resources);
    checkDesktopExperimental(resources, desktop, opening, fixture.path());
}
