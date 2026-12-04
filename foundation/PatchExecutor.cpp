#include "PatchExecutor.h"
#include <algorithm>
#include <exception>

namespace antcolonysim {
PatchExecutor::PatchExecutor(std::size_t workers)
    : workers_(std::max<std::size_t>(1, workers ? workers : std::thread::hardware_concurrency())) {}

PatchExecutor::~PatchExecutor() { stop(); }

void PatchExecutor::stop() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_all();
    for (auto &thread : threads_)
        if (thread.joinable()) thread.join();
}

void PatchExecutor::consume() {
    try {
        for (;;) {
            const auto index = next_.fetch_add(1, std::memory_order_relaxed);
            if (index >= count_) return;
            job_(index);
        }
    } catch (...) {
        std::lock_guard lock(mutex_);
        if (!failure_) failure_ = std::current_exception();
        next_.store(count_, std::memory_order_relaxed);
    }
}

void PatchExecutor::worker() {
    std::size_t observed = 0;
    std::unique_lock lock(mutex_);
    for (;;) {
        wake_.wait(lock, [&] { return stopping_ || observed != generation_; });
        if (stopping_) return;
        observed = generation_;
        lock.unlock();
        consume();
        lock.lock();
        if (!--outstanding_) finished_.notify_one();
    }
}

void PatchExecutor::run(std::size_t count, std::function<void(std::size_t)> job) {
    if (count <= 1 || workers_ == 1) {
        for (std::size_t i = 0; i < count; ++i) job(i);
        return;
    }
    if (threads_.empty()) {
        try {
            const auto background = std::min(workers_, count) - 1;
            threads_.reserve(background);
            for (std::size_t i = 0; i < background; ++i) threads_.emplace_back([this] { worker(); });
        } catch (...) {
            stop();
            threads_.clear();
            stopping_ = false;
            throw;
        }
    }
    {
        std::lock_guard lock(mutex_);
        job_ = std::move(job);
        failure_ = {};
        next_.store(0, std::memory_order_relaxed);
        count_ = count;
        outstanding_ = threads_.size();
        ++generation_;
    }
    wake_.notify_all();
    consume();
    std::unique_lock lock(mutex_);
    finished_.wait(lock, [&] { return outstanding_ == 0; });
    job_ = {};
    if (failure_) std::rethrow_exception(failure_);
}
}
