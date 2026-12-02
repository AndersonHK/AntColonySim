#include "PatchScheduler.h"

#include <algorithm>
#include <condition_variable>
#include <exception>
#include <iterator>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <tuple>

namespace antcolonysim {

struct PatchScheduler::Crew {
    using Job = std::function<void(std::size_t)>;

    explicit Crew(std::size_t size) {
        threads.reserve(size);
        for (std::size_t i = 0; i < size; ++i)
            threads.emplace_back([this](std::stop_token stop) { work(stop); });
    }

    void run(std::size_t size, const Job &job) {
        std::unique_lock lock(mutex);
        operation = &job;
        next = 0;
        count = unfinished = size;
        failure = {};
        ready.notify_all();
        done.wait(lock, [this] { return unfinished == 0; });
        operation = nullptr;
        if (failure)
            std::rethrow_exception(failure);
    }

  private:
    void work(std::stop_token stop) {
        std::unique_lock lock(mutex);
        while (ready.wait(lock, stop, [this] { return next < count; })) {
            const auto index = next++;
            const auto *job = operation;
            lock.unlock();
            std::exception_ptr error;
            try {
                (*job)(index);
            } catch (...) {
                error = std::current_exception();
            }
            lock.lock();
            if (error && !failure)
                failure = error;
            if (--unfinished == 0)
                done.notify_one();
        }
    }

    std::mutex mutex;
    std::condition_variable_any ready;
    std::condition_variable done;
    const Job *operation{};
    std::size_t next{}, count{}, unfinished{};
    std::exception_ptr failure;
    std::vector<std::jthread> threads;
};

PatchScheduler::PatchScheduler(std::size_t workers) {
    if (!workers)
        throw std::invalid_argument("A patch scheduler needs at least one worker");
    const auto bound = std::max(1u, std::thread::hardware_concurrency());
    const auto count = std::min(workers, static_cast<std::size_t>(bound));
    if (count > 1)
        crew_ = std::make_unique<Crew>(count);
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
    if (crew_ && ordered.size() > 1)
        crew_->run(ordered.size(), advancePatch);
    else
        for (std::size_t i = 0; i < ordered.size(); ++i)
            advancePatch(i);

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
