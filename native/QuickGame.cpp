#include "QuickGame.h"
#include "../foundation/DosSimPoint.h"
#include "../foundation/EditionProfile.h"
#include "../foundation/RoomScenes.h"
#include "LocalWorldRenderer.h"
#include "../foundation/Resources.h"
#include <algorithm>
#include <cstdlib>
#include <stdexcept>

namespace antcolonysim {
namespace {
std::vector<std::uint8_t> loadSineTable(const Resources &resources) {
    auto table = resources.record(ResourceKind::TileSet, 1000);
    if (!table)
        throw std::runtime_error("The fractional sine table is missing from SHARED.");
    return std::move(*table);
}
} // namespace
struct QuickGame::Patch {
    Patch(std::uint16_t seed, Nest::Start start, const std::vector<std::uint8_t> &sine,
          GameMode mode, const std::optional<RaidPolicy> &raidPolicy, bool redOpening = false)
        : world(seed, start.houseLayout), nest(world, start),
          colony(world, nest, sine, mode, mode != GameMode::Tutorial && mode != GameMode::Full,
                 raidPolicy, redOpening) {}
    SurfaceWorld world;
    Nest nest;
    ColonySimulation colony;
};

QuickGame::QuickGame(const Resources &resources, std::uint16_t seed, GameMode mode)
    : QuickGame(resources, YardCampaign(seed), mode) {}

QuickGame::QuickGame(const Resources &resources, YardCampaign yard, GameMode mode)
    : QuickGame(resources, std::move(yard), mode,
                readEditionProfile(resources.dataDirectory() / editionProfileFilename), true) {}

QuickGame::QuickGame(const Resources &resources, YardCampaign yard, GameMode mode, EditionProfile profile,
                     bool redOpening)
    : mode_(mode), scoreRules_(std::move(profile.score)), raidPolicy_(std::move(profile.raidPolicy)),
      yard_(std::move(yard)),
      yardLife_(yard_.currentSeed(), std::move(profile.yardActors),
                profile.yard ? std::optional{profile.yard->swarm} : std::nullopt),
      sine_(loadSineTable(resources)),
      patch_(std::make_unique<Patch>(
          yard_.currentSeed(),
          Nest::Start{mode == GameMode::Full ? 0 : 1, 1, mode != GameMode::Experimental}, sine_,
          mode, raidPolicy_, redOpening)),
      worldRenderer_(std::make_unique<LocalWorldRenderer>(resources, mode == GameMode::Full)) {
    if (mode_ == GameMode::Experimental) {
        view_.select(false, Nest::Colony::Black);
    } else {
        view_.select(yellow().underground, Nest::Colony::Black);
        centerOnAnt();
    }
}

QuickGame::~QuickGame() = default;

bool QuickGame::houseTerrain() const {
    return patch_->world.house();
}
const ColonySimulation &QuickGame::simulation() const {
    return patch_->colony;
}
ColonyStatusScore QuickGame::statusScore() const {
    using Side = Nest::Colony;
    const auto &colony = simulation();
    const auto &black = colony.census(Side::Black);
    const auto &reds = colony.census(Side::Red);
    const int scale = scoreRules_ ? scoreRules_->percentScale : 100;
    const auto percent = [scale](std::uint64_t value, std::uint64_t total, int empty) {
        const int points = total ? static_cast<int>(static_cast<unsigned>(scale) * value / total) : empty;
        return points * static_cast<int>(Nourishment::unitsPerPoint);
    };

    ColonyStatusScore result;
    auto &scores = result.percentages;
    const auto &history = colony.history();
    const auto total = colony.historySamples();
    const auto capacity = static_cast<unsigned>(history.size());
    const auto historyLimit = scoreRules_ ? scoreRules_->historySamples : capacity;
    const auto count = std::min({total, capacity, historyLimit});
    std::uint64_t healthSum = 0, blackFood = 0, redFood = 0;
    for (unsigned t = total - count; t < total; ++t) {
        const auto &sample = history[t % history.size()];
        healthSum += sample[ColonySimulation::blackQueenReserveHistoryColumn];
        blackFood += sample[2];
        redFood += sample[3];
    }
    scores[0] = count ? static_cast<int>(healthSum / count) : 0;
    scores[1] = percent(blackFood, blackFood + redFood, 0);
    scores[2] = percent(black.laid - std::min(black.laid, black.broodLost), black.laid, scale);
    // DOS CalcScore uses BlackLost / (BlackLost + RedLost) under the Fights Won label.
    scores[3] = percent(reds.fightsWon,
                        static_cast<std::uint64_t>(black.fightsWon) + reds.fightsWon, scale);
    const bool full = mode() == GameMode::Full;
    if (full) {
        const auto &campaign = yard();
        const auto h = campaign.history();
        scores[4] = percent(h.blackStarted, h.blackStarted + h.redStarted, scale);
        scores[5] = percent(h.blackStarted, h.blackStarted + h.blackLost, scale);
        unsigned inside = 0, outside = 0, insideSites = 0, outsideSites = 0;
        for (int y = 0; y < YardCampaign::height; ++y) {
            for (int x = 0; x < YardCampaign::width; ++x) {
                const auto &site = campaign.patch(x, y);
                const bool interior = scoreRules_ ?
                    x < scoreRules_->insideColumns ||
                        (x == scoreRules_->insideColumns && y < scoreRules_->partialColumnRows) : site.house;
                ++(interior ? insideSites : outsideSites);
                if (site.black > 0)
                    ++(interior ? inside : outside);
            }
        }
        scores[6] = percent(outside, scoreRules_ ? scoreRules_->outsideSites : outsideSites, 0);
        scores[7] = percent(inside, scoreRules_ ? scoreRules_->insideSites : insideSites, 0);
    }

    if (scoreRules_)
        result.total = evaluateScore(*scoreRules_, scores, yellowHealth(), turns(), full,
                                     outcome() == CampaignOutcome::Lost);
    return result;
}

unsigned QuickGame::yellowHealth() const {
    return patch_->colony.yellowHealth();
}
Nest::Ant QuickGame::yellow() const {
    return patch_->nest.yellow();
}
Nest::Caste QuickGame::controlledCaste() const noexcept {
    return patch_->nest.controlledCaste();
}
int QuickGame::controlledType() const noexcept {
    return patch_->nest.controlledType();
}
namespace {
constexpr std::array<GameMode, 4> dosModes{GameMode::Tutorial, GameMode::Quick, GameMode::Full,
                                           GameMode::Experimental};
constexpr std::array<int, 9> dosLessons{1, 7, 10, 11, 16, 18, 19, 41, 56};
constexpr std::array<int, 13> dosTools{1, 2, 3, 3, 4, 5, 5, 5, 5, 5, 6, 1, 4};

TutorialLesson projectDosLesson(int lesson) {
    const auto checkpoint = std::ranges::lower_bound(dosLessons, lesson);
    return checkpoint == dosLessons.end() ? TutorialLesson::Complete
                                         : static_cast<TutorialLesson>(checkpoint - dosLessons.begin());
}

ExperimentalTool projectDosTool(int code) {
    const auto tool = std::ranges::find(dosTools, code);
    return tool == dosTools.end() ? ExperimentalTool::Food
                                  : static_cast<ExperimentalTool>(tool - dosTools.begin());
}
} // namespace
DosSimSave QuickGame::toDos() const {
    auto save = imported_ ? *imported_ : DosSimSave{};
    const auto mode = std::ranges::find(dosModes, mode_) - dosModes.begin();
    save.set("CurGameType", static_cast<int>(mode));
    save.set("GameTime", static_cast<int>(std::min<std::uint64_t>(turns(), INT32_MAX)));
    yard_.writeDos(save);
    if (mode_ == GameMode::Quick) {
        save.set("IsGameOver", quickOutcome_ != CampaignOutcome::InProgress);
        save.set("BlackWon", quickOutcome_ == CampaignOutcome::Won);
    }
    patch_->world.writeDos(save);
    patch_->nest.writeDos(save);
    yardLife_.writeDos(save);
    patch_->colony.writeDos(save);
    save.set("MapPlane", underground() ? (viewedColony() == Nest::Colony::Black ? 2 : 3) : 1);
    save.set("MapMode", save.get("MapPlane"));
    save.set("OptionStates", view_.tracking(), 0);
    save.set("MeDropAlarm", dropAlarm_);
    writeDosPoint(save, "AMapPnt",
                  view_.center(false));
    writeDosPoint(save, viewedColony() == Nest::Colony::Black ? "BMapPnt" : "RMapPnt",
                  view_.center(true));
    save.set("MapPnt",
             save.get(underground() ? (viewedColony() == Nest::Colony::Black ? "BMapPnt" : "RMapPnt")
                                   : "AMapPnt"));
    // Keep the imported lesson until native progress reaches a different checkpoint.
    if (mode_ == GameMode::Tutorial &&
        (!imported_ || projectDosLesson(save.get("TutLesson")) != tutorial_.lesson()))
        save.set("TutLesson", dosLessons.at(static_cast<std::size_t>(tutorial_.lesson())));
    if (mode_ == GameMode::Experimental)
        save.set("CurExpTool", importedToolCode_.value_or(dosTools.at(static_cast<std::size_t>(tool_))));
    return save;
}
std::unique_ptr<QuickGame> QuickGame::fromDos(const Resources &resources, const DosSimSave &save) {
    const auto patch = readDosPoint(save, "CurYardPnt");
    const auto mode = save.get("CurGameType");
    if (!YardCampaign::contains(patch.x, patch.y) || mode < 0 ||
        mode >= static_cast<int>(dosModes.size()) ||
        save.get("GameTime") < 0)
        throw std::runtime_error("Invalid DOS game mode, time or active yard patch");
    const auto seed =
        static_cast<std::uint16_t>(save.get("YMapSeeds", patch.y * YardCampaign::width + patch.x));
    auto g = std::unique_ptr<QuickGame>(new QuickGame(
        resources, YardCampaign(seed ? seed : std::uint16_t{1}), dosModes[mode],
        readEditionProfile(resources.dataDirectory() / editionProfileFilename), false));
    g->view_.setTracking(save.get("OptionStates", 0) != 0);
    g->imported_ = std::make_unique<DosSimSave>(save);
    g->yard_.readDos(save);
    if (g->mode_ == GameMode::Quick)
        g->quickOutcome_ = g->yard_.outcome();
    g->patch_->world.readDos(save);
    g->worldRenderer_->setHouse(g->houseTerrain());
    g->patch_->nest.readDos(save);
    g->yardLife_.readDos(save);
    g->patch_->colony.readDos(save);
    g->patch_->nest.restoreDosPlayerMarker();
    g->patch_->nest.restoreDosPlayerOrder(save);
    g->patch_->colony.rebuildDosRoutes();
    g->clock_.restore(static_cast<unsigned>(save.get("GameTime")));
    g->dropAlarm_ = save.get("MeDropAlarm") != 0;
    const auto plane = save.get("MapPlane");
    const auto ant = g->yellow();
    g->view_.select(plane == 2 || plane == 3 || (plane == 0 && ant.underground),
                    plane == 3 ? Nest::Colony::Red : plane == 2 ? Nest::Colony::Black : ant.colony);
    g->view_.restoreCenters(
        readDosPoint(save, "AMapPnt"),
        readDosPoint(save, g->viewedColony() == Nest::Colony::Red ? "RMapPnt" : "BMapPnt"));
    if (g->mode_ == GameMode::Tutorial)
        g->tutorial_.restoreLesson(projectDosLesson(save.get("TutLesson")));
    if (g->mode_ == GameMode::Experimental) {
        const int code = save.get("CurExpTool");
        g->tool_ = projectDosTool(code);
        g->importedToolCode_ = code;
    }
    return g;
}

void QuickGame::showSpider() {
    showPlane(false, viewedColony());
    const auto p = patch_->colony.spider().position;
    centerAt(p.x, p.y);
}

void QuickGame::switchView() {
    showPlane(!underground(), patch_->nest.yellow().colony);
}

void QuickGame::setViewport(int columns, int rows) {
    view_.resize(columns, rows, yellow(), patch_->nest.playerActive());
}
void QuickGame::showPlane(bool below, Nest::Colony side) {
    view_.select(below, side);
    const auto ant = patch_->nest.yellow();
    if (viewingAnt(ant))
        centerOnAnt();
    else if (below) {
        const auto q = patch_->colony.queen(side);
        centerAt(q.x, q.y);
    }
}
void QuickGame::centerAt(int x, int y) {
    view_.centerAt(x, y);
}
int QuickGame::surfaceEntranceX(Nest::Colony colony, int nestColumn) const {
    return patch_->world.entranceX(colony == Nest::Colony::Red, nestColumn);
}
bool QuickGame::isSurfaceEntrance(GridPoint at) const {
    return patch_->world.isEntrance(at.x, at.y);
}
std::optional<GridPoint> QuickGame::surfaceEntrance(Nest::Colony colony, int nestColumn) const {
    return patch_->world.entrance(colony == Nest::Colony::Red, nestColumn);
}
int QuickGame::lastEntranceColumn(Nest::Colony colony) const {
    return patch_->world.lastEntranceColumn(colony == Nest::Colony::Red);
}
std::uint8_t QuickGame::groundAt(int x, int y) const {
    return underground()
               ? patch_->nest.tile(x, y, viewedColony())
               : static_cast<std::uint8_t>(yardLife_.surfaceTile(x, y, patch_->world.tile(x, y)));
}
std::uint8_t QuickGame::lifeAt(int x, int y) const {
    const auto adult = adultAt(x, y);
    return adult ? adult : broodAt(x, y);
}
std::uint8_t QuickGame::adultAt(int x, int y) const {
    return underground() ? patch_->nest.adultAt(x, y, viewedColony()) : patch_->world.life(x, y);
}
std::uint8_t QuickGame::broodAt(int x, int y) const {
    return underground() ? patch_->nest.broodAt(x, y, viewedColony()) : patch_->world.broodAt(x, y);
}

void QuickGame::pan(int dx, int dy) {
    view_.pan(dx, dy);
}

bool QuickGame::viewingAnt(const Nest::Ant &ant) const noexcept {
    return patch_->nest.playerActive() && view_.viewing(ant);
}

std::array<int, 2> QuickGame::viewOrigin() const {
    return view_.origin();
}

void QuickGame::centerOnAnt() {
    const auto ant = patch_->nest.yellow();
    centerAt(ant.x, ant.y);
}

bool QuickGame::command(int x, int y, bool alternate) {
    const auto at = view_.tileAt(x, y);
    if (!at)
        return false;
    if (mode_ == GameMode::Experimental)
        return editExperimentalCell(*at, alternate);
    return commandAtWorld(*at, alternate, underground(), viewedColony());
}
bool QuickGame::commandAtWorld(GridPoint at, bool alternate, bool below, Nest::Colony side) {
    return submit(WorldOrder{at, alternate, below, side}).accepted();
}
bool QuickGame::holdEggDropMove() noexcept {
    return patch_->nest.holdEggDropMove();
}
void QuickGame::releaseEggDropMove(bool cancel) noexcept {
    patch_->nest.releaseEggDropMove(cancel);
}

SessionActionResult QuickGame::submit(const SessionAction &action) {
    return std::visit([this](const auto &request) { return apply(request); }, action);
}

SessionActionResult QuickGame::apply(const WorldOrder &order) {
    if (outcome() != CampaignOutcome::InProgress)
        return {SessionActionStatus::Unavailable};
    ++actions_;
    const auto accepted = commandWorld(order.target.x, order.target.y, order.alternate,
                                       order.underground, order.colony);
    return {accepted ? SessionActionStatus::Applied : SessionActionStatus::Blocked};
}
bool QuickGame::editExperimentalCell(GridPoint at, bool alternate) {
    return submit(ExperimentalEdit{at, alternate}).accepted();
}

SessionActionResult QuickGame::apply(const ExperimentalEdit &edit) {
    if (mode_ != GameMode::Experimental)
        return {SessionActionStatus::Unavailable};
    if (!experiment(edit.target, edit.alternate, underground(), viewedColony(), tool_))
        return {SessionActionStatus::Blocked};
    ++actions_;
    return {SessionActionStatus::Applied};
}
void QuickGame::setDropAlarm(bool enabled) {
    if (enabled == dropAlarm_)
        return;
    dropAlarm_ = enabled;
    ++actions_;
}
unsigned QuickGame::hungerSetpoint() const {
    return patch_->nest.hungerSetpoint();
}
void QuickGame::setHungerSetpoint(unsigned value) {
    value = std::min(value, 100u);
    if (value == hungerSetpoint())
        return;
    patch_->nest.setHungerSetpoint(value);
    ++actions_;
}
bool QuickGame::approachAnt(bool enemy, bool give) {
    if (mode_ == GameMode::Experimental || foundingQueen() ||
        outcome() != CampaignOutcome::InProgress)
        return false;
    auto at = patch_->colony.nearestAnt(enemy, give);
    if (!at)
        return false;
    const auto a = patch_->nest.yellow();
    ++actions_;
    showPlane(a.underground, a.colony);
    centerOnAnt();
    return give ? patch_->colony.chooseAnt(at->x, at->y, a.underground, a.colony, true)
                : commandWorld(at->x, at->y, false, a.underground, a.colony);
}
bool QuickGame::commandWorld(int x, int y, bool alternate, bool below, Nest::Colony side) {
    if (outcome() != CampaignOutcome::InProgress)
        return false;
    if (mode_ == GameMode::Experimental)
        return experiment({x, y}, alternate, below, side, tool_);
    if (foundingQueen() && simulation().playerDefeated())
        return false;
    if (foundingQueen() && !yellow().underground) {
        if (below)
            return false;
        return alternate ? patch_->nest.commandFoundingHole(x, y)
                         : patch_->nest.commandInView(x, y, false, false, Nest::Colony::Black);
    }
    patch_->colony.clearCaterpillarTarget();
    if (!below && isSurfaceEntrance({x, y})) {
        patch_->colony.cancelInteraction();
        return patch_->nest.commandInView(x, y, false, false, side);
    }
    if (alternate && !below && patch_->colony.targetCaterpillar({x, y}))
        return true;
    if (patch_->colony.chooseAnt(x, y, below, side, false))
        return true;
    patch_->colony.cancelInteraction();
    return patch_->nest.commandInView(x, y, alternate, below, side);
}
void QuickGame::setAllocation(bool caste, ColonySimulation::Weights weights, bool automatic) {
    if (patch_->colony.allocation(caste) == weights &&
        (caste || patch_->colony.automaticNursing() == automatic))
        return;
    patch_->colony.setAllocation(caste, weights, automatic);
    if (!caste && mode_ == GameMode::Tutorial)
        tutorial_.changeActivity();
    ++actions_;
}
bool QuickGame::tutorialAction(TutorialAction action) {
    if (mode_ != GameMode::Tutorial || action != TutorialAction::Acknowledge ||
        !tutorial_.acknowledge())
        return false;
    ++actions_;
    return true;
}

bool QuickGame::applyMate() {
    if (mode_ != GameMode::Full || foundingQueen())
        return false;
    const auto &black = simulation().census(Nest::Colony::Black);
    return yard_.mate(black.breeders, black.queenAlive);
}

bool QuickGame::digHole() {
    return submit(FounderOrder::DigHole).accepted();
}

bool QuickGame::startBrood() {
    return submit(FounderOrder::StartBrood).accepted();
}

SessionActionResult QuickGame::apply(FounderOrder order) {
    if (!foundingQueen() || outcome() != CampaignOutcome::InProgress)
        return {SessionActionStatus::Unavailable};
    if (patch_->colony.fightingPlayer())
        return {SessionActionStatus::Blocked};

    switch (order) {
    case FounderOrder::DigHole:
        if (!patch_->nest.digFoundingHole())
            return {SessionActionStatus::Blocked};
        ++actions_;
        showPlane(true, Nest::Colony::Black);
        return {SessionActionStatus::Applied};
    case FounderOrder::StartBrood: {
        const auto founder = patch_->nest.yellow();
        if (simulation().census(Nest::Colony::Black).queenAlive || !patch_->nest.startBrood())
            return {SessionActionStatus::Blocked};
        if (!patch_->colony.activateQueen(Nest::Colony::Black))
            throw std::logic_error("Founding queen missing after brood placement");
        yard_.founded();
        showPlane(true, Nest::Colony::Black);
        ++actions_;
        broodStarted_ = BroodStartedEvent{firstBroods() + 1, founder, patch_->nest.yellow()};
        return {SessionActionStatus::Applied, broodStarted_};
    }
    }
    return {SessionActionStatus::Unavailable};
}

bool QuickGame::mate() {
    if (!applyMate())
        return false;
    ++actions_;
    return true;
}

void QuickGame::setAutomaticPlacement(bool enabled) {
    if (mode_ != GameMode::Full || outcome() != CampaignOutcome::InProgress ||
        enabled == yard_.automatic())
        return;
    yard_.setAutomatic(enabled);
    yard_.placeAutomaticQueens();
    ++actions_;
}

void QuickGame::setAutomaticMating(bool enabled) {
    if (mode_ != GameMode::Full || outcome() != CampaignOutcome::InProgress || enabled == automaticMating_)
        return;
    automaticMating_ = enabled;
    ++actions_;
}

bool QuickGame::placeQueen(int x, int y) {
    if (mode_ != GameMode::Full || !yard_.placeQueen(x, y))
        return false;
    ++actions_;
    return true;
}

bool QuickGame::applyTransfer(int x, int y) {
    if (mode_ != GameMode::Full || !yard_.canTransfer(x, y))
        return false;
    const auto site = yard_.patch(x, y);
    const int ordinal = x * YardCampaign::height + y;
    const int layout = ordinal < static_cast<int>(std::tuple_size_v<RoomScenes>) ? ordinal : -1;
    auto next = std::make_unique<Patch>(
        yard_.seedAt(x, y), Nest::Start{site.black, site.red, true, layout}, sine_, mode_, raidPolicy_);
    for (const bool caste : {false, true})
        next->colony.setAllocation(caste, simulation().allocation(caste),
                                   simulation().automaticNursing());
    next->nest.setHungerSetpoint(hungerSetpoint());
    patch_ = std::move(next);
    worldRenderer_->setHouse(houseTerrain());
    yardLife_.resetPatch();
    yard_.transfer(x, y);
    dropAlarm_ = false;
    if (imported_) {
        // The transfer creates a healthy worker even when the imported player was a queen.
        imported_->set("MeType", 0x10);
        imported_->set("MeBase", 0);
    }
    showPlane(true, Nest::Colony::Black);
    return true;
}

bool QuickGame::transferPatch(int x, int y) {
    if (!applyTransfer(x, y))
        return false;
    ++actions_;
    return true;
}

bool QuickGame::experiment(GridPoint at, bool alternate, bool below, Nest::Colony side,
                           ExperimentalTool tool) {
    using enum ExperimentalTool;
    const auto [x, y] = at;
    if (x < 0 || x >= (below ? Nest::width : SurfaceWorld::width) || y < (below ? 1 : 0) ||
        y >= SurfaceWorld::height)
        return false;
    auto &world = patch_->world;
    auto &nest = patch_->nest;
    auto &colony = patch_->colony;
    switch (tool) {
    case Barrier:
    case Pebbles:
        return !below && world.paintBarrier(x, y, alternate, tool == Pebbles);
    case Dig:
        if (!below || !nest.editTunnel(x, y, side, alternate))
            return false;
        colony.synchronizeNestFood(side);
        return true;
    case BlackAnt:
    case RedAnt: {
        const auto home = tool == BlackAnt ? Nest::Colony::Black : Nest::Colony::Red;
        return colony.addAnt(at, below, side, home);
    }
    case Food:
    case FoodPatch: {
        const auto apply = [&](int col, int row) {
            return below ? nest.editFood(col, row, side, alternate)
                         : world.editFood(col, row, alternate);
        };
        bool changed = false;
        if (tool == FoodPatch) {
            const auto before = world.random();
            for (int i = 0; i < 20; ++i) {
                const int col = x + world.random().draw(9) - 4;
                const int row = y + world.random().draw(9) - 4;
                changed = apply(col, row) || changed;
            }
            if (!changed)
                world.random() = before; // A rejected edit leaves the random stream unchanged.
        } else
            changed = apply(x, y);
        if (changed && below)
            colony.synchronizeNestFood(side);
        return changed;
    }
    case BlackHomeScent:
    case BlackFoodScent:
    case RedHomeScent:
    case RedFoodScent:
    case AlarmScent:
        return !below &&
               colony.editScent(at,
                                static_cast<unsigned>(tool) - static_cast<unsigned>(BlackHomeScent),
                                alternate);
    case Insecticide: {
        bool removed = false;
        bool dosed = false;
        const int radius = alternate ? 1 : 0;
        for (int dy = -radius; dy <= radius; ++dy)
            for (int dx = -radius; dx <= radius; ++dx) {
                const GridPoint point{x + dx, y + dy};
                if (!below && !dosed)
                    dosed = colony.strikeCaterpillar(point);
                removed |= colony.removeAnt(point, below, side);
            }
        return removed || dosed;
    }
    }
    return false;
}

void QuickGame::provision(GridPoint near, unsigned rations) {
    auto &world = patch_->world;
    for (int radius = 1; radius <= 6 && rations; ++radius)
        for (int y = near.y - radius; y <= near.y + radius && rations; ++y)
            for (int x = near.x - radius; x <= near.x + radius && rations; ++x) {
                if (std::max(std::abs(x - near.x), std::abs(y - near.y)) != radius || x < 0 ||
                    x >= SurfaceWorld::width || y < 0 || y >= SurfaceWorld::height)
                    continue;
                if (world.tile(x, y) < 0x10 && !world.life(x, y) && world.putFood(x, y)) {
                    --rations;
                    if (mode_ == GameMode::Tutorial)
                        tutorial_.setFoodTarget(GridPoint{x, y});
                }
            }
}

void QuickGame::updateTutorial(Nest::StepResult step, Nest::Ant previous) {
    const auto ant = yellow();
    const bool inBlackNest = ant.underground && ant.colony == Nest::Colony::Black;
    const bool moved = ant.x != previous.x || ant.y != previous.y;
    const bool deposited = step == Nest::StepResult::FoodHandled && inBlackNest &&
                           previous.carryingFood && !ant.carryingFood;
    tutorial_.observe(step == Nest::StepResult::Dug && inBlackNest, !ant.underground, inBlackNest,
                      moved, ant.carryingFood, deposited);
    if (tutorial_.lesson() != TutorialLesson::Gather || ant.underground)
        return;
    const auto target = tutorial_.foodTarget();
    if (target) {
        const auto t = patch_->world.tile(target->x, target->y);
        if (t >= 0x48 && t <= 0x4b)
            return;
    }
    tutorial_.setFoodTarget({});
    provision({ant.x, ant.y}, 1);
}

void QuickGame::advanceYard() {
    auto &colony = patch_->colony;
    auto swarm = yard_.flightSize();
    if (automaticMating_ && !yard_.swarmTurns() && colony.breederFlightReady(Nest::Colony::Black, swarm))
        static_cast<void>(applyMate());
    const auto newQueens = colony.flyBreeders(yard_.swarmTurns(), swarm);
    yard_.addFlight(swarm, newQueens);
    const auto &red = colony.census(Nest::Colony::Red);
    auto redSwarm = yard_.redFlightSize();
    if (!yard_.redSwarmTurns() && colony.breederFlightReady(Nest::Colony::Red, redSwarm))
        static_cast<void>(yard_.mateRed(red.maleBreeders, red.newQueens, red.queenAlive));
    const auto newRedQueens =
        colony.flyBreeders(Nest::Colony::Red, yard_.redSwarmTurns(), redSwarm);
    yard_.addRedFlight(redSwarm, newRedQueens);
    yard_.advanceSwarm();
    const bool founderAlive = !colony.playerDefeated();
    const int black = foundingQueen() && !founderAlive ? colony.census(Nest::Colony::Black).adults()
                                                       : colony.countedAdults(Nest::Colony::Black);
    yard_.advance(black, colony.countedAdults(Nest::Colony::Red), founderAlive);
}

void QuickGame::reconcilePlayerStep(Nest::Ant previous, Nest::StepResult step) {
    const auto ant = patch_->nest.yellow();
    if (previous.x != ant.x || previous.y != ant.y) {
        patch_->colony.playerMoved();
        patch_->colony.playerFoodStep(false);
        if (dropAlarm_ && !ant.underground)
            patch_->colony.depositAlarm({ant.x, ant.y});
    }
    if (previous.underground != ant.underground)
        dropAlarm_ = false;
    if (step == Nest::StepResult::FoodHandled && !previous.carryingFood && ant.carryingFood)
        patch_->colony.playerFoodStep(true);
    if (previous.underground != ant.underground || previous.colony != ant.colony) {
        if (viewingAnt(previous) && view_.contains({previous.x, previous.y}) && !viewingAnt(ant)) {
            view_.select(ant.underground, ant.colony);
            centerOnAnt();
        }
    } else if (view_.tracking() &&
               (step == Nest::StepResult::Moved || step == Nest::StepResult::Dug) &&
               viewingAnt(ant)) {
        view_.followStep({previous.x, previous.y}, {ant.x, ant.y});
    }
    if (step == Nest::StepResult::FoodHandled && ant.underground)
        patch_->colony.synchronizeNestFood(ant.colony, patch_->nest.takePlayerNestMeal());
}

Nest::StepResult QuickGame::advanceTurn() {
    const auto previous = patch_->nest.yellow();
    const bool blackQueen = simulation().census(Nest::Colony::Black).queenAlive;
    const bool redQueen = simulation().census(Nest::Colony::Red).queenAlive;

    if (mode_ == GameMode::Full)
        yard_.placeAutomaticQueens();
    // Yard effects and colony actors can change what the player can do this turn.
    yardLife_.step(yard_.current(), mode_, yard_.houseSold(), houseTerrain(), patch_->world,
                   patch_->colony, yard_);
    patch_->colony.step();
    const auto step = mode_ == GameMode::Experimental || patch_->colony.fightingPlayer()
                          ? Nest::StepResult::Idle
                          : patch_->colony.stepPlayer();
    reconcilePlayerStep(previous, step);

    // Project the committed local state into campaign or tutorial progress before late wildlife.
    if (mode_ == GameMode::Tutorial)
        updateTutorial(step, previous);
    if (mode_ == GameMode::Full)
        advanceYard();
    patch_->world.advanceSowBugs();
    clock_.commit();
    if (mode_ == GameMode::Quick) {
        // DOS recount handles red loss after black loss when both occur in one turn.
        if (redQueen && !simulation().census(Nest::Colony::Red).queenAlive)
            quickOutcome_ = CampaignOutcome::Won;
        else if (blackQueen && !simulation().census(Nest::Colony::Black).queenAlive)
            quickOutcome_ = CampaignOutcome::Lost;
    }
    return step;
}

Nest::StepResult QuickGame::update(std::chrono::milliseconds delta, bool stopAtPlayerEvent) {
    if (outcome() != CampaignOutcome::InProgress)
        return Nest::StepResult::Idle;
    clock_.admit(delta);
    auto event = Nest::StepResult::Idle;
    const auto &encounter = patch_->colony.encounters();
    const auto captures = encounter.yellowSpiderCaptures, births = encounter.rebirths,
               pits = encounter.yellowPitCaptures, hazards = encounter.hazardPlayerDeaths,
               battles = encounter.playerBattleDeaths, starved = encounter.playerStarvations;
    while (clock_.ready()) {
        const auto step = advanceTurn();
        if (step == Nest::StepResult::Turned || step == Nest::StepResult::Digging || step == Nest::StepResult::Dug ||
            step == Nest::StepResult::Rejected ||
            step == Nest::StepResult::FoodHandled || step == Nest::StepResult::BroodHandled)
            event = step;
        if (outcome() != CampaignOutcome::InProgress) {
            patch_->nest.stop();
            clock_.clearPending();
            break;
        }
        if (stopAtPlayerEvent &&
            (encounter.yellowSpiderCaptures != captures || encounter.rebirths != births ||
             encounter.yellowPitCaptures != pits || encounter.hazardPlayerDeaths != hazards ||
             encounter.playerBattleDeaths != battles || encounter.playerStarvations != starved)) {
            clock_.discardWholeTicks();
            break;
        }
    }
    return event;
}

void QuickGame::render(std::span<std::uint32_t> frame, int yellowEggStage, int scentLayer,
                       const YellowPose *pose, bool firstBrood) const {
    renderViewport(frame, width, height, yellowEggStage, scentLayer, pose, firstBrood);
}

void QuickGame::renderViewport(std::span<std::uint32_t> frame, int frameWidth, int frameHeight,
                               int yellowEggStage, int scentLayer, const YellowPose *pose,
                               bool firstBrood) const {
    worldRenderer_->render(*this, frame, frameWidth, frameHeight, view_.columns(), view_.rows(),
                           yellowEggStage, scentLayer, pose, firstBrood);
}

std::span<const std::uint8_t, 4096> QuickGame::heatTileIndices() const noexcept {
    return worldRenderer_->heatTileIndices();
}
} // namespace antcolonysim
