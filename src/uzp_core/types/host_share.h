#pragma once

// How much of the machine one process takes: `UZP_THREADS` and `UZP_MEMORY_GB`, which
// `UzPainter.exe` sets from `--threads` and `--memory-gb` (src/main.cpp) and the processes it starts
// inherit. Several exports then run side by side without taking each other's processors and memory.
// Without them a process takes half of the threads: the machine is also somebody's desk.
// Neither changes a result: every loop gives the same bits on any number of threads, and a tile the
// memory has no room for is computed again.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string_view>
#include <thread>

#include "uzp_core/types/native_text.h"

namespace uzp::core {

inline constexpr unsigned kMaxShare = 1024;

/// A whole number from 1 to `kMaxShare`, or none.
[[nodiscard]] inline std::optional<unsigned> ParseShare(NativeView text) {
    if (text.empty() || text.size() > 4) return std::nullopt;
    unsigned value = 0;
    for (const NativeChar c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        value = value * 10 + static_cast<unsigned>(c - '0');
    }
    return value >= 1 && value <= kMaxShare ? std::optional(value) : std::nullopt;
}

inline constexpr const NativeChar* kThreadsVariable = UZP_NATIVE("UZP_THREADS");
inline constexpr const NativeChar* kMemoryVariable = UZP_NATIVE("UZP_MEMORY_GB");

[[nodiscard]] inline std::optional<unsigned> ShareOf(const NativeChar* variable) {
    const NativeChar* value = ReadEnvironment(variable);
    return value == nullptr ? std::nullopt : ParseShare(value);
}

/// Whether `variable` is unset, empty or a share: the entry point refuses to start on any other value.
[[nodiscard]] inline bool ShareIsValid(const NativeChar* variable) {
    const NativeChar* value = ReadEnvironment(variable);
    return value == nullptr || *value == 0 || ParseShare(value).has_value();
}

/// The threads of one loop of CPU work, the calling one included: `UZP_THREADS`, or half of the hardware's.
[[nodiscard]] inline unsigned HostThreads() {
    static const unsigned threads = ShareOf(kThreadsVariable).value_or(std::max(1u, std::thread::hardware_concurrency() / 2));
    return threads;
}

/// The memory the process may plan with, in bytes: `UZP_MEMORY_GB`, or none (what the machine has free).
[[nodiscard]] inline std::optional<std::uint64_t> HostMemory() {
    const std::optional<unsigned> gibibytes = ShareOf(kMemoryVariable);
    return gibibytes ? std::optional(std::uint64_t{*gibibytes} << 30) : std::nullopt;
}

}  // namespace uzp::core
