// Host parameters. IDs are frozen: sessions and automation refer to them.
// One table drives the host layout, the Settings snapshot the engine reads,
// preset/slot storage and value formatting in the editor.
#pragma once
#include "dsp/Settings.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <functional>

namespace silt::params
{
enum Kind { kFloat, kBool, kChoice, kInt };
enum Unit { uNone, uPct, uDb, uHz, uMs, uSec, uBits, uTimes, uDbfs };
enum Map { mLin, mMuffle, mThin, mRate, mLog };

struct Def
{
    const char* id;
    const char* name;
    Kind kind;
    Unit unit;
    Map map;
    float lo, hi, def;
    juce::StringArray choices;
    bool inPreset;      // stored in presets and A/B slots (the rest belongs to the session)
    std::function<double (const Settings&)> get;
    std::function<void (Settings&, double)> set;
};

inline const char* const kBypassId = "bypass";

inline const std::vector<Def>& defs()
{
    static const std::vector<Def> table = []
    {
        std::vector<Def> v;
        const Settings d;
        auto num = [&] (const char* id, const char* name, Unit u, Map m, float lo, float hi, double Settings::* p, bool preset = true)
        {
            v.push_back ({ id, name, kFloat, u, m, lo, hi, (float) (d.*p), {}, preset,
                           [p] (const Settings& s) { return s.*p; }, [p] (Settings& s, double x) { s.*p = x; } });
        };
        auto flag = [&] (const char* id, const char* name, bool Settings::* p, bool preset = true)
        {
            v.push_back ({ id, name, kBool, uNone, mLin, 0, 1, (d.*p) ? 1.0f : 0.0f, {}, preset,
                           [p] (const Settings& s) { return (s.*p) ? 1.0 : 0.0; }, [p] (Settings& s, double x) { s.*p = x >= 0.5; } });
        };
        auto pick = [&] (const char* id, const char* name, juce::StringArray c, int Settings::* p)
        {
            v.push_back ({ id, name, kChoice, uNone, mLin, 0, (float) (c.size() - 1), (float) (d.*p), c, true,
                           [p] (const Settings& s) { return (double) (s.*p); }, [p] (Settings& s, double x) { s.*p = (int) std::lround (x); } });
        };
        auto toggleAsChoice = [&] (const char* id, const char* name, juce::StringArray c, bool Settings::* p)
        {
            v.push_back ({ id, name, kChoice, uNone, mLin, 0, 1, (d.*p) ? 1.0f : 0.0f, c, true,
                           [p] (const Settings& s) { return (s.*p) ? 1.0 : 0.0; }, [p] (Settings& s, double x) { s.*p = x >= 0.5; } });
        };
        static const char* modId[kNumModules] = { "noise", "drive", "tone", "squash", "crush", "wobble", "speaker" };
        static const char* modName[kNumModules] = { "Noise", "Drive", "Tone", "Squash", "Crush", "Wobble", "Speaker" };
        static juce::StringArray keep;   // owns the composed id/name strings
        auto owned = [] (const juce::String& s) { keep.add (s); return keep.getReference (keep.size() - 1).toRawUTF8(); };

        // AGE
        num ("age", "Age", uPct, mLin, 0, 1, &Settings::age);
        pick ("profile", "Profile", { "DRUMS", "KEYS", "VOCAL", "BUS" }, &Settings::profile);
        for (int m = 0; m < kNumModules; ++m)
            v.push_back ({ owned (juce::String (modId[m]) + "_on"), owned (juce::String (modName[m]) + " On"), kBool, uNone, mLin, 0, 1,
                           d.on[m] ? 1.0f : 0.0f, {}, true,
                           [m] (const Settings& s) { return s.on[m] ? 1.0 : 0.0; }, [m] (Settings& s, double x) { s.on[m] = x >= 0.5; } });
        for (int m = 0; m < mSpeaker; ++m)
            v.push_back ({ owned (juce::String (modId[m]) + "_age_exclude"), owned (juce::String (modName[m]) + " Excluded From Age"), kBool, uNone, mLin, 0, 1,
                           0.0f, {}, true,
                           [m] (const Settings& s) { return s.ageExclude[m] ? 1.0 : 0.0; }, [m] (Settings& s, double x) { s.ageExclude[m] = x >= 0.5; } });

        // INPUT
        num ("in_trim", "Trim", uDb, mLin, -24, 24, &Settings::inTrimDb);
        num ("calibration", "Calibration", uDbfs, mLin, -24, -12, &Settings::calDb, false);
        flag ("invert_l", "Invert L", &Settings::polL);
        flag ("invert_r", "Invert R", &Settings::polR);

        // NOISE
        num ("noise", "Noise", uPct, mLin, 0, 1, &Settings::noiseLevel);
        num ("hiss", "Hiss", uPct, mLin, 0, 1, &Settings::hiss);
        num ("crackle", "Crackle", uPct, mLin, 0, 1, &Settings::crackle);
        num ("hum", "Hum", uPct, mLin, 0, 1, &Settings::hum);
        num ("follow", "Follow", uPct, mLin, 0, 1, &Settings::follow);
        toggleAsChoice ("hum_hz", "Hum Frequency", { "50 Hz", "60 Hz" }, &Settings::hum60);
        toggleAsChoice ("noise_entry", "Noise Entry", { "ON TAPE", "OVER" }, &Settings::entryOver);

        // DRIVE
        num ("drive", "Drive", uPct, mLin, 0, 1, &Settings::drive);
        pick ("circuit", "Circuit", { "TAPE", "4-TRACK" }, &Settings::circuit);

        // TONE
        num ("muffle", "Muffle", uHz, mMuffle, 500, 20000, &Settings::muffleHz);
        num ("thin", "Thin", uHz, mThin, 20, 2000, &Settings::thinHz);
        num ("peak", "Peak", uPct, mLin, 0, 1, &Settings::peak);
        num ("tilt", "Tilt", uDb, mLin, -6, 6, &Settings::tiltDb);

        // SQUASH
        num ("squash", "Squash", uPct, mLin, 0, 1, &Settings::squash);
        num ("squash_speed", "Squash Speed", uPct, mLin, 0, 1, &Settings::squashSpeed);
        num ("squash_mix", "Squash Mix", uPct, mLin, 0, 1, &Settings::squashMix);
        flag ("thump", "Thump", &Settings::thump);
        toggleAsChoice ("squash_position", "Squash Position", { "HERE", "BEFORE DRIVE" }, &Settings::squashPre);

        // CRUSH
        num ("rate", "Rate", uHz, mRate, 1000, 48000, &Settings::rateHz);
        num ("bits", "Bits", uBits, mLin, 4, 16, &Settings::bits);
        toggleAsChoice ("crush_filter", "Crush Filter", { "RAW", "VINTAGE" }, &Settings::vintage);

        // WOBBLE
        num ("wobble", "Wobble", uPct, mLin, 0, 1, &Settings::wobble);
        num ("wow_flutter", "Wow / Flutter", uPct, mLin, 0, 1, &Settings::balance);
        num ("wobble_speed", "Wobble Speed", uTimes, mLog, 0.5f, 2.0f, &Settings::wobbleSpeed);
        num ("azimuth", "Azimuth", uPct, mLin, 0, 1, &Settings::azimuth);
        num ("drop_random", "Dropout Random", uPct, mLin, 0, 1, &Settings::dropRandom);
        num ("drop_depth", "Dropout Depth", uPct, mLin, 0, 1, &Settings::dropDepth);
        num ("drop_length", "Dropout Length", uMs, mLog, 40, 800, &Settings::dropLenMs);
        flag ("drop_now", "Drop Now", &Settings::dropNow, false);

        // SPEAKER
        num ("speaker", "Speaker", uPct, mLin, 0, 1, &Settings::speaker);
        num ("breakup", "Breakup", uPct, mLin, 0, 1, &Settings::breakup);
        pick ("voicing", "Voicing", { "PHONE", "RADIO", "TV", "PA HORN" }, &Settings::voicing);
        toggleAsChoice ("driver", "Driver", { "MONO", "STEREO" }, &Settings::driverStereo);

        // OUTPUT
        num ("mix", "Mix", uPct, mLin, 0, 1, &Settings::mix);
        num ("out_trim", "Output Trim", uDb, mLin, -24, 24, &Settings::outTrimDb);
        num ("ceiling", "Ceiling", uDb, mLin, -12, 0, &Settings::ceilDb);
        flag ("ceiling_on", "Ceiling On", &Settings::ceilOn);
        num ("match", "Match Gain", uDb, mLin, -24, 24, &Settings::matchDb);
        flag ("delta", "Delta", &Settings::delta);
        flag ("mono", "Mono Audition", &Settings::monoAudition);

        // RENDER (stepped: the engine crossfades over 50 ms)
        v.push_back ({ "seed", "Seed", kInt, uNone, mLin, 0, 9999, (float) d.seed, {}, false,
                       [] (const Settings& s) { return (double) s.seed; }, [] (Settings& s, double x) { s.seed = (int) std::lround (x); } });
        num ("slip", "Slip", uSec, mLin, -30, 30, &Settings::slipSec, false);
        return v;
    }();
    return table;
}

inline juce::String formatValue (const Def& d, double v)
{
    if (d.kind == kChoice) return d.choices[juce::jlimit (0, d.choices.size() - 1, (int) std::lround (v))];
    if (d.kind == kBool)   return v >= 0.5 ? "On" : "Off";
    if (d.kind == kInt)    return juce::String ((int) std::lround (v));
    switch (d.unit)
    {
        case uPct:   return juce::String ((int) std::lround (v * 100.0)) + "%";
        case uDb:    return (std::abs (v) < 0.05 ? juce::String ("0") : juce::String (v, 1)) + " dB";
        case uDbfs:  return juce::String (v, 1) + " dBFS";
        case uHz:    return v >= 1000.0 ? juce::String (v / 1000.0, v >= 10000.0 ? 0 : 1) + " kHz" : juce::String ((int) std::lround (v)) + " Hz";
        case uMs:    return juce::String ((int) std::lround (v)) + " ms";
        case uSec:   return (v > 0 ? "+" : "") + juce::String (v, 3) + " s";
        case uBits:  return juce::String (v, 1) + " bit";
        case uTimes: return juce::String (v, 2) + "x";
        case uNone:  break;
    }
    return juce::String (v, 2);
}

inline juce::NormalisableRange<float> rangeFor (const Def& d)
{
    auto custom = [&] (double (*toPos) (double), double (*fromPos) (double))
    {
        return juce::NormalisableRange<float> (d.lo, d.hi,
            [fromPos] (float lo, float hi, float n) { return juce::jlimit (lo, hi, (float) fromPos (n)); },
            [toPos] (float, float, float x) { return (float) toPos (x); },
            [] (float lo, float hi, float x) { return juce::jlimit (lo, hi, x); });
    };
    switch (d.map)
    {
        case mMuffle: return custom ([] (double hz) { return muffleToPos (hz); }, [] (double p) { return posToMuffle (p); });
        case mThin:   return custom ([] (double hz) { return thinToPos (hz); }, [] (double p) { return posToThin (p); });
        case mRate:   return custom ([] (double hz) { return rateToPos (hz); }, [] (double p) { return posToRate (p); });
        case mLog:
        {
            juce::NormalisableRange<float> r (d.lo, d.hi);
            r.setSkewForCentre (std::sqrt (d.lo * d.hi));
            return r;
        }
        case mLin: break;
    }
    return { d.lo, d.hi };
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    for (const auto& d : defs())
    {
        const juce::ParameterID pid { d.id, 1 };
        switch (d.kind)
        {
            case kBool:   layout.add (std::make_unique<juce::AudioParameterBool> (pid, d.name, d.def >= 0.5f)); break;
            case kChoice: layout.add (std::make_unique<juce::AudioParameterChoice> (pid, d.name, d.choices, (int) d.def)); break;
            case kInt:    layout.add (std::make_unique<juce::AudioParameterInt> (pid, d.name, (int) d.lo, (int) d.hi, (int) d.def)); break;
            case kFloat:
            {
                const Def* dp = &d;   // the table is static, so the pointer stays valid
                layout.add (std::make_unique<juce::AudioParameterFloat> (pid, d.name, rangeFor (d), d.def,
                    juce::AudioParameterFloatAttributes().withStringFromValueFunction (
                        [dp] (float v, int) { return formatValue (*dp, v); })));
                break;
            }
        }
    }
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { kBypassId, 1 }, "Bypass", false));
    return layout;
}
} // namespace silt::params
