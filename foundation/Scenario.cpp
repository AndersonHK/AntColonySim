#include "Scenario.h"
#include "YardCensus.h"
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace antcolonysim {

std::string_view TutorialProgress::instruction() const noexcept {
    using enum TutorialLesson;
    switch (lesson_) {
    case Welcome:
        return "Tutorial: click here or press Enter to begin.";
    case Dig:
        return "Double-click dirt beside your ant to dig.";
    case GoOutside:
        return "Click the nest entrance to go outside.";
    case Explore:
        return "Click another surface tile to walk there.";
    case Gather:
        return "Double-click food";
    case Return:
        return "Click the black nest entrance to return.";
    case Deposit:
        return "Double-click a tunnel tile to store food.";
    case Activity:
        return "Open Behavior and change the task balance.";
    case Complete:
        return "Tutorial complete.";
    }
    return {};
}

bool TutorialProgress::acknowledge() noexcept {
    if (lesson_ != TutorialLesson::Welcome)
        return false;
    lesson_ = TutorialLesson::Dig;
    return true;
}

void TutorialProgress::observe(bool dug, bool outside, bool inBlackNest, bool moved, bool carrying,
                               bool deposited) noexcept {
    using enum TutorialLesson;
    if (lesson_ == Dig && dug)
        lesson_ = GoOutside;
    else if (lesson_ == GoOutside && outside)
        lesson_ = Explore;
    else if (lesson_ == Explore && outside && moved)
        lesson_ = Gather;
    else if (lesson_ == Gather && outside && carrying) {
        food_.reset();
        lesson_ = Return;
    } else if (lesson_ == Return && inBlackNest && carrying)
        lesson_ = Deposit;
    else if (lesson_ == Deposit && deposited)
        lesson_ = Activity;
    else if ((lesson_ == Return || lesson_ == Deposit) && !carrying)
        lesson_ = Gather;
}

void TutorialProgress::changeActivity() noexcept {
    if (lesson_ == TutorialLesson::Activity)
        lesson_ = TutorialLesson::Complete;
}

std::size_t YardCampaign::index(int x, int y) noexcept {
    return static_cast<std::size_t>(y * width + x);
}

namespace {
constexpr int flightRadius = 4;

GridPoint landingSite(GridPoint source, GameRandom &random) {
    const auto axis = [&](int coordinate, int extent) {
        return std::clamp(coordinate + random.draw(2 * flightRadius + 1) - flightRadius, 0, extent - 1);
    };
    return {axis(source.x, YardCampaign::width), axis(source.y, YardCampaign::height)};
}

// Incremental Manhattan-neighborhood influence. An established site contributes
// twice locally and once to each adjacent site. The unused border makes an
// ownership change a fixed-cost operation even on a corner of the yard.
class ColonyInfluence {
    static constexpr int stride = YardCampaign::width + 2;
    std::array<int, stride *(YardCampaign::height + 2)> votes_{};
    static constexpr int cell(int x, int y) {
        return (y + 1) * stride + x + 1;
    }

  public:
    explicit ColonyInfluence(const YardCampaign &yard) {
        for (int y = 0; y < YardCampaign::height; ++y) {
            for (int x = 0; x < YardCampaign::width; ++x) {
                const auto &site = yard.patch(x, y);
                add(x, y, int(site.black > 0) - int(site.red > 0));
            }
        }
    }
    void add(int x, int y, int change) {
        const auto i = cell(x, y);
        votes_[i] += change * 2;
        votes_[i - 1] += change;
        votes_[i + 1] += change;
        votes_[i - stride] += change;
        votes_[i + stride] += change;
    }
    int balance(int x, int y) const {
        return votes_[cell(x, y)];
    }
};

YardCampaign::SeedTable seedsForStartingPatch(std::uint16_t seed) {
    YardCampaign::SeedTable seeds{};
    (void)fillPatchSeeds(seeds, seed, 37);
    const auto start = YardCampaign::startingPatch;
    seeds[start.y * YardCampaign::width + start.x] = seed;
    return seeds;
}
} // namespace

YardCampaign::YardCampaign(std::uint16_t seed) : YardCampaign(seedsForStartingPatch(seed)) {}

YardCampaign::YardCampaign(SeedTable seeds)
    : seeds_(seeds), random_(currentSeed()), redPlacementRandom_(random_) {
    for (int x = 0; x < width; ++x)
        for (int y = 0; y < height; ++y)
            patches_[index(x, y)].house = x < 2 || (x == 3 && y < 5);
    changePopulation(patches_[index(current_.x, current_.y)], true, 1);
}

void YardCampaign::changePopulation(YardPatch &patch, bool red, int population) noexcept {
    auto &present = red ? patch.red : patch.black;
    if (present <= 0 && population > 0) {
        auto &started = red ? history_.redStarted : history_.blackStarted;
        ++started;
    } else if (present > 0 && population <= 0) {
        auto &lost = red ? history_.redLost : history_.blackLost;
        ++lost;
    }
    present = population;
}

void YardCampaign::founded() noexcept {
    foundingQueen_ = false;
    auto &active = patches_[index(current_.x, current_.y)];
    changePopulation(active, false, std::max(1, active.black));
}

bool YardCampaign::contains(int x, int y) noexcept {
    return x >= 0 && x < width && y >= 0 && y < height;
}

const YardPatch &YardCampaign::patch(int x, int y) const {
    if (!contains(x, y))
        throw std::out_of_range("Yard site");
    return patches_[index(x, y)];
}

std::uint16_t YardCampaign::seedAt(int x, int y) const {
    if (!contains(x, y))
        throw std::out_of_range("Yard seed");
    return std::max<std::uint16_t>(1, seeds_[index(x, y)]);
}

unsigned YardCampaign::securedSites() const noexcept {
    return censusYard(patches_, index(current_.x, current_.y)).occupiedHouseSites;
}

bool YardCampaign::mate(int breeders, bool queenAlive) noexcept {
    return startFlight(blackFlight_, breeders, queenAlive);
}

bool YardCampaign::mateRed(int males, int newQueens, bool queenAlive) noexcept {
    return males > 0 && newQueens > 0 && queenAlive && !redFlight_.turns && !redFlight_.queens &&
           redLandingSite(current_, current_).has_value() && startFlight(redFlight_, 2, queenAlive);
}

bool YardCampaign::startFlight(Flight &flight, int breeders, bool queenAlive) noexcept {
    if (outcome_ != CampaignOutcome::InProgress || !queenAlive || breeders < 1 || flight.turns)
        return false;
    flight.turns = matingTurns;
    return true;
}

void YardCampaign::advanceSwarm() noexcept {
    for (auto *flight : {&blackFlight_, &redFlight_}) {
        if (flight->turns)
            --flight->turns;
    }
}

void YardCampaign::birdTakesQueens() noexcept {
    for (auto *flight : {&blackFlight_, &redFlight_}) {
        flight->queens -= (flight->queens + 7) / 8;
        flight->swarm -= (flight->swarm + 7) / 8;
    }
}

bool YardCampaign::canPlaceQueenAt(GridPoint at) const noexcept {
    return contains(at.x, at.y) &&
           std::max(std::abs(at.x - current_.x), std::abs(at.y - current_.y)) <= queenPlacementRadius &&
           patches_[index(at.x, at.y)].black == 0;
}

bool YardCampaign::placeQueen(int x, int y) noexcept {
    if (!blackFlight_.queens || outcome_ != CampaignOutcome::InProgress || !canPlaceQueenAt({x, y}))
        return false;
    changePopulation(patches_[index(x, y)], false, 1);
    --blackFlight_.queens;
    return true;
}

void YardCampaign::placeAutomaticQueens() noexcept {
    if (!automatic_ || outcome_ != CampaignOutcome::InProgress)
        return;

    const auto priority = [this](GridPoint at) {
        const auto &site = patches_[index(at.x, at.y)];
        const auto distance = std::max(std::abs(at.x - current_.x), std::abs(at.y - current_.y));
        return std::tuple{site.red != 0, !site.house, distance, at.x, at.y};
    };
    while (blackFlight_.queens) {
        std::optional<GridPoint> best;
        for (int x = current_.x - queenPlacementRadius; x <= current_.x + queenPlacementRadius; ++x) {
            for (int y = current_.y - queenPlacementRadius; y <= current_.y + queenPlacementRadius; ++y) {
                const GridPoint at{x, y};
                if (at != current_ && canPlaceQueenAt(at) && (!best || priority(at) < priority(*best)))
                    best = at;
            }
        }
        if (!best || !placeQueen(best->x, best->y))
            return;
    }
}

bool YardCampaign::canTransfer(int x, int y) const noexcept {
    if (!contains(x, y) || current_ == GridPoint{x, y} || outcome_ != CampaignOutcome::InProgress ||
        patches_[index(x, y)].black == 0)
        return false;
    return !foundingQueen_ ||
           censusYard(patches_, index(current_.x, current_.y)).establishedBlackSites > 1;
}

void YardCampaign::transfer(int x, int y) noexcept {
    current_ = {x, y};
    foundingQueen_ = false;
    for (auto *flight : {&blackFlight_, &redFlight_})
        flight->queens = flight->swarm = 0;
}

void YardCampaign::advance(int black, int red, bool founderAlive) {
    if (outcome_ != CampaignOutcome::InProgress)
        return;
    const bool refresh = ++turns_ % 32 == 0;
    const auto activeIndex = index(current_.x, current_.y);
    auto &active = patches_[activeIndex];
    if (refresh || (foundingQueen_ && !founderAlive))
        changePopulation(active, false, std::min(black & 0x3ff, maxPopulation));
    if (refresh) {
        changePopulation(active, true, std::min(red & 0x3ff, maxPopulation));
        evolve();
    }
    if (redFlight_.queens)
        evolveRedFlight();
    placeAutomaticQueens();
    const bool checkLoss = !founderAlive && !blackFlight_.queens;
    if (!refresh && !houseForSale_ && !checkLoss)
        return;

    const auto census = censusYard(patches_, activeIndex);
    if (refresh && census.occupiedHouseSites > 24)
        houseForSale_ = true;
    if (houseForSale_ && !census.redPresent)
        outcome_ = CampaignOutcome::Won;
    else if (checkLoss && census.establishedBlackSites == 0)
        outcome_ = CampaignOutcome::Lost;
}

void YardCampaign::maintainFlight(Flight &flight) noexcept {
    const unsigned loss = std::min(flight.swarm, std::max(1u, flight.swarm / 4));
    flight.swarm = std::min(50u, std::max(flight.queens, flight.swarm - loss));
}

std::optional<GridPoint> YardCampaign::redLandingSite(GridPoint origin, GridPoint preferred) const noexcept {
    const auto available = [&](GridPoint at) {
        return at != origin && at != current_ && contains(at.x, at.y) && !patches_[index(at.x, at.y)].red;
    };
    if (available(preferred))
        return preferred;

    std::optional<GridPoint> best;
    int bestDistance = 4 * flightRadius + 1;
    for (int y = origin.y - flightRadius; y <= origin.y + flightRadius; ++y) {
        for (int x = origin.x - flightRadius; x <= origin.x + flightRadius; ++x) {
            const GridPoint at{x, y};
            const int distance = std::abs(x - preferred.x) + std::abs(y - preferred.y);
            if (distance < bestDistance && available(at)) {
                best = at;
                bestDistance = distance;
            }
        }
    }
    return best;
}

void YardCampaign::evolveRedFlight() {
    auto &flight = redFlight_;
    if (++flight.delay <= static_cast<unsigned>(redPlacementRandom_.draw(8) + 10))
        return;
    flight.delay = 0;
    while (flight.queens) {
        const auto at = redLandingSite(current_, landingSite(current_, redPlacementRandom_));
        if (!at)
            break;
        changePopulation(patches_[index(at->x, at->y)], true, 1);
        --flight.queens;
    }
}

void YardCampaign::evolve() {
    maintainFlight(blackFlight_);
    maintainFlight(redFlight_);
    ColonyInfluence influence(*this);
    const auto update = [&](int x, int y, bool red, int value) {
        auto &site = patches_[index(x, y)];
        const auto previous = red ? site.red : site.black;
        changePopulation(site, red, value);
        const int newlyOccupied = int(value > 0) - int(previous > 0);
        if (newlyOccupied)
            influence.add(x, y, red ? -newlyOccupied : newlyOccupied);
    };
    for (int x = 0; x < width; ++x)
        for (int y = 0; y < height; ++y) {
            auto &site = patches_[index(x, y)];
            if (current_ == GridPoint{x, y} || (!site.black && !site.red))
                continue;
            const int pressure = 3 * influence.balance(x, y);
            for (bool red : {false, true}) {
                const int population = red ? site.red : site.black;
                if (!population)
                    continue;
                const int delta = pressure == 0 ? 1 : (red ? -pressure : pressure);
                const int next = std::clamp(population + delta, 0, maxPopulation);
                update(x, y, red, next);
                if (next != maxPopulation || random_.draw(10) != 0)
                    continue;
                const auto preferred = landingSite({x, y}, random_);
                if (red) {
                    if (const auto at = redLandingSite({x, y}, preferred))
                        update(at->x, at->y, true, 1);
                    continue;
                }
                const auto [nx, ny] = preferred;
                if (nx != x || ny != y) {
                    auto &target = patches_[index(nx, ny)];
                    update(nx, ny, false, std::min(maxPopulation, target.black + 1));
                }
            }
        }
}

} // namespace antcolonysim
