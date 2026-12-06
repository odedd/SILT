// Small building blocks: biquads, one-poles, smoothers, K-weighting.
#pragma once
#include <algorithm>
#include <cmath>

namespace silt
{
inline double dbToGain (double db) noexcept   { return std::pow (10.0, db * 0.05); }
inline double gainToDb (double g) noexcept    { return 20.0 * std::log10 (std::max (g, 1.0e-12)); }
inline double clamp01 (double x) noexcept     { return x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x); }
inline double lerp (double a, double b, double t) noexcept { return a + (b - a) * t; }
inline double smoothstep (double x) noexcept  { x = clamp01 (x); return x * x * (3.0 - 2.0 * x); }

// tanh through a single exp: exact to rounding, and noticeably cheaper than std::tanh.
inline double fastTanh (double x) noexcept
{
    const double e = std::exp (2.0 * std::clamp (x, -20.0, 20.0));
    return (e - 1.0) / (e + 1.0);
}

struct BiquadCoeffs
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;

    static BiquadCoeffs make (double b0, double b1, double b2, double a0, double a1, double a2) noexcept
    {
        const double inv = 1.0 / a0;
        return { b0 * inv, b1 * inv, b2 * inv, a1 * inv, a2 * inv };
    }

    static double limitFreq (double f, double fs) noexcept { return std::clamp (f, 5.0, fs * 0.49); }

    static BiquadCoeffs lowpass (double fs, double f, double q) noexcept
    {
        const double w = 2.0 * M_PI * limitFreq (f, fs) / fs, c = std::cos (w), al = std::sin (w) / (2.0 * q);
        return make ((1 - c) * 0.5, 1 - c, (1 - c) * 0.5, 1 + al, -2 * c, 1 - al);
    }
    static BiquadCoeffs highpass (double fs, double f, double q) noexcept
    {
        const double w = 2.0 * M_PI * limitFreq (f, fs) / fs, c = std::cos (w), al = std::sin (w) / (2.0 * q);
        return make ((1 + c) * 0.5, -(1 + c), (1 + c) * 0.5, 1 + al, -2 * c, 1 - al);
    }
    static BiquadCoeffs peak (double fs, double f, double q, double gainDb) noexcept
    {
        const double a = std::pow (10.0, gainDb / 40.0);
        const double w = 2.0 * M_PI * limitFreq (f, fs) / fs, c = std::cos (w), al = std::sin (w) / (2.0 * q);
        return make (1 + al * a, -2 * c, 1 - al * a, 1 + al / a, -2 * c, 1 - al / a);
    }
    static BiquadCoeffs highShelf (double fs, double f, double q, double gainDb) noexcept
    {
        const double a = std::pow (10.0, gainDb / 40.0);
        const double w = 2.0 * M_PI * limitFreq (f, fs) / fs, c = std::cos (w), al = std::sin (w) / (2.0 * q);
        const double r = 2.0 * std::sqrt (a) * al;
        return make (a * ((a + 1) + (a - 1) * c + r), -2 * a * ((a - 1) + (a + 1) * c), a * ((a + 1) + (a - 1) * c - r),
                     (a + 1) - (a - 1) * c + r, 2 * ((a - 1) - (a + 1) * c), (a + 1) - (a - 1) * c - r);
    }
    static BiquadCoeffs lowShelf (double fs, double f, double q, double gainDb) noexcept
    {
        const double a = std::pow (10.0, gainDb / 40.0);
        const double w = 2.0 * M_PI * limitFreq (f, fs) / fs, c = std::cos (w), al = std::sin (w) / (2.0 * q);
        const double r = 2.0 * std::sqrt (a) * al;
        return make (a * ((a + 1) - (a - 1) * c + r), 2 * a * ((a - 1) - (a + 1) * c), a * ((a + 1) - (a - 1) * c - r),
                     (a + 1) + (a - 1) * c + r, -2 * ((a - 1) + (a + 1) * c), (a + 1) + (a - 1) * c - r);
    }
};

// Transposed direct form II state for one channel.
struct BiquadState
{
    double z1 = 0, z2 = 0;
    void reset() noexcept { z1 = z2 = 0; }
    inline double process (const BiquadCoeffs& c, double x) noexcept
    {
        const double y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        return y;
    }
};

struct OnePole
{
    double z = 0;
    void reset() noexcept { z = 0; }
    static double coeff (double fs, double f) noexcept { return 1.0 - std::exp (-2.0 * M_PI * f / fs); }
    inline double lp (double a, double x) noexcept { z += a * (x - z); return z; }
};

// One-pole parameter smoother evaluated at control rate; snaps so settled
// values are exact (needed for the null guarantees).
struct Smooth
{
    double v = 0, target = 0;
    void snap (double t) noexcept { v = target = t; }
    inline void tick (double coef) noexcept
    {
        const double d = target - v;
        if (std::abs (d) < 1.0e-7 * (1.0 + std::abs (target))) v = target;
        else v += coef * d;
    }
    bool settled() const noexcept { return v == target; }
};

// Linear 0..1 fader for switch crossfades.
struct Fade
{
    double v = 0, target = 0;
    void snap (double t) noexcept { v = target = t; }
    inline void tick (double step) noexcept
    {
        if (v < target)      v = std::min (target, v + step);
        else if (v > target) v = std::max (target, v - step);
    }
    bool active() const noexcept { return v != target; }
};

// ITU-R BS.1770 K-weighting, designed for any sample rate.
struct KWeight
{
    BiquadCoeffs shelf, hp;
    BiquadState s1, s2;
    void prepare (double fs) noexcept
    {
        shelf = BiquadCoeffs::highShelf (fs, 1681.97, 0.7071752, 3.99984);
        hp = BiquadCoeffs::highpass (fs, 38.135, 0.5003);
        s1.reset(); s2.reset();
    }
    inline double process (double x) noexcept { return s2.process (hp, s1.process (shelf, x)); }
};
} // namespace silt
