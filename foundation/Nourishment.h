#pragma once

#include "FoodExchange.h"

#include <cstdint>

namespace antcolonysim {

class SnapshotReader;
class SnapshotWriter;

// Owns an actor's nourishment and carry slot. A turn with movement spends
// both the basal cost and the successful step cost.
class Nourishment {
  public:
    static constexpr unsigned maximumHealth = 100;
    static constexpr unsigned unitsPerPoint = 256;
    static constexpr unsigned maximumReserve = maximumHealth * unitsPerPoint;
    // Each exact Q8.8 debit is 50% of the 0.1.4 rate.
    static constexpr int basalCostPerTurn = 2;
    static constexpr int movementCostPerStep = 64;
    static constexpr unsigned rationUnits = 100;
    static constexpr unsigned hungerThreshold = 30;
    static constexpr unsigned urgentHungerThreshold = 10;
    static constexpr unsigned donationLimit = 10;
    static constexpr unsigned donorReserve = 10;

    explicit Nourishment(unsigned initial = maximumHealth);
    void writeSnapshot(SnapshotWriter &writer) const;
    void readSnapshot(SnapshotReader &reader);

    [[nodiscard]] std::uint16_t health() const noexcept { return health_; }
    [[nodiscard]] bool alive() const noexcept { return health_ != 0; }
    [[nodiscard]] bool aboveHealth(unsigned threshold) const noexcept {
        return threshold < maximumHealth && health_ > threshold * unitsPerPoint;
    }
    [[nodiscard]] bool wantsFood(unsigned threshold = hungerThreshold) const noexcept {
        return threshold > maximumHealth || health_ < threshold * unitsPerPoint;
    }
    void advanceTurn() noexcept;
    void successfulStep() noexcept;

    // Whole food occupies the mandibles. Fluid retained after sharing is internal.
    bool takeRation() noexcept;
    [[nodiscard]] bool hasWholeRation() const noexcept {
        return wholeRation_;
    }
    [[nodiscard]] unsigned carriedFood() const noexcept {
        return (wholeRation_ ? rationUnits * unitsPerPoint : 0u) + fluid_;
    }
    // EatMyFood consumes the entire piece, even if the ant needs less than one ration.
    void eatMeal() noexcept;
    bool dropWholeRation() noexcept;
    // Requests are in whole points. Actual debits and credits are returned in Q8.8 units.
    [[nodiscard]] unsigned eatCarried(unsigned requested = rationUnits) noexcept;

    // A successful feed opens a donor's whole ration, stores its remainder in
    // the donor's slot, and credits the receiver's body. The caller can gate an
    // automatic request on wantsFood(). A manual request is valid at any health.
    // The returned transfer is in Q8.8 units, while requests use whole points.
    [[nodiscard]] FoodExchangeResult receiveCarried(const FoodParticipant &self,
                                                    const FoodParticipant &donorActor,
                                                    Nourishment &donorBody,
                                                    unsigned requested = rationUnits) noexcept;
    [[nodiscard]] FoodExchangeResult donate(const FoodParticipant &self,
                                            const FoodParticipant &recipientActor,
                                            Nourishment &recipientBody,
                                            unsigned requested = donationLimit) noexcept;

    // Automatic feeding spends edible carried food first, then eligible body reserve.
    // The returned transfer is in Q8.8 units.
    [[nodiscard]] unsigned feedHungryNestmate(const FoodParticipant &self,
                                              const FoodParticipant &recipientActor,
                                              Nourishment &recipientBody) noexcept;

  private:
    std::uint16_t health_{};
    std::uint16_t fluid_{};
    bool wholeRation_ = false;

    void spend(unsigned raw) noexcept;
    void debitFood(unsigned raw) noexcept;
    [[nodiscard]] FoodExchangeResult donateReserve(const FoodParticipant &self,
                                                   const FoodParticipant &recipientActor,
                                                   Nourishment &recipientBody, unsigned requestedReserve,
                                                   unsigned reserve) noexcept;
};

} // namespace antcolonysim
