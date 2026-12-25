#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#if defined(__x86_64__) || defined(_M_X64)
 #include <immintrin.h>
 #if defined(_MSC_VER)
  #include <intrin.h>
 #endif
 #define SFIM_X64 1
#endif

namespace sfim {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 2.0 * kPi;

inline double midiToHz(double note) { return 440.0 * std::pow(2.0, (note - 69.0) / 12.0); }
inline double hzToMidi(double hz) { return 69.0 + 12.0 * std::log2(hz / 440.0); }
inline double dbToGain(double db) { return std::pow(10.0, db / 20.0); }
inline double gainToDb(double g) { return 20.0 * std::log10(std::max(g, 1.0e-12)); }
/** Per-sample multiplier reaching -60 dB after t60 seconds. */
inline double decayPerSample(double t60, double sampleRate) {
    return std::exp(-6.907755278982137 / (std::max(t60, 1.0e-4) * sampleRate));
}

/** xorshift128+ PRNG: deterministic, allocation free, real-time safe. */
class Rng {
public:
    explicit Rng(uint64_t seed = 0x9E3779B97F4A7C15ull) { reseed(seed); }
    void reseed(uint64_t seed) {
        a = seed ^ 0x2545F4914F6CDD1Dull; b = (seed << 1) | 1ull;
        for (int i = 0; i < 8; ++i) next();
    }
    uint64_t next() {
        uint64_t x = a; const uint64_t y = b; a = y; x ^= x << 23;
        b = x ^ y ^ (x >> 17) ^ (y >> 26);
        return b + y;
    }
    float uniform() { return static_cast<float>(next() >> 40) * (1.0f / 16777216.0f); }
    float bipolar() { return uniform() * 2.0f - 1.0f; }
private:
    uint64_t a = 1, b = 2;
};

/** Bounded single-producer single-consumer queue. N must be a power of two. */
template <typename T, size_t N>
class SpscQueue {
    static_assert((N & (N - 1)) == 0, "N must be a power of two");
public:
    bool push(const T& v) {
        const size_t h = head.load(std::memory_order_relaxed);
        if (h - tail.load(std::memory_order_acquire) >= N) return false;
        data[h & (N - 1)] = v;
        head.store(h + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& v) {
        const size_t t = tail.load(std::memory_order_relaxed);
        if (t == head.load(std::memory_order_acquire)) return false;
        v = data[t & (N - 1)];
        tail.store(t + 1, std::memory_order_release);
        return true;
    }
private:
    std::array<T, N> data{};
    std::atomic<size_t> head{0}, tail{0};
};

/** Runtime CPU feature check (AVX2 + FMA with OS YMM state support). */
inline bool cpuHasAvx2() {
#if defined(SFIM_X64) && defined(_MSC_VER)
    int r[4]; __cpuid(r, 0); if (r[0] < 7) return false;
    __cpuid(r, 1);
    const bool osxsave = (r[2] & (1 << 27)) != 0, fma = (r[2] & (1 << 12)) != 0;
    if (!osxsave || !fma || (_xgetbv(0) & 6) != 6) return false;
    __cpuidex(r, 7, 0); return (r[1] & (1 << 5)) != 0;
#elif defined(SFIM_X64)
    return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
#else
    return false;
#endif
}

/** Flush denormals to zero for the lifetime of the object. */
class ScopedNoDenormals {
public:
#if defined(SFIM_X64)
    ScopedNoDenormals() : saved(_mm_getcsr()) { _mm_setcsr(saved | 0x8040); }
    ~ScopedNoDenormals() { _mm_setcsr(saved); }
private:
    unsigned saved;
#else
    ScopedNoDenormals() = default;
#endif
};

} // namespace sfim
