#pragma once

// The processor's optional instructions, for the few functions compiled for them (`target` attribute).

#include <cpuid.h>

namespace uzp::core {

/// Whether the processor has AVX2 and the system saves its registers.
[[nodiscard]] inline bool HasAvx2() {
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (__get_cpuid(1, &a, &b, &c, &d) == 0 || (c & bit_OSXSAVE) == 0) return false;
    unsigned saved = 0, high = 0;
    __asm__ volatile("xgetbv" : "=a"(saved), "=d"(high) : "c"(0));
    return (saved & 0x6u) == 0x6u && __get_cpuid_count(7, 0, &a, &b, &c, &d) != 0 && (b & bit_AVX2) != 0;
}

}  // namespace uzp::core
