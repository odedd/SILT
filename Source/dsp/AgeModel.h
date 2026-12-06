// AGE make-up model. AGE closes Muffle and opens Thin; how much loudness that
// costs depends on what the rest of the chain already removed (a phone speaker
// has no top left to lose). This estimates K-weighted pink loudness through
// the static band shape of TONE, CRUSH (vintage filters) and SPEAKER from
// their magnitude responses, so the make-up is the loss AGE itself caused.
#pragma once
#include "Modules.h"
#include "Settings.h"

namespace silt
{
struct AgeModel
{
    static constexpr int kBands = 28;
    static constexpr double kFs = 192000.0;

    struct Context   // everything but the tone corners
    {
        bool toneOn = false, crushOn = false, speakerOn = false;
        bool thump = false, fourTrack = false;
        double peak = 0.0, tiltDb = 0.0, rateHz = 48000.0, vintage = 0.0, speakerAmt = 0.0;
        int voicing = 0;
        bool operator== (const Context&) const = default;
    };

    AgeModel()
    {
        KWeight k;
        k.prepare (kFs);
        for (int b = 0; b < kBands; ++b)
        {
            const double f = 25.0 * std::pow (800.0, (double) b / (kBands - 1));   // 25 Hz .. 20 kHz
            const double w = 2.0 * M_PI * f / kFs;
            c1[b] = std::cos (w);
            c2[b] = std::cos (2.0 * w);
            kw[b] = mag2 (k.shelf, b) * mag2 (k.hp, b);   // pink: equal power per log band
        }
    }

    // What AGE's tone moves do, in dB: the change in final (K-weighted) loudness,
    // and the change in level at the compressor's detector right after TONE.
    void estimate (const Context& c, double baseMuffle, double baseThin, double effMuffle, double effThin,
                   double& loudnessDb, double& detectorDb) noexcept
    {
        loudnessDb = detectorDb = 0.0;
        if (! c.toneOn || (baseMuffle == effMuffle && baseThin == effThin))
            return;
        if (! (c == ctx) || ! valid)
        {
            ctx = c;
            valid = true;
            buildRest();
            keyMuffle = keyThin = -1.0;
        }
        if (baseMuffle != keyMuffle || baseThin != keyThin)
        {
            keyMuffle = baseMuffle; keyThin = baseThin;
            effKeyMuffle = effKeyThin = -1.0;
            through (baseMuffle, baseThin, basePower, baseDet);
        }
        if (effMuffle != effKeyMuffle || effThin != effKeyThin)   // steady state costs nothing
        {
            effKeyMuffle = effMuffle; effKeyThin = effThin;
            double p, d;
            through (effMuffle, effThin, p, d);
            lastLoudDb = 10.0 * std::log10 (std::max (p, 1.0e-12) / basePower);
            lastDetDb = 10.0 * std::log10 (std::max (d, 1.0e-12) / baseDet);
        }
        loudnessDb = lastLoudDb;
        detectorDb = lastDetDb;
    }

private:
    double c1[kBands], c2[kBands], kw[kBands], rest[kBands];
    Context ctx;
    bool valid = false;
    double keyMuffle = -1.0, keyThin = -1.0, basePower = 1.0, baseDet = 1.0;
    double det[kBands];
    double effKeyMuffle = -1.0, effKeyThin = -1.0, lastLoudDb = 0.0, lastDetDb = 0.0;

    double mag2 (const BiquadCoeffs& q, int b) const noexcept
    {
        const double num = q.b0 * q.b0 + q.b1 * q.b1 + q.b2 * q.b2 + 2.0 * (q.b0 * q.b1 + q.b1 * q.b2) * c1[b] + 2.0 * q.b0 * q.b2 * c2[b];
        const double den = 1.0 + q.a1 * q.a1 + q.a2 * q.a2 + 2.0 * (q.a1 + q.a1 * q.a2) * c1[b] + 2.0 * q.a2 * c2[b];
        return num / std::max (den, 1.0e-18);
    }

    void buildRest() noexcept
    {
        CrushCore cr;
        SpeakerCore sp;
        if (ctx.crushOn)   cr.update (kFs, ctx.rateHz, 16.0, 0.125);
        if (ctx.speakerOn) sp.update (kFs, ctx.voicing, 0.0, 0.125);
        const auto scHp = BiquadCoeffs::highpass (kFs, 150.0, 0.7071);
        DriveCore four;
        four.update (kFs, DriveCore::FourTrack, 0.5, 0.125);
        for (int b = 0; b < kBands; ++b)
        {
            double p = kw[b];
            if (ctx.crushOn && ctx.vintage > 0.0)
            {
                const double h = std::sqrt (mag2 (cr.aa1, b) * mag2 (cr.aa2, b) * mag2 (cr.rc1, b) * mag2 (cr.rc2, b));
                const double g = 1.0 + ctx.vintage * (h - 1.0);
                p *= g * g;
            }
            if (ctx.speakerOn && ctx.speakerAmt > 0.0)
            {
                double h2 = mag2 (sp.hp1, b) * mag2 (sp.cone, b) * mag2 (sp.lp1, b);
                if (sp.hasHp2) h2 *= mag2 (sp.hp2, b);
                if (sp.hasLp2) h2 *= mag2 (sp.lp2, b);
                for (int i = 0; i < 3; ++i) h2 *= mag2 (sp.pk[i], b);
                const double g = 1.0 + ctx.speakerAmt * (std::sqrt (h2) - 1.0);
                p *= g * g;
            }
            // what reaches TONE: the 4-track circuit has already narrowed the band
            const double src = ctx.fourTrack ? mag2 (four.bandHp, b) * mag2 (four.bandLp, b) * mag2 (four.honk, b) : 1.0;
            rest[b] = p * src;
            det[b] = src * (ctx.thump ? mag2 (scHp, b) : 1.0);
        }
    }

    void through (double muffleHz, double thinHz, double& loud, double& detector) noexcept
    {
        ToneCore t;
        t.update (kFs, thinHz, muffleHz, ctx.peak, ctx.tiltDb);
        loud = detector = 0.0;
        for (int b = 0; b < kBands; ++b)
        {
            double p = 1.0;
            if (t.useHp)   p *= mag2 (t.hp, b);
            if (t.useLp)   p *= mag2 (t.lp1, b) * mag2 (t.lp2, b);
            if (t.useTilt) p *= mag2 (t.tilt, b);
            loud += p * rest[b];
            detector += p * det[b];
        }
    }
};
} // namespace silt
