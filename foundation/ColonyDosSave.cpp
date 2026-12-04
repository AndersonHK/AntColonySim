#include "ColonySimulation.h"
#include "DosSimSave.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string_view>

namespace antcolonysim {
namespace {
using Side = Nest::Colony;

// A mode byte depends on the physical plane: surface 4 heads home while a resident
// in mode 4 excavates. Foreign mode 7 advances into the nest.
enum class DosMode : std::uint8_t {
    NurseOrHeadHome = 1,
    Forage = 2,
    ReturnFood = 3,
    DigOrHeadHome = 4,
    CarrySoil = 5,
    Raid = 7,
    Egg = 8,
    ResidentQueen = 9,
    BreederExit = 15,
    BreederFlight = 16,
};

enum class BodyKind : int {
    BroodCarrier = 0x08,
    Worker = 0x10,
    WorkerWithFood = 0x18,
    Male = 0x20,
    WorkerWithSoil = 0x28,
    Soldier = 0x30,
    SoldierWithFood = 0x38,
    NewQueen = 0x40,
    SoldierWithSoil = 0x48,
    QueenHead = 0x60,
    QueenTail = 0x68,
};

enum class Cargo { Empty, Food, Soil, Brood };

// Breeder types have no DOS cargo variants. A pending departure keeps its normal mode
// and uses these status values so the native loader can resume unloading it first.
constexpr int pendingBreederCargo = 0xb0;

struct LifeType {
    int raw;
    BodyKind kind() const noexcept { return static_cast<BodyKind>(raw & 0x78); }
    bool fightOverlay() const noexcept { return (raw & 0x78) >= 0x70; }
    bool brood() const noexcept { return (raw & 0x7f) >= 1 && (raw & 0x7f) <= 7; }
    Side side() const noexcept { return raw & 0x80 ? Side::Red : Side::Black; }
    int direction() const noexcept { return raw & 7; }
    int adultCaste() const noexcept {
        switch (kind()) {
        case BodyKind::BroodCarrier:
        case BodyKind::Worker:
        case BodyKind::WorkerWithFood:
        case BodyKind::WorkerWithSoil:
            return static_cast<int>(BodyKind::Worker);
        case BodyKind::Soldier:
        case BodyKind::SoldierWithFood:
        case BodyKind::SoldierWithSoil:
            return static_cast<int>(BodyKind::Soldier);
        case BodyKind::Male:
        case BodyKind::NewQueen:
            return static_cast<int>(kind());
        default:
            return 0;
        }
    }
    Cargo cargo() const noexcept {
        switch (kind()) {
        case BodyKind::WorkerWithFood:
        case BodyKind::SoldierWithFood: return Cargo::Food;
        case BodyKind::WorkerWithSoil:
        case BodyKind::SoldierWithSoil: return Cargo::Soil;
        case BodyKind::BroodCarrier: return Cargo::Brood;
        default: return Cargo::Empty;
        }
    }
};

struct LifeRecord {
    GridPoint at;
    int type;
    DosMode mode;
    int status;

    LifeType primaryType() const noexcept {
        const LifeType displayed{type}, underlay{status};
        if (displayed.fightOverlay() &&
            (underlay.adultCaste() || underlay.kind() == BodyKind::QueenHead))
            return underlay;
        return displayed;
    }
};

int adultType(int caste, Cargo cargo) noexcept {
    switch (cargo) {
    case Cargo::Brood: return static_cast<int>(BodyKind::BroodCarrier);
    case Cargo::Soil: return caste + 0x18;
    case Cargo::Food: return caste + 8;
    case Cargo::Empty: return caste;
    }
    return caste;
}

struct LifeColumns {
    std::string_view count, x, y, type, mode, status;
    int width;
    std::size_t capacity;
};

constexpr std::array columns{
    LifeColumns{"ListIndexA", "AlistX", "AlistY", "AlistT", "AlistM", "AlistS", 128, 1000},
    LifeColumns{"ListIndexB", "BlistX", "BlistY", "BlistT", "BlistM", "BlistS", 64, 500},
    LifeColumns{"ListIndexR", "RlistX", "RlistY", "RlistT", "RlistM", "RlistS", 64, 500},
};

constexpr std::array sides{Side::Black, Side::Red};
constexpr std::array historyFields{"H_BPop",  "H_RPop",  "H_BFood", "H_RFood",
                                   "H_BHeal", "H_RHeal", "H_FoodA"};
constexpr std::array foodFields{"FoodB", "FoodR"};
constexpr std::array healthFields{"HealthB", "HealthR"};
constexpr std::array eatingFields{"EatCountB", "EatCountR"};
constexpr std::array populationFields{"BpopT", "RpopT"};
constexpr std::array eatenFields{"BAntsEaten", "RAntsEaten"};
constexpr std::array expiredFields{"BAntsExpired", "RAntsExpired"};
constexpr std::array killedFields{"BAntsKilled", "RAntsKilled"};
constexpr std::array queensFields{"BlkQueens", "RedQueens"};
constexpr std::array casteFields{"CastePopB", "CastePopR"};
constexpr std::array scentFields{"PherMapBN", "PherMapBT", "PherMapRN", "PherMapRT"};

unsigned nonnegative(const DosSimSave &save, std::string_view name, std::size_t index = 0) {
    return static_cast<unsigned>(std::max(0, save.get(name, index)));
}

int dosCounter(unsigned value) {
    return static_cast<int>(
        std::min(value, static_cast<unsigned>(std::numeric_limits<int>::max())));
}

bool within(GridPoint point, int width, int firstRow = 0) {
    return point.x >= 0 && point.x < width && point.y >= firstRow && point.y < 64;
}

std::vector<LifeRecord> readLife(const DosSimSave &save, const LifeColumns &layout) {
    const auto count = save.get(layout.count);
    if (count < 0 || static_cast<std::size_t>(count) > layout.capacity)
        throw std::runtime_error("The DOS save has an invalid live-ant list count");
    const auto x = save.record(layout.x);
    const auto y = save.record(layout.y);
    const auto type = save.record(layout.type);
    const auto mode = save.record(layout.mode);
    const auto status = save.record(layout.status);
    std::vector<LifeRecord> live;
    live.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        if (!type[i] || type[i] >= 0xfe)
            continue;
        const GridPoint point{x[i], y[i]};
        if (!within(point, layout.width, layout.width == 64 ? 1 : 0))
            throw std::runtime_error("A live DOS ant lies outside its saved plane");
        live.push_back({point, type[i], static_cast<DosMode>(mode[i]), status[i]});
    }
    return live;
}

void writeLife(DosSimSave &save, const LifeColumns &layout, const std::vector<LifeRecord> &live) {
    if (live.size() > layout.capacity)
        throw std::runtime_error("The current colony exceeds the DOS ant list capacity");
    const auto x = save.record(layout.x);
    const auto y = save.record(layout.y);
    const auto type = save.record(layout.type);
    const auto mode = save.record(layout.mode);
    const auto status = save.record(layout.status);
    for (const auto values : {x, y, type, mode, status})
        std::ranges::fill(values, std::uint8_t{0});
    for (std::size_t i = 0; i < live.size(); ++i) {
        const auto &ant = live[i];
        x[i] = static_cast<std::uint8_t>(ant.at.x);
        y[i] = static_cast<std::uint8_t>(ant.at.y);
        type[i] = static_cast<std::uint8_t>(ant.type);
        mode[i] = static_cast<std::uint8_t>(ant.mode);
        status[i] = static_cast<std::uint8_t>(ant.status);
    }
    save.set(layout.count, static_cast<int>(live.size()));
}

ColonySimulation::Weights readWeights(const DosSimSave &save, std::string_view field,
                                      ColonySimulation::Weights fallback) {
    std::array<int, 3> raw{};
    for (std::size_t i = 0; i < raw.size(); ++i)
        raw[i] = save.get(field, i) & 0xffff;
    const int total = std::accumulate(raw.begin(), raw.end(), 0);
    if (!total)
        return fallback;
    ColonySimulation::Weights result{};
    std::array<int, 3> remainder{};
    for (std::size_t i = 0; i < raw.size(); ++i) {
        result[i] = raw[i] * 100 / total;
        remainder[i] = raw[i] * 100 % total;
    }
    for (int pending = 100 - std::accumulate(result.begin(), result.end(), 0); pending > 0;
         --pending) {
        const auto selected = std::ranges::max_element(remainder);
        ++result[static_cast<std::size_t>(selected - remainder.begin())];
        *selected = -1;
    }
    return result;
}

void writeWeights(DosSimSave &save, std::string_view field, ColonySimulation::Weights weights) {
    int used = 0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        const int raw = i + 1 == weights.size() ? 65'535 - used : weights[i] * 65'535 / 100;
        save.set(field, raw, i);
        used += raw;
    }
}

// DOS stores one byte per cell. A saturated byte restores native full scale.
constexpr SurfaceScentField::Concentration decodeDOSScent(std::uint8_t value) noexcept {
    return value == 255 ? SurfaceScentField::maximum
                        : static_cast<SurfaceScentField::Concentration>(2 * value);
}

constexpr std::uint8_t encodeDOSScent(SurfaceScentField::Concentration value) noexcept {
    return static_cast<std::uint8_t>(value / 2);
}

void readScent(const DosSimSave &save, std::string_view field, SurfaceScentField &target) {
    const auto raw = save.record(field);
    for (int y = 0; y < SurfaceScentField::height; ++y)
        for (int x = 0; x < SurfaceScentField::width; ++x)
            target.setCell({x, y}, decodeDOSScent(raw[x * SurfaceScentField::height + y]));
}

void writeScent(DosSimSave &save, std::string_view field, const SurfaceScentField &source) {
    const auto raw = save.record(field);
    for (int y = 0; y < SurfaceScentField::height; ++y)
        for (int x = 0; x < SurfaceScentField::width; ++x)
            raw[x * SurfaceScentField::height + y] = encodeDOSScent(source.sampleCell({x, y}));
}

} // namespace

void ColonySimulation::rebuildDosRoutes() {
    rebuildSurfaceRoutes();
    for (const auto side : sides)
        rebuildNestRoutes(colonies_[index(side)], side);
}

void ColonySimulation::readDosCorpses() {
    std::ranges::fill(corpses_, Corpse{});
    activeCorpses_.clear();

    const bool house = surface_.house();
    const int surfacePoses = house ? 2 : 4;
    const auto restoreSurface = [&](GridPoint at, int tile) -> std::optional<std::uint8_t> {
        const int encoded = tile - (house ? 0x08 : 0x10);
        if (encoded < 0 || encoded >= (house ? 16 : 8))
            return std::nullopt;
        const auto color = encoded & surfacePoses ? AntCorpse::Red : AntCorpse::Black;
        leaveCorpse({at.x, at.y, CombatPlane::Surface},
                    {color, static_cast<std::uint8_t>(encoded % surfacePoses)});
        return static_cast<std::uint8_t>(house ? encoded / 4 : 0);
    };
    for (int x = 0; x < SurfaceWorld::width; ++x)
        for (int y = 0; y < SurfaceWorld::height; ++y)
            if (const auto ground = restoreSurface({x, y}, surface_.tile(x, y)))
                surface_.restoreDosGround(x, y, *ground);
    if (!house)
        for (auto &bug : surface_.bugs_)
            if (const auto ground = restoreSurface({bug.position.x, bug.position.y}, bug.ground))
                bug.ground = *ground;

    for (const auto side : sides) {
        const auto plane = side == Side::Black ? CombatPlane::BlackNest : CombatPlane::RedNest;
        auto &ground = nest_.layer(side).ground;
        for (int x = 0; x < Nest::width; ++x) {
            for (int y = 0; y < Nest::height; ++y) {
                const int encoded = nest_.tile(x, y, side) - 0x08;
                if (encoded < 0 || encoded >= 8)
                    continue;
                const auto color = encoded >= 4 ? AntCorpse::Red : AntCorpse::Black;
                leaveCorpse({x, y, plane}, {color, static_cast<std::uint8_t>(encoded % 4)});
                ground[x][y] = 0;
            }
        }
    }
}

void ColonySimulation::readDos(const DosSimSave &save) {
    std::array<std::vector<LifeRecord>, 3> rosters;
    for (std::size_t plane = 0; plane < rosters.size(); ++plane)
        rosters[plane] = readLife(save, columns[plane]);

    for (auto &group : colonies_) {
        group.ants.clear();
        group.queenCourier.reset();
        group.nextQueenCourier = 0;
        group.brood.clear();
        group.queenEggReady = false;
        group.census = {};
        group.census.queenAlive = false;
        group.head = group.tail = {};
        group.queenDirection = 2;
    }
    encounters_ = {};
    fights_.clear();
    observers_.clear();
    prey_.clear();
    battles_ = AntCombat(fightRules());
    interaction_.reset();
    emptyHealthTurns_ = 0;
    defeatedPlayer_ = save.get("MeMode") == 1;
    nextId_ = 4;
    playerId_ = 1;
    dormantDosLife_.clear();
    displacedBrood_.clear();

    std::array<std::optional<LifeRecord>, 2> queenHeads{}, queenTails{};
    for (std::size_t plane = 0; plane < rosters.size(); ++plane) {
        const bool inside = plane != 0;
        const auto physical = plane == 2 ? Side::Red : Side::Black;
        const auto retain = [&](const LifeRecord &record) {
            dormantDosLife_.push_back({record.at, plane, record.type,
                                      static_cast<int>(record.mode), record.status});
        };
        // Read highest slots first, then give resident adults precedence over visible brood.
        for (auto it = rosters[plane].rbegin(); it != rosters[plane].rend(); ++it) {
            const auto &record = *it;
            const auto type = record.primaryType();
            const auto side = type.side();
            const auto i = index(side);
            auto &group = colonies_[i];
            const auto kind = type.kind();
            const int direction = type.direction();
            if (type.brood()) {
                if (!inside || physical != side) {
                    displacedBrood_.push_back({record.at, static_cast<CombatPlane>(plane),
                                               {side, direction}, static_cast<int>(record.mode), record.status});
                    continue;
                }
                group.brood.push_back({record.at, direction});
                continue;
            }
            if (kind == BodyKind::QueenHead || kind == BodyKind::QueenTail) {
                auto &segment = kind == BodyKind::QueenHead ? queenHeads[i] : queenTails[i];
                if (!inside || physical != side || segment ||
                    (occupant(record.at, true, physical) & 0x70)) {
                    retain(record);
                    continue;
                }
                segment = record;
                if (kind == BodyKind::QueenHead)
                    group.queenDirection = direction;
                mark(record.at, true, side, static_cast<std::uint8_t>(type.raw));
                continue;
            }
            const int caste = type.adultCaste();
            if (!caste || (occupant(record.at, inside, physical) & 0x70))
                throw std::runtime_error(
                    "A DOS ant has an invalid caste or overlaps another adult");
            newWorker(group, side, record.at, caste, direction, inside);
            auto &ant = group.ants.back();
            ant.nestSide = inside ? physical : side;
            const bool breeder = isBreeder(caste);
            ant.migrating = breeder && (record.mode == DosMode::BreederExit ||
                                         record.mode == DosMode::BreederFlight);
            auto cargo = type.cargo();
            const int stage = record.status & 7;
            if (breeder) {
                if (ant.migrating && (record.status & 0xf8) == pendingBreederCargo)
                    cargo = stage ? Cargo::Brood : Cargo::Food;
                else if (record.mode == DosMode::ReturnFood)
                    cargo = Cargo::Food;
                else if (record.mode == DosMode::NurseOrHeadHome && record.status == stage && stage)
                    cargo = Cargo::Brood;
            }
            ant.carrying = cargo == Cargo::Food;
            ant.carryingDirt = cargo == Cargo::Soil;
            if ((breeder || (inside && physical == side)) && cargo == Cargo::Brood && stage &&
                (record.mode == DosMode::NurseOrHeadHome || ant.migrating))
                group.brood.push_back({record.at, stage, ant.id});
            if (inside && physical != side) {
                // There is no native equivalent of the special DOS red-nest stay order.
                const bool advancing = record.mode == DosMode::Raid && !ant.carrying;
                ant.raid = advancing ? RaidPhase::Advancing : RaidPhase::Returning;
            } else if (!inside && record.mode == DosMode::Raid &&
                     (caste == 0x30 || (side == Side::Red && caste == 0x10))) {
                ant.raid = RaidPhase::Advancing;
                ant.raidWindow = 1;
            } else if (inside && record.mode == DosMode::NurseOrHeadHome) {
                ant.nestTask = 2;
                ant.dutyTurns = 16;
            } else if (inside && record.mode == DosMode::DigOrHeadHome) {
                ant.nestTask = 1;
                ant.dutyTurns = 16;
            }
            mark(record.at, inside, ant.nestSide,
                 static_cast<std::uint8_t>((type.raw & 0x80) + adultBodyType(ant) + direction));
        }
    }
    std::ranges::reverse(dormantDosLife_);
    std::ranges::reverse(displacedBrood_);
    for (const auto side : sides) {
        const auto i = index(side);
        auto &group = colonies_[i];
        std::ranges::reverse(group.ants);
        std::ranges::reverse(group.brood);
        if (queenHeads[i] && !queenTails[i]) {
            const auto behind = gridNeighbor(queenHeads[i]->at,
                                             clockwiseDirections[(group.queenDirection + 4) % 8]);
            if (within(behind, 64, 1) && !(occupant(behind, true, side) & 0x70) &&
                nest_.tile(behind.x, behind.y, side) < 0x20) {
                const int tail = (side == Side::Red ? 0x80 : 0) + 0x68 + group.queenDirection;
                queenTails[i] = LifeRecord{behind, tail, DosMode::ResidentQueen, 0};
                mark(behind, true, side, static_cast<std::uint8_t>(tail));
            }
        }
        group.census.queenAlive = queenHeads[i].has_value() && queenTails[i].has_value();
        if (group.census.queenAlive) {
            group.head = queenHeads[i]->at;
            group.tail = queenTails[i]->at;
        } else {
            for (const auto &segment : {queenHeads[i], queenTails[i]})
                if (segment)
                    dormantDosLife_.push_back(
                        {segment->at, i + 1, segment->type, static_cast<int>(segment->mode),
                         segment->status});
        }
        setQueenReserve(group, decodeDOSHealth(save.get(healthFields[i])));
        const std::uint64_t casualties = std::uint64_t{nonnegative(save, killedFields[i])} +
                                         nonnegative(save, eatenFields[i]) +
                                         nonnegative(save, expiredFields[i]);
        group.census.casualties = static_cast<unsigned>(
            std::min(casualties, std::uint64_t{std::numeric_limits<unsigned>::max()}));
        group.census.fightsWon = nonnegative(save, killedFields[1 - i]);
        group.eatCount = std::max(0, save.get(eatingFields[i]));
        readScent(save, scentFields[i * 2], group.scent[0]);
        readScent(save, scentFields[i * 2 + 1], group.scent[1]);
        count(group, side);
        group.populationSnapshot = std::clamp(save.get(populationFields[i]), 0, 2003);
    }
    for (const auto &life : dormantDosLife_) {
        const auto physical = life.plane == 2 ? Side::Red : Side::Black;
        const bool inside = life.plane != 0;
        const int stage = life.type & 0x7f;
        if ((!inside || stage > 7) && !occupant(life.at, inside, physical))
            mark(life.at, inside, physical, static_cast<std::uint8_t>(life.type));
    }
    for (const auto &away : displacedBrood_)
        if (away.plane == CombatPlane::Surface)
            surface_.brood_[away.at.x][away.at.y] = away.egg.marker();
    auto &black = colonies_[0].census;
    black.broodLost = nonnegative(save, "TotalEggsDiedB");
    black.laid = std::max(nonnegative(save, "TotalEggsLaidB"),
                          black.broodLost + static_cast<unsigned>(black.eggs));
    black.hatched = black.laid - black.broodLost - static_cast<unsigned>(black.eggs);
    colonies_[1].census.laid = static_cast<unsigned>(colonies_[1].census.eggs);

    turns_ = nonnegative(save, "GameTime");
    cycle_ = std::min(4096u, nonnegative(save, "Cycle"));
    nextFeed_ = std::max(1, save.get("NextFeed"));
    redStrategy_ = std::clamp(save.get("StrategicModeR"), 0, 5);
    attackTurns_ = redStrategy_ == 0 ? 1 : 0;
    raidWindow_ = 1;
    refreshBlackRaidRoute_ = 0;
    playerFoodScent_ = 0;
    taskWeights_ = readWeights(save, "modeLevels", taskWeights_);
    casteWeights_ = readWeights(save, "casteLevels", casteWeights_);
    automaticNursing_ = save.get("ModeAuto") != 0;
    readScent(save, "PherMapA", alarmScent_);

    history_ = {};
    const int start = save.get("HistStart");
    const int countHistory = save.get("HistCnt");
    if (start < 0 || start >= 64 || countHistory < 0 || countHistory >= 64)
        throw std::runtime_error("The DOS save history indexes are outside their ring");
    samples_ = static_cast<unsigned>(countHistory);
    if (countHistory == 63 && std::ranges::any_of(historyFields, [&](std::string_view field) {
            return save.get(field, static_cast<std::size_t>(start)) != 0;
        }))
        ++samples_;
    for (unsigned row = 0; row < samples_; ++row) {
        const auto at = (static_cast<unsigned>(start) + 64 - samples_ + row) % 64;
        for (std::size_t column = 0; column < historyFields.size(); ++column) {
            const auto value = save.get(historyFields[column], at);
            history_[row][column] = isQueenReserveHistoryColumn(column) ? decodeDOSHealth(value) : value;
        }
        history_[row][9] =
            static_cast<int>(nonnegative(save, "H_ADead", at) + nonnegative(save, "H_FDead", at) +
                             nonnegative(save, "H_PDead", at));
    }

    spiderActor_->enabled = save.get("SpidOn") != 0;
    const GridPoint spiderPixels{save.get("SpidX"), save.get("SpidY")};
    const GridPoint spiderAt{spiderPixels.x / 16, spiderPixels.y / 16};
    const int spiderDirection = save.get("SpidDir");
    if (spiderActor_->enabled && (spiderPixels.x < 0 || spiderPixels.y < 0 || !within(spiderAt, 128) ||
                           spiderDirection < 0 || spiderDirection > 7))
        throw std::runtime_error("The live DOS spider has invalid coordinates or direction");
    if (spiderActor_->enabled)
        spiderActor_->model.restoreState({spiderAt,
                              static_cast<GridDirection>(spiderDirection),
                              nonnegative(save, "Scycle2") % 8,
                              std::min(32u, nonnegative(save, "EatCnt")),
                              {}});
    readDosCaterpillar(save);
    readDosCorpses();
    pits_.clear();
    lionState_.clear();
    const auto lionCount = save.get("LionIndex");
    if (lionCount < 0 || lionCount > 10)
        throw std::runtime_error("The DOS ant-lion list count is invalid");
    for (int i = 0; i < lionCount; ++i) {
        const auto slot = static_cast<std::size_t>(i);
        const GridPoint pit{save.get("LionListX", slot), save.get("LionListY", slot)};
        if (!within(pit, 128) || std::ranges::find(pits_, pit) != pits_.end())
            throw std::runtime_error("A DOS ant-lion pit is invalid or duplicated");
        const auto terrain = surface_.tile(pit.x, pit.y);
        if (terrain < 0x38 || terrain > 0x3e)
            continue;
        pits_.push_back(pit);
        lionState_.push_back(
            {terrain - 0x38, save.get("LionListS", slot), save.get("LionListM", slot) == 2});
    }
}

void ColonySimulation::writeDos(DosSimSave &save) const {
    // DOS stores corpses as floor tiles. Preserve food, water and other terrain
    // that has no corpse tile, and encode the controlled ant as its DOS team.
    const auto surfaceCorpseTile = [&](const Corpse &corpse, int ground) -> std::optional<std::uint8_t> {
        if (!corpse.remainingTurns)
            return std::nullopt;
        const bool red = corpse.appearance.color == AntCorpse::Red;
        const int pose = corpse.appearance.pose;
        if (surface_.house() && ground < 4)
            return static_cast<std::uint8_t>(0x08 + 4 * ground + 2 * red + pose % 2);
        if (!surface_.house() && ground < 0x18)
            return static_cast<std::uint8_t>(0x10 + 4 * red + pose);
        return std::nullopt;
    };
    const auto surfaceMap = save.record("MapA");
    for (std::size_t cell = 0; cell < surfaceCorpseCells; ++cell) {
        const auto &corpse = corpses_[cell];
        if (!corpse.remainingTurns)
            continue;
        const GridPoint at{static_cast<int>(cell / SurfaceWorld::height),
                           static_cast<int>(cell % SurfaceWorld::height)};
        if (const auto tile = surfaceCorpseTile(corpse, surface_.tile(at.x, at.y)))
            surfaceMap[cell] = *tile;
    }
    for (const auto side : sides) {
        const auto map = save.record(side == Side::Black ? "MapB" : "MapR");
        const auto offset = surfaceCorpseCells + index(side) * nestCorpseCells;
        for (std::size_t cell = 0; cell < nestCorpseCells; ++cell) {
            const auto &corpse = corpses_[offset + cell];
            if (!corpse.remainingTurns)
                continue;
            const GridPoint at{static_cast<int>(cell / Nest::height), static_cast<int>(cell % Nest::height)};
            const int ground = nest_.tile(at.x, at.y, side);
            if (ground < 0x10)
                map[cell] = static_cast<std::uint8_t>(0x08 + 4 * (corpse.appearance.color == AntCorpse::Red) +
                                                     corpse.appearance.pose);
        }
    }

    std::array<std::vector<LifeRecord>, 3> rosters;
    std::array<std::vector<GridPoint>, 3> separatedTiles;
    std::vector<std::pair<CombatantId, GridPoint>> separatedAnts;
    // DOS actor records cannot represent two active adults in one cell. Keep the host
    // in place and snapshot the other ant at its pre-fight tile if it is still free.
    for (const auto &fight : fights_) {
        const bool below = fight.at.plane != CombatPlane::Surface;
        const auto physical = fight.at.plane == CombatPlane::RedNest ? Side::Red : Side::Black;
        auto &reserved = separatedTiles[below ? index(physical) + 1 : 0];
        const int width = below ? Nest::width : SurfaceWorld::width;
        const auto free = [&](GridPoint at) {
            return within(at, width, below ? 1 : 0) && !occupant(at, below, physical) &&
                   (below ? !nest_.flooded(at.y) && nest_.tile(at.x, at.y, physical) < 0x20
                          : surface_.antWalkable(at.x, at.y)) &&
                   std::ranges::find(reserved, at) == reserved.end();
        };
        GridPoint origin{fight.guestOrigin.x, fight.guestOrigin.y};
        if (!free(origin)) {
            std::optional<GridPoint> nearest;
            int bestDistance = SurfaceWorld::width;
            for (int y = below ? 1 : 0; y < Nest::height; ++y)
                for (int x = 0; x < width; ++x) {
                    const int distance = std::max(std::abs(x - fight.at.x), std::abs(y - fight.at.y));
                    if (distance < bestDistance && free({x, y})) {
                        bestDistance = distance;
                        nearest = GridPoint{x, y};
                    }
                }
            if (!nearest)
                throw std::runtime_error("No free tile to save both ants in a fight.");
            origin = *nearest;
        }
        reserved.push_back(origin);
        separatedAnts.emplace_back(fight.guest, origin);
        if (fight.guest == playerId_) {
            save.set("MeLocX", origin.x);
            save.set("MeLocY", origin.y);
            save.set("MeLastX", origin.x);
            save.set("MeLastY", origin.y);
            if (!save.get("MeMoveMe")) {
                save.set("MeGoalX", origin.x);
                save.set("MeGoalY", origin.y);
            }
        }
    }
    for (const auto side : sides) {
        const auto i = index(side);
        const int color = side == Side::Red ? 0x80 : 0;
        const auto &group = colonies_[i];
        if (group.census.queenAlive) {
            rosters[i + 1].push_back({group.head, color + 0x60 + group.queenDirection,
                                      DosMode::ResidentQueen, 0});
            rosters[i + 1].push_back({group.tail, color + 0x68 + group.queenDirection,
                                      DosMode::ResidentQueen, 0});
        }
        for (const auto &ant : group.ants) {
            auto &list = rosters[ant.inside ? index(ant.nestSide) + 1 : 0];
            const auto brood = std::ranges::find(group.brood, std::optional{ant.id}, &Egg::carrier);
            const bool atHome = ant.inside && ant.nestSide == side;
            const bool breeder = isBreeder(ant.caste);
            const bool carryingBrood = brood != group.brood.end() && (breeder || (atHome && ant.caste == 0x10));
            const Cargo cargo = carryingBrood ? Cargo::Brood
                                : ant.carryingDirt ? Cargo::Soil
                                : ant.carrying ? Cargo::Food : Cargo::Empty;
            const auto mode = [&] {
                if (ant.migrating)
                    return ant.inside ? DosMode::BreederExit : DosMode::BreederFlight;
                if (cargo == Cargo::Brood)
                    return DosMode::NurseOrHeadHome;
                if (cargo == Cargo::Soil)
                    return DosMode::CarrySoil;
                if (breeder && cargo == Cargo::Food)
                    return DosMode::ReturnFood;
                if (ant.raid == RaidPhase::Advancing && !atHome)
                    return DosMode::Raid;
                // A surface homeward order also represents ordinary trips in DOS.
                if ((ant.raid == RaidPhase::Returning && !ant.inside && !ant.carrying) ||
                    (ant.inside && ant.nestTask == 2 && ant.dutyTurns))
                    return DosMode::NurseOrHeadHome;
                if (atHome && ant.nestTask == 1 && ant.dutyTurns)
                    return DosMode::DigOrHeadHome;
                return ant.carrying ? DosMode::ReturnFood : DosMode::Forage;
            }();
            const auto separated = std::ranges::find(separatedAnts, ant.id,
                                                    &std::pair<CombatantId, GridPoint>::first);
            const auto location = separated == separatedAnts.end() ? ant.at : separated->second;
            const int stage = carryingBrood ? brood->stage : 0;
            const int status = breeder && ant.migrating && (carryingBrood || ant.carrying) ?
                                   pendingBreederCargo | stage : stage;
            const int type = breeder ? ant.caste : adultType(ant.caste, cargo);
            list.push_back({location, color + type + ant.direction, mode, status});
        }
        for (const auto &egg : group.brood) {
            auto at = egg.at;
            auto plane = i + 1;
            if (egg.carrier) {
                const auto carrier = std::ranges::find(group.ants, *egg.carrier, &Worker::id);
                if (carrier != group.ants.end() && (isBreeder(carrier->caste) ||
                    (carrier->caste == 0x10 && carrier->inside && carrier->nestSide == side)))
                    continue;
                if (carrier != group.ants.end()) {
                    at = carrier->at;
                    plane = carrier->inside ? index(carrier->nestSide) + 1 : 0;
                }
            }
            rosters[plane].push_back({at, color + egg.stage, DosMode::Egg, 0});
        }
        const auto &census = group.census;
        const auto dormantQueens =
            std::ranges::count_if(dormantDosLife_, [&](const DormantDosLife &life) {
                return (life.type & 0xf8) == color + 0x60;
            });
        const int queens = static_cast<int>(dormantQueens) + (census.queenAlive ? 1 : 0);
        save.set(foodFields[i], nest_.foodUnits(side));
        save.set(healthFields[i], encodeDOSHealth(census.queenReserve));
        save.set(eatingFields[i], group.eatCount);
        save.set(populationFields[i], group.populationSnapshot);
        save.set(queensFields[i], queens);
        save.set(killedFields[i], dosCounter(colonies_[1 - i].census.fightsWon));
        const std::array counts{census.eggs,         census.workers,   census.soldiers,
                                census.maleBreeders, census.newQueens, queens};
        for (std::size_t caste = 0; caste < counts.size(); ++caste)
            save.set(casteFields[i], counts[caste], caste);
        writeScent(save, scentFields[i * 2], group.scent[0]);
        writeScent(save, scentFields[i * 2 + 1], group.scent[1]);
    }
    for (const auto &life : dormantDosLife_)
        rosters[life.plane].push_back({life.at, life.type, static_cast<DosMode>(life.mode),
                                      life.status});
    for (const auto &away : displacedBrood_)
        rosters[static_cast<std::size_t>(away.plane)].push_back({away.at, away.egg.marker(),
            away.mode < 0 ? DosMode::Egg : static_cast<DosMode>(away.mode), away.status});
    for (std::size_t plane = 0; plane < rosters.size(); ++plane)
        writeLife(save, columns[plane], rosters[plane]);

    const auto &black = colonies_[0].census;
    save.set("FoodA", surface_.foodUnits());
    save.set("TotalEggsDiedB", dosCounter(black.broodLost));
    save.set("TotalEggsLaidB", dosCounter(black.laid));
    save.set("Cycle", static_cast<int>(cycle_));
    save.set("NextFeed", nextFeed_);
    save.set("StrategicModeR", redStrategy_);
    save.set("ModeAuto", automaticNursing_ ? 1 : 0);
    writeWeights(save, "modeLevels", taskWeights_);
    writeWeights(save, "casteLevels", casteWeights_);
    writeScent(save, "PherMapA", alarmScent_);

    const auto sampleCount = std::min(64u, samples_);
    for (const auto field : historyFields)
        std::ranges::fill(save.record(field), std::uint8_t{0});
    for (const auto field : {"H_ADead", "H_FDead", "H_PDead"})
        std::ranges::fill(save.record(field), std::uint8_t{0});
    for (unsigned row = 0; row < sampleCount; ++row) {
        const auto &sample = history_[(samples_ - sampleCount + row) % history_.size()];
        for (std::size_t i = 0; i < historyFields.size(); ++i) {
            const auto value = isQueenReserveHistoryColumn(i)
                ? encodeDOSHealth(static_cast<unsigned>(sample[i])) : std::clamp(sample[i], 0, 32'767);
            save.set(historyFields[i], value, row);
        }
        save.set("H_FDead", std::clamp(sample[9], 0, 32'767), row);
    }
    save.set("HistCnt", static_cast<int>(std::min(63u, sampleCount)));
    save.set("HistStart", static_cast<int>(sampleCount % 64));

    const auto spider = spiderActor_->model.state();
    save.set("SpidOn", spiderActor_->enabled ? 1 : 0);
    const auto writeSpiderAxis = [&](std::string_view field, int cell) {
        const int prior = save.get(field);
        if (prior < 0 || prior / 16 != cell)
            save.set(field, cell * 16);
    };
    writeSpiderAxis("SpidX", spider.position.x);
    writeSpiderAxis("SpidY", spider.position.y);
    save.set("SpidDir", static_cast<int>(spider.heading));
    save.set("Scycle2", static_cast<int>(spider.animationFrame));
    save.set("EatCnt", static_cast<int>(spider.cooldown));
    save.set("SMode", spider.cooldown ? 3 : 0);
    if (pits_.size() > 10)
        throw std::runtime_error("The current yard exceeds the DOS ant-lion capacity");
    for (const auto field : {"LionListX", "LionListY", "LionListM", "LionListT", "LionListS"})
        std::ranges::fill(save.record(field), std::uint8_t{0});
    std::size_t slot = 0;
    for (std::size_t i = 0; i < pits_.size(); ++i) {
        const auto pit = pits_[i];
        const auto terrain = surface_.tile(pit.x, pit.y);
        if (terrain < 0x38 || terrain > 0x3e)
            continue;
        const auto lion = i < lionState_.size() ? lionState_[i] : LionState{};
        save.set("LionListX", pit.x, slot);
        save.set("LionListY", pit.y, slot);
        save.set("LionListM", lion.closing ? 2 : lion.frame ? 1 : 0, slot);
        save.set("LionListS", std::clamp(lion.remaining, 0, 255), slot);
        save.set("LionListT", lion.frame, slot);
        ++slot;
    }
    save.set("LionIndex", static_cast<int>(slot));
    writeDosCaterpillar(save);
}

} // namespace antcolonysim
