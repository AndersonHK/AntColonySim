#include "GameDesktop.h"
#include "DisplayScaleSettings.h"
#include "../foundation/EditionProfile.h"
#include "../foundation/LocalTables.h"
#include "../foundation/MapProjection.h"
#include "QuickGame.h"
#include "GuiResources.h"
#include "WindowStack.h"
#include "YardPanel.h"
#include "ColonyStatusPanel.h"
#include "MenuBar.h"
#include "AllocationTriangle.h"
#include "InfoPanel.h"
#include "ContextOverlay.h"
#include "ProximityMenu.h"
#include <limits>
#include <map>
#include <cmath>
#include <utility>

namespace antcolonysim {
namespace {
using namespace ui;
using Side = Nest::Colony;
enum class LocalEventClip : std::uint16_t { FoodShare = 1, Pit = 2, Spider = 3 };
enum Panel : unsigned {
    Edit = 0,
    Map = 1,
    Result = 4,
    Info = 5,
    Behavior = 18,
    Caste = 19,
    History = 21,
    Score = 24,
    Yard = 25,
    Volume = 100,
    Help,
    About,
    Scent,
    MiniMap,
    Tools,
    Population,
    Experiment,
    DisplayScale
};
constexpr Byte viewPixels = 254;
constexpr auto maxEggPressInterval = std::chrono::milliseconds{65'535};
constexpr Byte eggPressPending = 1, eggPressHasTarget = 2, eggPressUnderground = 4,
               eggPressRed = 8, eggPressEntering = 16;
constexpr std::size_t desktopOptionsBaseSize = 18;
constexpr int deathFrameCount = 32, deathFrameMs = 55;
constexpr auto deathAnimationFinished = std::numeric_limits<std::uint16_t>::max();
constexpr int eggLeadMs = 824, eggFrameMs = 220, eggEndMs = eggLeadMs + 6 * eggFrameMs;
constexpr int rebirthNoticeMs = 5493;
enum class SavedPresentation { Death = 1, Rebirth };
struct PresentationCheckpoint {
    std::optional<ColonySimulation::PlayerDeath> death;
    std::uint16_t actionElapsed = deathAnimationFinished;
    std::uint32_t cardElapsed{};
    bool skippedClip{};
    std::optional<bool> pendingBrood;
    int rebirthElapsed = -1;
};

PresentationCheckpoint readPresentationCheckpoint(std::span<const Byte> bytes) {
    SnapshotReader reader(bytes.subspan(desktopOptionsBaseSize));
    PresentationCheckpoint checkpoint;
    const auto saved = reader.enumeration(SavedPresentation::Rebirth);
    if (saved == SavedPresentation::Death) {
        const CombatPosition at{reader.u8(), reader.u8(), reader.enumeration(CombatPlane::RedNest)};
        const auto cause = reader.enumeration(ColonySimulation::PlayerDeathCause::Mower);
        const auto bodyType = reader.u8();
        checkpoint.death = ColonySimulation::PlayerDeath{at, cause, bodyType};
        checkpoint.actionElapsed = reader.u16();
        checkpoint.cardElapsed = reader.u32();
        checkpoint.skippedClip = reader.boolean();
        const auto selection = reader.u8();
        if (selection)
            checkpoint.pendingBrood = selection == 2;
        if (at.x >= (at.plane == CombatPlane::Surface ? SurfaceWorld::width : Nest::width) ||
            at.y >= Nest::height || bodyType > 0x78 || selection > 2 ||
            (checkpoint.actionElapsed != deathAnimationFinished &&
             (checkpoint.actionElapsed >= deathFrameCount * deathFrameMs ||
              checkpoint.cardElapsed != 0 || checkpoint.skippedClip)) ||
            (checkpoint.skippedClip && cause != ColonySimulation::PlayerDeathCause::Pit))
            throw SnapshotError("Invalid native desktop yellow ant death presentation");
    } else if (saved == SavedPresentation::Rebirth) {
        checkpoint.rebirthElapsed = reader.u16();
        if (checkpoint.rebirthElapsed >= eggEndMs + (bytes[8] ? rebirthNoticeMs : 0))
            throw SnapshotError("Invalid native desktop yellow ant rebirth presentation");
    } else {
        throw SnapshotError("Invalid native desktop presentation type");
    }
    reader.finish();
    return checkpoint;
}
constexpr Byte paper = 0, ink = 15, grey = 12, blue = 6, red = 3;
constexpr std::array experimentNames{
    "Barrier",          "Dig / fill",       "Black ant",      "Red ant",        "Food",
    "Black home scent", "Black food scent", "Red home scent", "Red food scent", "Alarm",
    "Insecticide",      "Pebbles",          "Scatter food"};
constexpr int volumeTrackWidth = 250;

bool openingAction(int command) noexcept {
    return command == 1 || command == 3 || command == 4 || command == 8 || command == 9 ||
           (command >= 0x31 && command <= 0x38) || (command >= 0x43 && command <= 0x46);
}
Rect rect(WindowRect r) {
    return {{r.left, r.top, r.right, r.bottom}};
}
Rect rect(MenuRect r) {
    return {{r.left, r.top, r.right, r.bottom}};
}
WindowRect bounds(Rect r) {
    return {r.left(), r.top(), r.right(), r.bottom()};
}
std::vector<MenuGroup> menus(const Resources &res) {
    auto bytes = requiredRecord(res, ResourceKind::Menu, 0);
    auto list = [&](unsigned index) {
        std::vector<std::string> names;
        for (auto entry = menuPointer(bytes, 4 * index); entry && entry < bytes.size();
             entry += 4) {
            auto offset = menuPointer(bytes, entry);
            if (!offset)
                break;
            auto s = nullTerminatedText(Bytes(bytes).subspan(offset));
            if (!s.empty())
                s.front() = static_cast<char>(static_cast<Byte>(s.front()) & 127);
            const auto first = s.find_first_not_of(' '), last = s.find_last_not_of(' ');
            names.push_back(first == std::string::npos ? "" : s.substr(first, last - first + 1));
        }
        return names;
    };
    std::vector<MenuGroup> groups;
    for (auto &name : list(0)) {
        const auto idx = static_cast<unsigned>(groups.size());
        MenuGroup group{name, {}};
        int command = static_cast<int>(idx) * 16;
        for (auto entry : list(idx + 1)) {
            ++command;
            group.items.push_back({command, entry == "---" ? "" : entry});
        }
        groups.push_back(std::move(group));
    }
    if (groups.size() != 5)
        throw std::runtime_error("Invalid menu record");
    groups[0].items.push_back({0, ""});
    groups[0].items.push_back({9, "Prepare Game Data..."});
    groups[3].items.push_back({0, ""});
    groups[3].items.push_back({0x37, "Master Volume..."});
    groups[3].items.push_back({0x38, "Display Scale..."});
    return groups;
}
void line(Canvas &c, int x, int y, int xx, int yy, Byte color) {
    const int dx = std::abs(xx - x), dy = -std::abs(yy - y), sx = x < xx ? 1 : -1,
              sy = y < yy ? 1 : -1;
    int e = dx + dy;
    for (;;) {
        c.pixel(x, y, color);
        if (x == xx && y == yy)
            break;
        const int a = e * 2;
        if (a >= dy) {
            e += dy;
            x += sx;
        }
        if (a <= dx) {
            e += dx;
            y += sy;
        }
    }
}
} // namespace

struct GameDesktop::State {
    const Resources &res;
    EditionProfile editionProfile;
    Palette palette;
    BitmapFont font;
    BitmapFont cardFont;
    InfoPanel infoPanel;
    YardPanel yardPanel;
    ColonyStatusPanel statusPanel;
    Canvas canvas{desktopBackground};
    IndexedDisplayData display;
    std::vector<std::uint32_t> worldFrame =
        std::vector<std::uint32_t>(Opening::width * Opening::height);
    std::map<unsigned, std::vector<WindowObject>> layouts;
    std::map<int, IndexedPicture> art;
    WindowStack stack{{0, 17, 640, 480}, 18, 14};
    MenuBar bar;
    ProximityMenu founderMenu;
    std::optional<DesktopEvent> event;
    bool mapCreatures = true;
    bool paused{}, effects = true, music = true, autoTrack{}, events = true, messages = true,
                   balloons = true;
    std::uint16_t simulationRemainder{};
    bool volumeDrag{}, altClick{}, inGame{};
    struct LocalTarget {
        GridPoint point;
        bool below;
        Side side;
        bool enteringNest{};
    };
    std::optional<LocalTarget> localPrimary;
    std::chrono::milliseconds doubleClickInterval{500};
    std::optional<std::chrono::steady_clock::time_point> eggDropPressDeadline;
    void releaseEggDropMove(QuickGame &g, bool cancel = false) {
        if (eggDropPressDeadline) {
            eggDropPressDeadline.reset();
            g.releaseEggDropMove(cancel);
        }
    }
    std::optional<GridPoint> brushCell;
    bool brushErase{}, brushOnMap{};
    void beginBrush(QuickGame &g, GridPoint at, bool alt, bool onMap) {
        brushCell = at;
        brushErase = alt;
        brushOnMap = onMap;
        g.editExperimentalCell(at, alt);
    }
    void brushMove(QuickGame &g, int x, int y) {
        if (!brushCell)
            return;
        const auto v = brushOnMap ? object(Map, 2) : viewport(g);
        if (!v.contains(x, y)) {
            brushCell.reset();
            return;
        }
        const auto origin = g.viewOrigin();
        const auto target = brushOnMap ? projection(g, v).cellAt({x, y})
                                       : std::optional<GridPoint>{{origin[0] + (x - v.left()) / 16,
                                                                   origin[1] + (y - v.top()) / 16}};
        if (!target) {
            brushCell.reset();
            return;
        }
        const auto next = *target;
        auto &last = *brushCell;
        if (next == last)
            return;
        const auto tool = g.experimentalTool();
        if (tool == ExperimentalTool::Barrier || tool == ExperimentalTool::Pebbles ||
            tool == ExperimentalTool::Dig) {
            // DropWall advances along cardinal cells even for diagonal mouse motion.
            while (last != next) {
                if (last.x != next.x)
                    last.x += last.x < next.x ? 1 : -1;
                else
                    last.y += last.y < next.y ? 1 : -1;
                g.editExperimentalCell(last, brushErase);
            }
        } else {
            g.editExperimentalCell(next, brushErase);
            last = next;
        }
    }
    std::optional<unsigned> triangleDrag;
    std::array<int, 2> preset{-1, -1};
    std::array<std::array<AllocationWeights, 3>, 2> presets{
        {{{{100, 0, 0}, {0, 100, 0}, {0, 0, 100}}}, {{{50, 25, 25}, {0, 100, 0}, {0, 0, 100}}}}};
    int speed = 1, scent = 0, editScent = -1;
    unsigned volume;
    int scalePercent{}, systemScalePercent{100}, scaleCursor{};
    using PlayerDeath = ColonySimulation::PlayerDeath;
    using DeathCause = ColonySimulation::PlayerDeathCause;
    const ColonySimulation *observedColony{};
    unsigned previousRebirths{}, previousPlayerDeaths{}, previousShares{}, previousPlayerFights{};
    std::optional<PlayerDeath> death;
    std::optional<bool> pendingRebirthFromBrood;
    std::uint32_t deathCardElapsed{};
    bool skippedDeathClip{};
    // Presentation poses never move the actor in the simulation or consume world RNG.
    std::vector<YellowPose> actionFrames;
    int actionElapsed{}, actionInterval{};
    void focus(QuickGame &game, bool underground, Side side, GridPoint origin) {
        game.showPlane(underground, side);
        game.centerAt(origin.x, origin.y);
        stack.show(Edit);
        bar.close();
    }
    void startAction(QuickGame &game, CombatPosition origin, int bodyType, bool struggle) {
        const bool underground = origin.plane != CombatPlane::Surface;
        const int count = struggle ? deathFrameCount : 6;
        actionInterval = struggle ? deathFrameMs : 110;
        actionElapsed = 0;
        actionFrames.clear();
        GameRandom random(static_cast<std::uint16_t>(1 + game.simulation().turns() % 65534));
        auto at = origin;
        for (int i = 0; i < count; ++i) {
            int d = random.draw(8);
            if (struggle && i == count - 1) {
                at = origin;
            } else if (struggle && i != 0) {
                const GridPoint goal =
                    at.x == origin.x && at.y == origin.y && i + 1 < count
                        ? GridPoint{origin.x + random.draw(7) - 3, origin.y + random.draw(7) - 3}
                        : GridPoint{origin.x, origin.y};
                int best = std::abs(at.x - goal.x) + std::abs(at.y - goal.y);
                GridPoint next{at.x, at.y};
                for (int j = 0; j < 8; ++j) {
                    const int dir = (d + j) & 7;
                    const auto n = gridNeighbor({at.x, at.y}, clockwiseDirections[dir]);
                    if (n.x < 0 || n.x >= (underground ? 64 : 128) || n.y < 0 || n.y >= 64)
                        continue;
                    const auto tile = game.groundAt(n.x, n.y);
                    if (underground ? tile > 0x18 : tile > 0x53)
                        continue;
                    const int distance = std::abs(n.x - goal.x) + std::abs(n.y - goal.y);
                    if (distance < best) {
                        best = distance;
                        next = n;
                    }
                }
                at.x = next.x;
                at.y = next.y;
            }
            actionFrames.push_back({at, d, bodyType, !struggle});
        }
    }
    void startDeath(QuickGame &game, PlayerDeath cause);
    void startRebirth(QuickGame &game, Nest::Ant ant, bool brood, bool founding);
    void finishDeath(QuickGame &game);
    void resetEncounterCues(const QuickGame &game);
    std::uint64_t previousFirstBroods{};
    bool firstWorker{};
    std::vector<TimedDesktopCue> cues;
    std::chrono::milliseconds cueClock{};
    enum class ResultPhase { None, Finale, Score, Acknowledged };
    ResultPhase resultPhase = ResultPhase::None;
    Panel resultPanel = Score;
    std::chrono::milliseconds resultRemaining{};
    static constexpr auto fullResultTimeout = std::chrono::seconds{99};
    EventPictures eventPictures;
    std::string buildLabel;
    std::vector<std::string> aboutCredits{"Native DOS edition port", "Original game by Maxis"};
    std::chrono::milliseconds aboutElapsed{};
    static constexpr std::chrono::milliseconds aboutPixelTime{50};
    int rebirthMs = -1;
    std::vector<WindowObject> eventLayout;
    std::vector<std::string> scenarioNames, windowPrompts, colonyWarnings;
    int helpPicture{};
    void showResult(GameMode mode) {
        resultPhase = ResultPhase::Score;
        resultPanel = mode == GameMode::Full ? Result : Score;
        resultRemaining = fullResultTimeout;
        bar.close();
        stack.cancelPointer();
        stack.setModal(resultPanel, true);
        stack.show(resultPanel);
    }
    void observeResult(const QuickGame &g) {
        const auto outcome = g.outcome();
        if (resultPhase != ResultPhase::None || outcome == CampaignOutcome::InProgress)
            return;
        founderMenu.cancel();
        if (g.mode() != GameMode::Full || outcome != CampaignOutcome::Won) {
            showResult(g.mode());
            return;
        }

        using namespace std::chrono_literals;
        const auto& positions = localTables().rules.payoffPositions;
        const auto first = positions.front();
        std::vector<GridPoint> extra;
        for (std::size_t i = 1; i < positions.size(); ++i)
            extra.push_back({positions[i].x, positions[i].y});
        std::vector<EventPictureFrame> finale{{550ms}};
        for (int f = 0; f < 70; ++f) {
            finale.push_back({146ms, 16210 + (f + 1) % 3, first.x, first.y, extra});
        }
        showEventPicture({16200, std::move(finale), {}});
        resultPhase = ResultPhase::Finale;
    }
    void finishFinale() {
        if (resultPhase == ResultPhase::Finale && !eventPictures.active())
            showResult(GameMode::Full);
    }
    void acknowledgeResult() {
        resultPhase = ResultPhase::Acknowledged;
        stack.hide(resultPanel);
        event = DesktopEvent{DesktopAction::NewGame};
    }
    bool dismissPresentation(QuickGame &game) {
        if (!actionFrames.empty()) {
            actionFrames.clear();
            finishDeath(game);
            return true;
        }
        if (eventPictures.active()) {
            if (eventPictures.dismiss() && death && eventPictures.active()) {
                skippedDeathClip = true;
                deathCardElapsed = 0;
            }
            finishDeath(game);
            finishFinale();
            return true;
        }
        if (rebirthMs < 0)
            return false;
        if (firstWorker && rebirthMs < eggEndMs)
            cues.push_back({DesktopCue::FirstWorkerHatch, cueClock});
        rebirthMs = -1;
        return true;
    }
    ContextOverlay contextHelp;
    std::vector<int> graphs{0, 1};
    explicit State(const Resources &resources, unsigned v)
        : res(resources), editionProfile(readEditionProfile(res.dataDirectory() / editionProfileFilename)),
          palette(res.palette()), font(res.fontFile(3)), cardFont(res.fontFile(1)),
          infoPanel(res, cardFont, {paper, ink, blue}), yardPanel(font, {grey, ink, red, blue}),
          statusPanel(res, font, {paper, ink}), bar(menus(res)), founderMenu(res, 8),
          volume(std::min(v, 100u)) {
        yardPanel.setArtLayout(editionProfile.yard);
        for (unsigned id : {Map, Behavior, Caste, Edit, Info, History, Score, Yard, Result})
            layouts.emplace(id, readWindow(res, static_cast<int>(id)));
        eventLayout = readWindow(res, 26);
        scenarioNames = stringList(res, 1001);
        windowPrompts = stringList(res, 1010);
        colonyWarnings = stringList(res, 1020);
        aboutCredits = stringList(res, 1700);
        registerWindows();
        updateMenuAvailability();
    }
    void updateMenuAvailability() {
        for (const auto &group : bar.groups()) {
            for (const auto &item : group.items) {
                if (!item.label.empty() && !openingAction(item.command))
                    bar.setItemState(item.command, inGame, item.checked);
            }
        }
    }
    void enterOpening() {
        if (!inGame)
            return;
        inGame = false;
        registerWindows();
        bar.close();
        contextHelp = {};
        volumeDrag = false;
        triangleDrag.reset();
        updateMenuAvailability();
    }
    void registerWindows(bool fullGame = false) {
        stack = WindowStack{{0, 17, 640, 480}, 18, 14};
        const auto add = [&](unsigned id, const char *defaultTitle, bool shown) {
            const auto data = requiredRecord(res, ResourceKind::Window, id);
            const auto flags = littleWord(data, 28);
            const auto &layout = layouts.at(id);
            std::string title = defaultTitle;
            if (layout.size() > 1 && layout[1].type == WindowObject::Type::Title &&
                !layout[1].text.empty() && layout[1].text != "%s") {
                title = layout[1].text;
            }
            WindowSpec panel{id,
                             bounds(layout.front().rect),
                             std::move(title),
                             shown,
                             (flags & 4) != 0,
                             (flags & 0x100) != 0,
                             false,
                             true};
            if (fullGame && id == Yard)
                panel.keepInsideDesktop = true;
            if (fullGame && id == Map) {
                const auto &yard = layouts.at(Yard)[0].rect;
                auto &r = panel.bounds;
                r.right = yard.left() + (r.right - r.left);
                r.bottom = yard.top() + (r.bottom - r.top);
                r.left = yard.left();
                r.top = yard.top();
            }
            panel.lowerable = (flags & 0x400) != 0;
            panel.resizable = (flags & 8) != 0;
            panel.frameInset = static_cast<int>(layout.front().borderWidth);
            panel.controlSize = {image(100).width, image(100).height};
            panel.resizeGripSize = {image(112).width, image(112).height};
            panel.minimumResizeSize = {180, 180};
            panel.growWithDesktop = id == Edit;
            stack.add(std::move(panel));
        };
        add(Caste, "Caste", false);
        add(Behavior, "Behavior", false);
        add(Map, "Map", false);
        add(Edit, "Local View", true);
        add(Info, "Information", false);
        add(History, "History", false);
        add(Score, "Colony Status", false);
        add(Yard, "Yard", false);
        const auto artwork = layouts.at(Result).front().rect;
        stack.add({Result, {artwork.left(), artwork.top(), artwork.right(), artwork.bottom() + 56},
                   "Full Game result", false, true, false, true});
        stack.add({Volume, {174, 178, 466, 272}, "Master Volume", false, true, false, true});
        stack.add({DisplayScale, {207, 151, 433, 291}, "Display Scale", false, true, false, true});
        stack.add({Help, {53, 72, 587, 418}, "Help", false, true, false, true});
        stack.add({About, {140, 175, 500, 278}, "About AntColonySim", false, true, false, true});
        stack.add({Scent, {193, 150, 450, 330}, "Scent display", false, true, false, true});
        stack.add({MiniMap, {420, 58, 552, 143}, "Mini map", false, true, false, false});
        stack.add(
            {Population, {205, 130, 451, 311}, "Colony population", false, true, false, true});
        stack.add({Experiment, {74, 62, 292, 359}, "Experimental tools", false, true, false, true});
        stack.add({Tools, {74, 62, 292, 227}, "Tools", false, true, false, true});
        stack.resizeDesktop({0, MenuBar::barHeight, canvas.width(), canvas.height()});
    }
    const IndexedPicture &image(int id) {
        auto found = art.find(id);
        return found != art.end()
                   ? found->second
                   : art.emplace(id, res.picture(static_cast<std::int16_t>(id))).first->second;
    }
    void showEventPicture(EventPictureSpec picture) {
        image(picture.base);
        for (const auto &frame : picture.frames) {
            if (frame.overlay) {
                if (!std::in_range<std::int16_t>(*frame.overlay)) {
                    throw std::invalid_argument("Invalid event overlay resource ID");
                }
                image(*frame.overlay);
            }
        }
        eventPictures.enqueue(std::move(picture));
        bar.close();
        stack.cancelPointer();
        triangleDrag.reset();
        volumeDrag = false;
    }
    void showPictureText(std::int16_t picture, int caption) {
        EventPictureSpec dialog{picture, {{std::chrono::milliseconds{2600}}}, {},
                                EventPictureFinish::Hold};
        dialog.pictureText = stringList(res, caption);
        showEventPicture(std::move(dialog));
    }
    void showComposedEvent(LocalEventClip clip, std::int16_t base,
                           EventPictureFinish fallback = EventPictureFinish::Timed,
                           bool mustDismiss = false) {
        EventPictureSpec picture{base, {}, {}, fallback};
        const auto source = editionProfile.events.find(static_cast<std::uint16_t>(clip));
        if (source == editionProfile.events.end()) {
            constexpr auto staticPictureTime = std::chrono::milliseconds{1600};
            picture.frames.push_back({staticPictureTime});
        } else {
            constexpr std::array finishes{EventPictureFinish::Timed, EventPictureFinish::Hold,
                                          EventPictureFinish::Loop};
            picture.finish = finishes[static_cast<std::size_t>(source->second.playback)];
            picture.frames.reserve(source->second.frames.size());
            for (const auto &frame : source->second.frames) {
                picture.frames.push_back({frame.duration, frame.overlay, frame.x, frame.y});
            }
        }
        if (mustDismiss && picture.finish == EventPictureFinish::Timed)
            picture.finish = EventPictureFinish::Hold;
        showEventPicture(std::move(picture));
    }
    YardPanel::Layout yardLayout() const {
        const auto &window = *stack.window(Yard);
        return {layouts.at(Yard), {window.bounds.left, window.bounds.top}, rect(stack.chrome(Yard)->client)};
    }
    bool expandedEditLayout() const {
        const auto &window = *stack.window(Edit);
        const auto original = layouts.at(Edit).front().rect;
        return window.maximized ||
               window.bounds.right - window.bounds.left != original.right() - original.left() ||
               window.bounds.bottom - window.bounds.top != original.bottom() - original.top();
    }
    Rect object(unsigned panel, int number) const {
        if (panel == Yard)
            return yardLayout().object(static_cast<std::size_t>(number));
        const auto &o = layouts.at(panel);
        const auto &win = *stack.window(panel);
        auto r = o.at(number).rect;
        const int dx = win.bounds.left - o[0].rect.left();
        const int top = panel == Result ? stack.chrome(panel)->client.top : win.bounds.top;
        const int dy = top - o[0].rect.top();
        r.edges[0] += dx;
        r.edges[2] += dx;
        r.edges[1] += dy;
        r.edges[3] += dy;
        if (panel == Edit && number == 4 && expandedEditLayout()) {
            r.edges[2] = win.bounds.right - 2;
            r.edges[3] = win.bounds.bottom - 17;
        }
        return r;
    }
    ColonyStatusPanel::Layout statusLayout(unsigned panel) const {
        const auto chrome = *stack.chrome(panel);
        return {rect(chrome.client), rect(chrome.close),
                [this, panel](int number) { return object(panel, number); }};
    }
    ColonyStatusPanel::View resultView() const noexcept {
        return resultPanel == Result ? ColonyStatusPanel::View::FullResult
                                     : ColonyStatusPanel::View::QuickResult;
    }
    void showContextHelp(unsigned owner, int anchorObject, int pictureId) {
        const auto *window = stack.window(owner);
        const auto layout = layouts.find(owner);
        if (!window || !window->visible || layout == layouts.end() || anchorObject < 0 ||
            static_cast<std::size_t>(anchorObject) >= layout->second.size())
            return;
        contextHelp.show({owner, anchorObject, pictureId});
        stack.cancelPointer();
    }
    Rect viewport() const {
        auto r = object(Edit, 4);
        r.edges[2] = r.left() + std::max(0, r.right() - r.left()) / 16 * 16;
        r.edges[3] = r.top() + std::max(0, r.bottom() - r.top()) / 16 * 16;
        return r;
    }
    Rect viewport(const QuickGame &g) const {
        auto r = viewport();
        r.edges[2] = std::min(r.right(), r.left() + g.viewColumns() * 16);
        r.edges[3] = std::min(r.bottom(), r.top() + g.viewRows() * 16);
        return r;
    }
    Rect editRibbon() const {
        if (!expandedEditLayout())
            return object(Edit, 21);
        const auto v = viewport();
        const auto &window = *stack.window(Edit);
        return {{v.left(), v.bottom(), window.bounds.right - 2, window.bounds.bottom - 2}};
    }
    static int experimentRowHeight(Rect client) {
        return std::clamp((client.bottom() - client.top() - 10) /
                              static_cast<int>(experimentNames.size()),
                          1, 20);
    }
    void label(int x, int y, std::string_view value, Byte color = ink) {
        font.drawMenu(canvas, x, y, value, color);
    }
    void centered(Rect r, std::string_view s, Byte color = ink) {
        label(std::max(r.left(), (r.left() + r.right() - static_cast<int>(s.size()) * 7) / 2),
              (r.top() + r.bottom() - font.height()) / 2, s, color);
    }
    void drawChrome(const WindowState &w, const std::string &title) {
        const auto chrome = *stack.chrome(w.id);
        canvas.fill(rect(w.bounds), grey);
        canvas.outline(rect(w.bounds), 2, ink);
        canvas.fill(rect(chrome.title), 14, grey);
        canvas.outline(rect(chrome.title), 1, ink);
        const auto caption = rect(chrome.caption);
        const int titleWidth = font.width(title);
        const int x =
            std::max(caption.left() + 2, (caption.left() + caption.right() - titleWidth) / 2);
        const int y = (caption.top() + caption.bottom() - font.height()) / 2;
        canvas.fill(
            intersect({{x - 2, caption.top() + 1, x + titleWidth + 2, caption.bottom() - 1}},
                      caption),
            menuBackground);
        font.draw(canvas, x, y, title, menuForeground, std::nullopt, caption);

        const auto button = [&](WindowRect bounds, std::string_view symbol) {
            if (bounds.left == bounds.right)
                return;
            const auto area = rect(bounds);
            canvas.fill(area, paper);
            canvas.outline(area, 1, ink);
            const int glyphX = (area.left() + area.right() - font.width(symbol)) / 2;
            const int glyphY = (area.top() + area.bottom() - font.height()) / 2;
            font.draw(canvas, glyphX, glyphY, symbol, ink, std::nullopt, area);
        };
        if (w.closeOnLeft) {
            const auto icon = [&](WindowRect area, int id) {
                if (area.left < area.right)
                    canvas.picture(image(id), area.left, area.top, rect(area));
            };
            icon(chrome.close, 100);
            icon(chrome.maximize, w.maximized ? 102 : 103);
            icon(chrome.lower, 105);
            icon(chrome.resizeGrip, 112);
            return;
        }
        button(chrome.close, "x");
        button(chrome.lower, "v");
        button(chrome.maximize, w.maximized ? "-" : "+");
    }
    Rect volumeTrack(Rect client) const {
        const int x = stack.window(Volume)->bounds.left + 20;
        const int y = client.top() + 38;
        return {{x, y, x + volumeTrackWidth + 2, y + 8}};
    }
    void drawVolume(Rect client) {
        const auto track = volumeTrack(client);
        label(track.left(), client.top() + 9, "Master volume   " + std::to_string(volume) + "%");
        canvas.fill(track, paper);
        canvas.outline(track, 1, ink);
        const int knob = track.left() + static_cast<int>(volume) * volumeTrackWidth / 100;
        canvas.fill({{knob - 3, track.top() - 5, knob + 4, track.bottom() + 5}}, blue);
    }
    static Rect scaleButton(Rect client, int index) {
        const int left = client.left() + 8, right = client.right() - 8;
        const int top = client.top() + 6;
        if (index == 0) return {{left, top, right, top + 22}};
        const int row = (index - 1) / 3, column = (index - 1) % 3;
        const int y = top + 27 + row * 26;
        return {{left + (right-left)*column/3 + 1, y,
                 left + (right-left)*(column+1)/3 - 1, y + 22}};
    }
    void drawScale(Rect client) {
        for (int i = 0; i < static_cast<int>(DisplayScaleSettings::choices.size()); ++i) {
            const int value = DisplayScaleSettings::choices[i];
            const auto button = scaleButton(client, i);
            const bool selected = scalePercent == value;
            canvas.fill(button, selected ? ink : paper);
            canvas.outline(button, 1, ink);
            if (i == scaleCursor && !selected) canvas.outline(button, 2, blue);
            centered(button, value ? std::to_string(value) + "%" :
                     "System (" + std::to_string(systemScalePercent) + "%)", selected ? paper : ink);
        }
    }
    void applyScale(int index) {
        scalePercent = DisplayScaleSettings::choices[index];
        stack.hide(DisplayScale);
        event = DesktopEvent{DesktopAction::DisplayScale, static_cast<unsigned>(scalePercent)};
    }
    void chooseScale(int x,int y) {
        const auto client = rect(stack.chrome(DisplayScale)->client);
        for (int i = 0; i < static_cast<int>(DisplayScaleSettings::choices.size()); ++i) {
            if (!scaleButton(client,i).contains(x,y)) continue;
            applyScale(i);
            return;
        }
    }
    static Rect aboutCreditBounds(Rect client) {
        return {{client.left() + 15, client.top() + 27, client.right() - 15, client.bottom() - 23}};
    }
    bool advanceAbout(std::chrono::milliseconds elapsed) {
        const auto *window = stack.window(About);
        if (!window || !window->visible)
            return false;
        if (elapsed.count() > 0 && !aboutCredits.empty()) {
            const auto clip = aboutCreditBounds(rect(stack.chrome(About)->client));
            const auto lineHeight = font.height() + 6;
            const auto distance = static_cast<std::int64_t>(aboutCredits.size()) * lineHeight +
                                  clip.bottom() - clip.top();
            const auto period = aboutPixelTime * distance;
            aboutElapsed = (aboutElapsed + elapsed % period) % period;
        }
        return true;
    }
    void drawAbout(Rect client) {
        constexpr std::string_view subtitle = "an open-source engine for the DOS edition of SimAnt";
        const Rect heading{{client.left() + 4, client.top() + 4,
                            client.right() - 4, client.top() + 27}};
        const int subtitleX = std::max(heading.left(),
            (heading.left() + heading.right() - font.width(subtitle)) / 2);
        font.draw(canvas, subtitleX, client.top() + 10, subtitle, ink, std::nullopt, heading);
        const auto clip = aboutCreditBounds(client);
        const int lineHeight = font.height() + 6;
        const auto rise = aboutElapsed / aboutPixelTime;
        const auto first = rise / lineHeight;
        auto y = static_cast<std::int64_t>(clip.top()) + 3 - rise % lineHeight;
        for (auto index = static_cast<std::size_t>(first);
             index < aboutCredits.size() && y < clip.bottom(); ++index, y += lineHeight) {
            const auto text = std::string_view(aboutCredits[index]).substr(0, Opening::width);
            const int x =
                clip.left() + std::max(0, clip.right() - clip.left() - font.width(text)) / 2;
            font.draw(canvas, x, static_cast<int>(y), text, ink, std::nullopt, clip);
        }
        label(client.left() + 15, client.bottom() - 16, buildLabel);
    }
    void changeVolume(unsigned next) {
        if (volume == next)
            return;
        volume = next;
        event = DesktopEvent{DesktopAction::Volume, volume};
    }
    void dragVolume(int x) {
        if (x < 0)
            return;
        const int left = volumeTrack(rect(stack.chrome(Volume)->client)).left();
        changeVolume(
            static_cast<unsigned>(std::clamp((std::int64_t{x} - left) * 100 / volumeTrackWidth,
                                             std::int64_t{0}, std::int64_t{100})));
    }
    void startVolumeDrag(int x, int y) {
        const auto track = volumeTrack(rect(stack.chrome(Volume)->client));
        const Rect hit{{track.left() - 4, track.top() - 5, track.right() + 4, track.bottom() + 5}};
        if (hit.contains(x, y)) {
            volumeDrag = true;
            dragVolume(x);
        }
    }
    void openVolume(bool toggle = false) {
        bar.close();
        stack.cancelPointer();
        volumeDrag = false;
        if (toggle && stack.window(Volume)->visible)
            stack.hide(Volume);
        else
            stack.show(Volume);
    }
    void drawBase(unsigned id) {
        const auto &objects = layouts.at(id);
        for (std::size_t i = 1; i < objects.size(); ++i) {
            const auto &o = objects[i];
            if (!o.visible())
                continue;
            if (o.type == WindowObject::Type::Picture) {
                const auto r = object(id, static_cast<int>(i));
                const auto clip = i == 1 ? stack.chrome(id)->client : stack.window(id)->bounds;
                canvas.picture(image(o.pictureId), r.left(), r.top(), rect(clip));
            }
        }
    }
    static std::string planeName(const QuickGame &g) {
        return !g.underground()                  ? "Surface"
               : g.viewedColony() == Side::Black ? "Black Nest"
                                                 : "Red Nest";
    }
    MapProjection projection(const QuickGame &g, Rect r) const {
        int cols = g.underground() ? 64 : 128;
        const int cell =
            std::max(1, std::min((r.right() - r.left()) / cols, (r.bottom() - r.top()) / 64));
        const int left = (r.right() + r.left() - cols * cell) / 2,
                  top = (r.bottom() + r.top() - 64 * cell) / 2;
        return MapProjection({left, top, left + cols * cell, top + 64 * cell}, cols, 64);
    }
    void drawOverview(const QuickGame &g, Rect r) {
        canvas.fill(r, ink);
        const auto map = projection(g, r);
        const auto &colors = localTables().map;
        const bool underground = g.underground();
        const bool house = !underground && g.houseTerrain();
        const int cols = underground ? 64 : 128;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < cols; ++x) {
                auto t = g.groundAt(x, y), life = g.lifeAt(x, y);
                auto c = underground ? (life >= 0xfe ? 1
                                        : life       ? (life & 0x80 ? 3 : 15)
                                                     : colors.CTabR.at(t >> 2))
                                     : (life    ? colors.LTab.at(life >> 3)
                                        : house ? colors.HTab.at(t)
                                                : colors.CTab.at(t));
                const Rect area{map.cellBounds({x, y})};
                if (!underground && scent && !life) {
                    const auto strength = g.simulation().scent(scent >= 3 ? Side::Red : Side::Black,
                                                              scent == 2 || scent == 4, x, y);
                    canvas.fillDisplay(area, static_cast<std::uint16_t>(overviewScentTag | strength),
                                       static_cast<Byte>(c));
                } else {
                    canvas.fill(area, static_cast<Byte>(c));
                }
            }
        if (!underground && mapCreatures) {
            const auto sp = g.simulation().spider().position;
            const auto at = map.cellBounds(sp);
            canvas.outline({{at[0] - 1, at[1] - 1, at[2] + 1, at[3] + 1}}, 1, ink);
        }
        auto o = g.viewOrigin();
        canvas.outline({map.regionBounds({o[0], o[1], o[0] + g.viewColumns(), o[1] + g.viewRows()})},
                       1, 0);
    }
    void drawMeter(Rect r, std::size_t index, unsigned raw, Byte foreground, Byte background,
                   bool vertical) {
        auto &meter = display.meters.at(index);
        const int length = vertical ? r.bottom() - r.top() : r.right() - r.left();
        if (length <= 0)
            return;
        meter = {raw, vertical ? r.bottom() - 1 : r.left(), static_cast<unsigned>(length),
                 static_cast<unsigned>(foreground) | (static_cast<unsigned>(background) << 8) |
                     (vertical ? 0x1'0000u : 0u)};
        canvas.fillDisplay(r, static_cast<std::uint16_t>(meterTag + index), background);
    }
    void renderMap(const QuickGame &g) {
        const auto mapArea = object(Map, 2);
        drawOverview(g, mapArea);
        if (const auto foot = g.yardLife().foot(g.yard().current()); !g.underground() && foot) {
            const auto cell = projection(g, mapArea).cellBounds(*foot);
            if (cell[0] < cell[2])
                canvas.picture(image(1200 + g.yardLife().footDirection()), cell[0], cell[1],
                               mapArea);
        }
        for (int i = 0; i < 2; ++i) {
            const auto &s = g.simulation().census(i ? Side::Red : Side::Black);
            auto r1 = object(Map, 25 + i);
            canvas.fill(r1, paper);
            centered(r1, std::to_string(s.adults()));
            drawMeter(object(Map, 27 + i), static_cast<std::size_t>(3 + i), s.queenReserve,
                      i ? red : ink, paper, false);
            auto pop = object(Map, 29 + i);
            canvas.fill(pop, paper);
            const int maxPop = std::max(g.simulation().census(Side::Black).adults(),
                                        g.simulation().census(Side::Red).adults());
            pop.edges[2] =
                pop.left() + s.adults() * (pop.right() - pop.left()) / std::max(1, maxPop);
            canvas.fill(pop, i ? red : ink);
        }
    }
    AllocationTriangle triangle(unsigned id) const {
        const auto r = object(id, 13);
        return AllocationTriangle({{{(r.left() + r.right()) / 2, r.top()},
                                    {r.left(), r.bottom() - 1},
                                    {r.right() - 1, r.bottom() - 1}}});
    }
    void displayWeights(const QuickGame &g, unsigned id) {
        auto weights = g.simulation().allocation(id == Caste);
        if (id == Caste)
            weights = {weights[2], weights[0], weights[1]};
        const auto knob = triangle(id).pointAt(weights);
        const auto &pic = image(1400);
        canvas.picture(pic, knob.x - pic.width / 2, knob.y - pic.height / 2);
        for (int i = 0; i < 3; ++i) {
            auto r = object(id, 9 + i);
            canvas.fill(r, paper);
            centered(r, std::to_string(weights[i]) + "%");
            auto b = object(id, 12);
            const int bw = (b.right() - b.left()) / 5;
            canvas.fill(
                {{b.left() + 2 * i * bw, b.bottom() - (b.bottom() - b.top()) * weights[i] / 100,
                  b.left() + (2 * i + 1) * bw, b.bottom()}},
                static_cast<Byte>(i + 2));
        }
        canvas.outline(object(id, preset[id == Caste] < 0 ? 4 : 5), 1, blue);
    }
    void history(const QuickGame &g) {
        const auto r = object(History, 14);
        const auto &sim = g.simulation();
        const auto &series = sim.history();
        const auto count = std::min<std::size_t>(sim.historySamples(), series.size());
        const auto value = [](const auto &sample, std::size_t column) {
            const auto raw = static_cast<std::uint32_t>(std::max(0, sample[column]));
            return ColonySimulation::isQueenReserveHistoryColumn(column) ? raw : raw * Nourishment::unitsPerPoint;
        };
        constexpr std::array<Byte, 10> colors{ink, red, 2, 4, 3, 13, 5, 10, 14, 9};
        auto &plot = display.history;
        plot.left = r.left();
        plot.baseline = r.bottom() - 2;
        plot.width = static_cast<unsigned>(std::max(0, r.right() - r.left() - 1));
        plot.height = static_cast<unsigned>(std::max(0, r.bottom() - r.top() - 8));
        plot.samples = static_cast<unsigned>(count);
        plot.upperBound = Nourishment::unitsPerPoint;
        plot.paper = paper;
        plot.seriesCount = static_cast<unsigned>(graphs.size());
        const auto first = sim.historySamples() - count;
        for (std::size_t i = 0; i < graphs.size(); ++i) {
            const auto column = static_cast<std::size_t>(graphs[i]);
            plot.colors[i] = colors[column];
            for (const auto &sample : series)
                plot.upperBound = std::max(plot.upperBound, value(sample, column));
            for (std::size_t j = 0; j < count; ++j)
                plot.values[i][j] = value(series[(first + j) % series.size()], column);
        }
        canvas.fillDisplay(r, historyTag, paper);
        for (int graph : graphs)
            canvas.outline(object(History, 3 + graph), 1, colors[graph]);
    }
    void renderPanel(const QuickGame &g, const WindowState &w);
    void observe(QuickGame &g);
    IndexedCompositeFrame layers(const QuickGame &g);
    void drawMenuBar();
    void menuCommand(QuickGame *game, int cmd);
    bool menuPointer(QuickGame *game, DesktopPointerPhase phase, int x, int y);
    bool menuKey(QuickGame *game, int key);
    bool modalKey(int key);
    void click(QuickGame &g, unsigned id, int x, int y, bool alt);
    void drag(QuickGame &g, int x, int y);
};

void GameDesktop::State::renderPanel(const QuickGame &g, const WindowState &w) {
    std::string title = w.title;
    if (w.id == Info) {
        if (const auto documentTitle = infoPanel.title())
            title = *documentTitle;
    }
    if (w.id == Edit) {
        constexpr std::array<unsigned, 4> names{1, 0, 2, 3};
        title = "SimAnt - " + scenarioNames.at(names.at(static_cast<unsigned>(g.mode())));
    } else if (w.id == Map)
        title = planeName(g) + " - Overview";
    else if (w.id == Caste)
        title = "Black Caste";
    else if (w.id == resultPanel && resultPhase == ResultPhase::Score) {
        title = g.mode() == GameMode::Full ? "Full Game" : "Quick Game";
        title += g.outcome() == CampaignOutcome::Won ? " won" : " lost";
    }
    drawChrome(w, title);
    const auto client = rect(stack.chrome(w.id)->client);
    if (layouts.contains(w.id) && w.id != Yard)
        drawBase(w.id);
    if (w.id == Edit || w.id == Map) {
        constexpr std::array<int, 13> iconGroups{1, 2, 3, 3, 4, 5, 5, 5, 5, 5, 6, 1, 4};
        const int id = g.mode() == GameMode::Experimental
                           ? 5100 + iconGroups.at(static_cast<unsigned>(g.experimentalTool()))
                           : 5107;
        const auto target = object(w.id, w.id == Edit ? 7 : 23);
        canvas.picture(image(id), target.left(), target.top(), client);
    }
    const auto &black = g.simulation().census(Side::Black);
    const auto &reds = g.simulation().census(Side::Red);
    switch (w.id) {
    case Edit: {
        const auto v = viewport();
        canvas.fill(viewport(g), viewPixels);
        const std::array<unsigned, 3> levels{g.yellowHealth(), black.queenReserve, reds.queenReserve};
        for (int i = 0; i < 3; ++i) {
            drawMeter(object(Edit, 17 + i), static_cast<std::size_t>(i), levels[i],
                      static_cast<Byte>(i == 0 ? 1 : i == 1 ? ink : red), grey, true);
        }
        const auto yellowMeter = object(Edit, 17);
        const int mark = yellowMeter.top() + (100 - static_cast<int>(g.hungerSetpoint())) *
                                                 (yellowMeter.bottom() - yellowMeter.top()) / 100;
        canvas.fill({{yellowMeter.left(), mark, yellowMeter.right(), mark + 1}}, ink);
        const auto ribbon = editRibbon();
        canvas.fill(ribbon, paper);
        std::string prompt;
        if (g.mode() == GameMode::Tutorial) {
            prompt = g.tutorial().instruction();
            if (const auto at = g.tutorial().foodTarget())
                prompt += " (" + std::to_string(at->x) + "," + std::to_string(at->y) + ")";
        } else if (messages && !paused && g.foundingQueen() && !g.yellow().underground &&
                   !g.underground()) {
            const auto &warning = colonyWarnings.at(3);
            const int x = (v.left() + v.right() - cardFont.width(warning)) / 2;
            const int y = v.top() + 3;
            canvas.fill({{x - 1, y, x + cardFont.width(warning) + 1, y + cardFont.height()}},
                        paper);
            cardFont.draw(canvas, x, y, warning, ink, paper);
        }
        if (paused)
            prompt = windowPrompts.at(2);
        label(ribbon.left() + 2, ribbon.top(), prompt);
        if (paused)
            canvas.outline(object(Edit, 15), 2, blue);
        break;
    }
    case Map:
        renderMap(g);
        break;
    case Behavior:
    case Caste:
        displayWeights(g, w.id);
        break;
    case History:
        history(g);
        break;
    case Result:
    case Score:
        statusPanel.draw(canvas, g,
                         w.id == resultPanel && resultPhase == ResultPhase::Score
                             ? resultView()
                             : ColonyStatusPanel::View::Status,
                         statusLayout(w.id), scenarioNames, windowPrompts.at(14));
        break;
    case Yard:
        yardPanel.draw(canvas, g, yardLayout(), [this](int id) -> const IndexedPicture & {
            return image(id);
        });
        break;
    case Volume: {
        drawVolume(client);
        break;
    }
    case DisplayScale:
        drawScale(client);
        break;
    case Help: {
        if (helpPicture) {
            const auto &p = image(helpPicture);
            canvas.picture(p, (client.left() + client.right() - p.width) / 2, client.top() + 8,
                           client);
            centered({{client.left(), client.bottom() - 25, client.right(), client.bottom() - 5}},
                     "Enter or Esc to close");
            break;
        }
        const std::array lines{"Click the ground to move the yellow ant.",
                               "Double-click dirt to dig or green food to carry it.",
                               "Click a nest entrance to cross between views.",
                               "Tab switches between your nest and the surface.",
                               "Arrow keys scroll. Backspace centers on your ant.",
                               "Use Window to bring a control panel to the front.",
                               "Alt+Enter maximizes or restores the Windows window."};
        for (std::size_t i = 0; i < lines.size(); ++i)
            label(client.left() + 10, client.top() + 10 + static_cast<int>(i) * 20, lines[i]);
        break;
    }
    case Experiment: {
        const int rowHeight = experimentRowHeight(client);
        for (std::size_t i = 0; i < experimentNames.size(); ++i)
            label(client.left() + 8, client.top() + 5 + static_cast<int>(i) * rowHeight,
                  std::string(i == static_cast<unsigned>(g.experimentalTool()) ? "* " : "  ") +
                      experimentNames[i]);
        break;
    }
    case Tools: {
        if (g.foundingQueen()) {
            label(client.left() + 8, client.top() + 5,
                  g.yellow().underground ? "Start Brood" : "Dig Hole");
            break;
        }
        const std::array names{"Black queen",
                               "Red queen",
                               "Request food (F)",
                               "Offer food (G)",
                               "Attack nearest red ant (A)",
                               g.dropsAlarm() ? "Stop alarm trail" : "Lay alarm trail"};
        for (int i = 0; i < static_cast<int>(names.size()); ++i)
            label(client.left() + 8, client.top() + 5 + i * 22, names[i]);
        break;
    }
    case MiniMap: {
        drawOverview(
            g, {{client.left() + 2, client.top() + 1, client.left() + 130, client.top() + 65}});
        break;
    }
    case Population: {
        const std::array categories{"Eggs", "Workers", "Soldiers", "Males", "New queens", "Queens"};
        const std::array bc{black.eggs,         black.workers,   black.soldiers,
                            black.maleBreeders, black.newQueens, int(black.queenAlive)};
        const std::array rc{reds.eggs,         reds.workers,   reds.soldiers,
                            reds.maleBreeders, reds.newQueens, int(reds.queenAlive)};
        label(client.left() + 12, client.top() + 8, "Caste        Black     Red");
        for (int i = 0; i < static_cast<int>(categories.size()); ++i) {
            const int y = client.top() + 28 + i * 19;
            label(client.left() + 12, y, categories[i]);
            label(client.left() + 105, y, std::to_string(bc[i]));
            label(client.left() + 172, y, std::to_string(rc[i]));
        }
        break;
    }
    case About:
        drawAbout(client);
        break;
    case Scent: {
        constexpr std::array names{"Terrain",          "Alarm",          "Black nest scent",
                                   "Black food trail", "Red nest scent", "Red food trail"};
        for (int i = 0; i < static_cast<int>(names.size()); ++i)
            label(client.left() + 12, client.top() + 5 + i * 23,
                  (editScent == i - 1 ? "* " : "  ") + std::string(names[i]));
        break;
    }
    case Info:
        infoPanel.draw(canvas, object(Info, 2), client);
        break;
    }
    if (w.closeOnLeft && stack.front() == w.id) {
        canvas.outline(rect(w.bounds), w.frameInset, 1);
    }
    if (w.resizable && !w.maximized) {
        const auto grip = stack.chrome(w.id)->resizeGrip;
        canvas.picture(image(112), grip.left, grip.top, rect(grip));
    }
    if (const auto overlay = contextHelp.target(); overlay && overlay->owner == w.id) {
        contextHelp.draw(canvas, w.id, image(overlay->pictureId),
                         object(w.id, overlay->anchorObject), client);
    }
}

void GameDesktop::State::startDeath(QuickGame &g, PlayerDeath cause) {
    using namespace std::chrono_literals;
    death = cause;
    deathCardElapsed = 0;
    skippedDeathClip = false;
    rebirthMs = -1;
    firstWorker = false;
    eventPictures.clear();
    founderMenu.cancel();
    stack.cancelPointer();
    brushCell.reset();
    focus(g, cause.at.plane != CombatPlane::Surface,
          cause.at.plane == CombatPlane::RedNest ? Side::Red : Side::Black, {cause.at.x, cause.at.y});
    if (cause.cause == DeathCause::Starvation)
        startAction(g, cause.at, cause.bodyType, true);
    else
        actionFrames.clear();
    if (!events)
        return;
    switch (cause.cause) {
    case DeathCause::Battle: showPictureText(9156, 0x2730); break;
    case DeathCause::Starvation: showPictureText(9154, 0x2738); break;
    case DeathCause::Spider:
        showComposedEvent(LocalEventClip::Spider, 12000, EventPictureFinish::Hold, true);
        break;
    case DeathCause::Pit:
        showComposedEvent(LocalEventClip::Pit, 9200);
        showEventPicture({9100, {{2600ms}}, windowPrompts.at(23), EventPictureFinish::Hold});
        break;
    case DeathCause::Flood: showPictureText(9150, 0x2736); break;
    case DeathCause::Foot: showPictureText(9155, 0x2732); break;
    case DeathCause::Mower: showPictureText(9152, 0x2734); break;
    }
}

void GameDesktop::State::startRebirth(QuickGame &g, Nest::Ant ant, bool brood, bool founding) {
    firstWorker = founding;
    if (founding)
        cues.push_back({DesktopCue::FirstWorkerEgg, cueClock});
    rebirthMs = brood ? 0 : -1;
    focus(g, ant.underground, ant.colony, {ant.x, ant.y});
}

void GameDesktop::State::finishDeath(QuickGame &g) {
    if (!death || !actionFrames.empty() || eventPictures.active())
        return;
    death.reset();
    if (const auto brood = std::exchange(pendingRebirthFromBrood, std::nullopt); brood)
        startRebirth(g, g.yellow(), *brood, false);
}

void GameDesktop::State::resetEncounterCues(const QuickGame &g) {
    const auto &encounter = g.simulation().encounters();
    observedColony = &g.simulation();
    previousPlayerDeaths = encounter.playerDeaths();
    previousPlayerFights = encounter.yellowFights;
    previousRebirths = encounter.rebirths;
    previousShares = encounter.shared;
    previousFirstBroods = g.firstBroods();
    actionFrames.clear();
    death.reset();
    pendingRebirthFromBrood.reset();
    eventPictures.clear();
    rebirthMs = -1;
    firstWorker = false;
}

void GameDesktop::State::observe(QuickGame &g) {
    const auto &simulation = g.simulation();
    if (observedColony != &simulation)
        resetEncounterCues(g);
    const auto &encounter = simulation.encounters();
    const auto player = g.yellow();
    const bool newDeath = encounter.playerDeaths() > previousPlayerDeaths;
    if (newDeath && simulation.latestPlayerDeath()) {
        startDeath(g, *simulation.latestPlayerDeath());
    } else if (!death && encounter.yellowFights > previousPlayerFights) {
        const CombatPosition at{player.x, player.y,
                                !player.underground            ? CombatPlane::Surface
                                : player.colony == Side::Black ? CombatPlane::BlackNest
                                                               : CombatPlane::RedNest};
        focus(g, player.underground, at.plane == CombatPlane::RedNest ? Side::Red : Side::Black,
              {at.x, at.y});
        startAction(g, at, g.controlledType(), false);
    }
    previousPlayerDeaths = encounter.playerDeaths();
    previousPlayerFights = encounter.yellowFights;
    if (!death && events && encounter.shared > previousShares && !encounter.gave)
        showComposedEvent(LocalEventClip::FoodShare, 9110);
    previousShares = encounter.shared;
    const auto rebirths = encounter.rebirths;
    const auto brood = g.latestBroodStarted();
    const bool founderHandoff = brood && brood->sequence != previousFirstBroods;
    previousFirstBroods = g.firstBroods();
    if (rebirths > previousRebirths) {
        if (death)
            pendingRebirthFromBrood = simulation.rebornFromBrood();
        else
            startRebirth(g, player, simulation.rebornFromBrood(), false);
    }
    if (founderHandoff)
        startRebirth(g, brood->worker, true, true);
    previousRebirths = rebirths;
    finishDeath(g);
    if (!death)
        observeResult(g);
    const auto v = viewport();
    const auto oldColumns = g.viewColumns(), oldRows = g.viewRows();
    g.setViewport((v.right() - v.left()) / 16, (v.bottom() - v.top()) / 16);
    if (death && (oldColumns != g.viewColumns() || oldRows != g.viewRows()))
        g.centerAt(death->at.x, death->at.y);
    if (const auto overlay = contextHelp.target()) {
        const auto *owner = stack.window(overlay->owner);
        if (!owner || !owner->visible)
            static_cast<void>(contextHelp.dismiss());
    }
}

IndexedCompositeFrame GameDesktop::State::layers(const QuickGame &g) {
    const auto v = viewport();
    const int egg = eventPictures.active() || rebirthMs < 0 || rebirthMs >= eggEndMs ? -1
                    : rebirthMs < eggLeadMs                                          ? 1
                                            : 2 + (rebirthMs - eggLeadMs) / eggFrameMs;
    const auto *pose =
        actionFrames.empty()
            ? nullptr
            : &actionFrames[static_cast<std::size_t>(actionElapsed / actionInterval)];
    g.renderViewport(worldFrame, canvas.width(), canvas.height(), egg, editScent, pose,
                     firstWorker && egg > 0, death ? &death->at : nullptr);
    if (editScent >= 0 && !g.underground())
        std::ranges::copy(g.heatTileIndices(), display.heatTiles.begin());
    canvas.fill(canvas.bounds(), desktopBackground);
    for (const auto &w : stack.windows())
        if (w.visible)
            renderPanel(g, w);
    drawMenuBar();
    founderMenu.draw(canvas);
    if (actionFrames.empty() && eventPictures.active()) {
        const auto &anchor = eventLayout.at(1).rect;
        eventPictures.draw(canvas, res, anchor.left(), anchor.top(), eventLayout.at(2).rect.bottom(),
                           font, cardFont,
                           [this](int id) -> const IndexedPicture & { return image(id); });
    } else if (rebirthMs >= eggEndMs && events) {
        const auto &artwork = image(9101);
        const auto &anchor = eventLayout[1].rect;
        const int x = anchor.left(), y = anchor.top();
        canvas.picture(artwork, x, y);
        canvas.outline({{x - 2, y - 2, x + artwork.width + 2, y + artwork.height + 2}}, 2, 1);
        centered({{x, y, x + artwork.width, eventLayout[2].rect.bottom()}},
                 windowPrompts.at(firstWorker ? 25 : 24), 1);
    }
    return {canvas.data(), worldFrame, palette, v.left(), v.top(), viewPixels,
            canvas.width(), canvas.height(), canvas.displayData(), &display};
}

void GameDesktop::State::drawMenuBar() {
    canvas.fill({{0, 0, canvas.width(), MenuBar::barHeight}}, menuBackground);
    bar.setItemState(0x41, inGame, paused);
    bar.setItemState(0x31, true, autoTrack);
    bar.setItemState(0x32, true, music);
    bar.setItemState(0x33, true, effects);
    bar.setItemState(0x34, true, events);
    bar.setItemState(0x35, true, messages);
    bar.setItemState(0x36, true, balloons);
    for (int i = 0; i < 4; ++i)
        bar.setItemState(0x43 + i, true, speed == i);
    for (std::size_t i = 0; i < bar.groups().size(); ++i) {
        const auto &group = bar.groups()[i];
        const auto &geo = bar.layout()[i];
        if (geo.title.empty())
            continue;
        const bool open = bar.openGroup() == i;
        if (open)
            canvas.fill(rect(geo.title), paper);
        label(geo.title.left + MenuBar::titleTextOffset, 1, group.label,
              open ? ink : menuForeground);
    }
    if (auto idx = bar.openGroup()) {
        const auto &group = bar.groups()[*idx];
        const auto &geo = bar.layout()[*idx];
        canvas.fill(rect(geo.popup), paper);
        canvas.outline(rect(geo.popup), 1, ink);
        for (std::size_t i = 0; i < group.items.size(); ++i) {
            const auto &item = group.items[i];
            if (geo.rows[i].empty())
                continue;
            const auto r = rect(geo.rows[i]);
            if (item.label.empty()) {
                line(canvas, r.left() + 2, r.top() + 7, r.right() - 3, r.top() + 7, 14);
                continue;
            }
            const bool hot = bar.highlightedItem() == i;
            if (hot)
                canvas.fill(r, ink);
            const Byte color = hot ? paper : item.enabled ? ink : 12;
            if (item.checked)
                label(r.left() + 2, r.top() + 1, "*", color);
            label(r.left() + MenuBar::rowTextOffset, r.top() + 1, item.label, color);
        }
    }
}
void GameDesktop::State::menuCommand(QuickGame *game, int cmd) {
    if (!game && !openingAction(cmd))
        return;
    switch (cmd) {
    case 1:
        aboutElapsed = {};
        stack.show(About);
        break;
    case 3:
        event = DesktopEvent{DesktopAction::NewGame};
        break;
    case 4:
        event = DesktopEvent{DesktopAction::Load};
        break;
    case 5:
        event = DesktopEvent{DesktopAction::Save};
        break;
    case 6:
        event = DesktopEvent{DesktopAction::SaveAs};
        break;
    case 8:
        event = DesktopEvent{DesktopAction::Quit};
        break;
    case 9:
        event = DesktopEvent{DesktopAction::PrepareData};
        break;
    case 0x11:
        stack.show(Edit);
        break;
    case 0x12:
        stack.show(Map);
        break;
    case 0x13:
        stack.show(Behavior);
        break;
    case 0x14:
        stack.show(Caste);
        break;
    case 0x15:
        stack.show(History);
        break;
    case 0x16:
        stack.show(Info);
        break;
    case 0x17:
        stack.show(Score);
        break;
    case 0x21:
    case 0x22:
    case 0x23:
    case 0x24:
        yardPanel.setMode(cmd - 0x21);
        stack.show(Yard);
        break;
    case 0x26:
    case 0x27:
    case 0x28:
        game->showPlane(cmd != 0x26, cmd == 0x28 ? Side::Red : Side::Black);
        stack.show(Edit);
        break;
    case 0x31:
        autoTrack = !autoTrack;
        if (game)
            game->setTracking(autoTrack);
        break;
    case 0x32:
        music = !music;
        break;
    case 0x33:
        effects = !effects;
        break;
    case 0x34:
        events = !events;
        break;
    case 0x35:
        messages = !messages;
        break;
    case 0x36:
        balloons = !balloons;
        break;
    case 0x37:
        openVolume();
        break;
    case 0x38:
        scaleCursor = static_cast<int>(std::ranges::find(DisplayScaleSettings::choices, scalePercent)
                                       - DisplayScaleSettings::choices.begin());
        stack.show(DisplayScale);
        break;
    case 0x41:
        paused = !paused;
        break;
    case 0x43:
    case 0x44:
    case 0x45:
    case 0x46:
        speed = cmd - 0x43;
        break;
    }
}
bool GameDesktop::State::menuPointer(QuickGame *game, DesktopPointerPhase phase, int x, int y) {
    MenuInput result;
    switch (phase) {
    case DesktopPointerPhase::Down:
        result = bar.pointerDown(x, y);
        break;
    case DesktopPointerPhase::Move:
        result = bar.pointerMove(x, y);
        break;
    case DesktopPointerPhase::Up:
        result = bar.pointerUp(x, y);
        break;
    }
    if (result.command)
        menuCommand(game, *result.command);
    return result.consumed;
}

bool GameDesktop::State::menuKey(QuickGame *game, int key) {
    if (key == 0x77) {
        openVolume(true);
        return true;
    }
    if (key != 0x79 && !bar.openGroup())
        return false;
    constexpr std::array keys{
        std::pair{0x79, MenuKey::Open}, std::pair{37, MenuKey::Left}, std::pair{38, MenuKey::Up},
        std::pair{39, MenuKey::Right},  std::pair{40, MenuKey::Down}, std::pair{13, MenuKey::Enter},
        std::pair{27, MenuKey::Escape},
    };
    for (const auto [virtualKey, action] : keys) {
        if (key == virtualKey) {
            if (const auto result = bar.key(action); result.command)
                menuCommand(game, *result.command);
            break;
        }
    }
    return true;
}

bool GameDesktop::State::modalKey(int key) {
    const auto front = stack.front();
    if (!front || !stack.window(*front)->modal)
        return false;
    if (*front == DisplayScale && key != 27) {
        const int last = static_cast<int>(DisplayScaleSettings::choices.size() - 1);
        switch (key) {
        case 13: applyScale(scaleCursor); break;
        case 36: scaleCursor = 0; break;
        case 35: scaleCursor = last; break;
        case 37: scaleCursor = std::max(0, scaleCursor - 1); break;
        case 39: scaleCursor = std::min(last, scaleCursor + 1); break;
        case 38: scaleCursor = std::max(0, scaleCursor - 3); break;
        case 40: scaleCursor = std::min(last, scaleCursor + (scaleCursor ? 3 : 1)); break;
        }
    } else if (key == 27 || key == 13) {
        volumeDrag = false;
        stack.hide(*front);
    } else if (*front == Volume) {
        if (key == 37 || key == 39)
            changeVolume(static_cast<unsigned>(
                std::clamp(static_cast<int>(volume) + (key == 39 ? 5 : -5), 0, 100)));
        else if (key == 36)
            changeVolume(0);
        else if (key == 35)
            changeVolume(100);
    }
    return true;
}

void GameDesktop::State::drag(QuickGame &g, int x, int y) {
    if (volumeDrag) {
        dragVolume(x);
    } else if (triangleDrag) {
        const auto id = *triangleDrag;
        auto w = triangle(id).weightsAt({x, y});
        if (id == Caste)
            w = {w[1], w[2], w[0]};
        g.setAllocation(id == Caste, w);
        preset[id == Caste] = 3;
    }
}
void GameDesktop::State::click(QuickGame &g, unsigned id, int x, int y, bool alt) {
    if (id == DisplayScale) {
        if (!alt) chooseScale(x, y);
        return;
    }
    if (id == Volume) {
        startVolumeDrag(x, y);
        return;
    }
    if (id == Scent) {
        const auto r = stack.window(Scent)->bounds;
        editScent = std::clamp((y - r.top - 20) / 23, 0, 5) - 1;
        stack.hide(Scent);
        return;
    }
    if (id == Experiment) {
        const auto client = rect(stack.chrome(Experiment)->client);
        const int row = y - client.top() - 5;
        const int rowHeight = experimentRowHeight(client);
        if (row >= 0 && row / rowHeight < static_cast<int>(experimentNames.size())) {
            g.setExperimentalTool(static_cast<ExperimentalTool>(row / rowHeight));
            stack.hide(Experiment);
        }
        return;
    }
    if (id == Tools && g.foundingQueen()) {
        if (y < stack.chrome(Tools)->client.top + 26) {
            static_cast<void>(g.submit(g.yellow().underground ? FounderOrder::StartBrood
                                                            : FounderOrder::DigHole));
            stack.hide(Tools);
        }
        return;
    }
    if (id == Tools) {
        const int offset = y - stack.chrome(Tools)->client.top - 5;
        if (offset < 0 || offset / 22 >= 6)
            return;
        const int choice = offset / 22;
        stack.hide(Tools);
        if (choice == 5)
            g.setDropAlarm(!g.dropsAlarm());
        else if (choice >= 2) {
            g.approachAnt(choice == 4, choice == 3);
        } else {
            const auto side = choice == 0 ? Side::Black : Side::Red;
            const auto queen = g.simulation().queen(side);
            g.showPlane(true, side);
            g.centerAt(queen.x, queen.y);
        }
        return;
    }
    if (id == MiniMap) {
        const auto c = stack.chrome(MiniMap)->client;
        if (const auto p =
                projection(g, {{c.left + 2, c.top + 1, c.left + 130, c.top + 65}}).cellAt({x, y}))
            g.centerAt(p->x, p->y);
        return;
    }
    if (id == Info) {
        infoPanel.click(object(Info, 2), rect(stack.chrome(Info)->client), x, y);
        return;
    }
    if (!layouts.contains(id))
        return;
    if (id == Yard) {
        switch (yardPanel.click(g, yardLayout(), x, y)) {
        case YardPanel::Intent::None: break;
        case YardPanel::Intent::ShowEdit: stack.show(Edit); break;
        case YardPanel::Intent::ReturnToMap:
            stack.hide(Yard);
            stack.show(Map);
            break;
        case YardPanel::Intent::ShowSurfaceMap:
            g.showPlane(false, Side::Black);
            stack.show(Map);
            break;
        case YardPanel::Intent::Help: showContextHelp(Yard, 6, 7011); break;
        }
        return;
    }
    const auto &objs = layouts.at(id);
    if (id == Edit && g.mode() == GameMode::Tutorial && editRibbon().contains(x, y) &&
        g.tutorialAction(TutorialAction::Acknowledge))
        return;
    if (id == Edit && viewport(g).contains(x, y)) {
        const auto v = viewport(g);
        if (g.mode() == GameMode::Experimental) {
            const auto origin = g.viewOrigin();
            beginBrush(g, {origin[0] + (x - v.left()) / 16, origin[1] + (y - v.top()) / 16}, alt,
                       false);
        } else
            g.command(x - v.left(), y - v.top(), alt);
        return;
    }
    int hit = -1;
    for (int i = static_cast<int>(objs.size()) - 1; i >= 2; --i) {
        if (objs[i].selectable() && object(id, i).contains(x, y)) {
            hit = i;
            break;
        }
    }
    if (id == Edit) {
        if (hit == 5)
            stack.show(MiniMap);
        else if (hit == 6) {
            showContextHelp(Edit, 2, 15001);
        } else if (hit == 7)
            stack.show(g.mode() == GameMode::Experimental ? Experiment : Tools);
        else if (hit >= 8 && hit <= 10)
            g.showPlane(hit != 8, hit == 10 ? Side::Red : Side::Black);
        else if (hit == 11) {
            auto a = g.yellow();
            g.showPlane(a.underground, a.colony);
            g.centerAt(a.x, a.y);
        } else if (hit == 12)
            g.showSpider();
        else if (hit == 13 || hit == 14) {
            auto side = hit == 13 ? Side::Black : Side::Red;
            auto q = g.simulation().queen(side);
            g.showPlane(true, side);
            g.centerAt(q.x, q.y);
        } else if (hit == 15)
            paused = !paused;
        else if (hit == 16)
            stack.show(Scent);
        else if (hit == 17) {
            const auto r = object(Edit, 17);
            g.setHungerSetpoint(
                static_cast<unsigned>(100 * (r.bottom() - y) / (r.bottom() - r.top())));
        } else if (hit >= 18 && hit <= 19)
            stack.show(Score);
    } else if (id == Map) {
        const auto r = object(Map, 2);
        if (r.contains(x, y)) {
            const auto at = projection(g, r).cellAt({x, y});
            if (!at)
                return;
            if (g.mode() == GameMode::Experimental) {
                beginBrush(g, *at, alt, true);
            } else {
                g.centerAt(at->x, at->y);
                stack.show(Edit);
            }
        } else if (hit == 5)
            stack.show(Yard);
        else if (hit >= 6 && hit <= 8) {
            g.showPlane(hit != 6, hit == 8 ? Side::Red : Side::Black);
            scent = 0;
        } else if (hit >= 9 && hit <= 13) {
            g.showPlane(false, Side::Black);
            scent = hit <= 10 ? hit - 8 : hit >= 12 ? hit - 9 : 0;
        } else if (hit == 15)
            stack.show(Behavior);
        else if (hit == 16) {
            const auto a = g.yellow();
            g.showPlane(a.underground, a.colony);
            stack.show(Edit);
        } else if (hit == 17)
            stack.show(Caste);
        else if (hit == 14) {
            mapCreatures = !mapCreatures;
        } else if (hit == 18) {
            stack.show(Edit);
        } else if (hit == 19)
            stack.show(History);
        else if (hit >= 24)
            stack.show(Population);
        else if (hit == 20)
            stack.show(Score);
        else if (hit == 21)
            stack.show(Info);
        else if (hit == 22) {
            showContextHelp(Map, 3, 14001);
        } else if (hit == 23)
            stack.show(g.mode() == GameMode::Experimental ? Experiment : Tools);
    } else if (id == Behavior || id == Caste) {
        const auto r = object(id, 13);
        if (r.contains(x, y)) {
            triangleDrag = id;
            drag(g, x, y);
        } else if (hit == 3) {
            showContextHelp(id, 14, id == Caste ? 4621 : 4601);
        } else if (hit >= 4 && hit <= 8) {
            auto &slot = preset[id == Caste];
            if (slot >= 0 && slot < 3 && hit >= 6)
                presets[id == Caste][slot] = g.simulation().allocation(id == Caste);
            if (hit == 4) {
                slot = -1;
                g.setAllocation(id == Caste,
                                id == Caste ? AllocationWeights{60, 40, 0}
                                            : AllocationWeights{60, 20, 20},
                                true);
            } else if (hit == 5) {
                slot = 3;
                g.setAllocation(id == Caste, g.simulation().allocation(id == Caste));
            } else {
                slot = std::clamp(hit - 6, 0, 2);
                g.setAllocation(id == Caste, presets[id == Caste][slot]);
            }
        }
    } else if (id == History) {
        if (hit == 13) {
            showContextHelp(History, 15, 16001);
        } else if (hit >= 3 && hit <= 12) {
            const int graph = hit - 3;
            if (std::erase(graphs, graph) == 0) {
                if (graphs.size() >= 4)
                    graphs.erase(graphs.begin());
                graphs.push_back(graph);
            }
        }
    } else if (id == Score &&
               statusPanel.click(ColonyStatusPanel::View::Status, statusLayout(Score), x, y, alt) ==
                   ColonyStatusPanel::Intent::Close) {
        stack.hide(Score);
    }
}

GameDesktop::GameDesktop(const Resources &r, unsigned v) : state_(std::make_unique<State>(r, v)) {}
GameDesktop::~GameDesktop() = default;
void GameDesktop::setBuildLabel(std::string label) {
    state_->buildLabel = std::move(label);
}
void GameDesktop::setDoubleClickInterval(std::chrono::milliseconds interval) {
    state_->doubleClickInterval = std::clamp(interval, std::chrono::milliseconds{}, maxEggPressInterval);
}
void GameDesktop::setAboutCredits(std::vector<std::string> credits) {
    state_->aboutCredits = std::move(credits);
    state_->aboutElapsed = {};
}
bool GameDesktop::advanceAbout(std::chrono::milliseconds elapsed) {
    return state_->advanceAbout(elapsed);
}
void GameDesktop::begin(QuickGame &g, bool preserveHeldMove) {
    state_->localPrimary.reset();
    state_->eggDropPressDeadline.reset();
    if (!preserveHeldMove)
        g.releaseEggDropMove(false);
    state_->brushCell.reset();
    state_->registerWindows(g.mode() == GameMode::Full);
    if (g.mode() == GameMode::Full) {
        for (const auto panel : {Caste, Behavior, Map})
            state_->stack.show(panel);
    }
    state_->stack.toggleMaximize(Edit);
    state_->bar.close();
    state_->inGame = true;
    state_->updateMenuAvailability();
    state_->contextHelp = {};
    state_->paused = false;
    state_->simulationRemainder = 0;
    state_->yardPanel.reset();
    state_->editScent = -1;
    state_->resetEncounterCues(g);
    state_->resultPhase = State::ResultPhase::None;
    state_->founderMenu.cancel();
    state_->cues.clear();
    state_->cueClock = {};
    state_->preset = {-1, -1};
    state_->triangleDrag.reset();
    state_->volumeDrag = false;
    auto v = state_->viewport();
    g.setViewport((v.right() - v.left()) / 16, (v.bottom() - v.top()) / 16);
    g.setTracking(state_->autoTrack);
    if (g.outcome() != CampaignOutcome::InProgress)
        state_->showResult(g.mode());
}
void GameDesktop::observe(QuickGame &g) {
    state_->observe(g);
}
void GameDesktop::resize(int logicalWidth, int logicalHeight) {
    auto &s = *state_;
    if (logicalWidth < 320 || logicalHeight < 240 ||
        !IndexedCompositeFrame::validExtent(logicalWidth, logicalHeight) ||
        (width() == logicalWidth && height() == logicalHeight))
        return;
    Canvas canvas{desktopBackground, logicalWidth, logicalHeight};
    std::vector<std::uint32_t> world(IndexedCompositeFrame::pixelsFor(logicalWidth, logicalHeight));
    s.bar.resize(logicalWidth, logicalHeight);
    s.canvas = std::move(canvas);
    s.worldFrame = std::move(world);
    s.stack.resizeDesktop({0, MenuBar::barHeight, logicalWidth, logicalHeight});
    s.localPrimary.reset();
    cancelPointer();
}
int GameDesktop::width() const noexcept { return state_->canvas.width(); }
int GameDesktop::height() const noexcept { return state_->canvas.height(); }
void GameDesktop::beginOpening() {
    resize(Opening::width, Opening::height);
    state_->enterOpening();
    state_->cues.clear();
    state_->cueClock = {};
}
std::vector<TimedDesktopCue> GameDesktop::takeCues() {
    state_->cueClock = {};
    return std::exchange(state_->cues, {});
}
IndexedCompositeFrame GameDesktop::layers(const QuickGame &g) {
    return state_->layers(g);
}
IndexedFrameSnapshot GameDesktop::snapshot(const QuickGame &g) {
    return IndexedFrameSnapshot(layers(g));
}
void GameDesktop::showEventPicture(EventPictureSpec picture) {
    state_->showEventPicture(std::move(picture));
}
bool GameDesktop::eventPictureActive() const noexcept {
    return state_->eventPictures.active();
}
bool GameDesktop::advancePresentation(std::chrono::milliseconds elapsed) {
    auto &s = *state_;
    const auto cueStart = s.cueClock;
    s.cueClock += std::max(elapsed, std::chrono::milliseconds{});
    if (s.founderMenu.advance(elapsed))
        return true;
    if (!s.actionFrames.empty()) {
        s.actionElapsed += static_cast<int>(std::clamp<std::int64_t>(elapsed.count(), 0, 10000));
        if (static_cast<std::size_t>(s.actionElapsed / s.actionInterval) >= s.actionFrames.size())
            s.actionFrames.clear();
        return true;
    }
    if (s.eventPictures.active()) {
        if (s.death) {
            const auto room = std::numeric_limits<std::uint32_t>::max() - s.deathCardElapsed;
            s.deathCardElapsed += static_cast<std::uint32_t>(
                std::clamp<std::int64_t>(elapsed.count(), 0, room));
        }
        s.eventPictures.advance(elapsed);
        s.finishFinale();
        return true;
    }
    if (s.rebirthMs < 0) {
        if (s.resultPhase != State::ResultPhase::Score)
            return s.advanceAbout(elapsed);
        if (s.resultPanel == Result) {
            s.resultRemaining -= std::clamp(elapsed, std::chrono::milliseconds{},
                                            s.resultRemaining);
            if (s.resultRemaining == std::chrono::milliseconds{})
                s.acknowledgeResult();
        }
        return true;
    }
    const int prior = s.rebirthMs;
    const bool hatching = s.firstWorker && prior < eggEndMs;
    s.rebirthMs += static_cast<int>(std::clamp<std::int64_t>(elapsed.count(), 0, 10000));
    if (hatching && s.rebirthMs >= eggEndMs)
        s.cues.push_back({DesktopCue::FirstWorkerHatch, cueStart +
                          std::chrono::milliseconds{eggEndMs - prior}});
    if (s.rebirthMs >= eggEndMs + (s.events ? rebirthNoticeMs : 0))
        s.rebirthMs = -1;
    return true;
}
bool GameDesktop::advancePresentation(QuickGame &game, std::chrono::milliseconds elapsed,
                                      std::chrono::steady_clock::time_point now) {
    if (state_->eggDropPressDeadline && now >= *state_->eggDropPressDeadline)
        state_->releaseEggDropMove(game);
    state_->observe(game);
    const bool active = advancePresentation(elapsed);
    state_->finishDeath(game);
    return active;
}
void GameDesktop::renderOpening(std::span<std::uint32_t> out) {
    if (out.size() != pixelCount)
        throw std::invalid_argument("Invalid opening desktop frame size");
    auto &s = *state_;
    resize(Opening::width, Opening::height);
    s.canvas.fill(screen, viewPixels);
    for (const auto &window : s.stack.windows()) {
        if (!window.visible || (window.id != Volume && window.id != About && window.id != DisplayScale))
            continue;
        s.drawChrome(window, window.title);
        const auto client = rect(s.stack.chrome(window.id)->client);
        if (window.id == Volume)
            s.drawVolume(client);
        else if (window.id == DisplayScale)
            s.drawScale(client);
        else
            s.drawAbout(client);
    }
    s.drawMenuBar();
    const auto &indices = s.canvas.data();
    for (std::size_t i = 0; i < indices.size(); ++i) {
        if (indices[i] != viewPixels)
            out[i] = s.palette[indices[i]];
    }
}

bool GameDesktop::openingPointer(DesktopPointerPhase phase, int x, int y) {
    auto &s = *state_;
    s.enterOpening();
    if (s.volumeDrag && phase != DesktopPointerPhase::Down) {
        s.dragVolume(x);
        if (phase == DesktopPointerPhase::Up) {
            s.volumeDrag = false;
            s.stack.cancelPointer();
        }
        return true;
    }
    if (s.menuPointer(nullptr, phase, x, y))
        return true;
    const auto front = s.stack.front();
    if (!front || !s.stack.window(*front)->modal)
        return false;
    if (phase == DesktopPointerPhase::Down) {
        const auto hit = s.stack.pointerDown(x, y);
        if (hit.id == Volume && hit.part == WindowPart::Client)
            s.startVolumeDrag(x, y);
        else if (hit.id == DisplayScale && hit.part == WindowPart::Client)
            s.chooseScale(x, y);
    } else if (phase == DesktopPointerPhase::Move) {
        s.stack.pointerMove(x, y);
    } else {
        s.stack.pointerUp(x, y);
    }
    return true;
}

bool GameDesktop::openingKey(int key) {
    state_->enterOpening();
    return state_->menuKey(nullptr, key) || state_->modalKey(key);
}

void GameDesktop::down(QuickGame &g, int x, int y, bool alt) {
    down(g, x, y, alt ? DesktopClick::Secondary : DesktopClick::Primary);
}
void GameDesktop::down(QuickGame &g, int x, int y, DesktopClick click, bool modifier,
                       std::chrono::steady_clock::time_point now) {
    auto &s = *state_;
    auto previousPrimary = std::exchange(s.localPrimary, std::nullopt);
    s.releaseEggDropMove(g, click == DesktopClick::DoublePrimary && previousPrimary.has_value());
    s.founderMenu.cancel();
    if (!s.death)
        s.observeResult(g);
    if (s.dismissPresentation(g))
        return;
    if (s.resultPhase == State::ResultPhase::Score) {
        if (s.statusPanel.click(s.resultView(), s.statusLayout(s.resultPanel), x, y,
                                click == DesktopClick::Secondary) == ColonyStatusPanel::Intent::Continue)
            s.acknowledgeResult();
        return;
    }
    if (s.contextHelp.pointerDown())
        return;
    if (s.menuPointer(&g, DesktopPointerPhase::Down, x, y))
        return;
    const auto hit = s.stack.pointerDown(x, y);
    if (hit.part != WindowPart::Client)
        return;
    const bool experimental = g.mode() == GameMode::Experimental;
    const bool alt = alternateWorldAction(click, experimental) || (experimental && modifier);
    if (hit.id == Edit && !experimental) {
        const auto view = s.viewport(g);
        if (view.contains(x, y)) {
            // Movement may have changed the viewport between the two button presses.
            if (click == DesktopClick::DoublePrimary && previousPrimary) {
                const auto &target = *previousPrimary;
                if (target.enteringNest && g.yellow().underground)
                    return;
                g.commandAtWorld(target.point, alt, target.below, target.side);
                return;
            }
            if (click == DesktopClick::Primary) {
                const auto [left, top] = g.viewOrigin();
                s.localPrimary =
                    State::LocalTarget{{left + (x - view.left()) / 16, top + (y - view.top()) / 16},
                                       g.underground(),
                                       g.viewedColony()};
                const auto &p = s.localPrimary->point;
                s.localPrimary->enteringNest = !g.underground() && !g.yellow().underground &&
                                               g.isSurfaceEntrance(p);
                if (g.foundingQueen() && g.lifeAt(p.x, p.y) == 0xff) {
                    s.founderMenu.press(x, y, s.canvas.bounds());
                    return;
                }
                // Pause the final step in case the second press changes the move to an egg drop.
                const auto &target = *s.localPrimary;
                if (g.commandAtWorld(target.point, alt, target.below, target.side) && g.holdEggDropMove())
                    s.eggDropPressDeadline = now + s.doubleClickInterval;
                return;
            }
        }
    }
    s.click(g, hit.id, x, y, alt);
}
void GameDesktop::move(QuickGame &g, int x, int y, std::optional<bool> erase) {
    if (state_->founderMenu.tracking()) {
        state_->founderMenu.move(x, y);
        return;
    }
    if (state_->brushCell && erase)
        state_->brushErase = *erase;
    if (state_->brushCell) {
        state_->brushMove(g, x, y);
        return;
    }
    if (state_->death || state_->eventPictures.active() || state_->contextHelp.blocksPointerMotion())
        return;
    if (state_->volumeDrag) {
        state_->dragVolume(x);
        return;
    }
    if (state_->menuPointer(&g, DesktopPointerPhase::Move, x, y))
        return;
    state_->stack.pointerMove(x, y);
    state_->drag(g, x, y);
}
void GameDesktop::up(QuickGame &g, int x, int y) {
    if (state_->founderMenu.tracking()) {
        const int command = state_->founderMenu.release(x, y);
        state_->stack.cancelPointer();
        if (command == 0 || command == 1)
            static_cast<void>(g.submit(command == 0 ? FounderOrder::DigHole : FounderOrder::StartBrood));
        else if (command == 2)
            state_->showEventPicture(
                {4503, {{std::chrono::milliseconds{1650}}}, {}, EventPictureFinish::Hold});
        return;
    }
    if (state_->brushCell) {
        state_->brushMove(g, x, y);
        state_->brushCell.reset();
        state_->stack.cancelPointer();
        return;
    }
    auto &s = *state_;
    if (s.death || s.eventPictures.active() || s.contextHelp.pointerUp())
        return;
    if (s.volumeDrag) {
        s.dragVolume(x);
        s.volumeDrag = false;
        s.stack.cancelPointer();
        return;
    }
    if (!s.menuPointer(&g, DesktopPointerPhase::Up, x, y))
        s.stack.pointerUp(x, y);
    s.volumeDrag = false;
    s.triangleDrag.reset();
}
bool GameDesktop::scrollInfo(int x, int y, int deltaPixels) {
    auto &s = *state_;
    if (!s.actionFrames.empty() || s.rebirthMs >= 0 || s.eventPictures.active() ||
        s.contextHelp.blocksPointerMotion() || s.bar.openGroup() ||
        s.stack.hitTest(x, y) != WindowHit{Info, WindowPart::Client}) {
        return false;
    }
    return s.infoPanel.scroll(deltaPixels);
}
void GameDesktop::cancelPointer() {
    state_->founderMenu.cancel();
    state_->brushCell.reset();
    state_->stack.cancelPointer();
    state_->contextHelp.cancelPointer();
    if (state_->bar.tracksPointer())
        state_->bar.close();
    state_->triangleDrag.reset();
    state_->volumeDrag = false;
}
bool GameDesktop::openMenu(wchar_t mnemonic) {
    if (state_->death || state_->eventPictures.active() || state_->resultPhase == State::ResultPhase::Score)
        return true;
    const auto lower = [](wchar_t letter) {
        return letter >= L'A' && letter <= L'Z' ? static_cast<wchar_t>(letter - L'A' + L'a')
                                                : letter;
    };
    const auto &groups = state_->bar.groups();
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const auto &label = groups[i].label;
        if (!label.empty() && lower(static_cast<unsigned char>(label.front())) == lower(mnemonic))
            return state_->bar.openIndex(i);
    }
    return false;
}
bool GameDesktop::key(QuickGame &g, int key) {
    auto &s = *state_;
    if (!s.death)
        s.observeResult(g);
    if (s.founderMenu.tracking()) {
        s.founderMenu.cancel();
        return true;
    }
    s.localPrimary.reset();
    s.releaseEggDropMove(g);
    if (s.dismissPresentation(g))
        return true;
    if (s.resultPhase == State::ResultPhase::Score) {
        if (s.statusPanel.key(s.resultView(), key) == ColonyStatusPanel::Intent::Continue)
            s.acknowledgeResult();
        return true;
    }
    if (s.contextHelp.dismiss())
        return true;
    if (key == 13 && g.mode() == GameMode::Tutorial &&
        g.tutorialAction(TutorialAction::Acknowledge))
        return true;
    if (s.menuKey(&g, key) || s.modalKey(key))
        return true;
    if (s.stack.front() == Info && s.infoPanel.key(key))
        return true;
    if (g.foundingQueen() && (key == '1' || key == '2')) {
        static_cast<void>(g.submit(key == '1' ? FounderOrder::DigHole : FounderOrder::StartBrood));
        return true;
    }
    if (key == 'F' || key == 'G' || key == 'A') {
        g.approachAnt(key == 'A', key == 'G');
        return true;
    }
    if (key == 'M') {
        if (s.stack.front() == MiniMap)
            s.stack.hide(MiniMap);
        else
            s.stack.show(MiniMap);
        return true;
    }
    if (key == 32) {
        s.paused = !s.paused;
        return true;
    }
    if (key == 8) {
        const auto a = g.yellow();
        g.showPlane(a.underground, a.colony);
        g.centerAt(a.x, a.y);
        s.stack.show(Edit);
        return true;
    }
    return false;
}
std::optional<DesktopEvent> GameDesktop::takeEvent() {
    return std::exchange(state_->event, std::nullopt);
}
void GameDesktop::setDisplayScalePercent(int percent) {
    const auto &choices = DisplayScaleSettings::choices;
    state_->scalePercent = std::ranges::find(choices, percent) == choices.end() ? 0 : percent;
}
int GameDesktop::displayScalePercent() const { return state_->scalePercent; }
void GameDesktop::setSystemDisplayScale(int percent) {
    state_->systemScalePercent = std::max(1, percent);
}
int GameDesktop::speedFactor() const {
    constexpr int mult[]{1, 2, 4, 12};
    return state_->paused ? 0 : mult[state_->speed];
}
std::chrono::milliseconds GameDesktop::simulationElapsed(std::chrono::milliseconds elapsed) {
    using namespace std::chrono_literals;
    // 21 and 7 Mac ticks round up to seven and three 18.2 Hz DOS ticks.
    // The two uncapped DOS speeds use native finite rates.
    const int speed = speedFactor();
    const int rate = speed == 1 ? 325 : speed == 2 ? 759 : speed * 500;
    const auto scaled = std::clamp(elapsed, 0ms, 250ms).count() * rate + state_->simulationRemainder;
    state_->simulationRemainder = static_cast<std::uint16_t>(scaled % 1000);
    return std::chrono::milliseconds{scaled / 1000};
}
std::array<int, 4> GameDesktop::viewBounds() const {
    return state_->viewport().edges;
}
bool GameDesktop::soundEnabled() const {
    return state_->effects;
}
bool GameDesktop::musicEnabled() const {
    return state_->music;
}
int GameDesktop::visibleYardMode() const {
    return yardInFront() ? state_->yardPanel.mode() : -1;
}
bool GameDesktop::yardInFront() const {
    return state_->stack.front() == Yard;
}
std::vector<std::uint8_t> GameDesktop::nativeOptions(std::chrono::steady_clock::time_point now) const {
    const auto &s = *state_;
    Byte flags{}, x{}, y{};
    unsigned remaining{};
    if (s.eggDropPressDeadline) {
        flags = eggPressPending;
        const auto duration = std::chrono::ceil<std::chrono::milliseconds>(*s.eggDropPressDeadline - now);
        remaining = static_cast<unsigned>(std::clamp(duration, std::chrono::milliseconds{},
                                                      maxEggPressInterval).count());
        if (const auto &target = s.localPrimary) {
            flags |= eggPressHasTarget;
            if (target->below) flags |= eggPressUnderground;
            if (target->side == Side::Red) flags |= eggPressRed;
            if (target->enteringNest) flags |= eggPressEntering;
            x = static_cast<Byte>(target->point.x);
            y = static_cast<Byte>(target->point.y);
        }
    }
    std::vector<Byte> base{3, static_cast<std::uint8_t>(s.speed), s.paused,
            static_cast<std::uint8_t>(s.yardPanel.mode()), s.stack.front() == Yard,
            s.autoTrack, s.music, s.effects, s.events, s.messages, s.balloons,
            static_cast<std::uint8_t>(s.simulationRemainder),
            static_cast<std::uint8_t>(s.simulationRemainder >> 8),
            static_cast<std::uint8_t>(remaining), static_cast<std::uint8_t>(remaining >> 8), flags, x, y};
    if (!s.death && (s.rebirthMs < 0 || s.firstWorker))
        return base;

    base[0] = 4;
    SnapshotWriter writer;
    writer.bytes(base);
    if (s.death) {
        writer.enumeration(SavedPresentation::Death);
        writer.u8(static_cast<Byte>(s.death->at.x));
        writer.u8(static_cast<Byte>(s.death->at.y));
        writer.enumeration(s.death->at.plane);
        writer.enumeration(s.death->cause);
        writer.u8(static_cast<Byte>(s.death->bodyType));
        writer.u16(s.actionFrames.empty() ? deathAnimationFinished
                                         : static_cast<std::uint16_t>(s.actionElapsed));
        writer.u32(s.deathCardElapsed);
        writer.boolean(s.skippedDeathClip);
        writer.u8(s.pendingRebirthFromBrood ? (*s.pendingRebirthFromBrood ? 2 : 1) : 0);
    } else {
        writer.enumeration(SavedPresentation::Rebirth);
        writer.u16(static_cast<std::uint16_t>(s.rebirthMs));
    }
    return std::move(writer).take();
}

void GameDesktop::validateNativeOptions(std::span<const std::uint8_t> bytes) {
    if (bytes.empty()) return;
    const bool original = bytes.size() == 11 && bytes[0] == 1;
    const bool pacing = bytes.size() == 13 && bytes[0] == 2;
    const bool eggClick = bytes.size() == desktopOptionsBaseSize && bytes[0] == 3;
    const bool presentation = bytes.size() > desktopOptionsBaseSize && bytes[0] == 4;
    if ((!original && !pacing && !eggClick && !presentation) ||
        bytes[1] > 3 || bytes[2] > 1 || bytes[3] > 3 ||
        std::ranges::any_of(bytes.subspan(4, 7), [](auto b) { return b > 1; }))
        throw std::runtime_error("Unsupported or invalid native desktop settings");
    if (!original && littleWord(bytes, 11) >= 1000)
        throw std::runtime_error("Invalid native desktop pacing remainder");
    if (!eggClick && !presentation) return;

    const auto flags = bytes[15];
    const bool pending = (flags & eggPressPending) != 0;
    const bool hasTarget = (flags & eggPressHasTarget) != 0;
    const bool below = (flags & eggPressUnderground) != 0;
    constexpr Byte knownFlags = eggPressPending | eggPressHasTarget | eggPressUnderground |
                                eggPressRed | eggPressEntering;
    if ((flags & ~knownFlags) || (!pending && (flags || littleWord(bytes, 13))) ||
        (!hasTarget && ((flags & ~eggPressPending) || bytes[16] || bytes[17])) ||
        (hasTarget && ((below && (flags & eggPressEntering)) ||
                       bytes[16] >= (below ? Nest::width : SurfaceWorld::width) ||
                       bytes[17] >= (below ? Nest::height : SurfaceWorld::height))))
        throw std::runtime_error("Invalid native desktop egg-drop click state");
    if (presentation)
        static_cast<void>(readPresentationCheckpoint(bytes));
}

void GameDesktop::applyNativeOptions(QuickGame &game, std::span<const std::uint8_t> bytes,
                                     std::chrono::steady_clock::time_point now) {
    validateNativeOptions(bytes);
    auto &s = *state_;
    s.localPrimary.reset();
    s.eggDropPressDeadline.reset();
    const Byte flags = bytes.size() >= desktopOptionsBaseSize ? bytes[15] : 0;
    if (flags & eggPressPending) {
        s.eggDropPressDeadline = now + std::chrono::milliseconds{littleWord(bytes, 13)};
        if (flags & eggPressHasTarget) {
            s.localPrimary = State::LocalTarget{{bytes[16], bytes[17]}, (flags & eggPressUnderground) != 0,
                                                (flags & eggPressRed) ? Side::Red : Side::Black,
                                                (flags & eggPressEntering) != 0};
        }
    } else {
        game.releaseEggDropMove(false);
    }
    if (bytes.empty()) return;
    const auto remainder = bytes[0] >= 2 ? littleWord(bytes, 11) : 0u;
    s.speed = bytes[1];
    s.paused = bytes[2] != 0;
    s.simulationRemainder = static_cast<std::uint16_t>(remainder);
    s.yardPanel.setMode(bytes[3]);
    if (bytes[4]) s.stack.show(Yard);
    s.autoTrack = bytes[5] != 0;
    s.music = bytes[6] != 0;
    s.effects = bytes[7] != 0;
    s.events = bytes[8] != 0;
    s.messages = bytes[9] != 0;
    s.balloons = bytes[10] != 0;
    game.setTracking(s.autoTrack);
    if (bytes[0] != 4)
        return;

    const auto checkpoint = readPresentationCheckpoint(bytes);
    if (checkpoint.death) {
        if (s.resultPhase == State::ResultPhase::Score) {
            s.stack.setModal(s.resultPanel, false);
            s.stack.hide(s.resultPanel);
            s.resultPhase = State::ResultPhase::None;
        }
        s.startDeath(game, *checkpoint.death);
        s.pendingRebirthFromBrood = checkpoint.pendingBrood;
        if (checkpoint.actionElapsed == deathAnimationFinished)
            s.actionFrames.clear();
        else
            s.actionElapsed = checkpoint.actionElapsed;
        if (checkpoint.skippedClip)
            s.eventPictures.dismiss();
        s.eventPictures.advance(std::chrono::milliseconds{checkpoint.cardElapsed});
        s.skippedDeathClip = checkpoint.skippedClip;
        s.deathCardElapsed = checkpoint.cardElapsed;
        s.finishDeath(game);
    } else {
        s.startRebirth(game, game.yellow(), true, false);
        s.rebirthMs = checkpoint.rebirthElapsed;
    }
}

void GameDesktop::writeDosOptions(DosSimSave &save) const {
    const auto &s = *state_;
    save.set("GamePaused", s.paused);
    save.set("GameSpeed", s.speed);
    save.set("YardMode", s.yardPanel.mode());
    if (s.stack.front() == Yard) {
        save.set("MapMode", 0);
        save.set("MapPlane", 0);
    }
    const std::array flags{s.autoTrack, s.music, s.effects, s.events, s.messages, s.balloons};
    for (std::size_t i = 0; i < flags.size(); ++i)
        save.set("OptionStates", flags[i], i);
}
void GameDesktop::readDosOptions(QuickGame &game, const DosSimSave &save) {
    auto &s = *state_;
    s.paused = save.get("GamePaused") != 0;
    s.speed = std::clamp(save.get("GameSpeed"), 0, 3);
    s.yardPanel.setMode(save.get("YardMode"));
    std::array flags{&s.autoTrack, &s.music, &s.effects, &s.events, &s.messages, &s.balloons};
    for (std::size_t i = 0; i < flags.size(); ++i)
        *flags[i] = save.get("OptionStates", i) != 0;
    game.setTracking(s.autoTrack);
    if (save.get("MapMode") == 0)
        s.stack.show(Yard);
}
} // namespace antcolonysim
