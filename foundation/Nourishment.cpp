#include "Nourishment.h"

#include <algorithm>
#include <stdexcept>

namespace antcolonysim {
namespace {

constexpr unsigned rationReserve = Nourishment::rationUnits * Nourishment::unitsPerPoint;

} // namespace

Nourishment::Nourishment(unsigned initial) {
    if (initial > maximumHealth) {
        throw std::invalid_argument("Initial nourishment exceeds capacity");
    }
    health_ = static_cast<std::uint16_t>(initial * unitsPerPoint);
}

void Nourishment::spend(unsigned raw) noexcept {
    health_ = static_cast<std::uint16_t>(health_ - std::min<unsigned>(health_, raw));
}

void Nourishment::advanceTurn() noexcept {
    spend(basalCostPerTurn);
}

void Nourishment::successfulStep() noexcept {
    spend(movementCostPerStep);
}

bool Nourishment::takeRation() noexcept {
    if (wholeRation_) {
        return false;
    }
    wholeRation_ = true;
    return true;
}

bool Nourishment::dropWholeRation() noexcept {
    if (!wholeRation_) {
        return false;
    }
    wholeRation_ = false;
    return true;
}

void Nourishment::eatMeal() noexcept {
    health_ = maximumReserve;
    wholeRation_ = false;
}
void Nourishment::debitFood(unsigned amount) noexcept {
    if (amount <= fluid_) {
        fluid_ = static_cast<std::uint16_t>(fluid_ - amount);
        return;
    }
    const unsigned fromRation = amount - fluid_;
    wholeRation_ = false;
    fluid_ = static_cast<std::uint16_t>(rationReserve - fromRation);
}

unsigned Nourishment::eatCarried(unsigned requested) noexcept {
    const auto amount = std::min({std::min(requested, rationUnits) * unitsPerPoint,
                                  carriedFood(), maximumReserve - health_});
    if (amount != 0) {
        health_ = static_cast<std::uint16_t>(health_ + amount);
        debitFood(amount);
    }
    return amount;
}

FoodExchangeResult Nourishment::receiveCarried(const FoodParticipant &self,
                                               const FoodParticipant &donorActor,
                                               Nourishment &donorBody,
                                               unsigned requested) noexcept {
    if (&donorBody == this) {
        return {FoodExchangeStatus::SelfExchange, 0};
    }
    FoodStock offered{donorBody.carriedFood(), 2 * rationReserve};
    FoodStock receiver{health_, maximumReserve};
    const auto result = shareFood(donorActor, offered, self, receiver,
                                  std::min(requested, rationUnits) * unitsPerPoint);
    if (result.transferred != 0) {
        health_ = static_cast<std::uint16_t>(receiver.units);
        donorBody.debitFood(result.transferred);
    }
    return result;
}

FoodExchangeResult Nourishment::donate(const FoodParticipant &self,
                                       const FoodParticipant &recipientActor,
                                       Nourishment &recipientBody, unsigned requested) noexcept {
    return donateReserve(self, recipientActor, recipientBody,
                         std::min(requested, donationLimit) * unitsPerPoint, donorReserve * unitsPerPoint);
}

FoodExchangeResult Nourishment::donateReserve(const FoodParticipant &self,
                                              const FoodParticipant &recipientActor,
                                              Nourishment &recipientBody, unsigned requestedReserve,
                                              unsigned reserve) noexcept {
    if (&recipientBody == this) {
        return {FoodExchangeStatus::SelfExchange, 0};
    }
    FoodStock donor{health_, maximumReserve}, recipient{recipientBody.health_, maximumReserve};
    const auto result = shareFood(self, donor, recipientActor, recipient, requestedReserve, reserve);
    health_ = static_cast<std::uint16_t>(donor.units);
    recipientBody.health_ = static_cast<std::uint16_t>(recipient.units);
    return result;
}

unsigned Nourishment::feedHungryNestmate(const FoodParticipant &self,
                                         const FoodParticipant &recipientActor,
                                         Nourishment &recipientBody) noexcept {
    if (this == &recipientBody || !recipientBody.wantsFood(urgentHungerThreshold))
        return 0;
    if (carriedFood())
        return recipientBody.receiveCarried(recipientActor, self, *this, donationLimit).transferred;
    return donateReserve(self, recipientActor, recipientBody, donationLimit * unitsPerPoint,
                         hungerThreshold * unitsPerPoint).transferred;
}

} // namespace antcolonysim
