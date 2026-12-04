#include "ColonySimulation.h"
#include "NativeSnapshot.h"

#include <algorithm>
#include <utility>

namespace antcolonysim {
namespace {

constexpr SpeciesId spiderSpecies = 1;
constexpr SpeciesId caterpillarSpecies = 2;
constexpr OrganismId wildlifeIdPrefix = OrganismId{1} << 63;

bool validCell(std::int64_t x, std::int64_t y) {
    return x >= 0 && x < SurfaceWorld::width && y >= 0 && y < SurfaceWorld::height;
}

GridPoint cell(std::int64_t x, std::int64_t y) {
    return {static_cast<int>(x), static_cast<int>(y)};
}

bool boolean(std::int64_t value) { return value == 0 || value == 1; }

} // namespace

void ColonySimulation::SpiderOrganism::step(PatchTurn &) { patch.hunt(); }

void ColonySimulation::SpiderOrganism::describe(SceneWriter &scene) const {
    const auto state = model.state();
    if (enabled)
        scene.place(state.position, state.heading, state.animationFrame);
}

std::vector<std::int64_t> ColonySimulation::SpiderOrganism::encode() const {
    const auto state = model.snapshot();
    const auto last = state.lastPosition.value_or(GridPoint{-1, -1});
    const auto target = state.state.target ? std::int64_t{*state.state.target} : -1;
    return {state.state.position.x, state.state.position.y, static_cast<int>(state.state.heading),
            state.state.animationFrame, state.state.cooldown, target, state.movePhase, last.x,
            last.y, random.state(), enabled};
}

bool ColonySimulation::SpiderOrganism::decode(std::span<const std::int64_t> fields) {
    if (fields.empty())
        return true;
    if (fields.size() != 11 || !validCell(fields[0], fields[1]) || fields[2] < 0 ||
        fields[2] > 7 || fields[3] < 0 || fields[3] >= 8 || fields[4] < 0 || fields[4] > 32 ||
        (fields[5] != -1 && !std::in_range<std::uint32_t>(fields[5])) || fields[6] < 0 ||
        fields[6] >= 4 || (!validCell(fields[7], fields[8]) && (fields[7] != -1 || fields[8] != -1)) ||
        !std::in_range<std::uint16_t>(fields[9]) || !boolean(fields[10]))
        return false;
    const auto target = fields[5] < 0 ? std::nullopt :
        std::optional{static_cast<std::uint32_t>(fields[5])};
    const auto previous = fields[7] < 0 ? std::nullopt : std::optional{cell(fields[7], fields[8])};
    model.restoreSnapshot({{cell(fields[0], fields[1]), static_cast<GridDirection>(fields[2]),
                            static_cast<unsigned>(fields[3]), static_cast<unsigned>(fields[4]), target},
                           static_cast<unsigned>(fields[6]), previous});
    random = GameRandom(static_cast<std::uint16_t>(fields[9]));
    enabled = fields[10] != 0;
    return true;
}

void ColonySimulation::CaterpillarOrganism::step(PatchTurn &) { patch.advanceCaterpillar(); }

void ColonySimulation::CaterpillarOrganism::describe(SceneWriter &scene) const {
    if (body && body->alive()) {
        unsigned segment = 0;
        for (const auto point : body->body())
            scene.place(point, body->heading(), segment++);
    }
}

std::vector<std::int64_t> ColonySimulation::CaterpillarOrganism::encode() const {
    std::vector<std::int64_t> fields{random.state(), hunted};
    if (body) {
        fields.push_back(body->health());
        fields.push_back(static_cast<int>(body->heading()));
        for (const auto point : body->body()) {
            fields.push_back(point.x);
            fields.push_back(point.y);
        }
    }
    return fields;
}

bool ColonySimulation::CaterpillarOrganism::decode(std::span<const std::int64_t> fields) {
    if (fields.empty())
        return true;
    if (fields.size() < 2 || !std::in_range<std::uint16_t>(fields[0]) || !boolean(fields[1]))
        return false;
    if (fields.size() != 2) {
        if (fields.size() < 6 || fields.size() > 4 + 2 * Caterpillar::maximumSegments ||
            fields.size() % 2 || fields[2] < 0 || fields[2] > 3 || fields[3] < 0 || fields[3] > 7)
            return false;
        Caterpillar::Body cells;
        for (std::size_t i = 4; i < fields.size(); i += 2) {
            if (!validCell(fields[i], fields[i + 1]))
                return false;
            const auto point = cell(fields[i], fields[i + 1]);
            if (std::ranges::find(cells, point) != cells.end())
                return false;
            cells.push_back(point);
        }
        body.emplace(std::move(cells), static_cast<GridDirection>(fields[3]));
        while (body->health() > static_cast<unsigned>(fields[2]))
            body->strike();
    } else {
        body.reset();
    }
    random = GameRandom(static_cast<std::uint16_t>(fields[0]));
    hunted = fields[1] != 0;
    return true;
}

void ColonySimulation::registerWildlife() {
    wildlife_.registerSpecies({spiderSpecies, OrganismPhase::Predation, spiderSpecies,
        [this](auto fields) -> std::unique_ptr<Organism> {
            auto spider = std::make_unique<SpiderOrganism>(*this);
            if (!spider->decode(fields))
                return {};
            return spider;
        }});
    wildlife_.registerSpecies({caterpillarSpecies, OrganismPhase::Ambient, caterpillarSpecies,
        [this](auto fields) -> std::unique_ptr<Organism> {
            auto caterpillar = std::make_unique<CaterpillarOrganism>(*this);
            if (!caterpillar->decode(fields))
                return {};
            return caterpillar;
        }});
    spiderActor_ = static_cast<SpiderOrganism *>(
        wildlife_.restore({spiderSpecies, wildlifeIdPrefix | spiderSpecies, {}}));
    caterpillarActor_ = static_cast<CaterpillarOrganism *>(
        wildlife_.restore({caterpillarSpecies, wildlifeIdPrefix | caterpillarSpecies, {}}));
}

void ColonySimulation::writeWildlifeSnapshot(SnapshotWriter &writer) const {
    const auto records = wildlife_.snapshot();
    writer.count(records.size());
    for (const auto &record : records) {
        writer.u16(record.species);
        writer.u64(record.id);
        writer.count(record.fields.size());
        for (const auto field : record.fields)
            writer.i64(field);
    }
}

void ColonySimulation::readWildlifeSnapshot(SnapshotReader &reader) {
    if (reader.count(2) != 2)
        throw SnapshotError("Invalid wildlife record count");
    const auto restore = [&](auto &actor, SpeciesId species, std::size_t maxFields) {
        if (reader.u16() != species || reader.u64() != (wildlifeIdPrefix | species))
            throw SnapshotError("Invalid wildlife species or ID");
        std::vector<std::int64_t> fields(reader.count(maxFields));
        for (auto &field : fields)
            field = reader.i64();
        if (fields.empty() || !actor.decode(fields))
            throw SnapshotError("Invalid wildlife state");
    };
    restore(*spiderActor_, spiderSpecies, 11);
    restore(*caterpillarActor_, caterpillarSpecies, 4 + 2 * Caterpillar::maximumSegments);
}

} // namespace antcolonysim
