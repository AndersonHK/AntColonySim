#include "Organisms.h"

#include <stdexcept>
#include <utility>

namespace antcolonysim {

void OrganismRegistry::registerSpecies(Species species) {
    if (!species.id || !species.create || !species_.try_emplace(species.id, std::move(species)).second)
        throw std::invalid_argument("Invalid or duplicate organism species");
}

Organism *OrganismRegistry::restore(const OrganismRecord &record) {
    const auto found = species_.find(record.species);
    if (!record.id || found == species_.end() || contains(record.id))
        return nullptr;
    auto organism = found->second.create(record.fields);
    if (!organism)
        return nullptr;
    auto *result = organism.get();
    actors_.emplace(record.id, Actor{&found->second, std::move(organism)});
    return result;
}

void OrganismRegistry::erase(OrganismId id) noexcept {
    actors_.erase(id);
}

void OrganismRegistry::advance(OrganismPhase phase, PatchTurn &turn) {
    for (auto &[id, actor] : actors_) {
        if (actor.species->phase == phase)
            actor.organism->step(turn);
    }
}

std::vector<OrganismRecord> OrganismRegistry::snapshot() const {
    std::vector<OrganismRecord> records;
    records.reserve(actors_.size());
    for (const auto &[id, actor] : actors_)
        records.push_back({actor.species->id, id, actor.organism->encode()});
    return records;
}

std::vector<OrganismPose> OrganismRegistry::describe() const {
    std::vector<OrganismPose> poses;
    poses.reserve(actors_.size());
    for (const auto &[id, actor] : actors_) {
        SceneWriter scene(poses, id, actor.species->appearance);
        actor.organism->describe(scene);
    }
    return poses;
}

} // namespace antcolonysim
