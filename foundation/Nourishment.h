#pragma once

#include "FoodExchange.h"

namespace antcolonysim {

// Owns an actor's nourishment and carry slot. Time and movement use separate
// clocks so a single turn may include both costs.
class Nourishment {
  public:
    static constexpr unsigned maximumHealth = 100;
    static constexpr unsigned rationUnits = 100;
    static constexpr unsigned hungerThreshold = 30;
    static constexpr unsigned urgentHungerThreshold = 10;
    static constexpr unsigned donationLimit = 10;
    static constexpr unsigned donorReserve = 10;

    explicit Nourishment(unsigned initial = maximumHealth);

    [[nodiscard]] unsigned health() const noexcept {
        return health_.units;
    }
    [[nodiscard]] bool wantsFood(unsigned threshold = hungerThreshold) const noexcept {
        return health() < threshold;
    }
    void advanceTurn() noexcept;
    void successfulStep() noexcept;

    // Whole food occupies the mandibles. Fluid retained after sharing is internal.
    bool takeRation() noexcept;
    [[nodiscard]] bool hasWholeRation() const noexcept {
        return wholeRation_;
    }
    [[nodiscard]] unsigned carriedUnits() const noexcept {
        return (wholeRation_ ? rationUnits : 0u) + fluid_.units;
    }
    // EatMyFood consumes the entire piece, even if the ant needs less than one ration.
    void eatMeal() noexcept;
    bool dropWholeRation() noexcept;
    [[nodiscard]] unsigned eatCarried(unsigned requested = rationUnits) noexcept;

    // A successful feed opens a donor's whole ration, stores its remainder in
    // the donor's slot, and credits the receiver's body. The caller can gate an
    // automatic request on wantsFood(). A manual request is valid at any health.
    [[nodiscard]] FoodExchangeResult receiveCarried(const FoodParticipant &self,
                                                    const FoodParticipant &donorActor,
                                                    Nourishment &donorBody,
                                                    unsigned requested = rationUnits) noexcept;
    [[nodiscard]] FoodExchangeResult donate(const FoodParticipant &self,
                                            const FoodParticipant &recipientActor,
                                            Nourishment &recipientBody,
                                            unsigned requested = donationLimit) noexcept;

  private:
    FoodStock health_;
    FoodStock fluid_{0, rationUnits};
    unsigned turnPhase_{};
    unsigned stepPhase_{};
    bool wholeRation_ = false;

    void drainUnit() noexcept;
    void debitFood(unsigned units) noexcept;
};

} // namespace antcolonysim
