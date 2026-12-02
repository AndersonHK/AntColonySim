#include "Nourishment.h"

#include <algorithm>
#include <stdexcept>

namespace antcolonysim {
namespace {

constexpr unsigned turnsPerUnit = 64;
constexpr unsigned stepsPerUnit = 2;

} // namespace

Nourishment::Nourishment(unsigned initial) : health_{initial, maximumHealth} {
    if (initial > maximumHealth) {
        throw std::invalid_argument("Initial nourishment exceeds capacity");
    }
}

void Nourishment::drainUnit() noexcept {
    if (health_.units != 0) {
        --health_.units;
    }
}

void Nourishment::advanceTurn() noexcept {
    if (++turnPhase_ == turnsPerUnit) {
        turnPhase_ = 0;
        drainUnit();
    }
}

void Nourishment::successfulStep() noexcept {
    if (++stepPhase_ == stepsPerUnit) {
        stepPhase_ = 0;
        drainUnit();
    }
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
    health_.units = maximumHealth;
    wholeRation_ = false;
}
void Nourishment::debitFood(unsigned amount) noexcept {
    if (amount <= fluid_.units) {
        fluid_.units -= amount;
        return;
    }
    const unsigned fromRation = amount - fluid_.units;
    wholeRation_ = false;
    fluid_.units = rationUnits - fromRation;
}

unsigned Nourishment::eatCarried(unsigned requested) noexcept {
    const auto available = carriedUnits();
    const auto amount = std::min({requested, available, health_.capacity - health_.units});
    if (amount != 0) {
        health_.units += amount;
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
    FoodStock offered{donorBody.carriedUnits(), 2 * rationUnits};
    const auto result = shareFood(donorActor, offered, self, health_, requested);
    if (result.transferred != 0) {
        donorBody.debitFood(result.transferred);
    }
    return result;
}

FoodExchangeResult Nourishment::donate(const FoodParticipant &self,
                                       const FoodParticipant &recipientActor,
                                       Nourishment &recipientBody, unsigned requested) noexcept {
    if (&recipientBody == this) {
        return {FoodExchangeStatus::SelfExchange, 0};
    }
    return shareFood(self, health_, recipientActor, recipientBody.health_,
                     std::min(requested, donationLimit), donorReserve);
}

} // namespace antcolonysim
