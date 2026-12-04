#include "ColonySimulation.h"
#include "NativeSnapshot.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <type_traits>
#include <unordered_set>

namespace antcolonysim {
namespace {

constexpr std::size_t maximumPatchActors = SurfaceWorld::width * SurfaceWorld::height +
                                          2 * Nest::width * Nest::height;

// Keep each record's field order in one place while preserving constness on write.
template <class Stream> class Transfer {
  public:
    static constexpr bool reading = std::is_same_v<Stream, SnapshotReader>;
    Stream &stream;

    template <class... Values> void values(Values &...value) {
        (scalar(value), ...);
    }

    template <class Enum> void enumeration(Enum &value, std::remove_cv_t<Enum> maximum) {
        if constexpr (reading)
            value = stream.enumeration(maximum);
        else
            stream.enumeration(value);
    }

    template <class Optional, class Record> void optional(Optional &value, const Record &record) {
        bool present = value.has_value();
        values(present);
        if constexpr (reading) {
            if (present)
                value.emplace();
            else
                value.reset();
        }
        if (present)
            record(*value);
    }

    template <class Optional> void optionalValue(Optional &value) {
        optional(value, [&](auto &item) { values(item); });
    }

    template <class Optional> void optionalPosition(Optional &value) {
        optional(value, [&](auto &item) { position(item); });
    }

    template <class Items, class Record>
    void records(Items &items, std::size_t maximum, const Record &record) {
        if constexpr (reading)
            items.resize(stream.count(maximum));
        else
            stream.count(items.size());
        for (auto &item : items)
            record(item);
    }

    template <class Position> void position(Position &value) {
        values(value.x, value.y);
        enumeration(value.plane, CombatPlane::RedNest);
    }

    template <class Size> void size(Size &value, std::size_t maximum) {
        if constexpr (reading)
            value = stream.count(maximum);
        else
            stream.count(value);
    }

    template <class Random> void random(Random &value) {
        if constexpr (reading)
            value = GameRandom(stream.u16());
        else
            stream.u16(value.state());
    }

    template <class Record> void snapshot(Record &value) {
        if constexpr (reading)
            value.readSnapshot(stream);
        else
            value.writeSnapshot(stream);
    }

  private:
    template <class T> void scalar(T &value) {
        using Value = std::remove_cv_t<T>;
        if constexpr (reading) {
            if constexpr (std::is_same_v<Value, bool>) value = stream.boolean();
            else if constexpr (std::is_same_v<Value, std::uint8_t>) value = stream.u8();
            else if constexpr (std::is_same_v<Value, std::uint16_t>) value = stream.u16();
            else if constexpr (std::is_same_v<Value, std::uint32_t>) value = stream.u32();
            else if constexpr (std::is_same_v<Value, std::uint64_t>) value = stream.u64();
            else if constexpr (std::is_same_v<Value, std::int32_t>) value = stream.i32();
            else if constexpr (std::is_same_v<Value, GridPoint>) value = stream.point();
            else static_assert(!sizeof(Value), "Missing snapshot scalar representation");
        } else {
            if constexpr (std::is_same_v<Value, bool>) stream.boolean(value);
            else if constexpr (std::is_same_v<Value, std::uint8_t>) stream.u8(value);
            else if constexpr (std::is_same_v<Value, std::uint16_t>) stream.u16(value);
            else if constexpr (std::is_same_v<Value, std::uint32_t>) stream.u32(value);
            else if constexpr (std::is_same_v<Value, std::uint64_t>) stream.u64(value);
            else if constexpr (std::is_same_v<Value, std::int32_t>) stream.i32(value);
            else if constexpr (std::is_same_v<Value, GridPoint>) stream.point(value);
            else static_assert(!sizeof(Value), "Missing snapshot scalar representation");
        }
    }
};

bool inPlane(GridPoint at, bool inside) {
    return at.x >= 0 && at.x < (inside ? Nest::width : SurfaceWorld::width) &&
           at.y >= 0 && at.y < (inside ? Nest::height : SurfaceWorld::height);
}

bool inPlane(CombatPosition at) {
    return inPlane({at.x, at.y}, at.plane != CombatPlane::Surface);
}

bool between(int value, int minimum, int maximum) {
    return value >= minimum && value <= maximum;
}

void require(bool valid, const char *message) {
    if (!valid)
        throw SnapshotError(message);
}

template <class Archive, class Scent> void transferScent(Archive &archive, Scent &scent) {
    for (int y = 0; y < SurfaceScentField::height; ++y) {
        for (int x = 0; x < SurfaceScentField::width; ++x) {
            const GridPoint cell{x, y};
            auto concentration = scent.sampleCell(cell);
            archive.values(concentration);
            if constexpr (Archive::reading) {
                require(concentration <= SurfaceScentField::maximum, "Invalid scent concentration");
                scent.setCell(cell, concentration);
            }
        }
    }
}

template <class Archive, class Census> void transferCensus(Archive &archive, Census &census) {
    archive.values(census.workers, census.soldiers, census.breeders, census.eggs, census.food,
                   census.queenReserve, census.queenAlive, census.depositDepthSum,
                   census.deepestDeposit, census.dugTiles, census.madeEntrances, census.pickedUp,
                   census.delivered, census.eaten, census.surfaceMeals, census.laid, census.hatched,
                   census.fightsWon, census.casualties, census.raids, census.shared,
                   census.queenRationsFetched, census.queenMeals, census.maleBreeders,
                   census.newQueens, census.carriedBrood, census.broodRelocations, census.broodLost);
}

template <class Archive, class Encounter> void transferEncounter(Archive &archive, Encounter &encounter) {
    const auto crossing = [&](auto &record) {
        archive.values(record.mouth, record.landing, record.surface, record.ant, record.loaded);
    };
    const auto supply = [&](auto &record) { archive.values(record.tile, record.ant); };
    archive.values(encounter.fights, encounter.yellowFights, encounter.deaths, encounter.rebirths,
                   encounter.shared, encounter.amount, encounter.refused, encounter.caught,
                   encounter.yellowPitCaptures, encounter.playerBattleDeaths,
                   encounter.playerStarvations, encounter.yellowSpiderCaptures, encounter.spiderMoves,
                   encounter.spiderPursuits, encounter.spiderEating, encounter.mobileAntStarvations,
                   encounter.mobileCargoMeals, encounter.gave, encounter.donorBefore,
                   encounter.donorAfter, encounter.receiverBefore, encounter.receiverAfter,
                   encounter.raidEntries, encounter.blackRaidEntries);
    crossing(encounter.lastBlackRaidEntry);
    archive.values(encounter.raidHole, encounter.raidLanding, encounter.raidWithdrawals,
                   encounter.raidReturns, encounter.raidThefts, encounter.raidDeposits,
                   encounter.raidCargoLost);
    crossing(encounter.lastRaidWithdrawal);
    crossing(encounter.lastRaidReturn);
    supply(encounter.lastRaidTheft);
    supply(encounter.lastRaidDeposit);
    archive.position(encounter.lastVictim);
    archive.position(encounter.lastCaptured);
    archive.values(encounter.lastVictimId, encounter.lastCapturedId, encounter.hazardPlayerDeaths);
    archive.optional(encounter.lastPlayerHazard, [&](auto &hazard) {
        archive.enumeration(hazard, HazardCause::Mower);
    });
    archive.position(encounter.playerHazardAt);
}

} // namespace

void DistanceField::writeSnapshot(SnapshotWriter &writer) const {
    // A negative word is the length of a run of unreachable cells.
    for (auto cell = distances_.begin(); cell != distances_.end();) {
        if (*cell >= 0) {
            writer.i32(*cell++);
            continue;
        }
        const auto next = std::find_if(cell, distances_.end(), [](int distance) {
            return distance >= 0;
        });
        writer.i32(-static_cast<int>(next - cell));
        cell = next;
    }
}

void DistanceField::readSnapshot(SnapshotReader &reader) {
    for (auto cell = distances_.begin(); cell != distances_.end();) {
        const int value = reader.i32();
        if (value >= 0) {
            require(value < width_ * height_, "Invalid cached route distance");
            *cell++ = value;
            continue;
        }
        const auto run = -std::int64_t{value};
        require(run <= distances_.end() - cell, "Invalid cached route length");
        cell = std::fill_n(cell, static_cast<std::ptrdiff_t>(run), -1);
    }
    frontier_.clear();
}

void Nourishment::writeSnapshot(SnapshotWriter &writer) const {
    writer.u16(health_);
    writer.u16(fluid_);
    writer.boolean(wholeRation_);
}

void Nourishment::readSnapshot(SnapshotReader &reader) {
    health_ = reader.u16();
    fluid_ = reader.u16();
    wholeRation_ = reader.boolean();
    require(health_ <= maximumReserve && fluid_ < rationUnits * unitsPerPoint,
            "Invalid nourishment or carried fluid");
}

template <class Archive, class Self> void AntCombat::transferSnapshot(Archive &archive, Self &self) {
    for (auto &raid : self.raids_)
        archive.optionalPosition(raid);
    archive.records(self.entries_, maximumPatchActors, [&](auto &entry) {
        auto &unit = entry.unit;
        auto &result = entry.result;
        archive.values(unit.id);
        archive.enumeration(unit.side, CombatSide::Red);
        archive.position(unit.position);
        archive.values(unit.stats.maxHealth, unit.stats.attack, unit.stats.defense, unit.raider,
                       unit.powerClass);
        archive.optionalValue(unit.initialHealth);
        archive.values(unit.soldier);
        archive.optionalPosition(unit.queenTail);

        archive.values(result.id, result.health);
        archive.enumeration(result.phase, CombatPhase::Defeated);
        archive.optionalValue(result.opponent);
        archive.optionalPosition(result.destination);
        archive.optionalPosition(result.fightAt);
        archive.values(entry.winner, entry.elapsed, entry.recovery);
        if constexpr (Archive::reading) {
            require(unit.id && result.id == unit.id && unit.stats.maxHealth > 0 &&
                        unit.stats.attack >= 0 && unit.stats.defense >= 0 &&
                        between(result.health, 0, unit.stats.maxHealth) &&
                        entry.recovery <= self.rules_.recoveryTurns &&
                        entry.elapsed <= self.rules_.maximumFightTurns,
                    "Invalid combatant state");
        }
    });
    archive.records(self.events_, maximumPatchActors * 2, [&](auto &event) {
        archive.enumeration(event.kind, CombatEventKind::Recovered);
        archive.values(event.actor, event.target, event.amount);
    });
}

void AntCombat::writeSnapshot(SnapshotWriter &writer) const {
    Transfer archive{writer};
    transferSnapshot(archive, *this);
}

void AntCombat::readSnapshot(SnapshotReader &reader) {
    Transfer archive{reader};
    transferSnapshot(archive, *this);
    states_.clear();
    states_.reserve(entries_.size());
    for (const auto &entry : entries_) {
        require(states_.empty() || states_.back().id < entry.result.id,
                "Combatant states are not in unique ID order");
        states_.push_back(entry.result);
    }
    next_.clear();
    nextEvents_.clear();
    for (auto &group : spatial_)
        group.clear();
}

template <class Archive, class Self>
void ColonySimulation::transferSnapshot(Archive &archive, Self &self) {
    archive.values(self.refreshBlackRaidRoute_, self.revision_, self.turns_, self.cycle_, self.samples_,
                   self.nextId_, self.playerId_, self.playerFoodScent_, self.redStrategy_,
                   self.attackTurns_, self.raidWindow_, self.emptyHealthTurns_, self.defeatedPlayer_,
                   self.nextFeed_, self.automaticNursing_, self.redDepartureGrace_);
    archive.random(self.battleRandom_);
    archive.random(self.pitRandom_);
    for (auto &weight : self.taskWeights_)
        archive.values(weight);
    for (auto &weight : self.casteWeights_)
        archive.values(weight);
    for (auto &row : self.history_) {
        for (auto &value : row)
            archive.values(value);
    }

    archive.optional(self.interaction_, [&](auto &interaction) {
        archive.values(interaction.id, interaction.offer);
        archive.optionalPosition(interaction.lastDestination);
        archive.optional(interaction.queenSegment, [&](auto &segment) {
            archive.enumeration(segment, QueenSegment::Abdomen);
        });
        if constexpr (Archive::reading) {
            require(!interaction.lastDestination || inPlane(*interaction.lastDestination),
                    "Invalid colony interaction destination");
        }
    });
    transferEncounter(archive, self.encounters_);
    transferScent(archive, self.alarmScent_);
    archive.snapshot(self.blackRaidRoute_);
    archive.snapshot(self.battles_);
    archive.records(self.fights_, maximumPatchActors, [&](auto &fight) {
        archive.position(fight.at);
        archive.values(fight.host, fight.guest);
        archive.position(fight.guestOrigin);
        if constexpr (Archive::reading) {
            require(fight.host && fight.guest && fight.host != fight.guest && inPlane(fight.at) &&
                        inPlane(fight.guestOrigin),
                    "Invalid active fight");
        }
    });

    std::unordered_set<CombatantId> antIds;
    for (auto &colony : self.colonies_) {
        transferCensus(archive, colony.census);
        archive.values(colony.queenEggReady, colony.head, colony.tail, colony.eatCount,
                       colony.populationSnapshot, colony.queenDirection);
        archive.optionalValue(colony.queenCourier);
        archive.size(colony.nextQueenCourier, maximumPatchActors);
        if constexpr (Archive::reading) {
            const auto &census = colony.census;
            require(between(colony.queenDirection, 0, 7) &&
                        (!census.queenAlive || (inPlane(colony.head, true) && inPlane(colony.tail, true))) &&
                        census.queenReserve <= Nourishment::maximumReserve &&
                        between(census.workers, 0, maximumPatchActors) &&
                        between(census.soldiers, 0, maximumPatchActors) &&
                        between(census.breeders, 0, maximumPatchActors) &&
                        between(census.maleBreeders, 0, maximumPatchActors) &&
                        between(census.newQueens, 0, maximumPatchActors) &&
                        between(colony.populationSnapshot, 0, maximumPatchActors),
                    "Invalid colony census or queen");
        }
        archive.records(colony.ants, maximumPatchActors, [&](auto &ant) {
            archive.values(ant.at, ant.caste, ant.direction, ant.inside, ant.carrying, ant.nestTask,
                           ant.dutyTurns, ant.scentStrength, ant.carryingDirt, ant.id);
            archive.enumeration(ant.nestSide, Nest::Colony::Red);
            archive.enumeration(ant.raid, RaidPhase::Delivering);
            archive.values(ant.raidWindow, ant.migrating, ant.justDroppedFlightCargo);
            archive.snapshot(ant.body);
            archive.values(ant.emptyHealthTurns);
            archive.optionalValue(ant.exitBypassDepth);
            archive.optional(ant.digging, [&](auto &digging) {
                archive.enumeration(digging.direction, GridDirection::NorthWest);
                archive.enumeration(digging.task, DigTask::Escape);
            });
            if constexpr (Archive::reading) {
                require(inPlane(ant.at, ant.inside) && between(ant.direction, 0, 7) &&
                            between(ant.caste, 0, 0x70) && (ant.caste & 7) == 0 &&
                            between(ant.nestTask, 0, 2) && ant.scentStrength <= SurfaceScentField::maximum &&
                            ant.id && ant.id != 2 && ant.id != 3 && ant.id < self.nextId_ &&
                            ant.id != self.playerId_ &&
                            antIds.insert(ant.id).second,
                        "Invalid or duplicated mobile ant");
            }
        });
        archive.records(colony.brood, maximumPatchActors, [&](auto &egg) {
            archive.values(egg.at, egg.stage);
            archive.optionalValue(egg.carrier);
            archive.optionalValue(egg.nurseryDrop);
            if constexpr (Archive::reading) {
                require(inPlane(egg.at, !egg.carrier) && between(egg.stage, 1, 7) &&
                            (!egg.nurseryDrop || inPlane(*egg.nurseryDrop, true)),
                        "Invalid attached or resident brood");
            }
        });
        for (auto &scent : colony.scent)
            transferScent(archive, scent);
        // Routes can lag behind the ground or entrances until the next scheduled refresh.
        archive.snapshot(colony.home);
        archive.snapshot(colony.exits);
        archive.snapshot(colony.digExits);
    }

    archive.records(self.dormantDosLife_, maximumPatchActors, [&](auto &life) {
        archive.values(life.at, life.type, life.mode, life.status);
        archive.size(life.plane, 2);
        if constexpr (Archive::reading) {
            require(inPlane(life.at, life.plane != 0) && between(life.type, 1, 253) &&
                        between(life.mode, 0, 255) && between(life.status, 0, 255),
                    "Invalid dormant DOS life");
        }
    });
    archive.records(self.displacedBrood_, maximumPatchActors, [&](auto &away) {
        archive.values(away.at, away.egg.stage, away.mode, away.status);
        archive.enumeration(away.plane, CombatPlane::RedNest);
        archive.enumeration(away.egg.side, Nest::Colony::Red);
        if constexpr (Archive::reading) {
            require(inPlane({away.at.x, away.at.y, away.plane}) && between(away.egg.stage, 1, 7) &&
                        between(away.mode, -1, 255) && between(away.status, 0, 255),
                    "Invalid displaced brood");
        }
    });

    if constexpr (Archive::reading) {
        std::ranges::fill(self.corpses_, Corpse{});
    }
    archive.records(self.activeCorpses_, self.corpses_.size(), [&](auto &cell) {
        archive.size(cell, self.corpses_.size() - 1);
        auto &corpse = self.corpses_[cell];
        if constexpr (Archive::reading)
            require(!corpse.remainingTurns, "Duplicated corpse cell");
        archive.enumeration(corpse.appearance.color, AntCorpse::Yellow);
        archive.values(corpse.appearance.pose, corpse.remainingTurns);
        if constexpr (Archive::reading) {
            require(corpse.appearance.color != AntCorpse::None && corpse.appearance.pose < 4 &&
                        corpse.remainingTurns && corpse.remainingTurns <= corpseLifetimeTurns,
                    "Invalid corpse pose or lifetime");
        }
    });
    archive.records(self.pits_, surfaceCorpseCells, [&](auto &pit) {
        archive.values(pit);
        if constexpr (Archive::reading)
            require(inPlane(pit, false), "Invalid ant-lion pit position");
    });
    archive.records(self.lionState_, self.pits_.size(), [&](auto &lion) {
        archive.values(lion.frame, lion.remaining, lion.closing);
        if constexpr (Archive::reading)
            require(between(lion.frame, 0, 6), "Invalid ant-lion pit frame");
    });
}

void ColonySimulation::writeSnapshot(SnapshotWriter &writer) const {
    Transfer archive{writer};
    transferSnapshot(archive, *this);
    writeWildlifeSnapshot(writer);
}

void ColonySimulation::readSnapshot(SnapshotReader &reader) {
    Transfer archive{reader};
    transferSnapshot(archive, *this);
    readWildlifeSnapshot(reader);

    const auto validWeights = [](const Weights &weights) {
        return std::ranges::all_of(weights, [](int weight) { return between(weight, 0, 100); }) &&
               std::accumulate(weights.begin(), weights.end(), 0) == 100;
    };
    require(cycle_ <= 4096 && between(redStrategy_, 0, 5) && nextId_ >= 4 &&
                nextId_ < std::numeric_limits<CombatantId>::max() &&
                (!nest_.playerActive() || playerId_) &&
                playerId_ != 2 && playerId_ != 3 && playerId_ < nextId_ &&
                playerFoodScent_ <= SurfaceScentField::maximum &&
                validWeights(taskWeights_) && validWeights(casteWeights_),
            "Invalid colony simulation controls");

    // These buffers are repopulated before any of their values are consulted.
    targets_.clear();
    observers_.clear();
    sharingDonors_.clear();
    prey_.clear();
    normalizePlayerMarkers();
}

} // namespace antcolonysim
