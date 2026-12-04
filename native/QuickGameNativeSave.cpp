#include "QuickGame.h"

#include "../foundation/EditionProfile.h"
#include "../foundation/NativeSnapshot.h"
#include "LocalWorldRenderer.h"

namespace antcolonysim {
namespace {

constexpr auto patchCount = YardCampaign::width * YardCampaign::height;
static_assert(patchCount == NativeSnapshot::maxPatchSections);
constexpr std::size_t maxDesktopBytes = 64 * 1024;
constexpr std::size_t maxSineBytes = 64 * 1024;
constexpr std::size_t minSineBytes = 128;

void writeAnt(SnapshotWriter &writer, const Nest::Ant &ant) {
    writer.point({ant.x, ant.y});
    writer.i32(ant.direction);
    writer.enumeration(ant.colony);
    writer.boolean(ant.underground);
    writer.boolean(ant.carryingFood);
}

Nest::Ant readAnt(SnapshotReader &reader) {
    const auto at = reader.point();
    const auto direction = reader.i32();
    const auto side = reader.enumeration(Nest::Colony::Red);
    const auto underground = reader.boolean();
    const auto carrying = reader.boolean();
    const int width = underground ? Nest::width : SurfaceWorld::width;
    const int height = underground ? Nest::height : SurfaceWorld::height;
    if (at.x < 0 || at.x >= width || at.y < 0 || at.y >= height || direction < 0 || direction >= 8)
        throw SnapshotError("Invalid native snapshot brood event ant");
    return {at.x, at.y, direction, side, underground, carrying};
}

void writeScore(SnapshotWriter &writer, const std::optional<ScoreRules> &rules) {
    writer.boolean(rules.has_value());
    if (!rules)
        return;
    const auto &r = *rules;
    writer.bytes(r.weights);
    for (const auto word : {r.statMultiplier, r.quickDivisor, r.quickMultiplier, r.turnsPerStep,
                            r.quickRampSteps, r.fullRampSteps, r.fullMultiplier, r.tiersPerOutcome,
                            r.historySamples, r.percentScale, r.outsideSites, r.insideSites,
                            r.insideColumns, r.partialColumnRows, r.fullRatingDivisor})
        writer.u16(word);
    writer.u32(r.ratingStride);
}

void writeRaidPolicy(SnapshotWriter &writer, const std::optional<RaidPolicy> &policy) {
    writer.boolean(policy.has_value());
    if (!policy)
        return;
    const auto &p = *policy;
    for (const auto word : {p.criticalHealth, p.urgentHealth, p.recoveryHealth, p.emergencyDivisor,
                            p.expansionMultiplier, p.maturePopulation, p.matureDivisor, p.probePopulation,
                            p.timing.firstProbeRange, p.timing.secondProbeRange, p.timing.minimumTurns,
                            p.timing.extraTurnRange})
        writer.u16(static_cast<std::uint16_t>(word));
}

} // namespace

std::vector<std::uint8_t> QuickGame::toNative(std::span<const std::uint8_t> desktop) const {
    if (desktop.size() > maxDesktopBytes)
        throw SnapshotError("Desktop options in native snapshot are too large");
    if (sine_.size() < minSineBytes || sine_.size() > maxSineBytes)
        throw SnapshotError("Invalid native snapshot sine table size");

    SnapshotWriter yard;
    yard.enumeration(mode_);
    yard_.writeSnapshot(yard);
    writeScore(yard, scoreRules_);
    writeRaidPolicy(yard, raidPolicy_);
    yard.count(sine_.size());
    yard.bytes(sine_);
    yard.enumeration(quickOutcome_);
    yardLife_.writeSnapshot(yard);
    tutorial_.writeSnapshot(yard);
    clock_.writeSnapshot(yard);
    view_.writeSnapshot(yard);
    yard.u64(actions_);
    yard.enumeration(tool_);
    yard.boolean(automaticMating_);
    yard.boolean(dropAlarm_);
    yard.boolean(broodStarted_.has_value());
    if (broodStarted_) {
        yard.u64(broodStarted_->sequence);
        writeAnt(yard, broodStarted_->founder);
        writeAnt(yard, broodStarted_->worker);
    }
    // Preserve the original DOS extension records solely for a future DOS export.
    yard.boolean(importedToolCode_.has_value());
    if (importedToolCode_)
        yard.i32(*importedToolCode_);
    yard.boolean(imported_ != nullptr);
    if (imported_)
        yard.bytes(imported_->bytes());
    yard.count(desktop.size());
    yard.bytes(desktop);

    const auto sections = mode_ == GameMode::Full ? yardPatches_.size() : std::size_t{1};
    std::vector<SnapshotWriter> patchBytes(sections);
    std::vector<NativeSnapshot::Section> patches;
    patches.reserve(sections);
    for (std::size_t index = 0; index < sections; ++index) {
        const auto &patch = mode_ == GameMode::Full ? *yardPatches_[index] : *singlePatch_;
        auto &writer = patchBytes[index];
        patch.world.writeSnapshot(writer);
        patch.nest.writeSnapshot(writer);
        patch.colony.writeSnapshot(writer);
        patches.push_back({static_cast<std::uint16_t>(index), writer.data()});
    }
    return NativeSnapshot::write(yard.data(), patches);
}

std::unique_ptr<QuickGame> QuickGame::fromNative(const Resources &resources,
                                                std::span<const std::uint8_t> bytes,
                                                std::size_t workers,
                                                std::vector<std::uint8_t> *desktop) {
    const auto archive = NativeSnapshot::read(bytes);
    SnapshotReader reader(archive.yard());
    const auto mode = reader.enumeration(GameMode::Experimental);
    const auto expected = mode == GameMode::Full ? patchCount : 1;
    if (archive.patches().size() != static_cast<std::size_t>(expected) ||
        archive.patches().back().index != expected - 1)
        throw SnapshotError("Native snapshot patch count does not match its game mode");

    YardCampaign yard(std::uint16_t{1});
    yard.readSnapshot(reader);
    EditionProfile profile;
    profile.score = reader.boolean()
        ? std::optional{decodeScoreRules(reader.bytes(scoreRuleBytes))} : std::nullopt;
    profile.raidPolicy = reader.boolean()
        ? std::optional{decodeRaidPolicy(reader.bytes(raidPolicyBytes))} : std::nullopt;
    const auto sine = reader.bytes(reader.count(maxSineBytes));
    if (sine.size() < minSineBytes)
        throw SnapshotError("Invalid native snapshot sine table size");

    auto game = std::unique_ptr<QuickGame>(new QuickGame(resources, std::move(yard), mode,
        std::move(profile), false, workers, false));
    game->sine_.assign(sine.begin(), sine.end());
    game->quickOutcome_ = reader.enumeration(CampaignOutcome::Lost);
    game->yardLife_.readSnapshot(reader);
    game->tutorial_.readSnapshot(reader);
    game->clock_.readSnapshot(reader);
    game->view_.readSnapshot(reader);
    game->actions_ = reader.u64();
    game->tool_ = reader.enumeration(ExperimentalTool::FoodPatch);
    game->automaticMating_ = reader.boolean();
    game->dropAlarm_ = reader.boolean();
    if (reader.boolean()) {
        const auto sequence = reader.u64();
        if (!sequence)
            throw SnapshotError("Invalid native snapshot brood event sequence");
        game->broodStarted_ = BroodStartedEvent{sequence, readAnt(reader), readAnt(reader)};
    }
    if (reader.boolean())
        game->importedToolCode_ = reader.i32();
    if (reader.boolean())
        game->imported_ = std::make_unique<DosSimSave>(DosSimSave::fromBytes(reader.bytes(DosSimSave::wireSize)));
    const auto desktopBytes = reader.bytes(reader.count(maxDesktopBytes));
    reader.finish();

    const auto active = game->yard_.current();
    for (const auto &section : archive.patches()) {
        const GridPoint location = mode == GameMode::Full
            ? GridPoint{section.index % YardCampaign::width, section.index / YardCampaign::width} : active;
        const auto seed = game->yard_.seedAt(location.x, location.y);
        auto patch = std::make_unique<Patch>(seed, Nest::Start{0, 0, false}, game->sine_,
            mode, game->raidPolicy_);
        SnapshotReader entry(section.bytes);
        patch->world.readSnapshot(entry);
        patch->nest.readSnapshot(entry);
        patch->colony.readSnapshot(entry);
        entry.finish();
        if (location == active)
            game->patch_ = patch.get();
        else
            patch->colony.releasePlayerControl();
        if (mode == GameMode::Full)
            game->yardPatches_[section.index] = std::move(patch);
        else
            game->singlePatch_ = std::move(patch);
    }
    game->worldRenderer_->setHouse(game->houseTerrain());
    if (desktop)
        desktop->assign(desktopBytes.begin(), desktopBytes.end());
    return game;
}

} // namespace antcolonysim
