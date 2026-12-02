#pragma once

#include "DistanceField.h"
#include "PatchSeeds.h"
#include "GameRandom.h"
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace antcolonysim {

class DosSimSave;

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

class YardCampaign {
  public:
    static constexpr int width = 12, height = 16;
    static constexpr GridPoint startingPatch{11, 8};
    using SeedTable = std::array<std::uint16_t, width * height>;
    static constexpr unsigned matingTurns = 200;
    explicit YardCampaign(std::uint16_t seed);
    explicit YardCampaign(SeedTable seeds);
    void readDos(const DosSimSave &save);
    void writeDos(DosSimSave &save) const;
    [[nodiscard]] static bool contains(int x, int y) noexcept;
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
        return blackFlight_.queens;
    }
    [[nodiscard]] unsigned swarmTurns() const noexcept {
        return blackFlight_.turns;
    }
    [[nodiscard]] unsigned redQueens() const noexcept {
        return redFlight_.queens;
    }
    [[nodiscard]] unsigned redFlightSize() const noexcept {
        return redFlight_.swarm;
    }
    [[nodiscard]] unsigned redSwarmTurns() const noexcept {
        return redFlight_.turns;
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
    void advanceSwarm() noexcept;
    bool houseSold() const noexcept {
        return houseForSale_;
    }
    void mow(GridPoint at) {
        auto &patch = patches_.at(index(at.x, at.y));
        changePopulation(patch, false, patch.black - patch.black / 4);
        changePopulation(patch, true, patch.red - patch.red / 4);
    }
    void birdTakesQueens() noexcept;
    unsigned flightSize() const noexcept {
        return blackFlight_.swarm;
    }
    void addFlight(unsigned swarm, unsigned queens) noexcept {
        blackFlight_.swarm = swarm;
        blackFlight_.queens += queens;
    }
    void addRedFlight(unsigned swarm, unsigned queens) noexcept {
        redFlight_.swarm = swarm;
        redFlight_.queens += queens;
    }
    bool automatic() const noexcept {
        return automatic_;
    }
    void setAutomatic(bool enabled) noexcept {
        automatic_ = enabled;
    }
    void storeQueens(unsigned count) noexcept {
        blackFlight_.queens += count;
    }
    bool placeQueen(int x, int y) noexcept;
    void placeAutomaticQueens() noexcept;
    [[nodiscard]] bool canTransfer(int x, int y) const noexcept;
    void transfer(int x, int y) noexcept;
    void advance(int black, int red, bool founderAlive);

  private:
    struct Flight {
        unsigned queens{}, swarm{}, turns{}, delay{};
    };
    static constexpr int maxPopulation = 250;
    static constexpr int queenPlacementRadius = 3;
    std::array<YardPatch, width * height> patches_{};
    YardHistory history_;
    SeedTable seeds_{};
    GridPoint current_ = startingPatch;
    GameRandom random_, redPlacementRandom_;
    bool houseForSale_{}, automatic_{};
    Flight blackFlight_, redFlight_;
    unsigned turns_{};
    CampaignOutcome outcome_ = CampaignOutcome::InProgress;
    bool foundingQueen_ = true;
    [[nodiscard]] static std::size_t index(int x, int y) noexcept;
    [[nodiscard]] bool canPlaceQueenAt(GridPoint at) const noexcept;
    [[nodiscard]] std::optional<GridPoint> redLandingSite(GridPoint origin, GridPoint preferred) const noexcept;
    void changePopulation(YardPatch &patch, bool red, int population) noexcept;
    bool startFlight(Flight &flight, int breeders, bool queenAlive) noexcept;
    static void maintainFlight(Flight &flight) noexcept;
    void evolveRedFlight();
    void evolve();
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
