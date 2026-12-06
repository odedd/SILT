// The individual stages of the strip. Each core is rate-agnostic (it is told
// the sample rate it runs at) and keeps per-channel state for up to 2 channels.
#pragma once
#include "Filters.h"
#include "Rng.h"
#include <array>
#include <vector>

namespace silt
{
constexpr int kMaxCh = 2;

//==============================================================================
// DRIVE: two circuits. Signals are normalised so 0 VU RMS = 0.25 before shaping.
struct DriveCore
{
    enum { Tape = 0, FourTrack = 1 };
    // Maximum pre-gain per circuit. These, with the tape emphasis below, are what
    // keep foldback under the stated limits at 4x; raise them and the claim fails.
    static constexpr double kTapeGainDb = 9.5, kFourGainDb = 18.0;
    // concave knob law: most of the gain arrives early in the travel
    static double law (double drive) noexcept { return 1.0 - (1.0 - drive) * (1.0 - drive); }

    BiquadCoeffs pre, de, bump, bandHp, bandLp, honk, post;
    struct Ch { BiquadState pre, de, bump, bandHp, bandLp, honk, post; };
    std::array<Ch, kMaxCh> ch;
    double g = 1.0, invNorm = 1.0, norm = 1.0, bias = 0.0, biasOut = 0.0;

    void reset() noexcept { ch = {}; }

    void update (double fs, int circuit, double drive, double ref) noexcept
    {
        norm = ref * 4.0;
        invNorm = 1.0 / norm;
        post = BiquadCoeffs::lowpass (fs, 30000.0, 0.6);
        if (circuit == Tape)
        {
            g = dbToGain (kTapeGainDb * law (drive));
            bias = 0.2 * drive * drive;            // a tired machine drifts off centre
            biasOut = std::tanh (bias);
            const double e = 2.5 + 2.0 * drive;
            pre = BiquadCoeffs::highShelf (fs, 2500.0, 0.6, e);
            de = BiquadCoeffs::highShelf (fs, 2500.0, 0.6, -e);
            bump = BiquadCoeffs::peak (fs, 80.0, 0.9, 1.5 + 1.0 * drive);
        }
        else
        {
            g = dbToGain (kFourGainDb * law (drive));
            bias = 0.25;
            bandHp = BiquadCoeffs::highpass (fs, 140.0, 0.7);
            bandLp = BiquadCoeffs::lowpass (fs, 5500.0, 0.7);
            honk = BiquadCoeffs::peak (fs, 1300.0, 1.2, 2.0 + 4.0 * drive);
            biasOut = std::tanh (bias);
        }
    }

    inline double process (int circuit, int c, double x) noexcept
    {
        auto& s = ch[(size_t) c];
        double u = x * invNorm;
        double y;
        if (circuit == Tape)
        {
            u = s.pre.process (pre, u);
            y = fastTanh (g * u + bias) - biasOut;
            y = s.de.process (de, y);
            y = s.bump.process (bump, y);
        }
        else
        {
            u = s.bandLp.process (bandLp, s.bandHp.process (bandHp, u));
            y = fastTanh (g * u + bias) - biasOut;
            y = s.honk.process (honk, y);
        }
        return s.post.process (post, y) * norm;
    }
};

//==============================================================================
// TONE: Thin (HP 12 dB/oct), Muffle (LP 24 dB/oct), Peak, Tilt.
struct ToneCore
{
    BiquadCoeffs hp, lp1, lp2, tilt;
    struct Ch { BiquadState hp, lp1, lp2, tilt; };
    std::array<Ch, kMaxCh> ch;
    double gain = 1.0;
    bool useHp = true, useLp = true, useTilt = false;

    void reset() noexcept { ch = {}; }

    void update (double fs, double thinHz, double muffleHz, double peak, double tiltDb) noexcept
    {
        useHp = thinHz > 20.5;
        useLp = muffleHz < 19900.0;
        useTilt = std::abs (tiltDb) > 0.01;
        hp = BiquadCoeffs::highpass (fs, thinHz, 0.7071 + 2.3 * peak);
        lp1 = BiquadCoeffs::lowpass (fs, muffleHz, 0.5412);
        lp2 = BiquadCoeffs::lowpass (fs, muffleHz, 1.3066 + 2.5 * peak);
        tilt = BiquadCoeffs::highShelf (fs, 1000.0, 0.5, tiltDb);
        gain = dbToGain (-0.5 * tiltDb - ((useHp || useLp) ? 1.5 * peak : 0.0));
    }

    inline double process (int c, double x) noexcept
    {
        auto& s = ch[(size_t) c];
        if (useHp)   x = s.hp.process (hp, x);
        if (useLp)   x = s.lp2.process (lp2, s.lp1.process (lp1, x));
        if (useTilt) x = s.tilt.process (tilt, x);
        return x * gain;
    }
};

//==============================================================================
// SQUASH: cassette-style auto-level compressor, linked detection.
struct SquashCore
{
    BiquadCoeffs scHp;
    std::array<BiquadState, kMaxCh> scState;
    double env2 = 0.0;          // detector power
    double attCoef = 0.0, relCoef = 0.0;
    double thr = 1.0, ratio = 4.0, makeup = 1.0, ref = 0.125;
    bool thump = false;
    double gainTarget = 1.0;    // set each control tick
    double grDb = 0.0;

    void reset() noexcept { scState = {}; env2 = 0.0; gainTarget = 1.0; grDb = 0.0; }

    void update (double fs, double amount, double speed, bool thumpOn, double refLevel, double makeupGain) noexcept
    {
        ref = refLevel;
        thump = thumpOn;
        scHp = BiquadCoeffs::highpass (fs, 150.0, 0.7071);
        const double attMs = 2.0 * std::pow (20.0, speed);        // 2 .. 40 ms
        const double relMs = 80.0 * std::pow (15.0, speed);       // 80 .. 1200 ms
        attCoef = 1.0 - std::exp (-1.0 / (attMs * 0.001 * fs));
        relCoef = 1.0 - std::exp (-1.0 / (relMs * 0.001 * fs));
        thr = dbToGain (-30.0 * amount);                          // relative to 0 VU
        ratio = 2.0 + 10.0 * amount;
        makeup = makeupGain;
    }

    // Feed the detector with this sample's channels.
    inline void detect (const double* x, int nc) noexcept
    {
        double m = 0.0;
        for (int c = 0; c < nc; ++c)
        {
            const double v = thump ? scState[(size_t) c].process (scHp, x[c]) : x[c];
            m = std::max (m, v * v);
        }
        env2 += (m > env2 ? attCoef : relCoef) * (m - env2);
    }

    // Control-rate gain computer (soft knee, 6 dB).
    void computeGain() noexcept
    {
        const double levelDb = 10.0 * std::log10 (std::max (env2, 1.0e-20)) - gainToDb (ref);
        const double thrDb = gainToDb (thr);
        const double over = levelDb - thrDb;
        const double knee = 6.0;
        double reduction = 0.0;
        const double slope = 1.0 - 1.0 / ratio;
        if (over > knee * 0.5)        reduction = slope * over;
        else if (over > -knee * 0.5)  reduction = slope * (over + knee * 0.5) * (over + knee * 0.5) / (2.0 * knee);
        grDb = reduction;
        gainTarget = dbToGain (-reduction) * makeup;
    }
};

//==============================================================================
// CRUSH: fractional sample-rate reduction + bit reduction, RAW or VINTAGE.
struct CrushCore
{
    BiquadCoeffs aa1, aa2, rc1, rc2;
    struct Ch { BiquadState aa1, aa2, rc1, rc2; double held = 0.0, prev = 0.0; };
    std::array<Ch, kMaxCh> ch;
    double phase = 0.0, inc = 1.0, steps = 32768.0, fullScale = 1.0, invFullScale = 1.0;
    double threshold = 1.0, rate = 48000.0;
    int64_t holdIndex = 0;
    uint32_t jitterSeed = 0;

    void reset() noexcept { ch = {}; phase = 0.0; holdIndex = 0; threshold = 1.0; }

    // Tie the sample clock to the timeline: hold k happens at time (k + jitter_k) / rate,
    // so a render that starts elsewhere lands on the same sampling instants.
    void syncToTime (double seconds) noexcept
    {
        const double q = rate * seconds;
        holdIndex = (int64_t) std::floor (q);
        phase = q - (double) holdIndex;
        threshold = 1.0;
    }

    void update (double fs, double rateHz, double bits, double ref) noexcept
    {
        rate = rateHz;
        inc = std::min (1.0, rateHz / fs);
        steps = std::pow (2.0, bits - 1.0);
        fullScale = ref * 8.0;
        invFullScale = 1.0 / fullScale;
        const double fc = std::min (0.42 * rateHz, 0.45 * fs);
        aa1 = BiquadCoeffs::lowpass (fs, fc, 0.5412);
        aa2 = BiquadCoeffs::lowpass (fs, fc, 1.3066);
        rc1 = BiquadCoeffs::lowpass (fs, fc, 0.5412);
        rc2 = BiquadCoeffs::lowpass (fs, fc, 1.6);
    }

    // vintage: 0 = RAW, 1 = VINTAGE (crossfaded). In VINTAGE each sampling instant
    // is displaced by a hashed amount (converter clock jitter) that does not accumulate.
    inline void process (double* x, int nc, double vintage) noexcept
    {
        phase += inc;
        const bool sample = phase >= threshold;
        double frac = 0.0;
        if (sample)
        {
            frac = std::min (1.0, (phase - threshold) / inc);   // how far past the sampling instant we are
            phase -= 1.0;
            ++holdIndex;
            threshold = 1.0 + 0.12 * vintage * hashBi (jitterSeed, kJitter, holdIndex + 1);
        }
        for (int c = 0; c < nc; ++c)
        {
            auto& s = ch[(size_t) c];
            double in = x[c];
            if (vintage > 0.0)
                in = lerp (in, s.aa2.process (aa2, s.aa1.process (aa1, in)), vintage);
            if (sample)
            {
                const double v = lerp (in, s.prev, frac) * invFullScale;   // value at the exact instant
                s.held = std::round (v * steps) / steps * fullScale;
            }
            s.prev = in;
            double out = s.held;
            if (vintage > 0.0)
                out = lerp (out, s.rc2.process (rc2, s.rc1.process (rc1, out)), vintage);
            x[c] = out;
        }
    }
};

//==============================================================================
// SPEAKER: modelled transducers (band shape, resonances, cone breakup).
struct SpeakerVoicing
{
    double hpF, hpQ2;       // second HP section Q (0 = 12 dB/oct only)
    double lpF, lpQ2;       // second LP section Q (0 = 12 dB/oct only)
    double pkF[3], pkQ[3], pkG[3];
    double coneLp;          // band limit before the cone nonlinearity
    double asym;
};

inline const SpeakerVoicing& speakerVoicing (int v) noexcept
{
    static const SpeakerVoicing table[4] = {
        // PHONE earpiece
        { 320.0, 1.3, 3400.0, 1.3, { 1100.0, 2600.0, 500.0 }, { 2.0, 3.0, 1.5 }, { 5.0, 6.0, -2.0 }, 6000.0, 0.5 },
        // RADIO (small transistor set)
        { 180.0, 0.0, 4500.0, 0.0, { 350.0, 800.0, 2200.0 }, { 3.0, 1.5, 2.0 }, { 3.0, 4.0, 3.0 }, 8000.0, 0.35 },
        // TV
        { 110.0, 0.0, 9000.0, 0.0, { 220.0, 1800.0, 5000.0 }, { 2.5, 1.2, 2.0 }, { 4.0, 2.0, 2.0 }, 11000.0, 0.2 },
        // PA HORN
        { 400.0, 1.1, 5000.0, 0.9, { 1000.0, 2000.0, 3200.0 }, { 2.5, 3.0, 4.0 }, { 6.0, 5.0, 4.0 }, 7000.0, 0.6 },
    };
    return table[std::clamp (v, 0, 3)];
}

struct SpeakerCore
{
    BiquadCoeffs hp1, hp2, lp1, lp2, pk[3], cone;
    struct Ch { BiquadState hp1, hp2, lp1, lp2, pk[3], cone; };
    std::array<Ch, kMaxCh> ch;
    bool hasHp2 = false, hasLp2 = false;
    double g = 1.0, invG = 1.0, bias = 0.0, biasOut = 0.0, norm = 1.0, invNorm = 1.0;

    void reset() noexcept { ch = {}; }

    void update (double fs, int voicing, double breakup, double ref) noexcept
    {
        const auto& v = speakerVoicing (voicing);
        norm = ref * 4.0;
        invNorm = 1.0 / norm;
        hasHp2 = v.hpQ2 > 0.0;
        hasLp2 = v.lpQ2 > 0.0;
        hp1 = BiquadCoeffs::highpass (fs, v.hpF, hasHp2 ? 0.5412 : 0.7071);
        hp2 = BiquadCoeffs::highpass (fs, v.hpF, hasHp2 ? v.hpQ2 : 0.7071);
        lp1 = BiquadCoeffs::lowpass (fs, v.lpF, hasLp2 ? 0.5412 : 0.7071);
        lp2 = BiquadCoeffs::lowpass (fs, v.lpF, hasLp2 ? v.lpQ2 : 0.7071);
        for (int i = 0; i < 3; ++i)
            pk[i] = BiquadCoeffs::peak (fs, v.pkF[i], v.pkQ[i], v.pkG[i]);
        cone = BiquadCoeffs::lowpass (fs, v.coneLp, 0.7071);
        g = 0.5 * std::pow (8.0, breakup);       // max x4: with the cone band-limit this keeps foldback in spec
        invG = 1.0 / g;
        bias = v.asym * 0.3;
        biasOut = std::tanh (bias);
    }

    inline double process (int c, double x) noexcept
    {
        auto& s = ch[(size_t) c];
        double u = x * invNorm;
        u = s.hp1.process (hp1, u);
        if (hasHp2) u = s.hp2.process (hp2, u);
        for (int i = 0; i < 3; ++i)
            u = s.pk[i].process (pk[i], u);
        u = s.cone.process (cone, u);
        double y = (fastTanh (g * u + bias) - biasOut) * invG;
        y = s.lp1.process (lp1, y);
        if (hasLp2) y = s.lp2.process (lp2, y);
        return y * norm;
    }
};

//==============================================================================
// Fractional delay line with 4-point Lagrange interpolation.
struct DelayLine
{
    std::vector<double> buf;
    int mask = 0, writePos = 0;

    void prepare (int minSize)
    {
        int n = 1;
        while (n < minSize) n <<= 1;
        buf.assign ((size_t) n, 0.0);
        mask = n - 1;
        writePos = 0;
    }
    void reset() noexcept { std::fill (buf.begin(), buf.end(), 0.0); writePos = 0; }

    inline void write (double x) noexcept
    {
        buf[(size_t) writePos] = x;
        writePos = (writePos + 1) & mask;
    }

    // Delay in samples relative to the sample just written; must be >= 1.
    inline double read (double delay) const noexcept
    {
        const int di = (int) delay;
        const double f = delay - (double) di;
        const int p = writePos - 1 - di;
        if (f == 0.0)
            return buf[(size_t) (p & mask)];
        const double xm1 = buf[(size_t) ((p + 1) & mask)];
        const double x0 = buf[(size_t) (p & mask)];
        const double x1 = buf[(size_t) ((p - 1) & mask)];
        const double x2 = buf[(size_t) ((p - 2) & mask)];
        const double c0 = -f * (f - 1.0) * (f - 2.0) / 6.0;
        const double c1 = (f + 1.0) * (f - 1.0) * (f - 2.0) * 0.5;
        const double c2 = -(f + 1.0) * f * (f - 2.0) * 0.5;
        const double c3 = (f + 1.0) * f * (f - 1.0) / 6.0;
        return xm1 * c0 + x0 * c1 + x1 * c2 + x2 * c3;
    }
};
} // namespace silt
