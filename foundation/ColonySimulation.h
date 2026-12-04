#pragma once
#include "DistanceField.h"
#include "Caterpillar.h"
#include "AntCombat.h"
#include "Predator.h"
#include "Nest.h"
#include "Organisms.h"
#include "RaidPolicy.h"
#include "Scenario.h"
#include "SurfaceScentField.h"
#include "SurfaceWorld.h"
#include <array>
#include <utility>
#include <vector>

namespace antcolonysim {
class DosSimSave;
class SnapshotReader;
class SnapshotWriter;
enum class AntCorpse : std::uint8_t { None, Black, Red, Yellow };
[[nodiscard]] constexpr int corpsePoseAt(GridPoint at) noexcept {
    return (at.x + at.y) & 3;
}
enum class HazardCause { Flood, Foot, Mower };
struct HazardArea {
    int x{}, y{}, width{}, height{};
};
struct HazardOutcome {
    unsigned adults{}, brood{}, food{};
    bool player{};
};

struct ColonyCensus {
    int workers{}, soldiers{}, breeders{}, eggs{}, food{};
    std::uint16_t queenReserve = Nourishment::maximumReserve; // Q8.8
    bool queenAlive{true};
    unsigned depositDepthSum{}, deepestDeposit{}, dugTiles{}, madeEntrances{};
    unsigned pickedUp{}, delivered{}, eaten{}, surfaceMeals{}, laid{}, hatched{}, fightsWon{}, casualties{},
        raids{}, shared{};
    unsigned queenRationsFetched{}, queenMeals{};
    int maleBreeders{}, newQueens{};
    int carriedBrood{};
    unsigned broodRelocations{}, broodLost{};
    int adults() const {
        return workers + soldiers + breeders + (queenAlive ? 1 : 0);
    }
};
class ColonySimulation {
  public:
    ColonySimulation(SurfaceWorld &surface, Nest &nest, std::vector<std::uint8_t> sineTable,
                     GameMode mode = GameMode::Quick, bool caterpillars = false,
                     std::optional<RaidPolicy> raidPolicy = {}, bool redOpening = false);
    ColonySimulation(const ColonySimulation &) = delete;
    ColonySimulation &operator=(const ColonySimulation &) = delete;
    void step();
    Nest::StepResult stepPlayer();
    void readDos(const DosSimSave &save);
    void writeDos(DosSimSave &save) const;
    // Restore into a colony with the saved session's mode, sine table and raid policy.
    void writeSnapshot(SnapshotWriter &writer) const;
    void readSnapshot(SnapshotReader &reader);
    void rebuildDosRoutes();
    bool wetSurfaceCell(GridPoint at, unsigned homeLoss = 40) noexcept;
    [[nodiscard]] SurfaceScentField::Concentration alarmScent(GridPoint at) const noexcept;
    HazardOutcome setFloodDepth(int leastFloodedRow);
    HazardOutcome strikeSurface(HazardArea area, HazardCause cause);
    bool activateQueen(Nest::Colony side);
    bool settleQueen(Nest::Colony side, const YardFounder &founder);
    void initializeYardPopulation(Nest::Colony side, int adults);
    enum class PlayerBody { None, Brood, Living };
    bool takePlayerControl();
    void releasePlayerControl();
    bool addAnt(GridPoint at, bool inside, Nest::Colony physical, Nest::Colony side);
    bool removeAnt(GridPoint at, bool inside, Nest::Colony physical);
    bool editScent(GridPoint at, unsigned channel, bool erase);
    [[nodiscard]] bool breederFlightReady(Nest::Colony side, unsigned swarm) const;
    unsigned flyBreeders(Nest::Colony side, unsigned recruitmentTurns, unsigned &swarm,
                         std::vector<YardFounder> *departures = nullptr);
    unsigned flyBreeders(unsigned recruitmentTurns, unsigned &swarm) {
        return flyBreeders(Nest::Colony::Black, recruitmentTurns, swarm);
    }
    [[nodiscard]] const Caterpillar *caterpillar() const noexcept {
        const auto &body = caterpillarActor_->body;
        return body && body->alive() ? &*body : nullptr;
    }
    bool targetCaterpillar(GridPoint point);
    void clearCaterpillarTarget() noexcept {
        caterpillarActor_->hunted = false;
    }
    bool strikeCaterpillar(GridPoint point);
    static constexpr std::uint8_t caterpillarMarker = 0xfe;
    struct RaidCrossing {
        GridPoint mouth{}, landing{}, surface{};
        CombatantId ant{};
        bool loaded{};
    };
    struct RaidSupply {
        GridPoint tile{};
        CombatantId ant{};
    };
    enum class PlayerDeathCause { Battle, Starvation, Spider, Pit, Flood, Foot, Mower };
    struct PlayerDeath {
        CombatPosition at;
        PlayerDeathCause cause;
        int bodyType;
    };
    struct Encounter {
        unsigned fights{}, yellowFights{}, deaths{}, rebirths{}, shared{}, amount{}, refused{};
        unsigned caught{}, yellowPitCaptures{}, playerBattleDeaths{}, playerStarvations{},
            yellowSpiderCaptures{}, spiderMoves{}, spiderPursuits{}, spiderEating{};
        unsigned mobileAntStarvations{}, mobileCargoMeals{};
        bool gave{};
        unsigned donorBefore{}, donorAfter{}, receiverBefore{}, receiverAfter{}, raidEntries{};
        unsigned blackRaidEntries{};
        RaidCrossing lastBlackRaidEntry{};
        GridPoint raidHole{}, raidLanding{};
        unsigned raidWithdrawals{}, raidReturns{}, raidThefts{}, raidDeposits{}, raidCargoLost{};
        RaidCrossing lastRaidWithdrawal{}, lastRaidReturn{};
        RaidSupply lastRaidTheft{}, lastRaidDeposit{};
        CombatPosition lastVictim{}, lastCaptured{};
        CombatantId lastVictimId{}, lastCapturedId{};
        unsigned hazardPlayerDeaths{};
        std::optional<HazardCause> lastPlayerHazard;
        CombatPosition playerHazardAt{};
        [[nodiscard]] unsigned playerDeaths() const noexcept {
            return yellowPitCaptures + yellowSpiderCaptures + playerBattleDeaths +
                   playerStarvations + hazardPlayerDeaths;
        }
    };
    const Encounter &encounters() const {
        return encounters_;
    }
    [[nodiscard]] const std::optional<PlayerDeath> &latestPlayerDeath() const noexcept {
        return latestPlayerDeath_;
    }
    [[nodiscard]] bool rebornFromBrood() const noexcept { return rebornFromBrood_; }
    std::optional<GridPoint> nearestAnt(bool enemy, bool offer = false) const;
    bool chooseAnt(int x, int y, bool inside, Nest::Colony plane, bool offer);
    void cancelInteraction() {
        interaction_.reset();
    }
    bool fightingPlayer() const;
    PredatorState spider() const {
        return spiderActor_->model.state();
    }
    bool spiderEnabled() const noexcept {
        return spiderActor_->enabled;
    }
    [[nodiscard]] std::vector<OrganismPose> organismPoses() const { return wildlife_.describe(); }
    [[nodiscard]] std::vector<OrganismRecord> organismState() const { return wildlife_.snapshot(); }
    unsigned yellowHealth() const {
        return nest_.nourishment().health();
    }
    bool fightingAt(int x, int y, bool inside, Nest::Colony plane) const;
    void depositAlarm(GridPoint at);
    void playerFoodStep(bool fresh);
    void playerMoved() {
        nest_.nourishment().successfulStep();
    }
    [[nodiscard]] bool playerAlive() const noexcept {
        return nest_.playerActive() && !defeatedPlayer_;
    }
    bool playerDefeated() const {
        return !colonies_[0].census.queenAlive && defeatedPlayer_;
    }
    [[nodiscard]] int countedAdults(Nest::Colony side) const {
        return colonies_[index(side)].populationSnapshot;
    }
    [[nodiscard]] const ColonyCensus &census(Nest::Colony c) const {
        return colonies_[index(c)].census;
    }
    [[nodiscard]] std::optional<int> carriedBroodStage(Nest::Colony side, GridPoint at) const;
    [[nodiscard]] unsigned groundBroodAt(Nest::Colony side, GridPoint at) const;
    static constexpr std::uint16_t corpseLifetimeTurns = 512;
    struct CorpseAppearance {
        AntCorpse color = AntCorpse::None;
        std::uint8_t pose{};
    };
    [[nodiscard]] std::optional<CorpseAppearance> corpseAppearanceAt(CombatPosition at) const noexcept;
    [[nodiscard]] std::optional<AntCorpse> corpseAt(CombatPosition at) const noexcept;
    void synchronizeNestFood(Nest::Colony side, bool playerAte = false) {
        auto &census = colonies_[index(side)].census;
        census.food = nest_.foodUnits(side);
        census.eaten += playerAte ? 1u : 0u;
    }
    [[nodiscard]] GridPoint queen(Nest::Colony c) const {
        return colonies_[index(c)].head;
    }
    [[nodiscard]] unsigned turns() const {
        return turns_;
    }
    using Weights = std::array<int, 3>;
    bool automaticNursing() const noexcept {
        return automaticNursing_;
    }
    void setAllocation(bool caste, Weights weights, bool automatic = false);
    [[nodiscard]] Weights allocation(bool caste) const {
        return caste ? casteWeights_ : taskWeights_;
    }
    [[nodiscard]] const std::array<std::array<int, 10>, 120> &history() const {
        return history_;
    }
    static constexpr std::size_t blackQueenReserveHistoryColumn = 4;
    static constexpr std::size_t redQueenReserveHistoryColumn = 5;
    [[nodiscard]] static constexpr bool isQueenReserveHistoryColumn(std::size_t column) noexcept {
        return column == blackQueenReserveHistoryColumn || column == redQueenReserveHistoryColumn;
    }
    [[nodiscard]] unsigned historySamples() const {
        return samples_;
    }
    [[nodiscard]] SurfaceScentField::Concentration scent(Nest::Colony colony, bool food, int x, int y) const {
        return colonies_[index(colony)].scent[food ? 1 : 0].sample({x, y});
    }

  private:
    template <class Archive, class Self> static void transferSnapshot(Archive &archive, Self &self);
    enum class RaidPhase { Idle, Advancing, Returning, Delivering };
    enum class DigTask { Grow, Yield, Escape };
    struct WorkerDig {
        GridDirection direction;
        DigTask task;
    };
    static constexpr SurfaceScentField::Concentration trailStartingCharge = 400;
    static constexpr SurfaceScentField::Concentration trailStepLoss = 2;
    struct Worker {
        GridPoint at;
        int caste{}, direction{};
        bool inside{}, carrying{};
        int nestTask{}, dutyTurns{};
        SurfaceScentField::Concentration scentStrength{};
        bool carryingDirt{};
        CombatantId id{};
        Nest::Colony nestSide{};
        RaidPhase raid = RaidPhase::Idle;
        unsigned raidWindow{};
        bool migrating{};
        bool justDroppedFlightCargo{};
        Nourishment body{};
        unsigned emptyHealthTurns{};
        std::optional<int> exitBypassDepth;
        std::optional<WorkerDig> digging{};
    };
    struct Egg {
        GridPoint at;
        int stage;
        std::optional<CombatantId> carrier{};
        std::optional<GridPoint> nurseryDrop{};
    };
    struct NurseryOpening {
        bool vacant{};
        bool spareForager{};
    };
    static constexpr bool isBreeder(int caste) noexcept {
        return caste == static_cast<int>(Nest::Caste::Male) ||
               caste == static_cast<int>(Nest::Caste::NewQueen);
    }
    static constexpr int adultBodyType(const Worker &ant) noexcept {
        // The DOS food offset on a breeder would select another caste's soil carrier.
        return ant.caste + (ant.carrying && !isBreeder(ant.caste) ? 8 : 0);
    }
    static constexpr int queenUnit = static_cast<int>(Nourishment::unitsPerPoint);
    static constexpr int queenMaximum = static_cast<int>(Nourishment::maximumHealth) * queenUnit;
    static constexpr int queenPelletReserve = queenMaximum / 20;
    static constexpr int queenMealThreshold = queenMaximum - queenPelletReserve;
    struct Colony {
        ColonyCensus census;
        bool queenEggReady{};
        GridPoint head{}, tail{};
        std::vector<Worker> ants;
        std::vector<Egg> brood;
        DistanceField home{128, 64};
        DistanceField exits{64, 64};
        DistanceField digExits{64, 64};
        int eatCount{}, populationSnapshot{1};
        std::optional<CombatantId> queenCourier;
        std::size_t nextQueenCourier{};
        int queenDirection = 2;
        std::array<SurfaceScentField, 2> scent{};
    };
    SurfaceWorld &surface_;
    Nest &nest_;
    struct Corpse {
        CorpseAppearance appearance{};
        std::uint16_t remainingTurns{};
    };
    static constexpr std::size_t surfaceCorpseCells = SurfaceWorld::width * SurfaceWorld::height;
    static constexpr std::size_t nestCorpseCells = Nest::width * Nest::height;
    std::vector<Corpse> corpses_;
    std::vector<std::size_t> activeCorpses_;
    std::vector<std::uint8_t> sine_;
    std::array<Colony, 2> colonies_;
    std::vector<std::uint8_t> passable_;
    std::vector<GridPoint> targets_;
    DistanceField blackRaidRoute_{Nest::width, Nest::height};
    unsigned refreshBlackRaidRoute_{};
    unsigned revision_{}, turns_{}, cycle_{}, samples_{};
    CombatantId nextId_ = 4, playerId_ = 1;
    SurfaceScentField::Concentration playerFoodScent_{};
    GameRandom battleRandom_;
    int redStrategy_ = 1, attackTurns_{};
    unsigned raidWindow_{};
    void selectRedStrategy();
    AntCombat battles_;
    std::vector<Combatant> observers_;
    std::vector<std::uint16_t> sharingDonors_;
    enum class QueenSegment { Head, Abdomen };
    struct Interaction {
        CombatantId id;
        bool offer;
        std::optional<CombatPosition> lastDestination;
        std::optional<QueenSegment> queenSegment;
    };
    std::optional<Interaction> interaction_;
    struct DormantDosLife {
        GridPoint at;
        std::size_t plane;
        int type, mode, status;
    };
    // Legacy life with no active native model keeps its DOS record and visual occupancy.
    std::vector<DormantDosLife> dormantDosLife_;
    // Brood carried out of its home nest stays at its current stage until returned.
    struct DisplacedEgg {
        GridPoint at;
        CombatPlane plane;
        Nest::CarriedEgg egg;
        int mode = -1, status = 0; // Preserve imported life-record attributes.
    };
    std::vector<DisplacedEgg> displacedBrood_;
    void placeDisplacedEgg(GridPoint at, CombatPlane plane, Nest::CarriedEgg egg);
    Encounter encounters_;
    unsigned emptyHealthTurns_{};
    bool defeatedPlayer_{};
    // Desktop cues are reconstructed from new encounters after loading a snapshot.
    std::optional<PlayerDeath> latestPlayerDeath_;
    bool rebornFromBrood_{};
    GameMode mode_;
    std::optional<RaidPolicy> raidPolicy_;
    SurfaceScentField alarmScent_{};
    int nextFeed_{1};
    bool automaticNursing_ = true;
    Weights taskWeights_{60, 20, 20}, casteWeights_{60, 40, 0};
    std::array<std::array<int, 10>, 120> history_{};
    static std::size_t index(Nest::Colony c) {
        return c == Nest::Colony::Black ? 0u : 1u;
    }
    void strengthenRedOpening();
    void rebuildSurfaceRoutes();
    void rebuildNestRoutes(Colony &group, Nest::Colony c);
    void work(Colony &group, Nest::Colony side, Worker &ant, NurseryOpening &nursery);
    [[nodiscard]] NurseryOpening nurseryVacancy(const Colony &group, Nest::Colony side,
                                                std::optional<CombatantId> courier) const;
    bool nurseBrood(Colony &group, Nest::Colony side, Worker &ant);
    [[nodiscard]] bool hasBroodCargo(const Colony &group, CombatantId carrier) const;
    bool unloadForFlight(Colony &group, Nest::Colony side, Worker &ant);
    unsigned loseCarriedBrood(Colony &group, CombatantId carrier);
    void clearWorker(Colony &group, const Worker &ant);
    void removeStarvedWorkers(Colony &group, Nest::Colony side);
    static std::size_t corpseCell(CombatPosition at) noexcept;
    void leaveCorpse(CombatPosition at, AntCorpse corpse);
    void leaveCorpse(CombatPosition at, CorpseAppearance appearance);
    void decayCorpses();
    void readDosCorpses();
    void defeatPlayer(PlayerDeathCause cause, CombatPosition at) noexcept;
    PlayerBody findPlayerBody();
    void normalizePlayerMarkers();
    void reproduce(Colony &group, Nest::Colony c);
    void matureBrood(Colony &group, Nest::Colony side);
    [[nodiscard]] std::optional<GridPoint> hatchSite(GridPoint layingSite, Nest::Colony side) const;
    [[nodiscard]] std::optional<CombatantId> advanceQueenCare(Colony &group, Nest::Colony side);
    [[nodiscard]] bool provisionQueen(Colony &group, Nest::Colony side, Worker &ant);
    [[nodiscard]] bool eatQueenLocalFood(Colony &group, Nest::Colony side);
    [[nodiscard]] bool offerQueenRation(Colony &group, Nest::Colony side);
    [[nodiscard]] bool seekQueenFood(Colony &group, Nest::Colony side);
    [[nodiscard]] bool queenCanEnter(const Colony &group, Nest::Colony side, GridPoint cell) const;
    void stepQueen(Colony &group, Nest::Colony side, GridDirection heading);
    static void recordQueenMeal(Colony &group) noexcept;
    static void setQueenReserve(Colony &group, int reserve) noexcept;
    bool renewQueen(Colony &group, Nest::Colony side);
    void layBrood(Colony &group, Nest::Colony side, bool queenMoved);
    void count(Colony &group, Nest::Colony c);
    bool feed(Colony &group, Nest::Colony c, Worker &ant, GridPoint position);
    void move(Worker &ant, Nest::Colony c, GridPoint to, bool inside, int direction,
              std::optional<Nest::Colony> destinationNest = {});
    static AntCombatRules fightRules();
    struct Fight {
        CombatPosition at;
        CombatantId host{}, guest{};
        CombatPosition guestOrigin;
    };
    std::vector<Fight> fights_;
    [[nodiscard]] bool queenCombatLocked(Nest::Colony side) const;
    void joinFight(Combatant &first, Combatant &second, CombatPosition at);
    void releaseFight(CombatantId removed);
    struct SpiderOrganism final : Organism {
        explicit SpiderOrganism(ColonySimulation &owner) : patch(owner) {}
        void step(PatchTurn &) override;
        void describe(SceneWriter &scene) const override;
        std::vector<std::int64_t> encode() const override;
        bool decode(std::span<const std::int64_t> fields);

        ColonySimulation &patch;
        Predator model{{64, 32}, GridDirection::North, {20, 4, 32, 2, 8}};
        GameRandom random{0x3751};
        bool enabled = true;
    };
    struct CaterpillarOrganism final : Organism {
        explicit CaterpillarOrganism(ColonySimulation &owner) : patch(owner) {}
        void step(PatchTurn &) override;
        void describe(SceneWriter &scene) const override;
        std::vector<std::int64_t> encode() const override;
        bool decode(std::span<const std::int64_t> fields);

        ColonySimulation &patch;
        std::optional<Caterpillar> body;
        GameRandom random{1};
        bool hunted{};
    };
    OrganismRegistry wildlife_;
    SpiderOrganism *spiderActor_{};
    CaterpillarOrganism *caterpillarActor_{};
    unsigned redDepartureGrace_ = YardCampaign::matingTurns;
    void writeWildlifeSnapshot(SnapshotWriter &writer) const;
    void readWildlifeSnapshot(SnapshotReader &reader);
    unsigned flyRedBreeders(unsigned recruitmentTurns, unsigned &swarm,
                            std::vector<YardFounder> *departures);
    std::vector<PredatorPrey> prey_;
    struct LionState {
        int frame{}, remaining{};
        bool closing{};
    };
    GameRandom pitRandom_{0xa723};
    std::vector<LionState> lionState_;
    std::vector<GridPoint> pits_;
    std::optional<std::uint32_t> huntAtPit();
    void registerWildlife();
    void hunt();
    void recordHazardDeath(CombatantId id, CombatPosition at);
    bool defeatByHazard(HazardCause cause);
    void spawnCaterpillar();
    void readDosCaterpillar(const DosSimSave &save);
    void writeDosCaterpillar(DosSimSave &save) const;
    void advanceCaterpillar();
    void markCaterpillar(bool placed);
    void advanceEncounters();
    [[nodiscard]] std::optional<std::pair<GridPoint, GridDirection>> exitTile(Nest::Colony,
                                                                              int column) const;
    [[nodiscard]] std::optional<GridDirection> workerExitStep(
        const Colony &, Nest::Colony, Worker &, std::span<const GridDirection>) const;
    void yieldEntrance(Colony &, Nest::Colony, Worker &inbound);
    void exchangeTunnelCells(Worker &first, Worker &second, Nest::Colony, GridDirection);
    [[nodiscard]] bool passIdleBreeder(Colony &, Nest::Colony, Worker &outbound);
    void surfaceForage(Colony &, Nest::Colony, Worker &,
                       std::optional<Nest::Colony> entranceSide = {});
    void growNest(Colony &, Nest::Colony, Worker &);
    bool digWorkerStep(Colony &, Nest::Colony, Worker &, GridDirection, DigTask);
    bool continueWorkerDig(Colony &, Nest::Colony, Worker &);
    void assignWorkerJob(Nest::Colony side, Worker &ant, bool foodDeposit = false);
    bool expireWorkerJob(Nest::Colony side, Worker &ant);
    [[nodiscard]] bool hasGroundBrood(Nest::Colony side, GridPoint at) const;
    [[nodiscard]] bool canLayAt(Nest::Colony side, GridPoint at, const Colony *movingQueen = nullptr) const;
    bool moveQueenForLaying(Colony &, Nest::Colony);
    void approachActors();
    [[nodiscard]] std::optional<GridPoint> raidLanding(GridPoint at, Nest::Colony target) const;
    bool patrolForRaid(Colony &, Worker &);
    void rebuildBlackRaidRoute();
    void advanceRaider(Worker &, Nest::Colony);
    void loseRaidCargo(const Worker &ant);
    bool exchange(Worker &, bool offer);
    [[nodiscard]] bool canTargetQueen(Nest::Colony side) const;
    void shareWithHungryNestmates(Colony &, Nest::Colony);
    void newWorker(Colony &, Nest::Colony, GridPoint, int caste, int direction, bool inside);
    Worker *findWorker(CombatantId id, Nest::Colony &owner);
    std::uint8_t occupant(GridPoint p, bool inside, Nest::Colony c) const;
    void mark(GridPoint p, bool inside, Nest::Colony c, std::uint8_t type);
};
} // namespace antcolonysim
