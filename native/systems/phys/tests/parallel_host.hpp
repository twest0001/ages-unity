// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A threaded parallel_for for the determinism test: a fixed pool of 8 threads
// that take ranges as they become free, so the split of work varies run to run.
#ifndef AGES_PHYS_TESTS_PARALLEL_HOST_HPP
#define AGES_PHYS_TESTS_PARALLEL_HOST_HPP

#include <condition_variable>
#include <mutex>
#include <thread>

#include "solver_common.hpp"

namespace test {

class ThreadPool {
public:
    static constexpr uint32_t kThreads = 8;

    ThreadPool()
    {
        for (uint32_t i = 0; i < kThreads; ++i) threads_[i] = std::thread([this, i] { work(i); });
    }
    ~ThreadPool()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        start_.notify_all();
        for (std::thread& t : threads_) t.join();
    }

    void run(uint32_t count, uint32_t grain, ages_range_fn fn, void* user)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        count_ = count;
        grain_ = grain ? grain : 1;
        fn_ = fn;
        user_ = user;
        next_ = 0;
        busy_ = kThreads;
        ++job_;
        start_.notify_all();
        done_.wait(lock, [this] { return busy_ == 0; });
    }

    // Turns a test host into one that may fan out every frame.
    void attach(Host& host)
    {
        host.api.flags = AGES_HOST_FLAG_FRAME_PARALLEL;
        host.api.user = &host;
        current() = this;
        host.api.worker_count = [](void*) -> uint32_t { return kThreads; };
        host.api.parallel_for = [](void*, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user) {
            current()->run(count, grain, fn, fn_user);
        };
    }

private:
    static ThreadPool*& current()
    {
        static ThreadPool* pool = nullptr;
        return pool;
    }
    void work(uint32_t worker)
    {
        uint64_t seen = 0;
        std::unique_lock<std::mutex> lock(mutex_);
        for (;;) {
            start_.wait(lock, [&] { return stop_ || job_ != seen; });
            if (stop_) return;
            seen = job_;
            while (next_ < count_) {
                const uint32_t begin = next_;
                const uint32_t end = count_ - begin > grain_ ? begin + grain_ : count_;
                next_ = end;
                lock.unlock();
                fn_(user_, begin, end, worker);
                lock.lock();
            }
            if (--busy_ == 0) done_.notify_one();
        }
    }

    std::thread threads_[kThreads];
    std::mutex mutex_;
    std::condition_variable start_, done_;
    uint32_t count_ = 0, grain_ = 1, next_ = 0, busy_ = 0;
    uint64_t job_ = 0;
    ages_range_fn fn_ = nullptr;
    void* user_ = nullptr;
    bool stop_ = false;
};

}  // namespace test

#endif
