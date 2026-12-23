#pragma once

// One loop over a range of elements on the process's threads, the hardware's unless it was given
// fewer (uzp_core/types/host_share.h) (cpu_store.cpp and the production
// rasters, production_sources.h; the export's padding and encoding).

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <immintrin.h>

#include "uzp_core/types/host_share.h"

namespace uzp::evaluator {

/// The threads of `ForEachRange`, one less than `core::HostThreads()`: started by the first loop and kept
/// until the process ends, since a loop is often shorter than the start of a thread.
class RangeWorkers {
public:
    /// Never destroyed: the process ends with its threads waiting.
    static RangeWorkers& Instance() {
        static auto* const workers = new RangeWorkers(core::HostThreads() - 1);
        return *workers;
    }

    [[nodiscard]] size_t Count() const { return m_count; }

    /// Runs `body(i)` for every i in [0, count), the calling thread too, and returns when all have ended.
    /// The caller can finish the loop alone, so a loop inside a loop or two callers at once cannot
    /// wait for each other. `body` does not throw.
    void Run(size_t count, const std::function<void(size_t)>& body) {
        const auto loop = std::make_shared<Loop>(count, &body);
        {
            const std::lock_guard<std::mutex> lock(m_mutex);
            m_loops.push_back(loop);
        }
        m_waiting.notify_all();
        std::unique_lock<std::mutex> lock(m_mutex);
        Work(*loop, lock);
        std::erase(m_loops, loop);
        m_ended.wait(lock, [&] { return loop->running == 0; });
    }

private:
    struct Loop {
        Loop(size_t count, const std::function<void(size_t)>* body) : count(count), body(body) {}
        size_t count;
        size_t next = 0;
        size_t running = 0;
        const std::function<void(size_t)>* body;  // the caller's: alive until `running` is 0 and none is left
    };

    explicit RangeWorkers(unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            try {
                std::thread([this] { Wait(); }).detach();
                ++m_count;
            } catch (const std::exception&) {
                return;  // no thread to start: the callers do the rest
            }
        }
    }

    /// Takes elements of `loop` until none is left. Holds `lock` but while it runs one.
    void Work(Loop& loop, std::unique_lock<std::mutex>& lock) {
        while (loop.next < loop.count) {
            const size_t element = loop.next++;
            ++loop.running;
            lock.unlock();
            (*loop.body)(element);
            lock.lock();
            if (--loop.running == 0 && loop.next == loop.count) m_ended.notify_all();
        }
    }

    void Wait() {
        std::unique_lock<std::mutex> lock(m_mutex);
        for (;;) {
            std::shared_ptr<Loop> open;
            m_waiting.wait(lock, [&] {
                const auto found = std::find_if(m_loops.begin(), m_loops.end(),
                                                [](const auto& loop) { return loop->next < loop->count; });
                if (found != m_loops.end()) open = *found;
                return open != nullptr;
            });
            Work(*open, lock);
        }
    }

    std::mutex m_mutex;
    std::condition_variable m_waiting;
    std::condition_variable m_ended;
    std::deque<std::shared_ptr<Loop>> m_loops;
    size_t m_count = 0;
};

/// Runs `body(first, last)` over [0, count) split into contiguous ranges, a few per thread
/// (B19, decision 246). Every element is computed by the same code from the same inputs and written by
/// exactly one thread, so the result is the single-threaded one bit for bit; each range first takes
/// the caller's MXCSR (rounding, flush-to-zero, denormals-are-zero), the state the arithmetic runs
/// under. An exception is rethrown once every range has ended: the one of the first range that threw,
/// which holds the first element whose computation throws, as the single-threaded loop would have
/// thrown it.
template <typename Body>
void ForEachRange(size_t count, const Body& body) {
    RangeWorkers& workers = RangeWorkers::Instance();
    const size_t threads = workers.Count() + 1;
    if (threads == 1 || count <= 1) {
        body(size_t{0}, count);
        return;
    }
    const size_t step = (count + std::min(count, threads * 4) - 1) / std::min(count, threads * 4);
    const size_t ranges = (count + step - 1) / step;
    const unsigned int control = _mm_getcsr();
    std::vector<std::exception_ptr> failures(ranges);
    workers.Run(ranges, [&](size_t range) {
        const unsigned int own = _mm_getcsr();
        _mm_setcsr(control);
        try {
            body(range * step, std::min(count, (range + 1) * step));
        } catch (...) {
            failures[range] = std::current_exception();
        }
        _mm_setcsr(own);
    });
    for (const std::exception_ptr& failure : failures) {
        if (failure) std::rethrow_exception(failure);
    }
}

}  // namespace uzp::evaluator
