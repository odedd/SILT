// The 24 factory presets: 12 by source, 12 by medium. Each stores its AGE
// profile and its own Match gain (see tests: silt_claims match-gains).
#pragma once
#include "dsp/Settings.h"
#include <functional>
#include <vector>

namespace silt
{
struct Preset
{
    const char* name;
    int bank;           // 0 = by source, 1 = by medium
    Settings settings;
};

inline const std::vector<Preset>& factoryPresets()
{
    static const std::vector<Preset> presets = []
    {
        std::vector<Preset> v;
        auto add = [&v] (const char* name, int bank, double matchDb, const std::function<void (Settings&)>& fn)
        {
            Settings s;
            for (auto& o : s.on) o = false;
            s.on[mDrive] = s.on[mTone] = true;
            s.noiseLevel = 0.0; s.drive = 0.2; s.wobble = 0.0; s.speaker = 0.0; s.muffleHz = 20000.0;
            s.age = 0.3;
            fn (s);
            s.matchDb = matchDb;
            v.push_back ({ name, bank, s });
        };
        const int tape = 0, four = 1;
        const int phone = 0, radio = 1, tv = 2, horn = 3;

        //---------------------------------------------------------------- by source
        add ("Dusty Rhodes", 0, -0.39, [=] (Settings& s)
        {
            s.profile = pKeys; s.age = 0.35;
            s.on[mNoise] = true; s.noiseLevel = 0.30; s.hiss = 0.6; s.crackle = 0.5; s.follow = 0.6;
            s.drive = 0.25; s.circuit = tape; s.muffleHz = 9000.0;
            s.on[mWobble] = true; s.wobble = 0.22; s.balance = 0.4; s.azimuth = 0.3;
        });
        add ("Felt Piano Tape", 0, 1.48, [=] (Settings& s)
        {
            s.profile = pKeys; s.age = 0.4;
            s.on[mNoise] = true; s.noiseLevel = 0.35; s.hiss = 0.9; s.crackle = 0.0; s.follow = 0.3;
            s.drive = 0.2; s.circuit = tape; s.muffleHz = 7000.0; s.thinHz = 60.0;
            s.on[mSquash] = true; s.squash = 0.25; s.squashSpeed = 0.8;
            s.on[mWobble] = true; s.wobble = 0.3; s.balance = 0.35; s.azimuth = 0.5;
        });
        add ("SP Drum Bus", 0, -3.98, [=] (Settings& s)
        {
            s.profile = pDrums; s.age = 0.3;
            s.on[mNoise] = true; s.noiseLevel = 0.10; s.hiss = 1.0; s.crackle = 0.0; s.follow = 0.8;
            s.drive = 0.3; s.circuit = tape; s.muffleHz = 14000.0;
            s.on[mSquash] = true; s.squash = 0.35; s.squashSpeed = 0.35; s.thump = true;
            s.on[mCrush] = true; s.rateHz = 26000.0; s.bits = 12.0; s.vintage = true;
        });
        add ("Crunchy Break", 0, -0.03, [=] (Settings& s)
        {
            s.profile = pDrums; s.age = 0.4;
            s.drive = 0.3; s.circuit = four; s.muffleHz = 11000.0; s.peak = 0.25;
            s.on[mSquash] = true; s.squash = 0.5; s.squashSpeed = 0.15; s.thump = true; s.squashPre = true;
            s.on[mCrush] = true; s.rateHz = 18000.0; s.bits = 10.0; s.vintage = false;
        });
        add ("Thump Kick & Bass", 0, -2.24, [=] (Settings& s)
        {
            s.profile = pDrums; s.age = 0.3;
            s.drive = 0.3; s.circuit = tape; s.muffleHz = 9000.0; s.tiltDb = -1.5;
            s.on[mSquash] = true; s.squash = 0.4; s.squashSpeed = 0.55; s.thump = true; s.squashMix = 0.8;
        });
        add ("Cassette Vocal", 0, 0.62, [=] (Settings& s)
        {
            s.profile = pVocal; s.age = 0.35;
            s.on[mNoise] = true; s.noiseLevel = 0.25; s.hiss = 1.0; s.crackle = 0.0; s.follow = 0.5;
            s.drive = 0.25; s.circuit = four; s.muffleHz = 10000.0; s.thinHz = 110.0;
            s.on[mSquash] = true; s.squash = 0.45; s.squashSpeed = 0.4;
            s.on[mWobble] = true; s.wobble = 0.08; s.balance = 0.6;
        });
        add ("Radio Double", 0, 3.81, [=] (Settings& s)
        {
            s.profile = pVocal; s.age = 0.3;
            s.drive = 0.2; s.circuit = four; s.muffleHz = 12000.0; s.thinHz = 150.0;
            s.on[mSpeaker] = true; s.speaker = 0.8; s.voicing = radio; s.breakup = 0.3;
            s.on[mWobble] = true; s.wobble = 0.06;
            s.mix = 0.5;
        });
        add ("Wobbly Guitar", 0, -0.40, [=] (Settings& s)
        {
            s.profile = pKeys; s.age = 0.3;
            s.on[mNoise] = true; s.noiseLevel = 0.2; s.hiss = 0.9; s.crackle = 0.1;
            s.drive = 0.3; s.circuit = tape; s.muffleHz = 8500.0;
            s.on[mWobble] = true; s.wobble = 0.45; s.balance = 0.4; s.azimuth = 0.5;
        });
        add ("Tape Pad", 0, -0.02, [=] (Settings& s)
        {
            s.profile = pKeys; s.age = 0.45;
            s.on[mNoise] = true; s.noiseLevel = 0.3; s.hiss = 1.0; s.crackle = 0.0; s.follow = 0.2;
            s.drive = 0.2; s.circuit = tape; s.muffleHz = 7000.0;
            s.on[mWobble] = true; s.wobble = 0.35; s.balance = 0.3; s.azimuth = 0.8;
            s.dropRandom = 0.25; s.dropDepth = 0.35; s.dropLenMs = 260.0;
        });
        add ("Mix Glue", 0, -1.76, [=] (Settings& s)
        {
            s.profile = pBus; s.age = 0.3;
            s.on[mNoise] = true; s.noiseLevel = 0.06; s.hiss = 1.0; s.crackle = 0.0; s.follow = 0.0;
            s.drive = 0.15; s.circuit = tape; s.muffleHz = 19000.0;
            s.on[mSquash] = true; s.squash = 0.2; s.squashSpeed = 0.75; s.squashMix = 0.7; s.thump = true;
            s.on[mWobble] = true; s.wobble = 0.03;
        });
        add ("Bus Dust", 0, -0.60, [=] (Settings& s)
        {
            s.profile = pBus; s.age = 0.4;
            s.on[mNoise] = true; s.noiseLevel = 0.3; s.hiss = 0.5; s.crackle = 0.8; s.follow = 0.3;
            s.drive = 0.2; s.circuit = tape; s.muffleHz = 16000.0;
            s.on[mWobble] = true; s.wobble = 0.06; s.balance = 0.3;
        });
        add ("Wrecked", 0, -1.55, [=] (Settings& s)
        {
            s.profile = pDrums; s.age = 0.6;
            s.on[mNoise] = true; s.noiseLevel = 0.5; s.hiss = 0.8; s.crackle = 0.6; s.hum = 0.4; s.follow = 0.3;
            s.drive = 0.2; s.circuit = four; s.muffleHz = 10000.0; s.peak = 0.5;
            s.on[mSquash] = true; s.squash = 0.7; s.squashSpeed = 0.1;
            s.on[mCrush] = true; s.rateHz = 7000.0; s.bits = 6.0; s.vintage = false;
            s.on[mWobble] = true; s.wobble = 0.14; s.dropRandom = 0.6; s.dropDepth = 0.6; s.dropLenMs = 120.0;
        });

        //---------------------------------------------------------------- by medium
        add ("Phone Call", 1, -2.78, [=] (Settings& s)
        {
            s.profile = pVocal; s.age = 0.3;
            s.on[mNoise] = true; s.noiseLevel = 0.2; s.hiss = 1.0; s.crackle = 0.0; s.follow = 0.7;
            s.drive = 0.15; s.circuit = four;
            s.on[mSquash] = true; s.squash = 0.5; s.squashSpeed = 0.2;
            s.on[mCrush] = true; s.rateHz = 11000.0; s.bits = 12.0; s.vintage = true;
            s.on[mSpeaker] = true; s.speaker = 1.0; s.voicing = phone; s.breakup = 0.3;
        });
        add ("Walkie", 1, -2.05, [=] (Settings& s)
        {
            s.profile = pVocal; s.age = 0.4;
            s.on[mNoise] = true; s.noiseLevel = 0.45; s.hiss = 1.0; s.crackle = 0.2; s.follow = 0.2;
            s.drive = 0.2; s.circuit = four; s.thinHz = 300.0;
            s.on[mSquash] = true; s.squash = 0.7; s.squashSpeed = 0.05;
            s.on[mCrush] = true; s.rateHz = 8000.0; s.bits = 8.0; s.vintage = false;
            s.on[mSpeaker] = true; s.speaker = 1.0; s.voicing = phone; s.breakup = 0.4;
        });
        add ("AM Radio", 1, 1.22, [=] (Settings& s)
        {
            s.profile = pVocal; s.age = 0.4;
            s.on[mNoise] = true; s.noiseLevel = 0.4; s.hiss = 0.8; s.crackle = 0.3; s.hum = 0.3; s.follow = 0.0;
            s.drive = 0.2; s.circuit = tape; s.muffleHz = 9000.0;
            s.on[mSquash] = true; s.squash = 0.5; s.squashSpeed = 0.6;
            s.on[mWobble] = true; s.wobble = 0.05; s.dropRandom = 0.3; s.dropDepth = 0.3; s.dropLenMs = 600.0;
            s.on[mSpeaker] = true; s.speaker = 1.0; s.voicing = radio; s.breakup = 0.3;
        });
        add ("Kitchen Radio", 1, 1.70, [=] (Settings& s)
        {
            s.profile = pKeys; s.age = 0.25;
            s.on[mNoise] = true; s.noiseLevel = 0.2; s.hiss = 0.9; s.crackle = 0.1; s.hum = 0.2; s.follow = 0.0;
            s.drive = 0.15; s.circuit = tape; s.muffleHz = 16000.0;
            s.on[mSquash] = true; s.squash = 0.3; s.squashSpeed = 0.6;
            s.on[mSpeaker] = true; s.speaker = 0.85; s.voicing = radio; s.breakup = 0.2;
        });
        add ("PA Announcement", 1, 2.10, [=] (Settings& s)
        {
            s.profile = pVocal; s.age = 0.3;
            s.on[mNoise] = true; s.noiseLevel = 0.15; s.hiss = 0.6; s.crackle = 0.0; s.hum = 0.6; s.follow = 0.0;
            s.drive = 0.2; s.circuit = four;
            s.on[mSquash] = true; s.squash = 0.6; s.squashSpeed = 0.3;
            s.on[mSpeaker] = true; s.speaker = 1.0; s.voicing = horn; s.breakup = 0.35;
        });
        add ("TV Next Door", 1, -3.36, [=] (Settings& s)
        {
            s.profile = pKeys; s.age = 0.3;
            s.on[mNoise] = true; s.noiseLevel = 0.12; s.hiss = 0.7; s.crackle = 0.0; s.hum = 0.5; s.follow = 0.0;
            s.drive = 0.15; s.circuit = tape; s.muffleHz = 12000.0; s.tiltDb = -6.0;
            s.on[mSpeaker] = true; s.speaker = 1.0; s.voicing = tv; s.breakup = 0.2;
        });
        add ("VHS Dub", 1, -2.43, [=] (Settings& s)
        {
            s.profile = pKeys; s.age = 0.4;
            s.on[mNoise] = true; s.noiseLevel = 0.35; s.hiss = 1.0; s.crackle = 0.05; s.hum = 0.15; s.follow = 0.2;
            s.drive = 0.25; s.circuit = tape; s.muffleHz = 10000.0;
            s.on[mCrush] = true; s.rateHz = 20000.0; s.bits = 12.0; s.vintage = true;
            s.on[mWobble] = true; s.wobble = 0.25; s.balance = 0.7; s.dropRandom = 0.35; s.dropDepth = 0.5; s.dropLenMs = 90.0;
        });
        add ("Walkman", 1, 1.47, [=] (Settings& s)
        {
            s.profile = pKeys; s.age = 0.35;
            s.on[mNoise] = true; s.noiseLevel = 0.3; s.hiss = 1.0; s.crackle = 0.0; s.follow = 0.3;
            s.drive = 0.3; s.circuit = tape; s.muffleHz = 11000.0;
            s.on[mSquash] = true; s.squash = 0.2; s.squashSpeed = 0.5;
            s.on[mWobble] = true; s.wobble = 0.3; s.balance = 0.6; s.azimuth = 0.6;
        });
        add ("4-Track Demo", 1, -0.42, [=] (Settings& s)
        {
            s.profile = pDrums; s.age = 0.35;
            s.on[mNoise] = true; s.noiseLevel = 0.35; s.hiss = 1.0; s.crackle = 0.0; s.follow = 0.4;
            s.drive = 0.3; s.circuit = four; s.muffleHz = 12000.0;
            s.on[mSquash] = true; s.squash = 0.45; s.squashSpeed = 0.3;
            s.on[mWobble] = true; s.wobble = 0.12; s.balance = 0.55;
        });
        add ("Worn Vinyl", 1, 0.16, [=] (Settings& s)
        {
            s.profile = pKeys; s.age = 0.35;
            s.on[mNoise] = true; s.noiseLevel = 0.45; s.hiss = 0.3; s.crackle = 1.0; s.hum = 0.15; s.follow = 0.0;
            s.entryOver = true;
            s.drive = 0.15; s.circuit = tape; s.muffleHz = 12000.0; s.thinHz = 40.0;
            s.on[mWobble] = true; s.wobble = 0.3; s.balance = 0.1; s.wobbleSpeed = 0.6;
        });
        add ("12-bit Sampler", 1, -1.60, [=] (Settings& s)
        {
            s.profile = pDrums; s.age = 0.2;
            s.drive = 0.15; s.circuit = tape; s.muffleHz = 16000.0; s.peak = 0.3;
            s.on[mCrush] = true; s.rateHz = 26000.0; s.bits = 12.0; s.vintage = true;
        });
        add ("Dictaphone", 1, -0.69, [=] (Settings& s)
        {
            s.profile = pVocal; s.age = 0.4;
            s.on[mNoise] = true; s.noiseLevel = 0.5; s.hiss = 1.0; s.crackle = 0.0; s.hum = 0.2; s.follow = 0.0;
            s.drive = 0.25; s.circuit = four; s.thinHz = 250.0;
            s.on[mSquash] = true; s.squash = 0.75; s.squashSpeed = 0.15;
            s.on[mWobble] = true; s.wobble = 0.4; s.balance = 0.7; s.wobbleSpeed = 1.6;
            s.on[mSpeaker] = true; s.speaker = 0.8; s.voicing = phone; s.breakup = 0.3;
        });
        return v;
    }();
    return presets;
}
} // namespace silt
