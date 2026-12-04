#pragma once

#include "DistanceField.h"
#include "PatchSeeds.h"
#include "GameRandom.h"
#include "Nourishment.h"
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace antcolonysim {

class DosSimSave;
class SnapshotReader;
class SnapshotWriter;

enum class GameMode : std::uint8_t { Quick, Tutorial, Full, Experimental };
enum class TutorialAction : std::uint8_t { Acknowledge };
enum class TutorialLesson : std::uint8_t {
    Welcome,
    Dig,
    GoOutside,
    Explore,
    Gather,
    Return,
    Deposit,
    Activity,
    Complete
};

class TutorialProgress {
  public:
    void readSnapshot(SnapshotReader &reader);
    void writeSnapshot(SnapshotWriter &writer) const;
    [[nodiscard]] TutorialLesson lesson() const noexcept {
        return lesson_;
    }
    [[nodiscard]] bool complete() const noexcept {
        return lesson_ == TutorialLesson::Complete;
    }
    [[nodiscard]] std::string_view instruction() const noexcept;
    [[nodiscard]] std::optional<GridPoint> foodTarget() const noexcept {
        return food_;
    }
    void restoreLesson(TutorialLesson lesson) noexcept {
        lesson_ = lesson;
        food_.reset();
    }
    bool acknowledge() noexcept;
    void observe(bool dug, bool outside, bool inBlackNest, bool moved, bool carrying,
                 bool deposited) noexcept;
    void changeActivity() noexcept;
    void setFoodTarget(std::optional<GridPoint> point) noexcept {
        food_ = point;
    }

  private:
    TutorialLesson lesson_ = TutorialLesson::Welcome;
    std::optional<GridPoint> food_;
};

enum class CampaignOutcome { InProgress, Won, Lost };
struct YardPatch {
    int black{}, red{};
    bool house{};
};

struct YardHistory {
    unsigned blackStarted{}, redStarted{}, blackLost{}, redLost{};
    bool operator==(const YardHistory &) const = default;
};

struct YardFounder {
    std::uint64_t sequence{}, sourceActor{};
    std::uint16_t reserve = Nourishment::maximumReserve;
    std::uint16_t carriedFood{};
    bool operator==(const YardFounder &) const = default;
};

class YardCampaign {
  public:
    static constexpr int width = 12, height = 16;
    static constexpr std::size_t patchCount = width * height;
    static constexpr int maxAdultPopulation = 500;
    static constexpr GridPoint startingPatch{11, 8};
    using SeedTable = std::array<std::uint16_t, patchCount>;
    using Settlement = std::function<bool(GridPoint, bool, const YardFounder &)>;
    static constexpr unsigned matingTurns = 200;
    explicit YardCampaign(std::uint16_t seed);
    explicit YardCampaign(SeedTable seeds);
    void readDos(const DosSimSave &save);
    void writeDos(DosSimSave &save) const;
    void readSnapshot(SnapshotReader &reader);
    void writeSnapshot(SnapshotWriter &writer) const;
    [[nodiscard]] static bool contains(int x, int y) noexcept;
    [[nodiscard]] static constexpr std::size_t index(int x, int y) noexcept {
        return static_cast<std::size_t>(y * width + x);
    }
    [[nodiscard]] static constexpr GridPoint position(std::size_t index) noexcept {
        return {static_cast<int>(index % width), static_cast<int>(index / width)};
    }
    [[nodiscard]] GridPoint current() const noexcept {
        return current_;
    }
    [[nodiscard]] const YardPatch &patch(int x, int y) const;
    [[nodiscard]] const YardHistory &history() const noexcept {
        return history_;
    }
    [[nodiscard]] std::uint16_t seedAt(int x, int y) const;
    [[nodiscard]] std::uint16_t currentSeed() const {
        return seedAt(current_.x, current_.y);
    }
    [[nodiscard]] unsigned queens() const noexcept {
        return static_cast<unsigned>(flight(false).founders.size());
    }
    [[nodiscard]] unsigned swarmTurns() const noexcept {
        return flight(false).turns;
    }
    [[nodiscard]] unsigned redQueens() const noexcept {
        return static_cast<unsigned>(flight(true).founders.size());
    }
    [[nodiscard]] unsigned redFlightSize() const noexcept {
        return flight(true).swarm;
    }
    [[nodiscard]] unsigned redSwarmTurns() const noexcept {
        return flight(true).turns;
    }
    [[nodiscard]] bool hasSwarm() const noexcept {
        return flightSize() || queens() || redFlightSize() || redQueens();
    }
    [[nodiscard]] unsigned securedSites() const noexcept;
    [[nodiscard]] CampaignOutcome outcome() const noexcept {
        return outcome_;
    }
    [[nodiscard]] bool foundingQueen() const noexcept {
        return foundingQueen_;
    }
    void founded() noexcept;
    bool mate(int breeders, bool queenAlive) noexcept;
    bool mateRed(int males, int newQueens, bool queenAlive) noexcept;
    bool mateAt(GridPoint origin, bool red, int breeders, bool queenAlive) noexcept;
    void advanceSwarm() noexcept { advanceSwarm(current_); }
    void advanceSwarm(GridPoint origin) noexcept;
    bool houseSold() const noexcept {
        return houseForSale_;
    }
    void birdTakesQueens() noexcept;
    void birdTakesQueens(GridPoint origin) noexcept;
    [[nodiscard]] std::optional<GridPoint> firstSwarmSite() const noexcept;
    unsigned flightSize() const noexcept {
        return flight(false).swarm;
    }
    void addFlight(unsigned swarm, unsigned queens) {
        addFlight(current_, false, swarm, queens);
    }
    void addRedFlight(unsigned swarm, unsigned queens) {
        addFlight(current_, true, swarm, queens);
    }
    bool automatic() const noexcept {
        return automatic_;
    }
    void setAutomatic(bool enabled) noexcept {
        automatic_ = enabled;
    }
    void storeQueens(unsigned count) {
        addFlight(current_, false, flightSize(), count);
    }
    [[nodiscard]] unsigned flightSize(GridPoint origin, bool red) const noexcept;
    [[nodiscard]] unsigned swarmTurns(GridPoint origin, bool red) const noexcept;
    void addFlight(GridPoint origin, bool red, unsigned swarm, unsigned queens);
    void addFlight(GridPoint origin, bool red, unsigned swarm, std::span<const YardFounder> founders);
    [[nodiscard]] std::span<const YardFounder> foundersAt(GridPoint origin, bool red) const noexcept {
        return flights_[index(origin.x, origin.y)][red].founders;
    }
    bool placeQueen(int x, int y, const Settlement &settle = {});
    void placeAutomaticQueens(const Settlement &settle = {});
    [[nodiscard]] bool canTransfer(int x, int y) const noexcept;
    void transfer(int x, int y) noexcept;
    void advance(int black, int red, bool founderAlive);
    void advanceLive(std::span<const YardPatch, patchCount> census, bool founderAlive,
                     const Settlement &settle);

  private:
    struct Flight {
        unsigned swarm{}, turns{}, delay{};
        std::uint64_t nextFounder = 1;
        std::vector<YardFounder> founders;
    };
    static constexpr int maxPopulation = 250;
    static constexpr int queenPlacementRadius = 3;
    std::array<YardPatch, patchCount> patches_{};
    YardHistory history_;
    SeedTable seeds_{};
    GridPoint current_ = startingPatch;
    GameRandom random_, redPlacementRandom_;
    bool houseForSale_{}, automatic_{};
    std::array<std::array<Flight, 2>, patchCount> flights_{};
    unsigned turns_{};
    CampaignOutcome outcome_ = CampaignOutcome::InProgress;
    bool foundingQueen_ = true;
    [[nodiscard]] Flight &flight(bool red) noexcept { return flights_[index(current_.x, current_.y)][red]; }
    [[nodiscard]] const Flight &flight(bool red) const noexcept {
        return flights_[index(current_.x, current_.y)][red];
    }
    [[nodiscard]] bool canPlaceQueenAt(GridPoint origin, GridPoint at) const noexcept;
    [[nodiscard]] std::optional<GridPoint> blackLandingSite(GridPoint origin,
                                                           std::span<const bool> proposed = {}) const noexcept;
    [[nodiscard]] std::optional<GridPoint> redLandingSite(GridPoint origin, GridPoint preferred,
                                                         std::span<const bool> proposed = {}) const noexcept;
    void changePopulation(YardPatch &patch, bool red, int population) noexcept;
    bool startFlight(Flight &flight, int breeders, bool queenAlive) noexcept;
    static void maintainFlight(Flight &flight) noexcept;
    void evaluateOutcome(bool founderAlive, bool refresh);
    void settleFlights(const Settlement &settle, bool refresh);
};

enum class ExperimentalTool : std::uint8_t {
    Barrier,
    Dig,
    BlackAnt,
    RedAnt,
    Food,
    BlackHomeScent,
    BlackFoodScent,
    RedHomeScent,
    RedFoodScent,
    AlarmScent,
    Insecticide,
    Pebbles,
    FoodPatch
};

} // namespace antcolonysim
