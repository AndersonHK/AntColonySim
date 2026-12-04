#pragma once
#include "../foundation/SurfaceWorld.h"
#include "../foundation/Nest.h"
#include "../foundation/ColonySimulation.h"
#include "../foundation/Scenario.h"
#include "../foundation/YardLife.h"
#include "../foundation/SimulationClock.h"
#include "../foundation/PatchExecutor.h"
#include "../foundation/DosSimSave.h"
#include "../foundation/ScoreRules.h"
#include "LocalView.h"
#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace antcolonysim {
class Resources;
class LocalWorldRenderer;
struct EditionProfile;
struct YellowPose {
    CombatPosition position;
    int direction, bodyType;
    bool fighting;
};
struct WorldOrder {
    GridPoint target;
    bool alternate;
    bool underground;
    Nest::Colony colony;
};
struct ExperimentalEdit {
    GridPoint target;
    bool alternate;
};
enum class FounderOrder { DigHole, StartBrood };
using SessionAction = std::variant<WorldOrder, ExperimentalEdit, FounderOrder>;

struct BroodStartedEvent {
    std::uint64_t sequence;
    Nest::Ant founder;
    Nest::Ant worker;
};
enum class SessionActionStatus { Applied, Unavailable, Blocked };
struct SessionActionResult {
    SessionActionStatus status;
    std::optional<BroodStartedEvent> broodStarted{};

    [[nodiscard]] bool accepted() const noexcept { return status == SessionActionStatus::Applied; }
};
struct ColonyStatusScore {
    std::array<int, 8> percentages{}; // Q8.8 percentage points.
    std::optional<ScoreResult> total;
};
struct PatchTiming {
    GridPoint patch;
    std::chrono::nanoseconds elapsed;
};

class QuickGame {
  public:
    QuickGame(const Resources &resources, std::uint16_t seed, GameMode mode = GameMode::Quick,
              std::size_t workers = 0);
    QuickGame(const Resources &resources, YardCampaign yard, GameMode mode, std::size_t workers = 0);
    ~QuickGame();
    QuickGame(const QuickGame &) = delete;
    QuickGame &operator=(const QuickGame &) = delete;
    void pan(int dx, int dy);
    void switchView();
    void showPlane(bool underground, Nest::Colony colony);
    void centerAt(int x, int y);
    [[nodiscard]] int surfaceEntranceX(Nest::Colony colony, int nestColumn) const;
    [[nodiscard]] bool isSurfaceEntrance(GridPoint at) const;
    [[nodiscard]] std::optional<GridPoint> surfaceEntrance(Nest::Colony colony, int nestColumn) const;
    [[nodiscard]] int lastEntranceColumn(Nest::Colony colony) const;
    void setViewport(int columns, int rows);
    [[nodiscard]] int viewColumns() const noexcept { return view_.columns(); }
    [[nodiscard]] int viewRows() const noexcept { return view_.rows(); }
    void setTracking(bool enabled) {
        view_.setTracking(enabled);
    }
    [[nodiscard]] Nest::Colony viewedColony() const {
        return view_.colony();
    }
    [[nodiscard]] const ColonySimulation &simulation() const;
    [[nodiscard]] const ColonySimulation &simulationAt(int x, int y) const;
    void setPatchProfiling(bool enabled) noexcept { profilePatches_ = enabled; }
    [[nodiscard]] std::span<const PatchTiming> lastPatchTimings() const noexcept {
        return profilePatches_ ? std::span<const PatchTiming>{patchTimings_} : std::span<const PatchTiming>{};
    }
    [[nodiscard]] GameMode mode() const noexcept {
        return mode_;
    }
    [[nodiscard]] CampaignOutcome quickOutcome() const noexcept {
        return quickOutcome_;
    }
    [[nodiscard]] CampaignOutcome outcome() const noexcept {
        return mode_ == GameMode::Full ? yard_.outcome() : quickOutcome_;
    }
    [[nodiscard]] const TutorialProgress &tutorial() const noexcept {
        return tutorial_;
    }
    bool tutorialAction(TutorialAction action);
    const YardLife &yardLife() const noexcept {
        return yardLife_;
    }
    [[nodiscard]] const YardCampaign &yard() const noexcept {
        return yard_;
    }
    [[nodiscard]] bool foundingQueen() const noexcept {
        return mode_ == GameMode::Full && yard_.foundingQueen() &&
               controlledCaste() == Nest::Caste::NewQueen;
    }
    [[nodiscard]] Nest::Caste controlledCaste() const noexcept;
    [[nodiscard]] int controlledType() const noexcept;
    [[nodiscard]] std::uint64_t firstBroods() const noexcept {
        return broodStarted_ ? broodStarted_->sequence : 0;
    }
    [[nodiscard]] std::optional<BroodStartedEvent> latestBroodStarted() const noexcept {
        return broodStarted_;
    }
    [[nodiscard]] SessionActionResult submit(const SessionAction &action);
    bool digHole();
    bool startBrood();
    bool mate();
    void setAutomaticPlacement(bool enabled);
    void setAutomaticMating(bool enabled);
    [[nodiscard]] bool automaticMating() const noexcept {
        return automaticMating_;
    }
    bool placeQueen(int x, int y);
    bool transferPatch(int x, int y);
    void setExperimentalTool(ExperimentalTool tool) noexcept {
        if (tool == tool_)
            return;
        tool_ = tool;
        importedToolCode_.reset();
    }
    [[nodiscard]] ExperimentalTool experimentalTool() const noexcept {
        return tool_;
    }
    void setAllocation(bool caste, ColonySimulation::Weights weights, bool automatic = false);
    [[nodiscard]] std::uint64_t turns() const noexcept {
        return clock_.turns();
    }
    [[nodiscard]] std::uint64_t actionCount() const noexcept {
        return actions_;
    }
    [[nodiscard]] DosSimSave toDos() const;
    [[nodiscard]] static std::unique_ptr<QuickGame> fromDos(const Resources &, const DosSimSave &,
                                                           std::size_t workers = 0);
    [[nodiscard]] std::vector<std::uint8_t> toNative(std::span<const std::uint8_t> desktop = {}) const;
    [[nodiscard]] static std::unique_ptr<QuickGame> fromNative(const Resources &,
                          std::span<const std::uint8_t>, std::size_t workers = 0,
                          std::vector<std::uint8_t> *desktop = nullptr);
    [[nodiscard]] std::uint8_t groundAt(int x, int y) const;
    [[nodiscard]] bool houseTerrain() const;
    [[nodiscard]] std::uint8_t lifeAt(int x, int y) const;
    [[nodiscard]] std::uint8_t adultAt(int x, int y) const;
    [[nodiscard]] std::uint8_t broodAt(int x, int y) const;
    bool command(int x, int y, bool alternate);
    bool commandAtWorld(GridPoint target, bool alternate, bool below, Nest::Colony side);
    bool holdEggDropMove() noexcept;
    void releaseEggDropMove(bool cancel) noexcept;
    void setDropAlarm(bool enabled);
    bool dropsAlarm() const noexcept {
        return dropAlarm_;
    }
    unsigned hungerSetpoint() const;
    void setHungerSetpoint(unsigned value);
    bool approachAnt(bool enemy, bool give);
    bool editExperimentalCell(GridPoint at, bool alternate);
    bool commandWorld(int x, int y, bool alternate, bool below, Nest::Colony side);
    unsigned yellowHealth() const;
    [[nodiscard]] ColonyStatusScore statusScore() const;
    void showSpider();
    [[nodiscard]] bool underground() const {
        return view_.underground();
    }
    [[nodiscard]] Nest::Ant yellow() const;
    [[nodiscard]] std::array<int, 2> viewOrigin() const;
    Nest::StepResult update(std::chrono::milliseconds delta, bool stopAtPlayerEvent = false);
    void render(std::span<std::uint32_t> frame, int yellowEggStage = -1, int scentLayer = -1,
                const YellowPose *pose = nullptr, bool firstBrood = false,
                const CombatPosition *deathAt = nullptr) const;
    void renderViewport(std::span<std::uint32_t> frame, int frameWidth, int frameHeight,
                        int yellowEggStage, int scentLayer, const YellowPose *pose,
                        bool firstBrood, const CombatPosition *deathAt = nullptr) const;
    [[nodiscard]] std::span<const std::uint8_t, 4096> heatTileIndices() const noexcept;
    static constexpr int width = LocalView::width, height = LocalView::height;

  private:
    struct Patch {
        Patch(std::uint16_t seed, Nest::Start start, const std::vector<std::uint8_t> &sine,
              GameMode mode, const std::optional<RaidPolicy> &raidPolicy, bool redOpening = false);
        SurfaceWorld world;
        Nest nest;
        ColonySimulation colony;
    };
    QuickGame(const Resources &resources, YardCampaign yard, GameMode mode, EditionProfile profile,
              bool redOpening, std::size_t workers, bool initializePatches = true);
    GameMode mode_;
    std::optional<ScoreRules> scoreRules_;
    std::optional<RaidPolicy> raidPolicy_;
    CampaignOutcome quickOutcome_ = CampaignOutcome::InProgress;
    YardCampaign yard_;
    YardLife yardLife_;
    TutorialProgress tutorial_;
    ExperimentalTool tool_ = ExperimentalTool::Food;
    std::optional<int> importedToolCode_;
    std::vector<std::uint8_t> sine_;
    std::array<std::unique_ptr<Patch>, YardCampaign::patchCount> yardPatches_;
    std::unique_ptr<Patch> singlePatch_;
    Patch *patch_{};
    PatchExecutor patchExecutor_;
    std::array<PatchTiming, YardCampaign::patchCount> patchTimings_{};
    bool profilePatches_{};
    SimulationClock clock_;
    std::uint64_t actions_{};
    bool automaticMating_{};
    std::optional<BroodStartedEvent> broodStarted_;
    std::unique_ptr<DosSimSave> imported_; // Retain fields owned only by the DOS edition.
    std::unique_ptr<LocalWorldRenderer> worldRenderer_;
    LocalView view_;
    bool dropAlarm_{};
    [[nodiscard]] bool viewingAnt(const Nest::Ant &ant) const noexcept;
    void centerOnAnt();
    bool experiment(GridPoint at, bool alternate, bool below, Nest::Colony side,
                    ExperimentalTool tool);
    SessionActionResult apply(const WorldOrder &order);
    SessionActionResult apply(const ExperimentalEdit &edit);
    SessionActionResult apply(FounderOrder order);
    Nest::StepResult advanceTurn();
    void reconcilePlayerStep(Nest::Ant previous, Nest::StepResult step);
    bool applyMate();
    bool applyTransfer(int x, int y);
    void buildPatches(bool redOpening, bool imported);
    [[nodiscard]] bool settleQueen(GridPoint at, bool red, const YardFounder &founder);
    Nest::StepResult advanceYardTurn();
    void advanceFlight(std::size_t index);
    void updateTutorial(Nest::StepResult step, Nest::Ant previous);
    void provision(GridPoint near, unsigned rations);
};
} // namespace antcolonysim
