#include "ColonySimulation.h"
#include "DosSimSave.h"
#include "PatchScheduler.h"
#include "Resources.h"
#include "SimulationClock.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <semaphore>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {
using namespace antcolonysim;
using namespace std::chrono_literals;

void require(bool result, const char *message) {
    if (!result)
        throw std::runtime_error(message);
}

constexpr SpeciesId visitor = 10;
constexpr std::uint16_t visitorAppearance = 11;
constexpr GridPoint portal{2, 1};

class Visitor final : public Organism {
  public:
    explicit Visitor(std::span<const std::int64_t> fields)
        : cell_{static_cast<int>(fields[0]), static_cast<int>(fields[1])},
          age_(fields[2]), energy_(fields[3]), cargo_(fields[4]) {}

    void step(PatchTurn &turn) override {
        ++age_;
        energy_ += turn.random->draw(5);
    }
    void describe(SceneWriter &scene) const override {
        scene.place(cell_, GridDirection::East, static_cast<unsigned>(age_ % 2));
    }
    [[nodiscard]] std::vector<std::int64_t> encode() const override {
        return {cell_.x, cell_.y, age_, energy_, cargo_};
    }

  private:
    GridPoint cell_;
    std::int64_t age_, energy_, cargo_;
};

struct SavedPatch {
    PatchId id;
    std::uint16_t random;
    std::uint64_t tick;
    bool flooded;
    std::vector<OrganismRecord> actors;
    bool operator==(const SavedPatch &) const = default;
};

constexpr OrganismId actorId(PatchId patch) { return (OrganismId{patch} << 32) | 1; }

struct CompletionOrder {
    std::binary_semaphore firstFinished{0};
    PatchId first{}, second{};

    void finish(PatchId id, PatchId delayed) {
        if (id == delayed) {
            require(firstFinished.try_acquire_for(2s), "Concurrent fixtures did not reach the barrier");
            second = id;
        } else {
            first = id;
            firstFinished.release();
        }
    }
};

class PilotPatch final : public ScheduledPatch {
  public:
    PilotPatch(const SavedPatch &save, PatchId delayed, CompletionOrder *completion)
        : id_(save.id), delayed_(delayed), completion_(completion), random_(save.random),
          tick_(save.tick), flooded_(save.flooded) {
        live_.registerSpecies({visitor, OrganismPhase::Ambient, visitorAppearance,
            [](auto fields) -> std::unique_ptr<Organism> {
                if (fields.size() != 5 || !std::in_range<int>(fields[0]) ||
                    !std::in_range<int>(fields[1]) || fields[2] < 0 || fields[3] < 0 || fields[4] < 0)
                    return {};
                return std::make_unique<Visitor>(fields);
            }});
        for (const auto &actor : save.actors)
            require(live_.restore(actor), "The registered visitor codec rejected saved state");
    }

    [[nodiscard]] PatchId id() const noexcept override { return id_; }

    void advance(PatchTurn &turn, std::vector<PatchTransfer> &outgoing) override {
        require(turn.tick == tick_ + 1, "A patch was stepped out of order or twice");
        tick_ = turn.tick;
        turn.random = &random_;
        flooded_ = id_ == 40 && tick_ == 2;
        live_.advance(OrganismPhase::Ambient, turn);
        if (tick_ == 1 && id_ <= 20) {
            request(30, outgoing);
            if (id_ == 10) {
                auto duplicate = outgoing.front();
                outgoing.push_back(std::move(duplicate));
            }
        } else if (id_ == 20 && (tick_ == 2 || tick_ == 3)) {
            request(40, outgoing);
        } else if (id_ == 10 && tick_ == 2) {
            outgoing.push_back({id_, 30, 1, portal, {visitor, actorId(id_), {}}});
        }
        if (completion_ && tick_ == 1 && id_ <= 20)
            completion_->finish(id_, delayed_);
    }

    [[nodiscard]] bool reserved(const PatchTransfer &transfer) const noexcept override {
        return ticket_ && transfer.sequence == ticket_ && transfer.actor.id == actorId(id_) &&
               live_.contains(transfer.actor.id);
    }

    bool admit(const PatchTransfer &transfer) override {
        if (flooded_ || transfer.entrance != portal || !live_.snapshot().empty())
            return false;
        auto actor = transfer.actor;
        actor.fields[0] = transfer.entrance.x;
        actor.fields[1] = transfer.entrance.y;
        return live_.restore(actor);
    }

    void resolve(const PatchTransfer &transfer, bool accepted) noexcept override {
        if (accepted)
            live_.erase(transfer.actor.id);
        ticket_ = 0;
    }

    [[nodiscard]] SavedPatch save() const {
        return {id_, random_.state(), tick_, flooded_, live_.snapshot()};
    }

    [[nodiscard]] std::array<std::uint16_t, 16> draw() const {
        std::array<std::uint16_t, 16> pixels{};
        for (const auto &pose : live_.describe()) {
            const auto index = static_cast<std::size_t>(pose.cell.y * 4 + pose.cell.x);
            pixels.at(index) = pose.appearance + static_cast<std::uint16_t>(pose.frame);
        }
        return pixels;
    }

  private:
    void request(PatchId destination, std::vector<PatchTransfer> &outgoing) {
        auto actors = live_.snapshot();
        require(actors.size() == 1, "The transfer fixture lost or duplicated its reserved actor");
        ticket_ = tick_;
        outgoing.push_back({id_, destination, ticket_, portal, std::move(actors.front())});
    }

    OrganismRegistry live_;
    PatchId id_, delayed_;
    CompletionOrder *completion_;
    GameRandom random_;
    std::uint64_t tick_, ticket_{};
    bool flooded_;
};

using YardState = std::array<SavedPatch, 4>;

struct Boundary {
    YardState saved;
    std::vector<TransferDecision> decisions;
    std::array<std::uint16_t, 16> pixels;
    std::uint64_t hash;
    bool operator==(const Boundary &) const = default;
};

std::vector<std::uint8_t> encode(const YardState &yard) {
    std::vector<std::uint8_t> bytes;
    const auto field = [&](std::uint64_t value) {
        for (unsigned i = 0; i < 8; ++i) {
            bytes.push_back(static_cast<std::uint8_t>(value & 255u));
            value >>= 8;
        }
    };
    field(1);
    for (const auto &patch : yard) {
        field(patch.id);
        field(patch.random);
        field(patch.tick);
        field(patch.flooded);
        field(patch.actors.size());
        for (const auto &actor : patch.actors) {
            field(actor.species);
            field(actor.id);
            field(actor.fields.size());
            for (const auto value : actor.fields)
                field(static_cast<std::uint64_t>(value));
        }
    }
    return bytes;
}

YardState decode(std::span<const std::uint8_t> bytes) {
    const auto field = [&] {
        require(bytes.size() >= 8, "Truncated pilot checkpoint");
        std::uint64_t value{};
        for (unsigned i = 0; i < 8; ++i)
            value |= std::uint64_t{bytes[i]} << (8 * i);
        bytes = bytes.subspan(8);
        return value;
    };
    require(field() == 1, "Unknown pilot checkpoint version");
    YardState yard{};
    for (auto &patch : yard) {
        const auto id = field(), random = field();
        require(std::in_range<PatchId>(id) && std::in_range<std::uint16_t>(random),
                "Invalid pilot patch identity");
        patch.id = static_cast<PatchId>(id);
        patch.random = static_cast<std::uint16_t>(random);
        patch.tick = field();
        const auto flooded = field(), actors = field();
        require(flooded <= 1 && actors <= 1, "Invalid pilot patch occupancy");
        patch.flooded = flooded != 0;
        if (actors) {
            const auto species = field(), actor = field(), count = field();
            require(std::in_range<SpeciesId>(species) && count == 5,
                    "Invalid actor record in pilot checkpoint");
            OrganismRecord record{static_cast<SpeciesId>(species), actor, {}};
            for (unsigned i = 0; i < count; ++i)
                record.fields.push_back(std::bit_cast<std::int64_t>(field()));
            patch.actors.push_back(std::move(record));
        }
    }
    require(bytes.empty(), "Trailing bytes in pilot checkpoint");
    return yard;
}

std::uint64_t hashBytes(std::span<const std::uint8_t> bytes) {
    auto hash = std::uint64_t{14695981039346656037ull};
    for (const auto value : bytes)
        hash = (hash ^ value) * 1099511628211ull;
    return hash;
}

std::vector<Boundary> runPilot(PatchScheduler &scheduler, PatchId delayed, bool reload, unsigned batch) {
    const YardState initial{{{10, 11, 0, false, {{visitor, actorId(10), {0, 0, 0, 0, 5}}}},
                             {20, 21, 0, false, {{visitor, actorId(20), {0, 0, 0, 0, 7}}}},
                             {30, 31, 0, false, {}}, {40, 41, 0, false, {}}}};
    std::array<std::unique_ptr<PilotPatch>, 4> patches;
    CompletionOrder order;
    auto *completion = delayed && std::thread::hardware_concurrency() > 1 ? &order : nullptr;
    const auto restore = [&](const YardState &saved) {
        for (std::size_t i = 0; i < patches.size(); ++i)
            patches[i] = std::make_unique<PilotPatch>(saved[i], delayed, completion);
    };
    restore(initial);
    SimulationClock clock;
    std::vector<Boundary> trace;
    while (clock.turns() < 4) {
        clock.admit(125ms * batch);
        while (clock.ready() && clock.turns() < 4) {
            std::array<ScheduledPatch *, 4> unordered{patches[3].get(), patches[1].get(),
                                                      patches[2].get(), patches[0].get()};
            auto decisions = scheduler.advance(clock.turns() + 1, unordered);
            clock.commit();
            YardState saved;
            for (std::size_t i = 0; i < patches.size(); ++i)
                saved[i] = patches[i]->save();
            const auto bytes = encode(saved);
            trace.push_back({saved, std::move(decisions), patches[2]->draw(), hashBytes(bytes)});
            if (reload && clock.turns() == 1) {
                const auto restored = decode(bytes);
                restore(restored);
                clock.restore(restored.front().tick);
            }
        }
    }
    if (completion)
        require(order.second == delayed && order.first != delayed,
                "The pilot did not force the requested opposite completion order");
    return trace;
}

void checkPilot() {
    PatchScheduler one, two(2), four(4);
    const auto serial = runPilot(one, 0, false, 1);
    require(serial == runPilot(two, 10, false, 2) && serial == runPilot(four, 20, true, 3),
            "Threaded or restored patches diverged from a committed serial tick");
    const auto &first = serial[0];
    require(first.decisions.size() == 2 && first.decisions[0].transfer.source == 10 &&
                first.decisions[0].accepted && !first.decisions[1].accepted &&
                first.saved[0].actors.empty() && first.saved[1].actors.size() == 1 &&
                first.saved[2].actors.size() == 1 && first.saved[2].actors[0].fields[2] == 1 &&
                first.pixels[6] == visitorAppearance + 1,
            "A queued actor duplicated, stepped twice or drew before the committed arrival");
    require(serial[1].decisions.size() == 1 && !serial[1].decisions[0].accepted &&
                serial[1].saved[1].actors[0].fields[4] == 7 && serial[1].saved[3].actors.empty(),
            "A flooded entrance or stale transfer lost a source actor or its cargo");
    require(serial[2].decisions.size() == 1 && serial[2].decisions[0].accepted &&
                serial[2].saved[1].actors.empty() && serial[2].saved[3].actors[0].fields[2] == 3 &&
                serial[3].saved[3].actors[0].fields[2] == 4,
            "A rejected actor could not retry or acted on the destination in the same tick");
}

void checkClock() {
    SimulationClock clock;
    clock.restore(9);
    clock.admit(310ms);
    clock.commit();
    clock.discardWholeTicks();
    require(clock.turns() == 10 && !clock.ready(), "Interrupt dropped a committed tick or kept a complete tick");
    clock.admit(65ms);
    require(clock.ready(), "Interrupt dropped the fractional elapsed time");
    clock.clearPending();
    require(clock.turns() == 10 && !clock.ready(), "Clearing an outcome changed the committed clock");
}

void checkLegacyOrganisms(const Resources &resources) {
    SurfaceWorld surface(0x3751);
    Nest nest(surface);
    const auto sine = resources.record(ResourceKind::TileSet, 1000);
    require(sine.has_value(), "The organism fixture lacks the surface resources");
    ColonySimulation colony(surface, nest, *sine, GameMode::Quick, true);
    const auto initial = colony.organismPoses();
    DosSimSave saved;
    surface.writeDos(saved);
    nest.writeDos(saved);
    colony.writeDos(saved);
    SurfaceWorld importedSurface(0x3751);
    Nest importedNest(importedSurface);
    ColonySimulation imported(importedSurface, importedNest, *sine, GameMode::Quick, true);
    importedSurface.readDos(saved);
    importedNest.readDos(saved);
    imported.readDos(saved);
    importedNest.restoreDosPlayerMarker();
    imported.rebuildDosRoutes();
    require(imported.organismPoses() == initial,
            "The DOS bridge did not restore the registered wildlife's starting poses");

    for (int i = 0; i < 12; ++i)
        colony.step();
    const auto poses = colony.organismPoses();
    const auto records = colony.organismState();
    const auto *animal = colony.caterpillar();
    require(animal && records.size() == 2 && records[0].species != records[1].species &&
                records[0].fields.size() == 11 && records[1].fields.size() >= 6 &&
                poses.size() == 1 + animal->body().size() &&
                poses.front().cell == colony.spider().position,
            "The runtime registry did not describe both existing wildlife species");
    for (std::size_t i = 0; i < animal->body().size(); ++i)
        require(poses[i + 1].cell == animal->body()[i], "A wildlife scene lost a live segment");
}

} // namespace

void checkSimulationArchitectureCore() {
    checkClock();
    checkPilot();
}

void checkSimulationArchitecture(const antcolonysim::Resources &resources) {
    checkSimulationArchitectureCore();
    checkLegacyOrganisms(resources);
}

std::uint64_t benchmarkPatchTransferFixture(unsigned workers, unsigned repetitions) {
    antcolonysim::PatchScheduler scheduler(workers);
    std::uint64_t checksum{};
    for (unsigned i = 0; i < repetitions; ++i) {
        const auto trace = runPilot(scheduler, 0, false, 1);
        for (const auto &boundary : trace)
            checksum = (checksum ^ boundary.hash) * 1099511628211ull;
    }
    return checksum;
}
