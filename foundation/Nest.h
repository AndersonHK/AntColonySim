#pragma once
#include "Nourishment.h"

#include <array>
#include <utility>
#include <cstdint>
#include <optional>

namespace antcolonysim {

class SurfaceWorld;
class ColonySimulation;
class DosSimSave;
class SnapshotReader;
class SnapshotWriter;

class Nest {
  public:
    enum class Colony { Black, Red };
    enum class Caste : std::uint8_t {
        Egg,
        Worker = 0x10,
        Male = 0x20,
        Soldier = 0x30,
        NewQueen = 0x40,
        Queen = 0x60
    };
    enum class StepResult { Idle, Moved, Turned, Digging, Dug, Rejected, FoodHandled, BroodHandled };

    struct Ant {
        int x;
        int y;
        int direction;
        Colony colony;
        bool underground = true;
        bool carryingFood = false;
    };
    struct Start {
        int black = 1, red = 1;
        bool player = true;
        int houseLayout = -1;
    };

    static constexpr int width = 64;
    static constexpr int height = 64;
    explicit Nest(SurfaceWorld &surface);
    Nest(SurfaceWorld &surface, Start start);
    void readDos(const DosSimSave &save);
    void writeDos(DosSimSave &save) const;
    void readSnapshot(SnapshotReader &reader);
    void writeSnapshot(SnapshotWriter &writer) const;
    void restoreDosPlayerMarker();
    void restoreDosPlayerOrder(const DosSimSave &save);
    [[nodiscard]] std::uint8_t tile(int x, int y, Colony colony = Colony::Black) const;
    [[nodiscard]] std::uint8_t terrainTile(int x, int y, Colony colony = Colony::Black) const;
    [[nodiscard]] std::uint8_t life(int x, int y, Colony colony = Colony::Black) const;
    [[nodiscard]] std::uint8_t adultAt(int x, int y, Colony colony) const {
        return layer(colony).life.at(x).at(y);
    }
    [[nodiscard]] std::uint8_t broodAt(int x, int y, Colony colony) const {
        return layer(colony).brood.at(x).at(y);
    }
    [[nodiscard]] bool flooded(int y) const noexcept {
        return y >= waterTable_ && y < height;
    }
    [[nodiscard]] int waterTable() const noexcept {
        return waterTable_;
    }
    [[nodiscard]] Ant yellow() const noexcept {
        return {yellow_.x, yellow_.y, yellow_.direction, yellow_.colony,
                yellow_.underground, body_.hasWholeRation()};
    }
    [[nodiscard]] Caste controlledCaste() const noexcept {
        return controlledCaste_;
    }
    [[nodiscard]] int controlledType() const noexcept;
    void setHungerSetpoint(unsigned value) {
        hungerSetpoint_ = std::min(value, 100u);
    }
    bool wantsFood() const {
        return !body_.aboveHealth(hungerSetpoint_) ||
               body_.wantsFood(Nourishment::urgentHungerThreshold);
    }
    unsigned hungerSetpoint() const {
        return hungerSetpoint_;
    }
    unsigned takeMealSurplus() noexcept {
        return std::exchange(yellowMealSurplus_, 0u);
    }
    bool takePlayerNestMeal() noexcept {
        return std::exchange(playerNestMeal_, false);
    }
    Nourishment &nourishment() {
        return body_;
    }
    const Nourishment &nourishment() const {
        return body_;
    }
    void stop() {
        command_.reset();
        travel_.reset();
    }
    bool rebirth();
    bool digFoundingHole();
    bool commandFoundingHole(int x, int y) noexcept;
    bool startBrood();
    bool editTunnel(int x, int y, Colony colony, bool fill);
    [[nodiscard]] bool playerActive() const noexcept {
        return playerActive_;
    }
    bool hasOrder() const {
        return command_.has_value() || travel_.has_value();
    }

    bool command(int x, int y, bool alternate = false) noexcept;
    bool commandInView(int x, int y, bool alternate, bool underground, Colony colony);
    bool holdEggDropMove() noexcept;
    void releaseEggDropMove(bool cancel) noexcept;
    StepResult step();
    void setAnt(int x, int y, Colony colony, std::uint8_t value) {
        layer(colony).life.at(x).at(y) = value;
    }
    bool editFood(int x, int y, Colony colony, bool erase);
    bool storeFood(int x, int y, Colony colony);
    bool takeFood(int x, int y, Colony colony);
    [[nodiscard]] int foodUnits(Colony colony) const {
        return layer(colony).foodUnits;
    }
    [[nodiscard]] int excavatedCells(Colony side) const {
        return layer(side).excavated;
    }
    void excavate(int x, int y, Colony colony);

  private:
    friend class ColonySimulation;
    struct Position {
        int x;
        int y;
        bool operator==(const Position &) const = default;
    };

    using Grid = std::array<std::array<std::uint8_t, height>, width>;

    struct Layer {
        Grid ground{};
        Grid life{};  // Mobile ants and queen segments occupy space.
        Grid brood{}; // Ground brood remains visible whenever the cell has no adult.
        Grid foodUnderlay{};
        Grid firstDig{};
        int foodUnits{}, excavated{};
    };

    enum class Action { Move, Dig, Food, Brood };
    enum class DigResult { Blocked, Digging, Dug };
    struct Command {
        Position target;
        Action action;
        Position last;
        // Retain the DOS steering fields when exporting an imported pending order.
        int stepsAround = -2;
        int searchDirection = 0;
        int rotation = 0;
        unsigned blockedTicks{};
        std::optional<Position> diggingTarget{};
        bool holdArrival{};
    };
    struct TravelOrder {
        Position destination;
        Colony colony;
        bool underground;
        bool alternate;
        std::optional<Action> destinationAction{};
        bool holdArrival{};
    };
    struct Pose {
        int x{}, y{}, direction{};
        Colony colony = Colony::Black;
        bool underground = true;
    };

    SurfaceWorld &surface_;
    Layer black_;
    Layer red_;
    Pose yellow_{32, 1, 2, Colony::Black};
    Pose birthplace_{};
    Caste controlledCaste_ = Caste::Worker;
    bool carryingSoil_{};
    struct CarriedEgg {
        Colony side;
        int stage;
        std::uint8_t marker() const { return static_cast<std::uint8_t>(stage + (side == Colony::Red ? 0x80 : 0)); }
    };
    std::optional<CarriedEgg> carriedEgg_;
    int controlledEggStage_{};
    Nourishment body_{};
    unsigned yellowMealSurplus_{}, hungerSetpoint_{30};
    bool playerNestMeal_{};
    bool playerActive_ = true;
    int waterTable_ = height;
    std::optional<Command> command_;
    std::optional<TravelOrder> travel_;

    static bool valid(Position position) noexcept;
    static Position neighbor(Position from, int direction) noexcept;
    static int distanceSquared(Position first, Position second) noexcept;
    static int directionTo(Position first, Position second) noexcept;
    [[nodiscard]] Layer &layer(Colony colony) noexcept;
    [[nodiscard]] const Layer &layer(Colony colony) const noexcept;
    [[nodiscard]] std::optional<Position> chamberCenter(Colony colony) const;
    unsigned setWaterTable(int depth) noexcept;
    void clearPlayerMarker();
    void relocatePlayer(Pose destination);
    void digEstablishedNest(Colony colony, int size, int entranceColumn);
    void placeQueen(Colony colony, int entranceColumn);
    bool settleQueen(Colony colony);
    void dig(Colony colony, Position at);
    DigResult digStep(Colony colony, Position at, bool linkSurface);
    DigResult excavateWorker(Colony colony, Position at);
    void smooth(Colony colony, Position at);
    [[nodiscard]] bool canMove(Position at) const noexcept;
    [[nodiscard]] bool eggDropFloor(Position at, bool underground, Colony colony) const;
    [[nodiscard]] bool validOnCurrentPlane(Position at) const noexcept;
    [[nodiscard]] std::uint8_t terrainAt(Position at) const;
    [[nodiscard]] std::uint8_t occupantAt(Position at) const;
    [[nodiscard]] bool atGoal(Position at) const noexcept;
    [[nodiscard]] int routeHeading(Position from) const;
    [[nodiscard]] bool exitNest(int nestColumn);
    [[nodiscard]] bool enterNest(Position hole);
    [[nodiscard]] bool turnToward(Position from, Position target) noexcept;
    [[nodiscard]] bool takePlayerFood(Position from, Position target);
    [[nodiscard]] bool canStoreFood(Position at, Colony colony) const;
    [[nodiscard]] StepResult dropFood(Position from, Position target);
    [[nodiscard]] bool commandHere(Position target, bool alternate) noexcept;
    [[nodiscard]] bool routeToEntrance();
    [[nodiscard]] StepResult finishTransition(bool crossed);
};

} // namespace antcolonysim
