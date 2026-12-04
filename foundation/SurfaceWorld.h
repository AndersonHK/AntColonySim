#pragma once
#include "DistanceField.h"
#include "GameRandom.h"
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace antcolonysim {
class DosSimSave;
class SnapshotReader;
class SnapshotWriter;

class SurfaceWorld {
  public:
    static constexpr int width = 128;
    static constexpr int height = 64;
    static constexpr int nestColumns = width / 2;
    static constexpr int surfaceX(bool red, int column) { return (red ? nestColumns : 0) + column; }
    explicit SurfaceWorld(std::uint16_t seed, int houseLayout = -1);
    void readDos(const DosSimSave &save);
    void writeDos(DosSimSave &save) const;
    void readSnapshot(SnapshotReader &reader);
    void writeSnapshot(SnapshotWriter &writer) const;
    [[nodiscard]] std::uint8_t tile(int x, int y) const {
        return ground_.at(x).at(y);
    }
    [[nodiscard]] std::uint8_t life(int x, int y) const {
        return life_.at(x).at(y);
    }
    [[nodiscard]] std::uint8_t broodAt(int x, int y) const {
        return brood_.at(x).at(y);
    }
    [[nodiscard]] std::uint16_t randomState() const {
        return random_.state();
    }
    [[nodiscard]] bool house() const noexcept {
        return house_;
    }
    [[nodiscard]] int dropDirection() const noexcept {
        return dropDirection_;
    }
    [[nodiscard]] bool bareFloor(int x, int y) const noexcept;
    [[nodiscard]] bool walkable(int x, int y) const noexcept;
    [[nodiscard]] bool antWalkable(int x, int y) const noexcept;
    [[nodiscard]] bool isEntrance(int x, int y) const noexcept;
    [[nodiscard]] int foodAt(int x, int y) const noexcept;
    [[nodiscard]] GameRandom &random() {
        return random_;
    }
    void advanceSowBugs();
    void populateStartingAnts(int black = 1, int red = 1);
    bool placeEntrance(bool red, int nestColumn);
    bool placeStartingEntrance(bool red, int nestColumn);
    bool placeDugEntrance(bool red, int nestColumn);
    bool placeEntranceAt(bool red, int x, int y);
    bool paintBarrier(int x, int y, bool erase, bool pebble = false);
    bool editFood(int x, int y, bool erase);
    bool foundingSiteClear(bool red, int x, int y) const noexcept;
    [[nodiscard]] std::optional<GridPoint> entrance(bool red, int nestColumn) const;
    [[nodiscard]] std::optional<int> entranceColumnAt(bool red, GridPoint hole) const noexcept;
    [[nodiscard]] int entranceX(bool red, int nestColumn) const;
    [[nodiscard]] int lastEntranceColumn(bool red) const;
    [[nodiscard]] bool takeFood(int x, int y);
    [[nodiscard]] bool putFood(int x, int y);
    [[nodiscard]] int foodUnits() const noexcept {
        return foodUnits_;
    }
    [[nodiscard]] unsigned terrainRevision() const noexcept {
        return terrainRevision_;
    }
    void setPitFrame(int x, int y, int frame);
    void setAnt(int x, int y, std::uint8_t value) {
        life_.at(x).at(y) = value;
    }
    void moveYellowMarker(int x, int y, bool present);
    void placeStartingFood(std::span<const std::uint8_t> sineTable);
    void replenishFood(std::span<const std::uint8_t> sineTable);

  private:
    class YardBuilder;
    friend class ColonySimulation;
    friend class Nest;
    struct Position {
        int x{}, y{};
    };
    struct FoodPlacement {
        Position at;
        std::uint8_t tile;
    };
    struct SowBug {
        Position position;
        int direction{};
        std::uint8_t ground{};
    };
    std::array<std::array<std::uint8_t, height>, width> ground_{};
    std::array<std::array<std::uint8_t, height>, width> life_{};
    std::array<std::array<std::uint8_t, height>, width> brood_{};
    std::array<std::array<std::uint8_t, height>, width> barrierUnderlay_{};
    std::array<SowBug, 3> bugs_{};
    std::array<std::array<GridPoint, nestColumns>, 2> entrances_{};
    std::array<int, 2> lastEntranceColumns_{};
    GameRandom random_;
    int foodUnits_{};
    unsigned terrainRevision_{};
    bool house_{};
    int dropDirection_{};
    void scatterFood(std::span<const std::uint8_t> sineTable, bool initial);
    int draw(int limit) {
        return random_.draw(limit);
    }
    bool clear(Position at) const;
    bool sowBugOccupies(Position at) const noexcept;
    [[nodiscard]] int foodUnitsForTile(std::uint8_t tile) const noexcept;
    [[nodiscard]] std::optional<FoodPlacement> foodPlacement(int x, int y) const;
    void placeFood(FoodPlacement placement);
    static int houseDropDirection(int layout);
    void buildHouse(int layout);
    void restoreDosGround(int x, int y, std::uint8_t ground);
    void buildYard();
    [[nodiscard]] bool entranceFootprintClear(int x, int y) const noexcept;
    [[nodiscard]] bool entranceRowRecoverable(int nestColumn, GridPoint mouth) const noexcept;
    bool placeMappedEntrance(bool red, int column, bool allowCrowded);
    bool tryPlaceMound(bool red, int column, GridPoint mouth, bool allowCrowded);
    void stampEntrance(bool red, int column, GridPoint mouth);
};
} // namespace antcolonysim
