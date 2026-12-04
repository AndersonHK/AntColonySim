#include "PatchScheduler.h"

#include <algorithm>
#include <iterator>
#include <set>
#include <stdexcept>
#include <thread>
#include <tuple>

namespace antcolonysim {

PatchScheduler::PatchScheduler(std::size_t workers)
    : executor_(std::min<std::size_t>(workers, std::max(1u, std::thread::hardware_concurrency()))) {
    if (!workers)
        throw std::invalid_argument("A patch scheduler needs at least one worker");
}

PatchScheduler::~PatchScheduler() = default;

std::vector<TransferDecision> PatchScheduler::advance(std::uint64_t tick,
                                                      std::span<ScheduledPatch *const> patches) {
    std::map<PatchId, ScheduledPatch *> byId;
    for (auto *patch : patches) {
        if (!patch || !byId.try_emplace(patch->id(), patch).second)
            throw std::invalid_argument("Null or duplicate scheduled patch");
    }
    std::vector<ScheduledPatch *> ordered;
    ordered.reserve(byId.size());
    for (const auto &entry : byId)
        ordered.push_back(entry.second);

    std::vector<std::vector<PatchTransfer>> outboxes(ordered.size());
    const auto advancePatch = [&](std::size_t index) {
        PatchTurn turn{tick};
        ordered[index]->advance(turn, outboxes[index]);
    };
    executor_.run(ordered.size(), advancePatch);

    std::vector<PatchTransfer> moves;
    for (std::size_t i = 0; i < outboxes.size(); ++i) {
        auto &outgoing = outboxes[i];
        if (std::ranges::any_of(outgoing, [&](const auto &move) {
                return move.source != ordered[i]->id();
            }))
            throw std::logic_error("Patch attempted to transfer another patch's actor");
        moves.insert(moves.end(), std::make_move_iterator(outgoing.begin()),
                     std::make_move_iterator(outgoing.end()));
    }
    std::ranges::stable_sort(moves, {}, [](const auto &move) {
        return std::tuple{move.destination, move.source, move.sequence};
    });
    std::vector<TransferDecision> decisions;
    decisions.reserve(moves.size());
    std::set<std::pair<PatchId, std::uint64_t>> seen;
    for (auto &move : moves) {
        auto &source = *byId.at(move.source);
        if (!seen.emplace(move.source, move.sequence).second || !source.reserved(move))
            continue;
        const auto target = byId.find(move.destination);
        const bool accepted = target != byId.end() && move.source != move.destination &&
                              target->second->admit(move);
        source.resolve(move, accepted);
        decisions.push_back({std::move(move), accepted});
    }
    return decisions;
}

} // namespace antcolonysim
