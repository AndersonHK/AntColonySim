#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace antcolonysim {

class GameRandom;
class SnapshotReader;
class SnapshotWriter;

using CombatantId = std::uint64_t;
enum class CombatSide { Black, Red };
enum class CombatPlane { Surface, BlackNest, RedNest };
enum class CombatPhase { Idle, Raiding, Fighting, Recovering, Defeated };

struct CombatPosition {
    int x{};
    int y{};
    CombatPlane plane{};

    bool operator==(const CombatPosition &) const = default;
};

struct CombatStats {
    int maxHealth = 100;
    int attack = 24;
    int defense = 6;
};

struct Combatant {
    CombatantId id{};
    CombatSide side{};
    CombatPosition position;
    CombatStats stats;
    bool raider{};
    int powerClass{};
    std::optional<int> initialHealth;
    bool soldier{};
    std::optional<CombatPosition> queenTail{};
};

struct CombatState {
    CombatantId id{};
    int health{};
    CombatPhase phase{};
    std::optional<CombatantId> opponent;
    std::optional<CombatPosition> destination;
    std::optional<CombatPosition> fightAt;

    bool operator==(const CombatState &) const = default;
};

enum class CombatEventKind { Engaged, Injured, Defeated, Recovered };

struct CombatEvent {
    CombatEventKind kind;
    CombatantId actor;
    CombatantId target;
    int amount{};

    bool operator==(const CombatEvent &) const = default;
};

struct AntCombatRules {
    unsigned minimumFightTurns = 3;
    unsigned maximumFightTurns = 24;
    unsigned recoveryTurns = 3;
    int healingPerTurn = 3;
    int sightRange = 10;
    // The contestants appear in stable ID order. An empty policy uses relative stats and health.
    std::function<bool(const Combatant &, const Combatant &, GameRandom &)> firstWins;
    // Called after the minimum fight length. An empty policy resolves at that minimum.
    std::function<bool(unsigned elapsed, GameRandom &)> shouldFinish;
};

class AntCombat {
  public:
    explicit AntCombat(AntCombatRules rules = {});
    void setRaidOrder(CombatSide side, std::optional<CombatPosition> target);
    // A unit lost outside combat leaves its opponent free without a defeat event.
    void discard(CombatantId id) noexcept;
    void writeSnapshot(SnapshotWriter &writer) const;
    void readSnapshot(SnapshotReader &reader);

    // Supply all live units each turn using nonzero IDs. A unit's state follows it across planes.
    // Output spans and state pointers remain valid until the next successful step or discard.
    [[nodiscard]] std::span<const CombatState> step(std::span<const Combatant> units,
                                                    GameRandom &random);
    [[nodiscard]] const CombatState *state(CombatantId id) const noexcept;
    [[nodiscard]] std::span<const CombatEvent> events() const noexcept {
        return events_;
    }

  private:
    template <class Archive, class Self> static void transferSnapshot(Archive &archive, Self &self);
    struct Entry {
        Combatant unit;
        CombatState result;
        CombatantId winner{};
        unsigned elapsed{};
        unsigned recovery{};
        bool resting{};
        bool engaged{};
    };

    struct LocatedEntry {
        std::pair<std::int64_t, std::int64_t> cell;
        Entry *entry;
    };

    AntCombatRules rules_;
    std::array<std::optional<CombatPosition>, 2> raids_;
    std::vector<Entry> entries_;
    std::vector<Entry> next_;
    std::vector<CombatState> states_;
    std::vector<CombatEvent> events_;
    std::vector<CombatEvent> nextEvents_;
    std::array<std::vector<LocatedEntry>, 6> spatial_;
    int cellShift_{};

    static Entry *find(std::vector<Entry> &entries, CombatantId id) noexcept;
    static std::optional<CombatPosition> contact(const Entry &first, const Entry &second) noexcept;
    void indexPositions();
    [[nodiscard]] Entry *nearest(const Entry &seeker, int range, bool contactOnly) const;
    void advanceFights(GameRandom &random);
    void startFights(GameRandom &random);
    void finish(Entry &winner, Entry &loser);
    void assignDestinations();
};

} // namespace antcolonysim
