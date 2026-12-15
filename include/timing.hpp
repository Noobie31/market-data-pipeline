#pragma once
// Cheap timestamps. On x86 we read the CPU cycle counter (rdtsc, ~7 ns) instead of
// std::chrono (~20-25 ns), so measuring a ~50 ns operation doesn't swamp it.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <vector>
#if defined(__x86_64__)
#include <x86intrin.h>
#endif

namespace ll {

inline uint64_t steady_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

inline uint64_t now_ticks() {
#if defined(__x86_64__)
    return __rdtsc();
#else
    return steady_ns();
#endif
}

// How many ticks pass per nanosecond. Calibrated once (~100 ms busy wait).
inline double ticks_per_ns() {
    static const double v = [] {
#if defined(__x86_64__)
        uint64_t t0 = steady_ns();
        uint64_t c0 = __rdtsc();
        while (steady_ns() - t0 < 100'000'000ULL) {}
        uint64_t t1 = steady_ns();
        uint64_t c1 = __rdtsc();
        return double(c1 - c0) / double(t1 - t0);
#else
        return 1.0;
#endif
    }();
    return v;
}

struct Percentiles {
    double p50, p99, p999, max;
};

// Input in ticks, output in nanoseconds.
inline Percentiles percentiles_ns(std::vector<uint32_t>& ticks) {
    std::sort(ticks.begin(), ticks.end());
    auto at = [&](double q) {
        size_t i = std::min(ticks.size() - 1, size_t(q * double(ticks.size())));
        return double(ticks[i]) / ticks_per_ns();
    };
    return {at(0.50), at(0.99), at(0.999), double(ticks.back()) / ticks_per_ns()};
}

}  // namespace ll
