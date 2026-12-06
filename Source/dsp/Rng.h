// Stateless randomness: every value is a pure function of (seed, stream, index).
// Nothing here keeps state, so a render never depends on where playback started.
#pragma once
#include <cmath>
#include <cstdint>

namespace silt
{
inline uint64_t mix64 (uint64_t x) noexcept
{
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

inline uint64_t hashKey (uint32_t seed, uint32_t stream, int64_t index) noexcept
{
    return mix64 (mix64 ((uint64_t) seed * 0x100000001B3ull + stream) ^ (uint64_t) index);
}

// Uniform in [0, 1)
inline double hash01 (uint32_t seed, uint32_t stream, int64_t index) noexcept
{
    return (double) (hashKey (seed, stream, index) >> 11) * (1.0 / 9007199254740992.0);
}

// Uniform in [-1, 1)
inline double hashBi (uint32_t seed, uint32_t stream, int64_t index) noexcept
{
    return hash01 (seed, stream, index) * 2.0 - 1.0;
}

// Smooth value noise in [-1, 1]: hashed lattice values joined with a quintic
// fade (C2 continuous), evaluated at lattice coordinate x.
inline double valueNoise (uint32_t seed, uint32_t stream, double x) noexcept
{
    const double fl = std::floor (x);
    const auto i = (int64_t) fl;
    const double f = x - fl;
    const double a = hashBi (seed, stream, i);
    const double b = hashBi (seed, stream, i + 1);
    const double u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return a + (b - a) * u;
}

enum Stream : uint32_t
{
    kDrift = 1, kWowWander, kFlutterA, kFlutterB, kAzimuth,
    kDropEvent, kDropPos, kDropDepth, kDropLen,
    kHissL, kHissR, kCrackEvent, kCrackPos, kCrackAmp, kCrackTone, kCrackPan,
    kJitter, kHumPhase, kCalNoise
};
} // namespace silt
