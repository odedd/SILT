// Everything the engine needs to know, in natural units, plus the AGE macro:
// a non-destructive offset computed from base values, never written back.
#pragma once
#include "Filters.h"

namespace silt
{
enum Module { mNoise = 0, mDrive, mTone, mSquash, mCrush, mWobble, mSpeaker, kNumModules };
enum Profile { pDrums = 0, pKeys, pVocal, pBus, kNumProfiles };

struct Settings
{
    // AGE
    double age = 0.0;                   // 0..1
    int profile = pKeys;
    bool ageExclude[kNumModules] = {};  // speaker entry unused: AGE never moves it

    bool on[kNumModules] = { true, true, true, false, false, true, true };

    // INPUT
    double inTrimDb = 0.0, calDb = -18.0;
    bool polL = false, polR = false;

    // NOISE
    double noiseLevel = 0.2, hiss = 0.7, crackle = 0.3, hum = 0.0, follow = 0.5;
    bool hum60 = false, entryOver = false;

    // DRIVE
    double drive = 0.3;
    int circuit = 0;

    // TONE
    double muffleHz = 12000.0, thinHz = 20.0, peak = 0.0, tiltDb = 0.0;

    // SQUASH
    double squash = 0.3, squashSpeed = 0.5, squashMix = 1.0;
    bool thump = false, squashPre = false;

    // CRUSH
    double rateHz = 48000.0, bits = 16.0;
    bool vintage = true;

    // WOBBLE
    double wobble = 0.15, balance = 0.5, wobbleSpeed = 1.0, azimuth = 0.0;
    double dropRandom = 0.0, dropDepth = 0.6, dropLenMs = 180.0;
    bool dropNow = false;

    // SPEAKER
    double speaker = 0.0, breakup = 0.3;
    int voicing = 1;
    bool driverStereo = false;

    // OUTPUT
    double mix = 1.0, outTrimDb = 0.0, ceilDb = -0.3, matchDb = 0.0;
    bool ceilOn = true, delta = false, monoAudition = false;

    // RENDER
    int seed = 1977;
    double slipSec = 0.0;

    bool hostBypass = false;
};

// Knob-travel mappings (0..1) for the log-scaled face controls.
inline double muffleToPos (double hz) noexcept  { return clamp01 (std::log (20000.0 / hz) / std::log (40.0)); }
inline double posToMuffle (double p) noexcept   { return 20000.0 * std::pow (40.0, -clamp01 (p)); }
inline double thinToPos (double hz) noexcept    { return clamp01 (std::log (hz / 20.0) / std::log (100.0)); }
inline double posToThin (double p) noexcept     { return 20.0 * std::pow (100.0, clamp01 (p)); }
inline double rateToPos (double hz) noexcept    { return clamp01 (std::log (48000.0 / hz) / std::log (48.0)); }
inline double posToRate (double p) noexcept     { return 48000.0 * std::pow (48.0, -clamp01 (p)); }

struct AgeProfile
{
    double drive;           // knob travel added at AGE 100
    double muffleFloorHz;   // AGE never takes Muffle below this
    double thinCeilHz;      // AGE never takes Thin above this (0 = not moved)
    double squash;
    double rateFloorHz;     // 0 = not moved
    double wobble;
    double wobbleCeil;      // knob position AGE never exceeds (cents / 35)
    double noise;
};

inline const AgeProfile& ageProfile (int p) noexcept
{
    static const AgeProfile table[kNumProfiles] = {
        { 0.70, 6000.0,   0.0, 0.50,  9000.0, 0.15,  5.0 / 35.0, 0.25 },   // DRUMS
        { 0.30, 3500.0, 120.0, 0.25, 16000.0, 0.55, 20.0 / 35.0, 0.45 },   // KEYS
        { 0.35, 4500.0, 250.0, 0.40, 14000.0, 0.12,  5.0 / 35.0, 0.30 },   // VOCAL
        { 0.20, 9000.0,   0.0, 0.20,     0.0, 0.10,  4.0 / 35.0, 0.15 },   // BUS
    };
    return table[p < 0 ? 0 : (p >= kNumProfiles ? kNumProfiles - 1 : p)];
}

// What the engine actually runs with once AGE is applied.
struct Effective
{
    double drive, muffleHz, thinHz, squash, rateHz, wobble, noiseLevel;
};

inline Effective computeEffective (const Settings& s) noexcept
{
    Effective e { s.drive, s.muffleHz, s.thinHz, s.squash, s.rateHz, s.wobble, s.noiseLevel };
    const double a = clamp01 (s.age);
    if (a <= 0.0)
        return e;

    const auto& p = ageProfile (s.profile);
    // Staged curves: drive, muffle and floor from the start; wobble and squash
    // arrive after 30; crush only after 70.
    const double early = std::pow (a, 0.85);
    const double mid = smoothstep ((a - 0.3) / 0.7);
    const double late = smoothstep ((a - 0.7) / 0.3);

    auto towards = [] (double basePos, double limitPos, double amount)
    {
        return basePos >= limitPos ? basePos : basePos + (limitPos - basePos) * amount;
    };

    if (! s.ageExclude[mDrive])
        e.drive = clamp01 (s.drive + p.drive * early);
    if (! s.ageExclude[mTone])
    {
        e.muffleHz = posToMuffle (towards (muffleToPos (s.muffleHz), muffleToPos (p.muffleFloorHz), early));
        if (p.thinCeilHz > 0.0)
            e.thinHz = posToThin (towards (thinToPos (s.thinHz), thinToPos (p.thinCeilHz), early));
    }
    if (! s.ageExclude[mNoise])
        e.noiseLevel = clamp01 (s.noiseLevel + p.noise * early);
    if (! s.ageExclude[mSquash])
        e.squash = clamp01 (s.squash + p.squash * mid);
    if (! s.ageExclude[mWobble])
        e.wobble = std::max (s.wobble, std::min (s.wobble + p.wobble * mid, p.wobbleCeil));
    if (! s.ageExclude[mCrush] && p.rateFloorHz > 0.0)
        e.rateHz = posToRate (towards (rateToPos (s.rateHz), rateToPos (p.rateFloorHz), late));
    return e;
}
} // namespace silt
