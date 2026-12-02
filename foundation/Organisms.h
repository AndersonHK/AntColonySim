#pragma once

#include "DistanceField.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <vector>

namespace antcolonysim {

class GameRandom;
using OrganismId = std::uint64_t;
using SpeciesId = std::uint16_t;

enum class OrganismPhase { Predation, Ambient };

struct PatchTurn {
    std::uint64_t tick;
    GameRandom *random{};
};

struct OrganismRecord {
    SpeciesId species{};
    OrganismId id{};
    std::vector<std::int64_t> fields;
    bool operator==(const OrganismRecord &) const = default;
};

struct OrganismPose {
    OrganismId id;
    std::uint16_t appearance;
    GridPoint cell;
    GridDirection heading;
    unsigned frame;
    bool operator==(const OrganismPose &) const = default;
};

class SceneWriter {
  public:
    void place(GridPoint cell, GridDirection heading, unsigned frame = 0) {
        poses_.push_back({id_, appearance_, cell, heading, frame});
    }

  private:
    friend class OrganismRegistry;
    SceneWriter(std::vector<OrganismPose> &poses, OrganismId id, std::uint16_t appearance)
        : poses_(poses), id_(id), appearance_(appearance) {}

    std::vector<OrganismPose> &poses_;
    OrganismId id_;
    std::uint16_t appearance_;
};

class Organism {
  public:
    virtual ~Organism() = default;
    virtual void step(PatchTurn &turn) = 0;
    virtual void describe(SceneWriter &scene) const = 0;
    [[nodiscard]] virtual std::vector<std::int64_t> encode() const = 0;
};

class OrganismRegistry {
  public:
    using Factory = std::function<std::unique_ptr<Organism>(std::span<const std::int64_t>)>;
    struct Species {
        SpeciesId id;
        OrganismPhase phase;
        std::uint16_t appearance;
        Factory create;
    };

    void registerSpecies(Species species);
    [[nodiscard]] bool contains(OrganismId id) const { return actors_.contains(id); }
    [[nodiscard]] Organism *restore(const OrganismRecord &record);
    void erase(OrganismId id) noexcept;
    void advance(OrganismPhase phase, PatchTurn &turn);
    [[nodiscard]] std::vector<OrganismRecord> snapshot() const;
    [[nodiscard]] std::vector<OrganismPose> describe() const;

  private:
    struct Actor {
        const Species *species;
        std::unique_ptr<Organism> organism;
    };

    std::map<SpeciesId, Species> species_;
    std::map<OrganismId, Actor> actors_;
};

} // namespace antcolonysim
