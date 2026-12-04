#include "Scenario.h"
#include "YardCensus.h"
#include "RoomScenes.h"
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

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

namespace {
constexpr int flightRadius = 4;

GridPoint landingSite(GridPoint source, GameRandom &random) {
    const auto axis = [&](int coordinate, int extent) {
        return std::clamp(coordinate + random.draw(2 * flightRadius + 1) - flightRadius, 0, extent - 1);
    };
    return {axis(source.x, YardCampaign::width), axis(source.y, YardCampaign::height)};
}

YardCampaign::SeedTable seedsForStartingPatch(std::uint16_t seed) {
    YardCampaign::SeedTable seeds{};
    (void)fillPatchSeeds(seeds, seed, 37);
    const auto start = YardCampaign::startingPatch;
    seeds[YardCampaign::index(start.x, start.y)] = seed;
    return seeds;
}
} // namespace

YardCampaign::YardCampaign(std::uint16_t seed) : YardCampaign(seedsForStartingPatch(seed)) {}

YardCampaign::YardCampaign(SeedTable seeds)
    : seeds_(seeds), random_(currentSeed()), redPlacementRandom_(random_) {
    for (int x = 0; x < width; ++x)
        for (int y = 0; y < height; ++y)
            patches_[index(x, y)].house = x * height + y < static_cast<int>(std::tuple_size_v<RoomScenes>);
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
    return censusYard(patches_).occupiedHouseSites;
}

bool YardCampaign::mate(int breeders, bool queenAlive) noexcept {
    return mateAt(current_, false, breeders, queenAlive);
}

bool YardCampaign::mateRed(int males, int newQueens, bool queenAlive) noexcept {
    return males > 0 && newQueens > 0 && mateAt(current_, true, 2, queenAlive);
}

bool YardCampaign::mateAt(GridPoint origin, bool red, int breeders, bool queenAlive) noexcept {
    auto &state = flights_[index(origin.x, origin.y)][red];
    if (red && (state.turns || !state.founders.empty() || !redLandingSite(origin, origin)))
        return false;
    return startFlight(state, breeders, queenAlive);
}

bool YardCampaign::startFlight(Flight &flight, int breeders, bool queenAlive) noexcept {
    if (outcome_ != CampaignOutcome::InProgress || !queenAlive || breeders < 1 || flight.turns)
        return false;
    flight.turns = matingTurns;
    return true;
}

void YardCampaign::advanceSwarm(GridPoint origin) noexcept {
    for (auto &state : flights_[index(origin.x, origin.y)]) {
        if (state.turns)
            --state.turns;
    }
}

unsigned YardCampaign::flightSize(GridPoint origin, bool red) const noexcept {
    return flights_[index(origin.x, origin.y)][red].swarm;
}

unsigned YardCampaign::swarmTurns(GridPoint origin, bool red) const noexcept {
    return flights_[index(origin.x, origin.y)][red].turns;
}

void YardCampaign::addFlight(GridPoint origin, bool red, unsigned swarm, unsigned queens) {
    auto &state = flights_[index(origin.x, origin.y)][red];
    state.swarm = swarm;
    for (unsigned i = 0; i < queens; ++i)
        state.founders.push_back({state.nextFounder++});
}

void YardCampaign::addFlight(GridPoint origin, bool red, unsigned swarm,
                             std::span<const YardFounder> founders) {
    auto &state = flights_[index(origin.x, origin.y)][red];
    state.swarm = swarm;
    for (auto founder : founders) {
        founder.sequence = state.nextFounder++;
        state.founders.push_back(founder);
    }
}

void YardCampaign::birdTakesQueens() noexcept {
    birdTakesQueens(current_);
}

void YardCampaign::birdTakesQueens(GridPoint origin) noexcept {
    for (auto &state : flights_[index(origin.x, origin.y)]) {
        const auto queens = state.founders.size();
        state.founders.resize(queens - (queens + 7) / 8);
        state.swarm -= (state.swarm + 7) / 8;
    }
}

std::optional<GridPoint> YardCampaign::firstSwarmSite() const noexcept {
    for (std::size_t i = 0; i < flights_.size(); ++i) {
        const auto at = position(i);
        if (at.x >= 5 && std::ranges::any_of(flights_[i], [](const Flight &state) {
                return !state.founders.empty() || state.swarm;
            }))
            return at;
    }
    return std::nullopt;
}

bool YardCampaign::canPlaceQueenAt(GridPoint origin, GridPoint at) const noexcept {
    return contains(at.x, at.y) &&
           std::max(std::abs(at.x - origin.x), std::abs(at.y - origin.y)) <= queenPlacementRadius &&
           patches_[index(at.x, at.y)].black == 0;
}

bool YardCampaign::placeQueen(int x, int y, const Settlement &settle) {
    auto &founders = flight(false).founders;
    if (founders.empty() || outcome_ != CampaignOutcome::InProgress || !canPlaceQueenAt(current_, {x, y}) ||
        (settle && !settle({x, y}, false, founders.front())))
        return false;
    changePopulation(patches_[index(x, y)], false, 1);
    founders.erase(founders.begin());
    return true;
}

void YardCampaign::placeAutomaticQueens(const Settlement &settle) {
    if (!automatic_ || outcome_ != CampaignOutcome::InProgress)
        return;
    while (queens()) {
        const auto best = blackLandingSite(current_);
        if (!best || !placeQueen(best->x, best->y, settle))
            return;
    }
}

std::optional<GridPoint> YardCampaign::blackLandingSite(GridPoint origin,
                                                       std::span<const bool> proposed) const noexcept {
    const auto priority = [this, origin](GridPoint at) {
        const auto &site = patches_[index(at.x, at.y)];
        const auto distance = std::max(std::abs(at.x - origin.x), std::abs(at.y - origin.y));
        return std::tuple{site.red != 0, !site.house, distance, at.x, at.y};
    };
    std::optional<GridPoint> best;
    for (int x = origin.x - queenPlacementRadius; x <= origin.x + queenPlacementRadius; ++x) {
        for (int y = origin.y - queenPlacementRadius; y <= origin.y + queenPlacementRadius; ++y) {
            const GridPoint at{x, y};
            if (at != origin && canPlaceQueenAt(origin, at) &&
                (proposed.empty() || !proposed[index(x, y)]) && (!best || priority(at) < priority(*best)))
                best = at;
        }
    }
    return best;
}

bool YardCampaign::canTransfer(int x, int y) const noexcept {
    if (!contains(x, y) || current_ == GridPoint{x, y} || outcome_ != CampaignOutcome::InProgress ||
        patches_[index(x, y)].black == 0)
        return false;
    return !foundingQueen_ ||
           censusYard(patches_).establishedBlackSites > 1;
}

void YardCampaign::transfer(int x, int y) noexcept {
    current_ = {x, y};
    foundingQueen_ = false;
}

void YardCampaign::advance(int black, int red, bool founderAlive) {
    if (outcome_ != CampaignOutcome::InProgress)
        return;
    const bool refresh = ++turns_ % 32 == 0;
    auto &active = patches_[index(current_.x, current_.y)];
    if (refresh || (foundingQueen_ && !founderAlive))
        changePopulation(active, false, std::min(black & 0x3ff, maxPopulation));
    if (refresh)
        changePopulation(active, true, std::min(red & 0x3ff, maxPopulation));
    placeAutomaticQueens();
    settleFlights({}, refresh);
    evaluateOutcome(founderAlive, refresh);
}

void YardCampaign::advanceLive(std::span<const YardPatch, patchCount> census, bool founderAlive,
                              const Settlement &settle) {
    if (outcome_ != CampaignOutcome::InProgress)
        return;
    const bool refresh = ++turns_ % 32 == 0;
    for (std::size_t i = 0; i < census.size(); ++i) {
        changePopulation(patches_[i], false, std::clamp(census[i].black, 0, maxAdultPopulation));
        changePopulation(patches_[i], true, std::clamp(census[i].red, 0, maxAdultPopulation));
    }
    settleFlights(settle, refresh);
    evaluateOutcome(founderAlive, refresh);
}

void YardCampaign::evaluateOutcome(bool founderAlive, bool refresh) {
    const bool checkLoss = !founderAlive && std::ranges::none_of(flights_, [](const auto &site) {
        return !site[0].founders.empty();
    });
    if (!refresh && !houseForSale_ && !checkLoss)
        return;
    const auto census = censusYard(patches_);
    if (refresh && census.occupiedHouseSites > 24)
        houseForSale_ = true;
    if (houseForSale_ && !census.redPresent && std::ranges::none_of(flights_, [](const auto &site) {
            return !site[1].founders.empty();
        }))
        outcome_ = CampaignOutcome::Won;
    else if (checkLoss && census.establishedBlackSites == 0)
        outcome_ = CampaignOutcome::Lost;
}

void YardCampaign::maintainFlight(Flight &flight) noexcept {
    const unsigned loss = std::min(flight.swarm, std::max(1u, flight.swarm / 4));
    const auto queens = static_cast<unsigned>(std::min<std::size_t>(flight.founders.size(), 50));
    flight.swarm = std::min(50u, std::max(queens, flight.swarm - loss));
}

std::optional<GridPoint> YardCampaign::redLandingSite(GridPoint origin, GridPoint preferred,
                                                     std::span<const bool> proposed) const noexcept {
    const auto available = [&](GridPoint at) {
        if (at == origin || !contains(at.x, at.y))
            return false;
        const auto site = index(at.x, at.y);
        return !patches_[site].red && (proposed.empty() || !proposed[site]);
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

void YardCampaign::settleFlights(const Settlement &settle, bool refresh) {
    struct Arrival {
        std::size_t source, destination;
        bool red;
        YardFounder founder;
    };
    std::vector<Arrival> arrivals;
    for (std::size_t i = 0; i < flights_.size(); ++i) {
        const auto origin = position(i);
        for (const bool red : {false, true}) {
            auto &state = flights_[i][red];
            if (refresh)
                maintainFlight(state);
            if (state.founders.empty())
                continue;
            if (red) {
                if (++state.delay <= static_cast<unsigned>(redPlacementRandom_.draw(8) + 10))
                    continue;
                state.delay = 0;
            } else if (!automatic_) {
                continue;
            }
            std::array<bool, patchCount> proposed{};
            for (const auto &founder : state.founders) {
                const auto at = red ? redLandingSite(origin, landingSite(origin, redPlacementRandom_), proposed)
                                    : blackLandingSite(origin, proposed);
                if (!at)
                    break;
                const auto destination = index(at->x, at->y);
                proposed[destination] = true;
                arrivals.push_back({i, destination, red, founder});
            }
        }
    }
    std::ranges::sort(arrivals, {}, [](const Arrival &arrival) {
        return std::tuple{arrival.destination, arrival.source, arrival.founder.sequence, arrival.red};
    });
    for (const auto &arrival : arrivals) {
        auto &site = patches_[arrival.destination];
        if ((arrival.red ? site.red : site.black) ||
            (settle && !settle(position(arrival.destination), arrival.red, arrival.founder)))
            continue;
        changePopulation(site, arrival.red, 1);
        auto &reserve = flights_[arrival.source][arrival.red].founders;
        const auto founder = std::ranges::find(reserve, arrival.founder.sequence, &YardFounder::sequence);
        reserve.erase(founder);
    }
}

} // namespace antcolonysim
