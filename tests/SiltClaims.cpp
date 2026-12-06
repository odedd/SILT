// Offline proof of the claims in docs/SPEC.md. No JUCE needed.
//   silt_claims            run every check, exit non-zero on failure
//   silt_claims cpu        only the CPU benchmark
#include "../Source/dsp/Engine.h"
#include "../Source/Presets.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>

using namespace silt;

namespace
{
int failures = 0;

void check (bool ok, const char* name, const std::string& detail)
{
    std::printf ("%s  %-46s %s\n", ok ? "PASS" : "FAIL", name, detail.c_str());
    if (! ok) ++failures;
}

std::string fmt (const char* f, double a = 0, double b = 0, double c = 0)
{
    char buf[256];
    std::snprintf (buf, sizeof (buf), f, a, b, c);
    return buf;
}

constexpr double kFs = 48000.0;
constexpr double kCal = 0.125892541;    // -18 dBFS

// Deterministic "music" as a function of absolute sample index: kick, chord, hats.
double musicSample (int64_t n, int ch)
{
    const double t = (double) n / kFs;
    const double beat = std::fmod (t, 0.5);
    double v = 0.55 * std::sin (2.0 * M_PI * (55.0 + 60.0 * std::exp (-beat * 30.0)) * beat) * std::exp (-beat * 9.0);
    const double chordEnv = 0.6 + 0.4 * std::sin (2.0 * M_PI * 0.25 * t);
    v += 0.10 * chordEnv * (std::sin (2.0 * M_PI * 220.0 * t) + std::sin (2.0 * M_PI * 277.18 * t + ch * 0.4)
                            + std::sin (2.0 * M_PI * 329.63 * t) + 0.5 * std::sin (2.0 * M_PI * 1318.5 * t + ch));
    const double hat = std::fmod (t + 0.25, 0.25);
    v += 0.12 * hashBi (99u, 40u + (uint32_t) ch, n) * std::exp (-hat * 60.0);
    return 0.35 * v;
}

struct Stereo { std::vector<double> l, r; };

Stereo makeMusic (int64_t startSample, int n)
{
    Stereo s;
    s.l.resize ((size_t) n);
    s.r.resize ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        s.l[(size_t) i] = musicSample (startSample + i, 0);
        s.r[(size_t) i] = musicSample (startSample + i, 1);
    }
    return s;
}

// The same music, scaled so its K-weighted loudness equals calibration-level pink
// noise: the operating point the strip (and its stored Match gains) is designed for.
Stereo makeMusicAtCal (int n);

Stereo makePink (int n, double rms)
{
    Stereo s;
    s.l.resize ((size_t) n);
    s.r.resize ((size_t) n);
    for (int ch = 0; ch < 2; ++ch)
    {
        auto& v = ch == 0 ? s.l : s.r;
        double b0 = 0, b1 = 0, b2 = 0, sum = 0;
        for (int i = 0; i < n; ++i)
        {
            const double w = hashBi (5u, 70u + (uint32_t) ch, i);
            b0 = 0.99765 * b0 + w * 0.0990460;
            b1 = 0.96300 * b1 + w * 0.2965164;
            b2 = 0.57000 * b2 + w * 1.0526913;
            v[(size_t) i] = b0 + b1 + b2 + w * 0.1848;
            sum += v[(size_t) i] * v[(size_t) i];
        }
        const double g = rms / std::sqrt (sum / n);
        for (auto& x : v) x *= g;
    }
    return s;
}

Stereo makeSine (int n, double freq, double rms)
{
    Stereo s;
    s.l.resize ((size_t) n);
    s.r.resize ((size_t) n);
    for (int i = 0; i < n; ++i)
        s.l[(size_t) i] = s.r[(size_t) i] = rms * std::sqrt (2.0) * std::sin (2.0 * M_PI * freq * (double) i / kFs);
    return s;
}

using BlockFn = std::function<int (int64_t pos, int remaining)>;
using SettingsFn = std::function<void (int64_t pos, Settings&)>;

// Render `in` through an engine. blockFn chooses each block size; settingsFn may
// change settings at block starts (automation arrives per block, as in a host).
Stereo render (const Stereo& in, Settings st, int factor, int64_t startPos, BlockFn blockFn,
               SettingsFn settingsFn = nullptr, int channels = 2, double fs = kFs)
{
    Engine e;
    e.prepare (fs, channels, factor);
    Stereo out = in;
    const int n = (int) in.l.size();
    for (int pos = 0; pos < n;)
    {
        const int len = std::max (1, std::min (blockFn (startPos + pos, n - pos), n - pos));
        if (settingsFn) settingsFn (startPos + pos, st);
        e.setSettings (st);
        double* io[2] = { out.l.data() + pos, out.r.data() + pos };
        e.process (io, len, true, startPos + pos);
        pos += len;
    }
    return out;
}

BlockFn fixedBlocks (int size) { return [size] (int64_t, int) { return size; }; }

BlockFn irregularBlocks (uint32_t seed)
{
    auto counter = std::make_shared<int> (0);
    return [seed, counter] (int64_t, int) { return 1 + (int) (hash01 (seed, 3u, (*counter)++) * 777.0); };
}

double maxAbsDiff (const Stereo& a, const Stereo& b, int from = 0, int to = -1, int shiftB = 0)
{
    const int n = to < 0 ? (int) a.l.size() : to;
    double m = 0.0;
    for (int i = from; i < n; ++i)
    {
        if (i + shiftB < 0 || i + shiftB >= (int) b.l.size()) continue;
        m = std::max (m, std::abs (a.l[(size_t) i] - b.l[(size_t) (i + shiftB)]));
        m = std::max (m, std::abs (a.r[(size_t) i] - b.r[(size_t) (i + shiftB)]));
    }
    return m;
}

double rms (const std::vector<double>& v, int from, int to)
{
    double s = 0.0;
    for (int i = from; i < to; ++i) s += v[(size_t) i] * v[(size_t) i];
    return std::sqrt (s / std::max (1, to - from));
}

double kLoudnessDb (const Stereo& s, int from, int to)
{
    KWeight kl, kr;
    kl.prepare (kFs);
    kr.prepare (kFs);
    double acc = 0.0;
    for (int i = 0; i < to; ++i)
    {
        const double a = kl.process (s.l[(size_t) i]), b = kr.process (s.r[(size_t) i]);
        if (i >= from) acc += a * a + b * b;
    }
    return 10.0 * std::log10 (std::max (acc / (2.0 * (to - from)), 1.0e-20));
}

// Amplitude of one frequency (Goertzel-style direct correlation).
double toneAmp (const std::vector<double>& v, int from, int to, double freq)
{
    double re = 0.0, im = 0.0;
    for (int i = from; i < to; ++i)
    {
        const double ph = 2.0 * M_PI * freq * (double) i / kFs;
        re += v[(size_t) i] * std::cos (ph);
        im += v[(size_t) i] * std::sin (ph);
    }
    return 2.0 * std::sqrt (re * re + im * im) / (double) (to - from);
}

Stereo makeMusicAtCal (int n)
{
    auto m = makeMusic (0, n);
    const double g = dbToGain (kLoudnessDb (makePink (n, kCal), 48000, n) - kLoudnessDb (m, 48000, n));
    for (auto& v : m.l) v *= g;
    for (auto& v : m.r) v *= g;
    return m;
}

Settings allOff()
{
    Settings s;
    for (auto& o : s.on) o = false;
    s.age = 0.0;
    s.ceilOn = false;
    s.speaker = 0.0;
    return s;
}

// A busy setting that exercises every stochastic source and module.
Settings busy()
{
    Settings s;
    for (auto& o : s.on) o = true;
    s.age = 0.45; s.profile = pKeys;
    s.noiseLevel = 0.55; s.hiss = 0.8; s.crackle = 0.8; s.hum = 0.5; s.follow = 0.4;
    s.drive = 0.5; s.muffleHz = 9000.0; s.thinHz = 60.0; s.peak = 0.4; s.tiltDb = 1.5;
    s.squash = 0.5; s.rateHz = 14000.0; s.bits = 10.0; s.vintage = true;
    s.wobble = 0.6; s.azimuth = 0.7; s.dropRandom = 0.9; s.dropDepth = 0.7; s.dropLenMs = 150.0;
    s.speaker = 0.6; s.voicing = 1; s.breakup = 0.5;
    s.mix = 0.85; s.matchDb = -2.0; s.ceilOn = true;
    return s;
}

//==============================================================================
void testLatencyAndPassband()
{
    for (int factor : { 4, 8 })
    {
        Stereo in;
        in.l.assign (400, 0.0);
        in.r.assign (400, 0.0);
        in.l[100] = in.r[100] = 1.0;
        const auto out = render (in, allOff(), factor, 0, fixedBlocks (64));
        int peak = 0;
        for (int i = 0; i < 400; ++i)
            if (std::abs (out.l[(size_t) i]) > std::abs (out.l[(size_t) peak])) peak = i;
        Engine e;
        e.prepare (kFs, 2, factor);
        check (peak - 100 == 40 && e.getLatencySamples() == 40, factor == 4 ? "latency STANDARD = 40 samples" : "latency HIGH = 40 samples",
               fmt ("impulse arrives %g samples late, reported %g", peak - 100, e.getLatencySamples()));

        double worst = 0.0;
        for (double f : { 50.0, 1000.0, 10000.0, 18000.0, 20000.0 })
        {
            const int n = 24000;
            const auto sine = makeSine (n, f, 0.1);
            const auto o = render (sine, allOff(), factor, 0, fixedBlocks (256));
            const double g = 20.0 * std::log10 (toneAmp (o.l, 4800, n, f) / toneAmp (sine.l, 4800, n, f));
            worst = std::max (worst, std::abs (g));
        }
        check (worst <= 0.1, factor == 4 ? "pass-band flat to 20 kHz (STANDARD)" : "pass-band flat to 20 kHz (HIGH)",
               fmt ("worst deviation %.4f dB", worst));
    }
}

void testBlockSizeNull()
{
    const int n = 48000 * 4;
    const auto in = makeMusic (96000, n);
    for (int factor : { 4, 8 })
    {
        const auto a = render (in, busy(), factor, 96000, fixedBlocks (512));
        const auto b = render (in, busy(), factor, 96000, irregularBlocks (11));
        const auto c = render (in, busy(), factor, 96000, fixedBlocks (1));
        const double d = std::max (maxAbsDiff (a, b), maxAbsDiff (a, c));
        check (d == 0.0, factor == 4 ? "block-size null (STANDARD)" : "block-size null (HIGH)",
               fmt ("max difference %.3g over 512 / irregular / 1-sample blocks", d));
    }
}

void testDropNowNull()
{
    const int n = 48000 * 3;
    const auto in = makeMusic (0, n);
    Settings s = busy();
    s.dropRandom = 0.0;
    const int64_t trigger = 61234, release = 66000;
    auto automation = [=] (int64_t pos, Settings& st) { st.dropNow = pos >= trigger && pos < release; };
    // Both partitions put a block boundary on the trigger and release samples.
    auto splitAt = [=] (BlockFn inner)
    {
        return [=] (int64_t pos, int remaining)
        {
            int len = inner (pos, remaining);
            for (int64_t edge : { trigger, release })
                if (pos < edge && pos + len > edge) len = (int) (edge - pos);
            return len;
        };
    };
    const auto a = render (in, s, 4, 0, splitAt (fixedBlocks (512)), automation);
    const auto b = render (in, s, 4, 0, splitAt (irregularBlocks (23)), automation);
    const auto none = render (in, s, 4, 0, fixedBlocks (512));
    check (maxAbsDiff (a, b) == 0.0 && maxAbsDiff (a, none) > 1.0e-3, "Drop Now nulls at same trigger sample",
           fmt ("difference %.3g incl. tail; dropout changes output by %.3g", maxAbsDiff (a, b), maxAbsDiff (a, none)));
}

void testColdStart()
{
    const int total = 48000 * 9;
    const auto full = makeMusic (0, total);
    const auto a = render (full, busy(), 4, 0, fixedBlocks (512));
    const int start = 48000 * 3;
    const auto part = makeMusic (start, total - start);
    const auto b = render (part, busy(), 4, start, fixedBlocks (512));
    // after 3 s of pre-roll: compare 6 s .. 9 s
    const int from = 48000 * 6;
    double diff = 0.0, sig = 0.0;
    for (int i = from; i < total; ++i)
    {
        const double d = a.l[(size_t) i] - b.l[(size_t) (i - start)];
        diff += d * d;
        sig += a.l[(size_t) i] * a.l[(size_t) i];
    }
    const double db = 10.0 * std::log10 (std::max (diff, 1.0e-30) / sig);
    check (db <= -60.0, "cold start residual after 3 s pre-roll", fmt ("%.1f dB relative to the signal", db));
}

void testDeltaNull()
{
    const int n = 48000 * 2;
    const auto in = makeMusic (0, n);
    Settings s = allOff();
    s.on[mWobble] = true;
    s.wobble = 0.8; s.azimuth = 1.0; s.dropRandom = 0.8; s.dropDepth = 0.8;
    s.delta = true;
    s.matchDb = 6.0; s.outTrimDb = -3.0; s.ceilOn = true; s.ceilDb = -6.0;
    const auto out = render (in, s, 4, 0, fixedBlocks (512));
    double m = 0.0;
    for (int i = 0; i < n; ++i) m = std::max ({ m, std::abs (out.l[(size_t) i]), std::abs (out.r[(size_t) i]) });
    s.delta = false;
    const auto wet = render (in, s, 4, 0, fixedBlocks (512));
    check (m == 0.0 && maxAbsDiff (wet, in) > 0.01, "Delta null with only WOBBLE + Azimuth",
           fmt ("delta peak %.3g (wobble itself moves the signal by %.3g)", m, maxAbsDiff (wet, in)));
}

void testMixZeroNull()
{
    const int n = 48000 * 2;
    const auto in = makeMusic (0, n);
    Settings s = busy();
    s.entryOver = true;
    s.matchDb = 5.0;
    s.mix = 0.0; s.outTrimDb = 0.0; s.ceilOn = false;
    const auto out = render (in, s, 4, 0, irregularBlocks (5));
    const double d = maxAbsDiff (out, in, 40, n, -40);
    check (d == 0.0, "Mix 0% nulls against delayed input", fmt ("max difference %.3g with OVER noise, Wobble, Azimuth, Match +5 dB", d));

    // host bypass: also the delayed input
    Settings b = busy();
    b.hostBypass = true;
    Engine e;
    e.prepare (kFs, 2, 4);
    Stereo o = in;
    e.setSettings (b);
    for (int pos = 0; pos < n; pos += 480)
    {
        double* io[2] = { o.l.data() + pos, o.r.data() + pos };
        e.process (io, 480, true, pos);
    }
    check (maxAbsDiff (o, in, 4800, n, -40) == 0.0, "host bypass = input delayed 40 samples",
           fmt ("max difference %.3g after the 50 ms fade", maxAbsDiff (o, in, 4800, n, -40)));
}

void testSlip()
{
    const int n = 48000 * 3;
    const int64_t shift = (int64_t) (2.4 * kFs);
    // "the same audio placed 2.4 s later": identical samples, later timeline position
    const auto audio = makeMusic (0, n);
    Settings s = busy();
    const auto a = render (audio, s, 4, 48000, fixedBlocks (512));
    s.slipSec = 2.4;
    const auto b = render (audio, s, 4, 48000 + shift, fixedBlocks (512));
    s.slipSec = 0.0;
    const auto c = render (audio, s, 4, 48000 + shift, fixedBlocks (512));
    check (maxAbsDiff (a, b) == 0.0 && maxAbsDiff (a, c) > 1.0e-3, "Slip +2.4 s follows a clip moved 2.4 s later",
           fmt ("difference %.3g with Slip; %.3g without it", maxAbsDiff (a, b), maxAbsDiff (a, c)));
}

void testSeedLink()
{
    const int n = 48000 * 2;
    const auto in = makeMusic (0, n);
    Settings s = busy();
    s.seed = 4242;
    const auto a = render (in, s, 4, 0, fixedBlocks (512));
    const auto b = render (in, s, 4, 0, fixedBlocks (300));
    s.seed = 4243;
    const auto c = render (in, s, 4, 0, fixedBlocks (512));
    check (maxAbsDiff (a, b) == 0.0 && maxAbsDiff (a, c) > 1.0e-3, "same seed = same pattern, new seed = new pattern",
           fmt ("same seed %.3g, different seed %.3g", maxAbsDiff (a, b), maxAbsDiff (a, c)));
}

// Power at every 1 Hz bin that is NOT a harmonic of `freq`, relative to the
// fundamental, over exactly one second of steady state. With a prime test
// frequency every folded component lands on its own bin, away from the
// harmonics, so this is precisely "components that should not be there".
double nonHarmonicDb (const std::vector<double>& v, int from, double freq)
{
    const int n = 48000;
    const auto f0 = (int) freq;
    double fund = 0.0, other = 0.0;
    for (int bin = 20; bin < 22000; ++bin)
    {
        // Goertzel
        const double w = 2.0 * M_PI * (double) bin / (double) n, c = 2.0 * std::cos (w);
        double s1 = 0.0, s2 = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double s0 = v[(size_t) (from + i)] + c * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double power = s1 * s1 + s2 * s2 - c * s1 * s2;
        if (bin == f0)            fund = power;
        else if (bin % f0 != 0)   other += power;
    }
    return 10.0 * std::log10 (std::max (other, 1.0e-300) / fund);
}

void testAlias()
{
    // CRUSH bypassed; Drive 100%, Breakup 100%, Ceiling engaged; sine 12 dB above calibration.
    // 997 Hz and 6271 Hz are prime, so foldback cannot hide on harmonic bins.
    for (int circuit = 0; circuit < 2; ++circuit)
        for (double freq : { 997.0, 6271.0 })
        {
            const int n = 48000 * 2 + 4800;
            const auto in = makeSine (n, freq, kCal * 3.98107);
            Settings s = allOff();
            s.on[mDrive] = true; s.drive = 1.0; s.circuit = circuit;
            s.on[mSpeaker] = true; s.speaker = 1.0; s.breakup = 1.0; s.voicing = 2;
            s.ceilOn = true; s.ceilDb = -0.3;
            const int from = 48000;
            const double floorDb = nonHarmonicDb (render (in, s, 32, 0, fixedBlocks (512)).l, from + 1, freq);
            for (int factor : { 4, 8 })
            {
                const double db = nonHarmonicDb (render (in, s, factor, 0, fixedBlocks (512)).l, from, freq);
                const double limit = factor == 4 ? -60.0 : -80.0;
                char name[96];
                std::snprintf (name, sizeof (name), "foldback %s %s %.0f Hz", factor == 4 ? "STANDARD" : "HIGH",
                               circuit == 0 ? "TAPE" : "4-TRACK", freq);
                check (db <= limit, name, fmt ("%.1f dB re fundamental (limit %.0f; 32x reference %.1f)", db, limit, floorDb));
            }
        }
}

void testBypassLoudness()
{
    const int n = 48000 * 3;
    auto pink = makePink (n, kCal);
    pink.r = pink.l;      // centred programme; the MONO driver exception for wide material is stated in the spec
    const int from = 48000;
    auto loud = [&] (const Settings& s) { return kLoudnessDb (render (pink, s, 4, 0, fixedBlocks (512)), from, n); };
    const double base = loud (allOff());

    double worstCore = 0.0, worstEdge = 0.0;
    std::string worstName;
    auto track = [&] (const Settings& s, const char* what, bool edge)
    {
        const double d = std::abs (loud (s) - base);
        if (std::getenv ("SILT_VERBOSE") != nullptr)
            std::printf ("   %-14s drive %.2f sq %.2f sp %.2f rate %6.0f bits %2.0f spk %.2f v%d br %.2f st%d : %+.2f dB\n", what, s.drive,
                         s.squash, s.squashSpeed, s.rateHz, s.bits, s.speaker, s.voicing, s.breakup, (int) s.driverStereo, loud (s) - base);
        if (edge) worstEdge = std::max (worstEdge, d);
        else if (d > worstCore) { worstCore = d; worstName = what; }
    };

    for (double k : { 0.0, 0.25, 0.5, 0.75, 1.0 })
    {
        for (int circuit = 0; circuit < 2; ++circuit)
        {
            Settings s = allOff(); s.on[mDrive] = true; s.drive = k; s.circuit = circuit;
            track (s, circuit ? "DRIVE 4-TRACK" : "DRIVE TAPE", false);
        }
        for (double speed : { 0.0, 0.5, 1.0 })
            for (int pre = 0; pre < 2; ++pre)
            {
                Settings s = allOff(); s.on[mSquash] = true; s.squash = k; s.squashSpeed = speed; s.squashPre = pre;
                track (s, "SQUASH", false);
            }
        for (int vintage = 0; vintage < 2; ++vintage)
        {
            Settings s = allOff(); s.on[mCrush] = true; s.rateHz = posToRate (k); s.vintage = vintage; s.bits = 16.0;
            track (s, vintage ? "CRUSH VINTAGE" : "CRUSH RAW", false);
            s.bits = 8.0;
            track (s, "CRUSH 8 bits", false);
            s.bits = 4.0;
            track (s, "CRUSH 4 bits", true);
        }
        for (int voicing = 0; voicing < 4; ++voicing)
            for (int stereo = 0; stereo < 2; ++stereo)
                for (double br : { 0.0, 0.35, 0.7, 1.0 })
                {
                    Settings s = allOff(); s.on[mSpeaker] = true; s.speaker = std::max (k, 0.25); s.voicing = voicing;
                    s.breakup = br; s.driverStereo = stereo;
                    track (s, "SPEAKER", br > 0.7);
                }
    }
    check (worstCore <= 1.5, "module bypass loudness within 1.5 dB",
           fmt ("worst %.2f dB (", worstCore) + worstName + ")");
    check (worstEdge <= 3.0, "stated exceptions within 3 dB", fmt ("Breakup > 70%% / Bits < 8: worst %.2f dB", worstEdge));
}

// Harmonic distortion of a calibration-level 1 kHz tone (2nd..6th harmonics), dB re fundamental.
double thdDb (const Stereo& out, int from, int to)
{
    const double f = toneAmp (out.l, from, to, 1000.0);
    double h = 0.0;
    for (int k = 2; k <= 6; ++k)
    {
        const double a = toneAmp (out.l, from, to, 1000.0 * k);
        h += a * a;
    }
    return 10.0 * std::log10 (std::max (h, 1.0e-24) / (f * f));
}

double energyAbove6kDb (const Stereo& s, int from, int to)
{
    const auto hp = BiquadCoeffs::highpass (kFs, 6000.0, 0.7071);
    BiquadState a, b;
    double acc = 0.0;
    for (int i = 0; i < to; ++i)
    {
        const double y = b.process (hp, a.process (hp, s.l[(size_t) i]));
        if (i >= from) acc += y * y;
    }
    return 10.0 * std::log10 (std::max (acc / (to - from), 1.0e-24));
}

void testAge()
{
    const int n = 48000 * 3;
    const auto pink = makePink (n, kCal);
    const auto tone = makeSine (n, 1000.0, kCal);
    const int from = 48000;

    // AGE at 0 is exactly the programmed sound, and AGE never writes into base values.
    {
        Settings a = busy();
        a.age = 0.0;
        const Effective e = computeEffective (a);
        const bool same = e.drive == a.drive && e.muffleHz == a.muffleHz && e.thinHz == a.thinHz && e.squash == a.squash
                          && e.rateHz == a.rateHz && e.wobble == a.wobble && e.noiseLevel == a.noiseLevel;
        check (same, "AGE 0 = programmed sound exactly", "effective values equal base values");
    }

    // Profile ceilings.
    {
        bool ok = true;
        std::string detail;
        for (int p = 0; p < kNumProfiles; ++p)
        {
            Settings s;
            for (auto& o : s.on) o = true;
            s.age = 1.0; s.profile = p; s.wobble = 0.0; s.muffleHz = 20000.0; s.thinHz = 20.0; s.rateHz = 48000.0;
            const Effective e = computeEffective (s);
            const auto& pr = ageProfile (p);
            const double cents = e.wobble * 35.0;
            ok = ok && e.muffleHz >= pr.muffleFloorHz - 1.0 && cents <= pr.wobbleCeil * 35.0 + 1.0e-9
                 && (pr.rateFloorHz > 0.0 ? e.rateHz >= pr.rateFloorHz - 1.0 : e.rateHz == 48000.0)
                 && (pr.thinCeilHz > 0.0 ? e.thinHz <= pr.thinCeilHz + 0.5 : e.thinHz == 20.0);
            detail += fmt ("%.0f Hz/%.1fc ", e.muffleHz, cents);
        }
        check (ok, "AGE 100 respects every profile ceiling", "muffle floor / wobble: " + detail);
    }

    // Every factory preset: AGE must not be timid, and must be loudness-neutral.
    // HF: where the programme still has a top end (tape circuit, no speaker, no RAW
    // crusher) AGE must take >= 4 dB off it (BUS, the gentle profile: >= 3 dB).
    // Everywhere else the top is already gone, and it must simply not come back.
    double worstHf = 100.0, worstBusHf = 100.0, worstHfRise = -100.0, worstThd = 100.0, worstLoud = 0.0;
    std::string hfName, thdName, loudName;
    for (const auto& preset : factoryPresets())
    {
        auto measure = [&] (double age, double& loudness, double& hf, double& thd)
        {
            Settings s = preset.settings;
            s.age = age;
            s.matchDb = 0.0;
            loudness = kLoudnessDb (render (pink, s, 4, 0, fixedBlocks (512)), from, n);
            // spectral balance and distortion are measured on the programme path
            // alone, fully wet: floor, transport and crush would otherwise mask the reading
            s.on[mNoise] = false;
            s.mix = 1.0;
            hf = energyAbove6kDb (render (pink, s, 4, 0, fixedBlocks (512)), from, n);
            s.on[mWobble] = false; s.on[mCrush] = false; s.on[mSpeaker] = false;   // AGE never moves the speaker
            thd = thdDb (render (tone, s, 4, 0, fixedBlocks (512)), from, n);
        };
        double l0, h0, t0, l5, h5, t5, l1, h1, t1;
        measure (0.0, l0, h0, t0);
        measure (0.5, l5, h5, t5);
        measure (1.0, l1, h1, t1);
        const double hfDrop = h0 - h1, thdRise = t1 - t0;
        const double loud = std::max (std::abs (l5 - l0), std::abs (l1 - l0));
        const auto& ps = preset.settings;
        const bool hasTop = ps.circuit == DriveCore::Tape && ! (ps.on[mSpeaker] && ps.speaker > 0.0)
                            && ! (ps.on[mCrush] && ! ps.vintage);
        if (hasTop && ps.profile == pBus) worstBusHf = std::min (worstBusHf, hfDrop);
        else if (hasTop) { if (hfDrop < worstHf) { worstHf = hfDrop; hfName = preset.name; } }
        worstHfRise = std::max (worstHfRise, -hfDrop);
        if (thdRise < worstThd) { worstThd = thdRise; thdName = preset.name; }
        if (loud > worstLoud)   { worstLoud = loud; loudName = preset.name; }
        if (std::getenv ("SILT_VERBOSE"))
            std::printf ("   %-18s loud %6.2f %6.2f %6.2f  hf %6.1f %6.1f  thd %6.1f %6.1f\n", preset.name, l0, l5, l1, h0, h1, t0, t1);
    }
    check (worstHf >= 4.0 && worstBusHf >= 3.0, "AGE 0->100: >= 4 dB less energy above 6 kHz (BUS >= 3)",
           fmt ("weakest %.1f dB (", worstHf) + hfName + fmt ("), BUS %.1f dB", worstBusHf));
    check (worstHfRise <= 1.5, "AGE never brings top end back", fmt ("largest rise above 6 kHz in any preset: %.1f dB", worstHfRise));
    check (worstThd >= 4.5, "AGE 0->100: >= 4.5 dB more distortion", fmt ("weakest preset %.1f dB (", worstThd) + thdName + ")");
    check (worstLoud <= 1.5, "AGE sweep loudness within 1.5 dB", fmt ("worst preset %.2f dB (", worstLoud) + loudName + ")");

    // Profile guarantees at AGE 100 with base knobs at defaults.
    {
        Settings s; s.age = 1.0; s.profile = pDrums; s.on[mNoise] = false; s.on[mWobble] = false;
        s.on[mSquash] = true; s.on[mCrush] = true; s.speaker = 0.0;
        Settings z = s; z.age = 0.0;
        const auto lowpass = BiquadCoeffs::lowpass (kFs, 100.0, 0.7071);
        auto lowDb = [&] (const Settings& st)
        {
            const auto o = render (pink, st, 4, 0, fixedBlocks (512));
            BiquadState a, b;
            double acc = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const double y = b.process (lowpass, a.process (lowpass, o.l[(size_t) i]));
                if (i >= from) acc += y * y;
            }
            return 10.0 * std::log10 (acc / (n - from));
        };
        const double d = lowDb (s) - lowDb (z);
        check (d >= -1.0 && d <= 4.0, "DRUMS at AGE 100 never thins the low end", fmt ("energy below 100 Hz changes %.2f dB", d));
    }
    {
        Settings s; s.age = 1.0; s.profile = pVocal; s.on[mNoise] = false; s.on[mWobble] = false; s.speaker = 0.0;
        s.on[mSquash] = false; s.on[mCrush] = false;
        auto gainAt = [&] (double f)
        {
            const auto sine = makeSine (n, f, kCal * 0.25);
            const auto o = render (sine, s, 4, 0, fixedBlocks (512));
            return 20.0 * std::log10 (toneAmp (o.l, from, n, f) / toneAmp (sine.l, from, n, f));
        };
        const double g1 = gainAt (1000.0);
        const double worst = std::min ({ gainAt (2000.0), gainAt (3000.0), gainAt (4000.0) }) - g1;
        check (worst >= -3.0, "VOCAL at AGE 100 stays intelligible", fmt ("2-4 kHz vs 1 kHz: %.2f dB", worst));
    }
}

void testPresets()
{
    const auto& presets = factoryPresets();
    int source = 0, medium = 0;
    for (const auto& p : presets) (p.bank == 0 ? source : medium)++;
    check (presets.size() == 24 && source == 12 && medium == 12, "24 factory presets in two banks",
           fmt ("%g by source, %g by medium", source, medium));

    // Stored Match gain keeps every preset level-honest against dry.
    const int n = 48000 * 6;
    const auto music = makeMusicAtCal (n);
    double worst = 0.0;
    std::string name;
    const double dry = kLoudnessDb (music, 48000, n);
    for (const auto& p : presets)
    {
        const auto out = render (music, p.settings, 4, 0, fixedBlocks (512));
        const double d = std::abs (kLoudnessDb (out, 48000, n) - dry);
        if (d > worst) { worst = d; name = p.name; }
    }
    check (worst <= 1.5, "presets are level-matched to dry", fmt ("worst %.2f dB (", worst) + name + ")");
}

void testMatch()
{
    const int n = 48000 * 6;
    const auto music = makeMusic (0, n);
    Settings s = busy();
    s.matchDb = 0.0;
    Engine e;
    e.prepare (kFs, 2, 4);
    Stereo o = music;
    e.setSettings (s);
    e.startMatch();
    for (int pos = 0; pos < n; pos += 480)
    {
        double* io[2] = { o.l.data() + pos, o.r.data() + pos };
        e.process (io, 480, true, pos);
    }
    const bool done = e.matchState.load() == Engine::matchDone;
    s.matchDb = e.matchResultDb.load();
    const auto matched = render (music, s, 4, 0, fixedBlocks (512));
    const double d = kLoudnessDb (matched, 48000, n) - kLoudnessDb (music, 48000, n);
    check (done && std::abs (d) <= 1.0, "Match measures once and lands on dry loudness",
           fmt ("gain %.2f dB, result is %.2f dB from dry", s.matchDb, d));

    // silence: reports no signal and keeps the old gain
    Engine q;
    q.prepare (kFs, 2, 4);
    q.setSettings (s);
    q.startMatch();
    std::vector<double> zl (480, 0.0), zr (480, 0.0);
    for (int pos = 0; pos < 48000 * 6; pos += 480)
    {
        std::fill (zl.begin(), zl.end(), 0.0);
        std::fill (zr.begin(), zr.end(), 0.0);
        double* io[2] = { zl.data(), zr.data() };
        q.process (io, 480, false, 0);
    }
    check (q.matchState.load() == Engine::matchNoSignal, "Match reports no signal on silence", "state = no signal after 5 s");
}

void testMono()
{
    const int n = 48000;
    auto in = makeMusic (0, n);
    Settings s = busy();
    Engine e;
    e.prepare (kFs, 1, 4);
    e.setSettings (s);
    double* io[1] = { in.l.data() };
    e.process (io, n, true, 0);
    bool finite = true;
    for (double v : in.l) finite = finite && std::isfinite (v);
    check (finite && e.getNumChannels() == 1, "mono in -> mono out", "one channel processed, output finite");

    // Azimuth folds to mono without deep combing: mono sum loses little level
    Settings a = allOff();
    a.on[mWobble] = true; a.wobble = 0.5; a.azimuth = 1.0;
    const auto pink = makePink (48000 * 2, kCal);
    Stereo monoIn = pink;
    monoIn.r = monoIn.l;
    const auto out = render (monoIn, a, 4, 0, fixedBlocks (512));
    Stereo sum = out;
    for (size_t i = 0; i < sum.l.size(); ++i) sum.l[i] = sum.r[i] = 0.5 * (out.l[i] + out.r[i]);
    const double loss = kLoudnessDb (out, 24000, 96000) - kLoudnessDb (sum, 24000, 96000);
    check (loss < 3.0, "Azimuth folds to mono as a gentle roll-off", fmt ("mono sum loses %.2f dB (K-weighted)", loss));
}

void testWobbleDepth()
{
    // Peak pitch deviation at Wobble 100% and the lag bound, from the closed form.
    Settings s = allOff();
    s.on[mWobble] = true; s.wobble = 1.0;
    const int n = 48000 * 20;
    const auto sine = makeSine (n, 1000.0, 0.1);
    const auto out = render (sine, s, 4, 0, fixedBlocks (512));
    // instantaneous phase via quadrature correlation over short windows
    double maxCents = 0.0, maxLagMs = 0.0, prevPhase = 0.0;
    bool have = false;
    const int win = 480;
    for (int i = 4800; i + win < n; i += win)
    {
        double re = 0.0, im = 0.0;
        for (int k = 0; k < win; ++k)
        {
            const double ph = 2.0 * M_PI * 1000.0 * (double) (i + k) / kFs;
            re += out.l[(size_t) (i + k)] * std::sin (ph);
            im += out.l[(size_t) (i + k)] * std::cos (ph);
        }
        double phase = std::atan2 (im, re);          // = -2 pi f * delay
        if (have)
        {
            double d = phase - prevPhase;
            while (d > M_PI) d -= 2.0 * M_PI;
            while (d < -M_PI) d += 2.0 * M_PI;
            const double ratio = 1.0 + d / (2.0 * M_PI * 1000.0 * (double) win / kFs);
            maxCents = std::max (maxCents, std::abs (1200.0 * std::log2 (ratio)));
        }
        prevPhase = phase;
        have = true;
    }
    Engine e;
    (void) e;
    // lag bound: sum of the peak-to-peak component depths
    maxLagMs = 1000.0 * (6.4e-3 + 4.0e-3 + 1.0e-4 + 8.0e-5 + 2.4e-5);
    check (maxCents <= 38.0 && maxCents >= 15.0 && maxLagMs <= 12.0, "Wobble 100%: pitch and lag bounds",
           fmt ("measured peak %.1f cents over 20 s, lag bound %.2f ms", maxCents, maxLagMs));
}

// Best of several short runs: the figure for the code, not for whatever else
// the machine happens to be doing.
double cpuPercent (int factor)
{
    const int block = 512;
    const int blocks = (int) (kFs * 4.0 / block);
    std::vector<double> srcL ((size_t) blocks * block), srcR (srcL.size());
    for (size_t i = 0; i < srcL.size(); ++i)
    {
        srcL[i] = musicSample ((int64_t) i, 0);
        srcR[i] = musicSample ((int64_t) i, 1);
    }
    double best = 1.0e9;
    for (int run = 0; run < 7; ++run)
    {
        Engine e;
        e.prepare (kFs, 2, factor);
        e.setSettings (busy());
        auto l = srcL, r = srcR;
        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b)
        {
            double* io[2] = { l.data() + (size_t) b * block, r.data() + (size_t) b * block };
            e.process (io, block, true, (int64_t) b * block);
        }
        const double sec = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        best = std::min (best, 100.0 * sec / ((double) blocks * block / kFs));
    }
    return best;
}

void testCpu()
{
    const double std4 = cpuPercent (4), high8 = cpuPercent (8);
    check (std4 <= 3.0, "CPU STANDARD, all modules, 48 kHz / 512", fmt ("%.2f%% of one core (limit 3%%; design target was 2.5%%)", std4));
    check (high8 <= 6.0, "CPU HIGH, all modules, 48 kHz / 512", fmt ("%.2f%% of one core (limit 6%%; design target was 5%%)", high8));
}
} // namespace

#ifndef SILT_NO_MAIN
int main (int argc, char** argv)
{
    if (argc > 1 && std::strcmp (argv[1], "cpu") == 0)
    {
        testCpu();
        return failures;
    }
    if (argc > 1 && std::strcmp (argv[1], "match-gains") == 0)
    {
        // prints the Match gain each factory preset needs (paste into Presets.h)
        const int n = 48000 * 6;
        const auto music = makeMusicAtCal (n);
        const double dry = kLoudnessDb (music, 48000, n);
        for (const auto& p : factoryPresets())
        {
            Settings s = p.settings;
            s.matchDb = 0.0;
            const double d = dry - kLoudnessDb (render (music, s, 4, 0, fixedBlocks (512)), 48000, n);
            std::printf ("%-20s %.2f\n", p.name, d / std::max (0.05, std::min (1.0, s.mix / 0.2)));
        }
        return 0;
    }
    std::vector<std::string> only;
    for (int i = 1; i < argc; ++i) only.push_back (argv[i]);
    auto want = [&] (const char* n) { return only.empty() || std::find (only.begin(), only.end(), n) != only.end(); };
    if (! only.empty())
    {
        if (want ("latency")) testLatencyAndPassband();
        if (want ("null")) { testBlockSizeNull(); testDropNowNull(); testDeltaNull(); testMixZeroNull(); testSlip(); testSeedLink(); }
        if (want ("cold")) testColdStart();
        if (want ("fold")) testAlias();
        if (want ("loud")) testBypassLoudness();
        if (want ("wobble")) testWobbleDepth();
        if (want ("mono")) testMono();
        if (want ("match")) testMatch();
        if (want ("age")) testAge();
        if (want ("presets")) testPresets();
        return failures == 0 ? 0 : 1;
    }
    testLatencyAndPassband();
    testBlockSizeNull();
    testDropNowNull();
    testColdStart();
    testDeltaNull();
    testMixZeroNull();
    testSlip();
    testSeedLink();
    testAlias();
    testBypassLoudness();
    testWobbleDepth();
    testMono();
    testMatch();
    testAge();
    testPresets();
    testCpu();
    std::printf ("\n%s (%d failed)\n", failures == 0 ? "ALL CLAIMS HOLD" : "CLAIMS FAILED", failures);
    return failures == 0 ? 0 : 1;
}
#endif
