// SILT engine: the whole strip, run at 4x or 8x, with one timing model.
//
//   INPUT -> NOISE -> DRIVE -> TONE -> SQUASH -> CRUSH -> WOBBLE -> SPEAKER -> OUTPUT
//
// Determinism: every random source is a closed-form function of (seed, timeline
// time); all state advances per sample, never per block, so the same start
// position renders identically whatever the host block sizes.
#pragma once
#include "AgeModel.h"
#include "Calibration.h"
#include "Resampler.h"
#include <atomic>

namespace silt
{
class Engine
{
public:
    static constexpr int kChunk = 128;
    static constexpr double kMaxLagSec = 0.012;

    //==========================================================================
    void prepare (double sampleRate, int numChannels, int oversampleFactor)
    {
        fs = sampleRate;
        nc = std::clamp (numChannels, 1, kMaxCh);
        factor = oversampleFactor;
        fsOs = fs * factor;
        cal = &Calibration::get();

        rs.prepare (factor, nc, kChunk);
        latency = rs.getLatencyBase();
        padOs = rs.getPadOs();

        for (int c = 0; c < kMaxCh; ++c)
        {
            osBuf[c].assign ((size_t) (kChunk * factor), 0.0);
            baseBuf[c].assign ((size_t) kChunk, 0.0);
            dryRing[c].assign ((size_t) latency, 0.0);
        }
        const int delaySize = padOs + (int) (fsOs * (kMaxLagSec + 0.002)) + 16;
        for (auto& d : wetDelay) d.prepare (delaySize);
        for (auto& d : dryDelay) d.prepare (delaySize);

        tickLen = 32 * factor;
        invTick = 1.0 / (double) tickLen;
        const double tickSec = (double) tickLen / fsOs;
        smoothCoef = 1.0 - std::exp (-tickSec / 0.007);
        fadeStep = tickSec / 0.050;
        fadeStepBase = 1.0 / (0.050 * fs);

        for (auto& k : kwOut) k.prepare (fsOs);
        for (auto& k : kwDry) k.prepare (fsOs);

        followAtt = OnePole::coeff (fsOs, 1.0 / (2.0 * M_PI * 0.002));
        followRel = OnePole::coeff (fsOs, 1.0 / (2.0 * M_PI * 0.300));
        hissCoef = OnePole::coeff (fsOs, 800.0);
        dropHfCoef = OnePole::coeff (fsOs, 1500.0);
        hissNorm = 1.9 * std::sqrt (fsOs / 48000.0);
        peakDecayCoef = std::exp (-1.0 / (0.6 * fs));
        rmsCoefBase = 1.0 - std::exp (-1.0 / (0.3 * fs));

        resetState (0);
    }

    int getLatencySamples() const noexcept   { return latency; }
    int getNumChannels() const noexcept      { return nc; }
    void setSettings (const Settings& s) noexcept { st = s; }

    //==========================================================================
    // In-place processing of n base-rate samples. `playing` + `timelinePos`
    // come from the host transport; when stopped, a free clock runs on.
    void process (double* const* io, int n, bool playing, int64_t timelinePos) noexcept
    {
        if (playing)
        {
            if (! wasPlaying || timelinePos != expectedPos)
                resetState (timelinePos);
            expectedPos = timelinePos + n;
        }
        wasPlaying = playing;

        // Drop Now: rising edge, stamped with this block's first sample.
        if (st.dropNow && ! lastDropNow)
        {
            manualDrop[manualIdx] = (double) clock / fs;
            manualIdx ^= 1;
        }
        lastDropNow = st.dropNow;

        for (int offset = 0; offset < n;)
        {
            const int len = std::min (kChunk, n - offset);
            double* ch[kMaxCh];
            for (int c = 0; c < nc; ++c)
                ch[c] = io[c] + offset;
            processChunk (ch, len);
            offset += len;
            clock += len;
        }
    }

    //==========================================================================
    // Meters and Match (read from the UI thread).
    std::atomic<float> inputVuDb { -100.0f }, gainReductionDb { 0.0f }, ceilingAmountDb { 0.0f };
    std::atomic<float> outPeak[kMaxCh] { }, outRms[kMaxCh] { };

    enum MatchState { matchIdle = 0, matchMeasuring, matchDone, matchNoSignal };
    std::atomic<int> matchState { matchIdle };
    std::atomic<float> matchResultDb { 0.0f }, matchProgress { 0.0f };
    void startMatch() noexcept { matchRequest.store (true); }

    //==========================================================================
    // Hard reset: all state cleared, smoothers snapped, clock set.
    void resetState (int64_t newClock) noexcept
    {
        clock = newClock;
        expectedPos = newClock;
        rs.reset();
        for (auto& d : wetDelay) d.reset();
        for (auto& d : dryDelay) d.reset();
        for (int c = 0; c < kMaxCh; ++c)
            std::fill (dryRing[c].begin(), dryRing[c].end(), 0.0);
        dryRingPos = 0;
        driveTape.reset(); driveFour.reset(); tone.reset(); squash.reset(); crush.reset();
        spkCur.reset(); spkPrev.reset();
        for (auto& p : hissLp) p.reset();
        for (auto& p : dropLpWet) p.reset();
        for (auto& p : dropLpDry) p.reset();
        followEnv = 0.0;
        vuMs = 0.0; vuAcc = 0.0; vuCount = 0;
        tickPhase = 0;
        osCount = 0;
        crackValid = false;
        for (auto& e : crackEvents) e.active = false;
        manualDrop[0] = manualDrop[1] = -1.0e9;
        lastDropNow = st.dropNow;
        firstTick = true;
        for (auto& p : outPeakHold) p = 0.0;
        for (auto& p : outMs) p = 0.0;
    }

private:
    //==========================================================================
    struct Lin
    {
        double v = 0, tgt = 0, inc = 0;
        void snap (double x) noexcept { v = tgt = x; inc = 0; }
        void next (double t, double invK) noexcept { v = tgt; tgt = t; inc = (tgt - v) * invK; }
    };

    struct TransportState
    {
        uint32_t seed = 0;
        int64_t slipOs = 0;
        double speed = 1.0;
        bool operator== (const TransportState& o) const noexcept
        { return seed == o.seed && slipOs == o.slipOs && speed == o.speed; }
    };

    struct CrackEvent { bool active = false; double t0 = 0, amp = 0, invTau = 0, omega = 0, gainL = 1, gainR = 1; };

    //==========================================================================
    // Closed-form transport. Time is seconds on the random timeline.
    static constexpr double kWowPP = 6.4e-3, kDriftPP = 4.0e-3;
    static constexpr double kCapstanPP = 1.0e-4, kFlutAPP = 8.0e-5, kFlutBPP = 2.4e-5;

    static double delaySeconds (const TransportState& ts, double t, double balance) noexcept
    {
        const double sp = ts.speed;
        const double amp = sp > 1.0 ? 1.0 / sp : 1.0;
        const double wowW = std::min (1.0, 2.0 * (1.0 - balance));
        const double fluW = std::min (1.0, 2.0 * balance);
        const double x = t * sp;
        const double seedPhase = hash01 (ts.seed, kWowWander, -1);

        const double drift = 0.5 + 0.5 * valueNoise (ts.seed, kDrift, x * 0.22);
        const double wow = 0.5 + 0.5 * std::sin (2.0 * M_PI * (0.55 * x + seedPhase
                                                                + 0.35 * valueNoise (ts.seed, kWowWander, x * 0.3)));
        const double capstan = 0.5 + 0.5 * std::sin (2.0 * M_PI * (9.3 * x + seedPhase * 3.0));
        const double flA = 0.5 + 0.5 * valueNoise (ts.seed, kFlutterA, x * 14.0);
        const double flB = 0.5 + 0.5 * valueNoise (ts.seed, kFlutterB, x * 31.0);

        return amp * (wowW * (kDriftPP * drift + kWowPP * wow)
                      + fluW * (kCapstanPP * capstan + kFlutAPP * flA + kFlutBPP * flB));
    }

    static double azimuthSeconds (const TransportState& ts, double t) noexcept
    {
        return 0.25e-3 * (0.6 + 0.4 * valueNoise (ts.seed, kAzimuth, t * 0.4));
    }

    static double dropShape (double s) noexcept
    {
        if (s <= 0.0 || s >= 1.0) return 0.0;
        return smoothstep (s / 0.2) * (1.0 - smoothstep ((s - 0.55) / 0.45));
    }

    // Random dropouts: 0.4 s cells, each may hold one event.
    // onlyStartedBefore: ignore events starting at or after this time (used to
    // let events in progress finish on the old timeline after a seed/slip change).
    static double randomDropout (const TransportState& ts, double t, double random, double lenMs,
                                 double onlyStartedBefore) noexcept
    {
        if (random <= 0.0) return 0.0;
        const double cellLen = 0.4;
        const double p = random * random * 0.5;
        const auto cell = (int64_t) std::floor (t / cellLen);
        double w = 0.0;
        for (int64_t i = cell - 3; i <= cell; ++i)
        {
            if (hash01 (ts.seed, kDropEvent, i) >= p) continue;
            const double start = ((double) i + hash01 (ts.seed, kDropPos, i)) * cellLen;
            if (start >= onlyStartedBefore) continue;
            const double len = lenMs * 0.001 * (0.6 + 0.8 * hash01 (ts.seed, kDropLen, i));
            const double depth = 0.5 + 0.5 * hash01 (ts.seed, kDropDepth, i);
            w = std::max (w, depth * dropShape ((t - start) / len));
        }
        return w;
    }

    static double ceilingCurve (double x, double level, double knee) noexcept
    {
        const double a = std::abs (x);
        if (a <= knee) return x;
        const double range = level - knee;
        const double y = knee + range * std::tanh ((a - knee) / range);
        return x < 0.0 ? -y : y;
    }

    //==========================================================================
    void controlTick (int64_t osIndexAtTick) noexcept
    {
        const bool snap = firstTick;
        firstTick = false;
        const double ref = dbToGain (st.calDb);
        const Effective eff = computeEffective (st);
        const double tNow = (double) osIndexAtTick / fsOs;                    // host timeline
        const double tNext = (double) (osIndexAtTick + tickLen) / fsOs;

        //---- module fades
        for (int m = 0; m < kNumModules; ++m)
        {
            modFade[m].target = st.on[m] ? 1.0 : 0.0;
            if (snap) modFade[m].snap (modFade[m].target);
            const bool wasOff = modFade[m].v == 0.0;
            modFade[m].tick (fadeStep);
            if (wasOff && modFade[m].v > 0.0)
                resetModule (m);
        }
        auto stepFade = [&] (Fade& f, double target)
        {
            f.target = target;
            if (snap) f.snap (target); else f.tick (fadeStep);
        };
        stepFade (circuitFade, st.circuit == DriveCore::FourTrack ? 1.0 : 0.0);
        stepFade (vintageFade, st.vintage ? 1.0 : 0.0);
        {
            // one driver: process a single channel; hand its state to the second when going stereo
            const bool wasMonoOnly = spkMonoOnly;
            stepFade (driverMono, st.driverStereo ? 0.0 : 1.0);
            spkMonoOnly = driverMono.v == 1.0 && driverMono.target == 1.0 && lDriverMono.v == 1.0 && lDriverMono.tgt == 1.0;
            if (wasMonoOnly && ! spkMonoOnly)
            {
                spkCur.ch[1] = spkCur.ch[0];
                spkPrev.ch[1] = spkPrev.ch[0];
            }
        }
        stepFade (entryOver, st.entryOver ? 1.0 : 0.0);
        stepFade (deltaFade, st.delta ? 1.0 : 0.0);
        stepFade (ceilFade, st.ceilOn ? 1.0 : 0.0);
        const bool crushTransparent = eff.rateHz >= 47900.0 && st.bits >= 15.9;
        stepFade (crushFade, (st.on[mCrush] && ! crushTransparent) ? 1.0 : 0.0);

        // Voicing: crossfade a second speaker when the selection changes.
        if (snap) { voicingCur = voicingPrev = st.voicing; voicingFade.snap (1.0); }
        else if (st.voicing != voicingCur && ! voicingFade.active())
        {
            voicingPrev = voicingCur;
            std::swap (spkCur, spkPrev);
            spkCur.reset();
            voicingCur = st.voicing;
            voicingFade.snap (0.0);
            voicingFade.target = 1.0;
            spkDirty = true;
        }
        else voicingFade.tick (fadeStep);

        // Squash position: fade out, move, fade back in.
        if (snap) { squashPre = st.squashPre; squashPosFade.snap (1.0); }
        else
        {
            if (st.squashPre != squashPre) squashPosFade.target = 0.0;
            squashPosFade.tick (fadeStep * 2.0);
            if (squashPosFade.v == 0.0 && st.squashPre != squashPre)
            {
                squashPre = st.squashPre;
                squash.reset();
                squashPosFade.target = 1.0;
            }
        }

        //---- transport state (seed, slip, speed) with crossfade
        TransportState want;
        want.seed = (uint32_t) st.seed;
        want.slipOs = (int64_t) std::llround (st.slipSec * fsOs);
        want.speed = st.wobbleSpeed;
        if (snap) { tsCur = tsPrev = want; tsFade.snap (1.0); tsChangeTime = -1.0e18; }
        else if (! (want == tsCur) && ! tsFade.active())
        {
            tsPrev = tsCur;
            tsCur = want;
            tsFade.snap (0.0);
            tsFade.target = 1.0;
            tsChangeTime = tNow;
        }
        else tsFade.tick (fadeStep);

        //---- smoothed continuous values
        auto sm = [&] (Smooth& s, double target)
        {
            s.target = target;
            if (snap) s.snap (target); else s.tick (smoothCoef);
            return s.v;
        };
        const double trim = sm (sTrim, dbToGain (st.inTrimDb));
        const double polL = sm (sPolL, st.polL ? -1.0 : 1.0);
        const double polR = sm (sPolR, st.polR ? -1.0 : 1.0);
        const double drive = sm (sDrive, eff.drive);
        const double mufflePos = sm (sMuffle, muffleToPos (eff.muffleHz));
        const double thinPos = sm (sThin, thinToPos (eff.thinHz));
        const double peak = sm (sPeak, st.peak);
        const double tilt = sm (sTilt, st.tiltDb);
        const double sqAmt = sm (sSquash, eff.squash);
        const double sqSpeed = sm (sSqSpeed, st.squashSpeed);
        const double sqMix = sm (sSqMix, st.squashMix);
        const double ratePos = sm (sRate, rateToPos (eff.rateHz));
        const double bits = sm (sBits, st.bits);
        const double mix = sm (sMix, st.mix);
        const double wobble = sm (sWobble, eff.wobble);
        const double balance = sm (sBalance, st.balance);
        const double azimuth = sm (sAzimuth, st.azimuth);
        const double dropDepth = sm (sDropDepth, st.dropDepth);
        const double spkAmt = sm (sSpkAmt, st.speaker);
        const double breakup = sm (sBreakup, st.breakup);
        const double outTrim = sm (sOutTrim, dbToGain (st.outTrimDb));
        const double ceilLevel = sm (sCeil, dbToGain (st.ceilDb));
        const double matchDb = sm (sMatch, st.matchDb);
        const double noiseLevel = sm (sNoise, eff.noiseLevel);
        const double hiss = sm (sHiss, st.hiss);
        const double crackle = sm (sCrackle, st.crackle);
        const double hum = sm (sHum, st.hum);
        const double follow = sm (sFollow, st.follow);

        // AGE make-up: the loudness AGE's own Muffle/Thin moves cost, given what
        // the crusher and speaker already removed.
        double ageMakeDb = 0.0;
        if (st.on[mTone] && (eff.muffleHz != st.muffleHz || eff.thinHz != st.thinHz))
        {
            AgeModel::Context c;
            c.toneOn = true;
            c.crushOn = st.on[mCrush] && ! crushTransparent;
            c.speakerOn = st.on[mSpeaker] && st.speaker > 0.0;
            c.peak = st.peak; c.tiltDb = st.tiltDb; c.rateHz = eff.rateHz; c.vintage = st.vintage ? 1.0 : 0.0;
            c.speakerAmt = st.speaker; c.voicing = st.voicing;
            c.thump = st.thump;
            c.fourTrack = st.on[mDrive] && st.circuit == DriveCore::FourTrack;
            double loudDb, detDb;
            ageModel.estimate (c, st.muffleHz, st.thinHz, eff.muffleHz, eff.thinHz, loudDb, detDb);
            ageMakeDb = -loudDb;
            // a compressor after TONE reacts to the level it lost and gives gain back
            if (st.on[mSquash] && ! st.squashPre)
            {
                const double slope = 1.0 - 1.0 / (2.0 + 10.0 * eff.squash);
                ageMakeDb += slope * st.squashMix * clamp01 (eff.squash * 5.0) * detDb;
            }
        }
        const double ageMake = dbToGain (sm (sAgeMake, ageMakeDb));

        refLevel = ref;
        mixNow = mix;
        const double lowMix = std::min (1.0, mix / 0.2);

        //---- per-sample ramps
        auto ln = [&] (Lin& l, double target) { if (snap) l.snap (target); else l.next (target, invTick); };
        ln (lTrimL, trim * polL);
        ln (lTrimR, trim * polR);
        ln (lMix, mix);
        ln (lWetGain, ageMake);
        ln (lMatch, dbToGain (matchDb * lowMix));
        ln (lOutTrim, outTrim);
        ln (lSpkAmt, spkAmt * modFade[mSpeaker].v);
        ln (lDelta, deltaFade.v);
        ln (lCeilMix, ceilFade.v);
        ln (lDriveMix, modFade[mDrive].v);
        ln (lToneMix, modFade[mTone].v);
        ln (lCrushMix, crushFade.v);
        ln (lCircuit, circuitFade.v);
        ln (lVintage, vintageFade.v);
        ln (lVoicing, voicingFade.v);
        ln (lDriverMono, driverMono.v);
        ceilLevelNow = ceilLevel;
        ceilKneeNow = ceilLevel * dbToGain (-3.0);

        //---- NOISE gains
        const double nOn = modFade[mNoise].v;
        const double master = noiseLevel <= 0.0 ? 0.0
                              : dbToGain (-52.0 + 40.0 * noiseLevel) * smoothstep (noiseLevel / 0.05) * ref * nOn;
        hissGain = master * hiss * hissNorm;
        crackGain = master * crackle * 3.0;
        humGain = master * hum * 1.4;
        noiseActive = master > 0.0 || lNoiseTape.v != 0.0 || lNoiseOver.v != 0.0 || lNoiseTape.tgt != 0.0 || lNoiseOver.tgt != 0.0;
        ln (lNoiseTape, master > 0.0 ? 1.0 - entryOver.v : 0.0);
        ln (lNoiseOver, master > 0.0 ? entryOver.v * lowMix : 0.0);
        followAmt = follow;
        crackDensity = 2.0 + 60.0 * crackle * crackle;
        {
            const double humHz = st.hum60 ? 60.0 : 50.0;
            const double tR = (double) (osIndexAtTick - tsCur.slipOs) / fsOs;
            const double phase = 2.0 * M_PI * (std::fmod (humHz * tR, 1.0) + hash01 (tsCur.seed, kHumPhase, 0));
            const double inc = 2.0 * M_PI * humHz / fsOs;
            static constexpr double harmonic[4] = { 1.0, 2.0, 3.0, 5.0 }, offset[4] = { 0.0, 0.7, 1.9, 0.3 };
            for (int h = 0; h < 4; ++h)
            {
                humSin[h] = std::sin (harmonic[h] * phase + offset[h]);
                humCos[h] = std::cos (harmonic[h] * phase + offset[h]);
                humRotS[h] = std::sin (harmonic[h] * inc);
                humRotC[h] = std::cos (harmonic[h] * inc);
            }
        }

        //---- DRIVE
        if (modFade[mDrive].v > 0.0)
        {
            const bool tapeOn = circuitFade.v < 1.0, fourOn = circuitFade.v > 0.0;
            if (tapeOn && (snap || drive != uDrive || ref != uRef || ! uTapeOn))
                driveTape.update (fsOs, DriveCore::Tape, drive, ref);
            if (fourOn && (snap || drive != uDrive || ref != uRef || ! uFourOn))
                driveFour.update (fsOs, DriveCore::FourTrack, drive, ref);
            if (tapeOn && ! uTapeOn) driveTape.reset();
            if (fourOn && ! uFourOn) driveFour.reset();
            uTapeOn = tapeOn; uFourOn = fourOn; uDrive = drive;
            driveCompTape = Calibration::interp (cal->drive[0], Calibration::kN, drive);
            driveCompFour = Calibration::interp (cal->drive[1], Calibration::kN, drive);
        }
        else { uTapeOn = uFourOn = false; }

        //---- TONE
        if (modFade[mTone].v > 0.0 && (snap || mufflePos != uMuffle || thinPos != uThin || peak != uPeak || tilt != uTilt))
        {
            tone.update (fsOs, posToThin (thinPos), posToMuffle (mufflePos), peak, tilt);
            uMuffle = mufflePos; uThin = thinPos; uPeak = peak; uTilt = tilt;
        }

        //---- SQUASH
        squashBlend = modFade[mSquash].v * squashPosFade.v;
        if (squashBlend > 0.0)
        {
            if (snap || sqAmt != uSqAmt || sqSpeed != uSqSpeed || st.thump != uThump || ref != uRef)
            {
                squash.update (fsOs, sqAmt, sqSpeed, st.thump, ref,
                               Calibration::interp (cal->squash, Calibration::kN, sqAmt));
                uSqAmt = sqAmt; uSqSpeed = sqSpeed; uThump = st.thump;
            }
            squash.computeGain();
            // parallel mix folded into one multiplier: 1 + m (g - 1)
            ln (lSquash, 1.0 + squashBlend * sqMix * (squash.gainTarget - 1.0));
            gainReductionDb.store ((float) (squash.grDb * squashBlend * sqMix), std::memory_order_relaxed);
        }
        else
        {
            ln (lSquash, 1.0);
            gainReductionDb.store (0.0f, std::memory_order_relaxed);
        }

        //---- CRUSH
        if (crushFade.v > 0.0)
        {
            if (snap || ratePos != uRate || bits != uBits || ref != uRef)
            {
                const bool wasIdle = uRate < 0.0;
                crush.update (fsOs, posToRate (ratePos), bits, ref);
                if (wasIdle) crush.syncToTime ((double) (osIndexAtTick - tsCur.slipOs) / fsOs);
                uRate = ratePos; uBits = bits;
            }
            crush.jitterSeed = tsCur.seed;
            crushComp = lerp (Calibration::interp (cal->crush[0], Calibration::kN, ratePos),
                              Calibration::interp (cal->crush[1], Calibration::kN, ratePos), vintageFade.v);
        }

        //---- SPEAKER
        speakerActive = (spkAmt * modFade[mSpeaker].v) > 0.0 || lSpkAmt.v != 0.0;
        if (speakerActive)
        {
            if (snap || spkDirty || breakup != uBreakup || ref != uRef)
            {
                spkCur.update (fsOs, voicingCur, breakup, ref);
                if (voicingFade.v < 1.0)
                    spkPrev.update (fsOs, voicingPrev, breakup, ref);
                uBreakup = breakup;
                spkDirty = false;
            }
            spkCompCur = Calibration::interp (cal->speaker[std::clamp (voicingCur, 0, 3)], Calibration::kBreak, breakup);
            spkCompPrev = Calibration::interp (cal->speaker[std::clamp (voicingPrev, 0, 3)], Calibration::kBreak, breakup);
            spkBlendTarget = lerp (cal->speakerBlendGain (voicingPrev, breakup, spkAmt),
                                   cal->speakerBlendGain (voicingCur, breakup, spkAmt), voicingFade.v);
            spkBlendTarget = 1.0 + modFade[mSpeaker].v * (spkBlendTarget - 1.0);
        }
        else spkBlendTarget = 1.0;
        ln (lSpkBlend, spkBlendTarget);
        uRef = ref;

        //---- WOBBLE: delay at the *next* tick, so the ramp lands exactly on it
        const double wobOn = modFade[mWobble].v;
        const double depth = wobble * wobOn * mix;
        double dL = 0.0, dR = 0.0, dropW = 0.0;
        if (wobOn > 0.0 && mix > 0.0)
        {
            const double tR = (double) (osIndexAtTick + tickLen - tsCur.slipOs) / fsOs;
            double d = depth > 0.0 ? delaySeconds (tsCur, tR, balance) : 0.0;
            double az = azimuth > 0.0 ? azimuthSeconds (tsCur, tR) : 0.0;
            dropW = randomDropout (tsCur, tR, st.dropRandom, st.dropLenMs, 1.0e18);
            if (tsFade.v < 1.0)
            {
                const double tP = (double) (osIndexAtTick + tickLen - tsPrev.slipOs) / fsOs;
                const double f = smoothstep (tsFade.v);
                if (depth > 0.0)   d = lerp (delaySeconds (tsPrev, tP, balance), d, f);
                if (azimuth > 0.0) az = lerp (azimuthSeconds (tsPrev, tP), az, f);
            }
            if (tNow - tsChangeTime < 2.0)
            {
                // events that began on the old timeline are allowed to finish
                const double tP = (double) (osIndexAtTick + tickLen - tsPrev.slipOs) / fsOs;
                const double changeP = tsChangeTime - (double) tsPrev.slipOs / fsOs;
                const double changeC = tsChangeTime - (double) tsCur.slipOs / fsOs;
                const double oldW = randomDropout (tsPrev, tP, st.dropRandom, st.dropLenMs, changeP);
                // new events only count if they start after the change
                const double newAll = dropW;
                const double newEarly = randomDropout (tsCur, tR, st.dropRandom, st.dropLenMs, changeC);
                dropW = std::max (oldW, newAll > newEarly ? newAll : 0.0);
            }
            for (double t0 : manualDrop)
                dropW = std::max (dropW, dropShape ((tNext - t0) / (st.dropLenMs * 0.001)));

            dL = depth * d * fsOs;
            dR = dL + (nc > 1 ? azimuth * wobOn * mix * az * fsOs : 0.0);
        }
        ln (lDelayL, (double) padOs + dL);
        ln (lDelayR, (double) padOs + dR);
        const double dropAmount = dropW * dropDepth * wobOn * mix;
        ln (lDropGain, dbToGain (-40.0 * dropAmount));
        ln (lDropHf, std::min (1.0, dropAmount * 1.2));
        dropActive = dropAmount > 0.0 || lDropGain.v != 1.0;

        //---- input VU (300 ms)
        if (vuCount > 0)
        {
            const double ms = vuAcc / (double) vuCount;
            const double a = 1.0 - std::exp (-((double) tickLen / fsOs) / 0.3);
            vuMs += a * (ms - vuMs);
            vuAcc = 0.0; vuCount = 0;
            inputVuDb.store ((float) (10.0 * std::log10 (std::max (vuMs, 1.0e-12)) - gainToDb (ref)), std::memory_order_relaxed);
        }

        matchTick ((double) tickLen / fsOs);

        rampsMoving = false;
        for (const Lin* l : ramps)
            rampsMoving = rampsMoving || l->inc != 0.0;
    }

    void resetModule (int m) noexcept
    {
        switch (m)
        {
            case mDrive:   driveTape.reset(); driveFour.reset(); uTapeOn = uFourOn = false; break;
            case mTone:    tone.reset(); uMuffle = -1.0; break;
            case mSquash:  squash.reset(); uSqAmt = -1.0; break;
            case mCrush:   crush.reset(); uRate = -1.0; break;
            case mSpeaker: spkCur.reset(); spkPrev.reset(); spkDirty = true; break;
            case mWobble:  for (auto& p : dropLpWet) p.reset(); for (auto& p : dropLpDry) p.reset(); break;
            default: break;
        }
    }

    //==========================================================================
    void matchTick (double tickSec) noexcept
    {
        if (matchRequest.exchange (false))
        {
            matchState.store (matchMeasuring);
            mAccOut = mAccDry = mSignalSec = mSilentSec = 0.0;
            for (auto& k : kwOut) k.prepare (fsOs);
            for (auto& k : kwDry) k.prepare (fsOs);
            matchGate = false;
        }
        measuring = matchState.load (std::memory_order_relaxed) == matchMeasuring;
        if (! measuring) return;

        matchGate = mTickDryPeak > 0.001;         // -60 dBFS
        mTickDryPeak = 0.0;
        if (matchGate) { mSignalSec += tickSec; mSilentSec = 0.0; }
        else           mSilentSec += tickSec;
        matchProgress.store ((float) std::min (1.0, mSignalSec / 3.0), std::memory_order_relaxed);

        if (mSignalSec >= 3.0)
        {
            double db = 10.0 * std::log10 (std::max (mAccDry, 1.0e-20) / std::max (mAccOut, 1.0e-20));
            const double lowMix = std::max (0.05, std::min (1.0, mixNow / 0.2));
            db = std::clamp (db / lowMix, -24.0, 24.0);
            matchResultDb.store ((float) db);
            matchState.store (matchDone);
        }
        else if (mSilentSec >= 5.0)
            matchState.store (matchNoSignal);
    }

    //==========================================================================
    inline void updateCrackle (int64_t cell, const TransportState& ts) noexcept
    {
        // shift the three-cell window; cells already cached keep their events
        // (so a seed or slip change never cuts a click in half)
        if (crackValid && cell - crackCell == 1)      { crackEvents[2] = crackEvents[1]; crackEvents[1] = crackEvents[0]; makeCrack (crackEvents[0], cell, ts); }
        else                 { for (int i = 0; i < 3; ++i) makeCrack (crackEvents[i], cell - i, ts); }
        crackCell = cell;
        crackValid = true;
    }

    void makeCrack (CrackEvent& e, int64_t cell, const TransportState& ts) const noexcept
    {
        e.active = hash01 (ts.seed, kCrackEvent, cell) < crackDensity * 0.001;
        if (! e.active) return;
        e.t0 = ((double) cell + hash01 (ts.seed, kCrackPos, cell)) * 0.001;
        const double a = hash01 (ts.seed, kCrackAmp, cell);
        e.amp = (0.25 + 4.0 * a * a * a * a * a * a) * (hashKey (ts.seed, kCrackAmp, ~cell) & 1 ? 1.0 : -1.0);
        const double tone = hash01 (ts.seed, kCrackTone, cell);
        e.invTau = 1.0 / (0.00008 + 0.00027 * tone);
        e.omega = 2.0 * M_PI * (2000.0 + 5000.0 * (1.0 - tone));
        const double pan = hash01 (ts.seed, kCrackPan, cell);
        e.gainL = nc > 1 ? std::sqrt (1.0 - 0.6 * pan) : 1.0;
        e.gainR = nc > 1 ? std::sqrt (0.4 + 0.6 * pan) : 1.0;
    }

    //==========================================================================
    void processChunk (double* const* io, int n) noexcept
    {
        // keep a bit-exact, latency-delayed copy of the input (host bypass, Mix 0%)
        double delayedIn[kMaxCh][kChunk];
        for (int c = 0; c < nc; ++c)
        {
            int p = dryRingPos;
            auto& ring = dryRing[c];
            for (int i = 0; i < n; ++i)
            {
                delayedIn[c][i] = ring[(size_t) p];
                ring[(size_t) p] = io[c][i];
                if (++p == latency) p = 0;
            }
        }
        dryRingPos = (dryRingPos + n) % latency;

        hostBypassFade.target = st.hostBypass ? 1.0 : 0.0;
        const bool fullyBypassed = hostBypassFade.v == 1.0 && hostBypassFade.target == 1.0;

        if (fullyBypassed)
        {
            needsResetAfterBypass = true;
        }
        else
        {
            if (needsResetAfterBypass)
            {
                const auto keepRingPos = dryRingPos;
                double keep[kMaxCh][64];
                for (int c = 0; c < nc; ++c)
                    for (int i = 0; i < latency && i < 64; ++i) keep[c][i] = dryRing[c][(size_t) i];
                resetState (clock);
                for (int c = 0; c < nc; ++c)
                    for (int i = 0; i < latency && i < 64; ++i) dryRing[c][(size_t) i] = keep[c][i];
                dryRingPos = keepRingPos;
                needsResetAfterBypass = false;
            }

            const int nOs = n * factor;
            for (int c = 0; c < nc; ++c)
                rs.upsample (c, io[c], osBuf[c].data(), n);

            renderOs (nOs);

            for (int c = 0; c < nc; ++c)
                rs.downsample (c, osBuf[c].data(), baseBuf[c].data(), n);
        }

        // exact-dry shortcut: Mix fully at 0 with nothing downstream shaping
        const bool exactDry = ! fullyBypassed
                              && sMix.v == 0.0 && sMix.target == 0.0 && lMix.v == 0.0 && lMix.tgt == 0.0
                              && sOutTrim.v == 1.0 && sOutTrim.target == 1.0 && lOutTrim.v == 1.0
                              && ceilFade.v == 0.0 && ceilFade.target == 0.0 && lCeilMix.v == 0.0
                              && deltaFade.v == 0.0 && deltaFade.target == 0.0 && lDelta.v == 0.0
                              && lNoiseOver.v == 0.0 && lNoiseOver.tgt == 0.0;

        monoFade.target = st.monoAudition ? 1.0 : 0.0;
        double ceilMax = 0.0;
        for (int i = 0; i < n; ++i)
        {
            hostBypassFade.tick (fadeStepBase);
            monoFade.tick (fadeStepBase);
            double y[kMaxCh];
            for (int c = 0; c < nc; ++c)
            {
                const double dry = delayedIn[c][i];
                if (fullyBypassed || exactDry) y[c] = dry;
                else                           y[c] = lerp (baseBuf[c][i], dry, hostBypassFade.v);
            }
            if (nc > 1 && monoFade.v > 0.0)
            {
                const double m = 0.5 * (y[0] + y[1]);
                y[0] = lerp (y[0], m, monoFade.v);
                y[1] = lerp (y[1], m, monoFade.v);
            }
            for (int c = 0; c < nc; ++c)
            {
                io[c][i] = y[c];
                const double a = std::abs (y[c]);
                outPeakHold[c] = std::max (a, outPeakHold[c] * peakDecayCoef);
                outMs[c] += rmsCoefBase * (y[c] * y[c] - outMs[c]);
            }
        }
        for (int c = 0; c < nc; ++c)
        {
            outPeak[c].store ((float) outPeakHold[c], std::memory_order_relaxed);
            outRms[c].store ((float) std::sqrt (outMs[c]), std::memory_order_relaxed);
        }
        ceilMax = ceilReductionMax;
        ceilReductionMax = 0.0;
        ceilingAmountDb.store ((float) ceilMax, std::memory_order_relaxed);
    }


    //==========================================================================
    void renderOs (int nOs) noexcept
    {
        double* bufL = osBuf[0].data();
        double* bufR = nc > 1 ? osBuf[1].data() : nullptr;
        const int64_t osBase = clock * (int64_t) factor;

        for (int s = 0; s < nOs; ++s)
        {
            const int64_t osIdx = osBase + s;
            if (tickPhase == 0)
                controlTick (osIdx);
            if (++tickPhase == tickLen)
                tickPhase = 0;

            double dry[kMaxCh], wet[kMaxCh];
            dry[0] = bufL[s];
            wet[0] = dry[0] * lTrimL.v;
            if (nc > 1) { dry[1] = bufR[s]; wet[1] = dry[1] * lTrimR.v; }

            // input VU and Follow envelope (before noise is added)
            double peakIn = 0.0;
            for (int c = 0; c < nc; ++c)
            {
                vuAcc += wet[c] * wet[c];
                peakIn = std::max (peakIn, std::abs (wet[c]));
            }
            vuCount += nc;
            followEnv += (peakIn > followEnv ? followAtt : followRel) * (peakIn - followEnv);

            //---- NOISE
            double over[kMaxCh] = { 0.0, 0.0 };
            if (noiseActive)
            {
                double nz[kMaxCh] = { 0.0, 0.0 };
                const int64_t rIdx = osIdx - tsCur.slipOs;
                if (hissGain > 0.0)
                {
                    for (int c = 0; c < nc; ++c)
                    {
                        double w = hashBi (tsCur.seed, kHissL + (uint32_t) c, rIdx);
                        if (tsFade.v < 1.0)
                            w = w * std::sqrt (tsFade.v)
                                + hashBi (tsPrev.seed, kHissL + (uint32_t) c, osIdx - tsPrev.slipOs) * std::sqrt (1.0 - tsFade.v);
                        nz[c] += hissGain * (w - 0.7 * hissLp[c].lp (hissCoef, w));
                    }
                }
                if (crackGain > 0.0)
                {
                    const double tR = (double) rIdx / fsOs;
                    const auto cell = (int64_t) std::floor (tR * 1000.0);
                    if (! crackValid || cell != crackCell)
                        updateCrackle (cell, tsCur);
                    for (const auto& e : crackEvents)
                    {
                        if (! e.active) continue;
                        const double dt = tR - e.t0;
                        if (dt < 0.0) continue;
                        const double v = e.amp * std::exp (-dt * e.invTau) * std::sin (e.omega * dt);
                        nz[0] += crackGain * v * e.gainL;
                        if (nc > 1) nz[1] += crackGain * v * e.gainR;
                    }
                }
                if (humGain > 0.0)
                {
                    // four harmonics as rotating phasors, re-seeded from the closed form every tick
                    const double h = humSin[0] + 0.5 * humSin[1] + 0.35 * humSin[2] + 0.15 * humSin[3];
                    for (int c = 0; c < nc; ++c) nz[c] += humGain * h;
                    for (int k = 0; k < 4; ++k)
                    {
                        const double sn = humSin[k] * humRotC[k] + humCos[k] * humRotS[k];
                        humCos[k] = humCos[k] * humRotC[k] - humSin[k] * humRotS[k];
                        humSin[k] = sn;
                    }
                }

                double gate = std::min (1.0, followEnv / (refLevel * 0.06));
                gate *= gate;
                const double g = 1.0 - followAmt * (1.0 - gate);
                for (int c = 0; c < nc; ++c)
                {
                    wet[c] += nz[c] * g * lNoiseTape.v;
                    over[c] = nz[c] * g * lNoiseOver.v;
                }
            }

            //---- SQUASH (pre-DRIVE position)
            if (squashBlend > 0.0 && squashPre)
            {
                squash.detect (wet, nc);
                for (int c = 0; c < nc; ++c) wet[c] *= lSquash.v;
            }

            //---- DRIVE
            if (lDriveMix.v > 0.0 || lDriveMix.tgt > 0.0)
            {
                for (int c = 0; c < nc; ++c)
                {
                    double y = 0.0;
                    if (uTapeOn) y += (1.0 - lCircuit.v) * driveCompTape * driveTape.process (DriveCore::Tape, c, wet[c]);
                    if (uFourOn) y += lCircuit.v * driveCompFour * driveFour.process (DriveCore::FourTrack, c, wet[c]);
                    wet[c] += lDriveMix.v * (y - wet[c]);
                }
            }

            //---- TONE
            if (lToneMix.v > 0.0 || lToneMix.tgt > 0.0)
                for (int c = 0; c < nc; ++c)
                    wet[c] += lToneMix.v * (tone.process (c, wet[c]) - wet[c]);

            //---- SQUASH (default position)
            if (squashBlend > 0.0 && ! squashPre)
            {
                squash.detect (wet, nc);
                for (int c = 0; c < nc; ++c) wet[c] *= lSquash.v;
            }

            //---- CRUSH
            if (lCrushMix.v > 0.0 || lCrushMix.tgt > 0.0)
            {
                double cr[kMaxCh] = { wet[0], nc > 1 ? wet[1] : 0.0 };
                crush.process (cr, nc, lVintage.v);
                for (int c = 0; c < nc; ++c)
                    wet[c] += lCrushMix.v * (cr[c] * crushComp - wet[c]);
            }

            //---- WOBBLE: wet and dry ride the same transport
            double wetW[kMaxCh], dryW[kMaxCh];
            for (int c = 0; c < nc; ++c)
            {
                wetDelay[c].write (wet[c]);
                dryDelay[c].write (dry[c]);
                const double d = c == 0 ? lDelayL.v : lDelayR.v;
                wetW[c] = wetDelay[c].read (d);
                dryW[c] = dryDelay[c].read (d);
            }
            if (dropActive)
            {
                for (int c = 0; c < nc; ++c)
                {
                    const double lw = dropLpWet[c].lp (dropHfCoef, wetW[c]);
                    const double ld = dropLpDry[c].lp (dropHfCoef, dryW[c]);
                    wetW[c] = (wetW[c] + lDropHf.v * (lw - wetW[c])) * lDropGain.v;
                    dryW[c] = (dryW[c] + lDropHf.v * (ld - dryW[c])) * lDropGain.v;
                }
            }

            //---- SPEAKER (wet only)
            if (speakerActive)
            {
                double in[kMaxCh] = { wetW[0], nc > 1 ? wetW[1] : 0.0 };
                if (nc > 1)
                {
                    const double m = 0.5 * (in[0] + in[1]);
                    in[0] += lDriverMono.v * (m - in[0]);
                    in[1] += lDriverMono.v * (m - in[1]);
                }
                const bool oneDriver = nc > 1 && spkMonoOnly;
                double shared = 0.0;
                for (int c = 0; c < nc; ++c)
                {
                    double y = shared;
                    if (c == 0 || ! oneDriver)
                    {
                        y = spkCompCur * spkCur.process (c, in[c]);
                        if (lVoicing.v < 1.0)
                            y = lerp (spkCompPrev * spkPrev.process (c, in[c]), y, lVoicing.v);
                        shared = y;
                    }
                    wetW[c] = (wetW[c] + lSpkAmt.v * (y - wetW[c])) * lSpkBlend.v;
                }
            }

            //---- OUTPUT: Mix -> Match -> OVER noise -> Trim -> Ceiling ; or Delta
            for (int c = 0; c < nc; ++c)
            {
                const double w = wetW[c] * lWetGain.v;
                const double blended = dryW[c] + lMix.v * (w - dryW[c]);

                if (measuring)
                {
                    const double ko = kwOut[c].process (blended), kd = kwDry[c].process (dryW[c]);
                    mTickDryPeak = std::max (mTickDryPeak, std::abs (dryW[c]));
                    if (matchGate) { mAccOut += ko * ko; mAccDry += kd * kd; }
                }

                double y = (blended * lMatch.v + over[c]) * lOutTrim.v;
                if (lCeilMix.v > 0.0)
                {
                    const double cl = ceilingCurve (y, ceilLevelNow, ceilKneeNow);
                    const double a = std::abs (y);
                    if (a > ceilKneeNow)
                        ceilReductionMax = std::max (ceilReductionMax, 20.0 * std::log10 (a / std::max (std::abs (cl), 1.0e-9)));
                    y += lCeilMix.v * (cl - y);
                }
                if (lDelta.v > 0.0)
                    y += lDelta.v * ((w - dryW[c]) - y);

                (c == 0 ? bufL : bufR)[s] = y;
            }

            // advance per-sample ramps
            if (rampsMoving)
                for (Lin* l : ramps)
                    l->v += l->inc;
            ++osCount;
        }
    }

    //==========================================================================
    double fs = 48000.0, fsOs = 192000.0;
    int nc = 2, factor = 4, latency = 40, padOs = 0;
    const Calibration* cal = nullptr;
    AgeModel ageModel;
    Resampler rs;
    std::vector<double> osBuf[kMaxCh], baseBuf[kMaxCh], dryRing[kMaxCh];
    int dryRingPos = 0;
    std::array<DelayLine, kMaxCh> wetDelay, dryDelay;

    Settings st;
    int64_t clock = 0, expectedPos = 0, osCount = 0;
    bool wasPlaying = false, lastDropNow = false, firstTick = true, needsResetAfterBypass = false;
    double manualDrop[2] = { -1.0e9, -1.0e9 };
    int manualIdx = 0;

    int tickLen = 64, tickPhase = 0;
    double invTick = 1.0 / 64.0, smoothCoef = 0.05, fadeStep = 0.01, fadeStepBase = 0.001;

    // modules
    DriveCore driveTape, driveFour;
    ToneCore tone;
    SquashCore squash;
    CrushCore crush;
    SpeakerCore spkCur, spkPrev;
    std::array<OnePole, kMaxCh> hissLp, dropLpWet, dropLpDry;
    std::array<KWeight, kMaxCh> kwOut, kwDry;

    // fades
    Fade modFade[kNumModules], circuitFade, vintageFade, driverMono, entryOver, deltaFade, ceilFade,
         crushFade, voicingFade, squashPosFade, tsFade, hostBypassFade, monoFade;
    int voicingCur = 0, voicingPrev = 0;
    bool squashPre = false, spkDirty = true, spkMonoOnly = false;
    TransportState tsCur, tsPrev;
    double tsChangeTime = -1.0e18;

    // smoothers
    Smooth sTrim, sPolL, sPolR, sDrive, sMuffle, sThin, sPeak, sTilt, sSquash, sSqSpeed, sSqMix, sRate, sBits,
           sMix, sWobble, sBalance, sAzimuth, sDropDepth, sSpkAmt, sBreakup, sOutTrim, sCeil, sMatch,
           sNoise, sHiss, sCrackle, sHum, sFollow, sAgeMake;

    // per-sample ramps
    Lin lTrimL, lTrimR, lMix, lWetGain, lMatch, lOutTrim, lSpkAmt, lDelta, lCeilMix, lDriveMix, lToneMix,
        lCrushMix, lCircuit, lVintage, lVoicing, lDriverMono, lNoiseTape, lNoiseOver, lSquash,
        lDelayL, lDelayR, lDropGain, lDropHf, lSpkBlend;
    std::array<Lin*, 24> ramps { &lTrimL, &lTrimR, &lMix, &lWetGain, &lMatch, &lOutTrim, &lSpkAmt, &lDelta, &lCeilMix,
                                 &lDriveMix, &lToneMix, &lCrushMix, &lCircuit, &lVintage, &lVoicing, &lDriverMono,
                                 &lNoiseTape, &lNoiseOver, &lSquash, &lDelayL, &lDelayR, &lDropGain, &lDropHf, &lSpkBlend };

    // values cached at control rate
    double refLevel = 0.125, mixNow = 1.0, ceilLevelNow = 1.0, ceilKneeNow = 0.7;
    double hissGain = 0, crackGain = 0, humGain = 0, followAmt = 0, crackDensity = 2.0, hissNorm = 1.0;
    double humSin[4] = {}, humCos[4] = {}, humRotS[4] = {}, humRotC[4] = {};
    double followEnv = 0, followAtt = 0, followRel = 0, hissCoef = 0, dropHfCoef = 0;
    double spkBlendTarget = 1;
    double driveCompTape = 1, driveCompFour = 1, crushComp = 1, spkCompCur = 1, spkCompPrev = 1, squashBlend = 0;
    bool rampsMoving = true, noiseActive = false, speakerActive = false, dropActive = false, uTapeOn = false, uFourOn = false, uThump = false;
    double uDrive = -1, uRef = -1, uMuffle = -1, uThin = -1, uPeak = -1, uTilt = -1, uSqAmt = -1, uSqSpeed = -1,
           uRate = -1, uBits = -1, uBreakup = -1;

    int64_t crackCell = 0;
    bool crackValid = false;
    CrackEvent crackEvents[3];

    // meters / match
    double vuMs = 0, vuAcc = 0;
    int vuCount = 0;
    double outPeakHold[kMaxCh] = {}, outMs[kMaxCh] = {}, ceilReductionMax = 0, peakDecayCoef = 1, rmsCoefBase = 0;
    std::atomic<bool> matchRequest { false };
    bool measuring = false, matchGate = false;
    double mAccOut = 0, mAccDry = 0, mSignalSec = 0, mSilentSec = 0, mTickDryPeak = 0;
};
} // namespace silt
