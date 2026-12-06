// Level honesty: each compensated stage is measured once with pink noise at
// calibration level (K-weighted) and the make-up gains are tabulated, so that
// toggling a module barely moves loudness. Computed once per process.
#pragma once
#include "Modules.h"
#include "Settings.h"
#include <mutex>

namespace silt
{
struct Calibration
{
    static constexpr int kN = 9;
    static constexpr int kBreak = 5;
    static constexpr int kLp = 13;

    double drive[2][kN] {};       // linear make-up vs drive
    double squash[kN] {};         // linear make-up vs amount
    double crush[2][kN] {};       // [raw, vintage] vs rate knob position
    double speaker[4][kBreak] {}; // per voicing vs breakup, fully through the speaker
    double speakerBlend[4][kBreak][5] {}; // extra make-up for partial Amount (0, .25, .5, .75, 1)
    double lpLossDb[kLp] {};      // loudness lost to Muffle vs knob position
    double hpLossDb[kN] {};       // loudness lost to Thin vs knob position

    double speakerBlendGain (int voicing, double breakup, double amount) const noexcept
    {
        const int v = std::clamp (voicing, 0, 3);
        const double x = clamp01 (breakup) * (kBreak - 1);
        const int i = std::min ((int) x, kBreak - 2);
        return lerp (interp (speakerBlend[v][i], 5, amount), interp (speakerBlend[v][i + 1], 5, amount), x - i);
    }

    static double interp (const double* t, int n, double pos) noexcept
    {
        const double x = clamp01 (pos) * (double) (n - 1);
        const int i = std::min ((int) x, n - 2);
        return lerp (t[i], t[i + 1], x - (double) i);
    }

    static const Calibration& get()
    {
        static Calibration instance;
        static std::once_flag once;
        std::call_once (once, [] { instance.build(); });
        return instance;
    }

private:
    static constexpr double kFs = 96000.0;
    static constexpr double kRef = 0.125;
    std::vector<double> noise;
    double msIn = 1.0;

    template <typename Fn>
    double measure (Fn&& processSample, int passes = 1)
    {
        KWeight k;
        k.prepare (kFs);
        double acc = 0.0;
        int count = 0;
        const int skip = (int) noise.size() / 8;
        for (int p = 0; p < passes; ++p)
            for (size_t i = 0; i < noise.size(); ++i)
            {
                const double y = k.process (processSample (noise[i]));
                if (p == passes - 1 && (int) i >= skip) { acc += y * y; ++count; }
            }
        return acc / std::max (1, count);
    }

    static double gainFor (double msInRef, double msOut) noexcept
    {
        return std::sqrt (msInRef / std::max (msOut, 1.0e-20));
    }

    void build()
    {
        // Deterministic pink noise at calibration level.
        const int n = (int) (kFs * 0.5);
        noise.resize ((size_t) n);
        double b0 = 0, b1 = 0, b2 = 0, sum = 0;
        for (int i = 0; i < n; ++i)
        {
            const double w = hashBi (7u, kCalNoise, i);
            b0 = 0.99765 * b0 + w * 0.0990460;
            b1 = 0.96300 * b1 + w * 0.2965164;
            b2 = 0.57000 * b2 + w * 1.0526913;
            const double v = b0 + b1 + b2 + w * 0.1848;
            noise[(size_t) i] = v;
            sum += v * v;
        }
        const double norm = kRef / std::sqrt (sum / n);
        for (auto& v : noise) v *= norm;

        msIn = measure ([] (double x) { return x; });

        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < kN; ++i)
            {
                DriveCore d;
                d.update (kFs, c, (double) i / (kN - 1), kRef);
                drive[c][i] = gainFor (msIn, measure ([&] (double x) { return d.process (c, 0, x); }));
            }

        for (int i = 0; i < kN; ++i)
        {
            SquashCore s;
            s.update (kFs, (double) i / (kN - 1), 0.5, false, kRef, 1.0);
            int tick = 0;
            double g = 1.0;
            squash[i] = gainFor (msIn, measure ([&] (double x)
            {
                s.detect (&x, 1);
                if ((tick++ & 31) == 0) { s.computeGain(); g = s.gainTarget; }
                return x * g;
            }, 3));
        }

        for (int v = 0; v < 2; ++v)
            for (int i = 0; i < kN; ++i)
            {
                CrushCore c;
                c.update (kFs, posToRate ((double) i / (kN - 1)), 16.0, kRef);
                crush[v][i] = gainFor (msIn, measure ([&] (double x)
                {
                    double y = x;
                    c.process (&y, 1, (double) v);
                    return y;
                }));
            }

        for (int v = 0; v < 4; ++v)
            for (int i = 0; i < kBreak; ++i)
            {
                SpeakerCore s;
                s.update (kFs, v, (double) i / (kBreak - 1), kRef);
                speaker[v][i] = gainFor (msIn, measure ([&] (double x) { return s.process (0, x); }));
                // dry and speaker are not in phase, so a partial blend needs its own make-up
                speakerBlend[v][i][0] = speakerBlend[v][i][4] = 1.0;
                for (int a = 1; a < 4; ++a)
                {
                    s.reset();
                    const double amt = 0.25 * a, full = speaker[v][i];
                    speakerBlend[v][i][a] = gainFor (msIn, measure ([&] (double x)
                                                     { return x + amt * (full * s.process (0, x) - x); }));
                }
            }

        for (int i = 0; i < kLp; ++i)
        {
            ToneCore t;
            t.update (kFs, 20.0, posToMuffle ((double) i / (kLp - 1)), 0.0, 0.0);
            lpLossDb[i] = 10.0 * std::log10 (measure ([&] (double x) { return t.process (0, x); }) / msIn);
        }
        for (int i = 0; i < kN; ++i)
        {
            ToneCore t;
            t.update (kFs, posToThin ((double) i / (kN - 1)), 20000.0, 0.0, 0.0);
            hpLossDb[i] = 10.0 * std::log10 (measure ([&] (double x) { return t.process (0, x); }) / msIn);
        }
        noise.clear();
        noise.shrink_to_fit();
    }
};
} // namespace silt
