#pragma once

// One loop over a range of elements on every hardware thread (cpu_store.cpp and the production
// rasters, production_sources.h).

#include <algorithm>
#include <cstddef>
#include <exception>
#include <thread>
#include <vector>

#include <immintrin.h>

namespace uzp::evaluator {

/// Runs `body(first, last)` over [0, count) split into contiguous ranges, one per hardware thread,
/// the calling thread taking the first (B19, decision 246). Every element is computed by the same
/// code from the same inputs and written by exactly one thread, so the result is the
/// single-threaded one bit for bit; each worker first takes the caller's MXCSR (rounding,
/// flush-to-zero, denormals-are-zero), the state the arithmetic runs under. An exception is
/// rethrown once every range has ended: the one of the first range that threw, which holds the
/// first element whose computation throws, as the single-threaded loop would have thrown it.
template <typename Body>
void ForEachRange(size_t count, const Body& body) {
    const size_t ranges = std::clamp<size_t>(std::thread::hardware_concurrency(), 1, std::max<size_t>(count, 1));
    if (ranges == 1) {
        body(size_t{0}, count);
        return;
    }
    const size_t step = (count + ranges - 1) / ranges;
    const unsigned int control = _mm_getcsr();
    std::vector<std::exception_ptr> failures(ranges);
    const auto run = [&](size_t range) {
        try {
            body(range * step, std::min(count, (range + 1) * step));
        } catch (...) {
            failures[range] = std::current_exception();
        }
    };
    std::vector<std::thread> workers;
    workers.reserve(ranges - 1);
    for (size_t range = 1; range < ranges && range * step < count; ++range) {
        try {
            workers.emplace_back([&run, control, range] {
                _mm_setcsr(control);
                run(range);
            });
        } catch (...) {
            run(range);  // no thread to start: this one computes the range
        }
    }
    run(0);
    for (std::thread& worker : workers) worker.join();
    for (const std::exception_ptr& failure : failures) {
        if (failure) std::rethrow_exception(failure);
    }
}

}  // namespace uzp::evaluator
