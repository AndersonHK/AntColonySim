#pragma once
#include "Scenario.h"
#include "GameRandom.h"
#include "YardActorData.h"
#include <array>
#include <optional>
namespace antcolonysim {
class ColonySimulation;
class SurfaceWorld;
struct YardTables;
struct YardSprite {
    GridPoint at;
    int picture{};
};
class YardLife {
  public:
    explicit YardLife(std::uint16_t seed, std::optional<YardActorData> data = std::nullopt,
                     std::optional<GridPoint> swarmAnchor = std::nullopt);
    void readDos(const DosSimSave &save);
    void writeDos(DosSimSave &save) const;
    void step(GridPoint patch, GameMode mode, bool sold, bool indoor, SurfaceWorld &surface,
              ColonySimulation &colony, YardCampaign &campaign);
    void resetPatch() noexcept;
    bool raining() const noexcept {
        return rainTurns_ > 0;
    }
    int waterTable() const noexcept {
        return waterTable_;
    }
    unsigned turn() const noexcept {
        return turn_;
    }
    int surfaceTile(int x, int y, int original) const noexcept;
    std::array<YardSprite, 6> sprites(bool houseView) const;
    std::optional<GridPoint> foot() const {
        return foot_;
    }
    unsigned rainSounds() const noexcept {
        return rainSounds_;
    }
    int footDirection() const {
        return humanDir_;
    }
    bool alternateFoot() const {
        return leftFoot_;
    }
    const auto &drops() const {
        return drops_;
    }

  private:
    using Outdoor = YardActivity;
    YardActorData actorData_;
    GridPoint swarmAnchor_;
    bool importedActors_;
    GameRandom random_, weather_;
    CrtRandom15 rainLocations_;
    unsigned turn_{}, rainSounds_{};
    int rainTurns_{}, waterTable_{64};
    struct Drop {
        int x{}, y{}, frame{-1};
    };
    std::array<Drop, 100> drops_{};
    std::array<std::uint8_t, 128 * 64> wetTiles_{};
    struct Dog {
        GridPoint at{};
        int direction{}, turnDelay{}, frame{};
        void step(unsigned turn, GridPoint human, bool humanInside, bool catActive,
                  GameRandom &random, const YardTables &art,
                  const std::array<GridPoint, 6> &stride);
    } dog_;
    struct Cat {
        enum class Motion { Absent = 0, Patrol = 1, Watch = 2, Flee = 3 };
        GridPoint at{};
        int direction{}, cycle{}, frame{};
        unsigned nextArrival{};
        Motion motion{Motion::Absent};
        bool active() const noexcept { return motion != Motion::Absent; }
        void step(unsigned turn, const Dog &dog, bool humanOutside, GameRandom &random,
                  const YardActorData::Start &start);
    } cat_;
    struct Bird {
        enum class Flight { Absent = 0, Approach = 1, Depart = 2 };
        GridPoint at{}, goal{};
        int frame{};
        unsigned nextArrival{};
        Flight flight{Flight::Absent};
        bool active() const noexcept { return flight != Flight::Absent; }
        void step(unsigned turn, GridPoint current, GridPoint swarmAnchor, YardCampaign &yard,
                  GameRandom &random);
    } bird_;
    GridPoint human_{};
    int node_{}, nodeFrame_{}, humanFrame_{}, humanDir_{}, humanTurn_{}, stand_{};
    Outdoor outdoor_{Outdoor::Hidden};
    bool mowing_{}, leftFoot_{}, sold_{};
    bool clearImportedRain_{};
    GridPoint lastMow_{}, mowerAt_{};
    std::array<unsigned, 12> grass_{};
    std::optional<GridPoint> foot_;
    void advanceHuman(GridPoint, GameMode, ColonySimulation &, YardCampaign &);
    void advanceOutdoorItinerary(GridPoint at, GameMode mode);
    void advancePets(GridPoint, YardCampaign &);
    void advanceRain(bool, SurfaceWorld &, ColonySimulation &);
    int mowDirection(GridPoint);
};
} // namespace antcolonysim
