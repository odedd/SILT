// Per-module CPU cost, as a percentage of one core at 48 kHz stereo.
#include "../Source/dsp/Engine.h"
#include <chrono>
#include <cstdio>

using namespace silt;

static double runOnce (Settings s, int factor)
{
    Engine e;
    e.prepare (48000, 2, factor);
    e.setSettings (s);
    std::vector<double> l (512), r (512);
    const auto t0 = std::chrono::steady_clock::now();
    const int blocks = 48000 * 3 / 512;
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < 512; ++i)
        {
            l[(size_t) i] = 0.1 * std::sin (0.01 * (b * 512 + i));
            r[(size_t) i] = l[(size_t) i] * 0.9;
        }
        double* io[2] = { l.data(), r.data() };
        e.process (io, 512, true, (int64_t) b * 512);
    }
    return 100.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / (blocks * 512 / 48000.0);
}

static double run (Settings s, int factor)
{
    double best = 1e9;
    for (int i = 0; i < 5; ++i) best = std::min (best, runOnce (s, factor));
    return best;
}

int main()
{
    {
        Resampler rs;
        rs.prepare (4, 2, 128);
        std::vector<double> in (128, 0.1), os (512), out (128);
        const auto t0 = std::chrono::steady_clock::now();
        const int chunks = 48000 * 10 / 128;
        double sink = 0;
        for (int b = 0; b < chunks; ++b)
            for (int c = 0; c < 2; ++c)
            {
                rs.upsample (c, in.data(), os.data(), 128);
                rs.downsample (c, os.data(), out.data(), 128);
                sink += out[5];
            }
        std::printf ("resampler only %.2f (%g)\n", 100.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / 10.0, sink);
    }
    Settings off;
    for (auto& o : off.on) o = false;
    off.ceilOn = false; off.speaker = 0; off.age = 0;
    std::printf ("all off        %.2f\n", run (off, 4));
    { auto s = off; s.ceilOn = true; std::printf ("+ceiling       %.2f\n", run (s, 4)); }
    { auto s = off; s.on[mNoise] = true; s.noiseLevel = .5; s.hiss = 1; s.crackle = 0; s.hum = 0; std::printf ("+hiss          %.2f\n", run (s, 4)); }
    { auto s = off; s.on[mNoise] = true; s.noiseLevel = .5; s.hiss = 0; s.crackle = 1; s.hum = 0; std::printf ("+crackle       %.2f\n", run (s, 4)); }
    { auto s = off; s.on[mNoise] = true; s.noiseLevel = .5; s.hiss = 0; s.crackle = 0; s.hum = 1; std::printf ("+hum           %.2f\n", run (s, 4)); }
    { auto s = off; s.on[mDrive] = true; std::printf ("+drive tape    %.2f\n", run (s, 4)); }
    { auto s = off; s.on[mTone] = true; s.muffleHz = 5000; s.thinHz = 100; s.tiltDb = 2; std::printf ("+tone          %.2f\n", run (s, 4)); }
    { auto s = off; s.on[mSquash] = true; std::printf ("+squash        %.2f\n", run (s, 4)); }
    { auto s = off; s.on[mCrush] = true; s.rateHz = 12000; std::printf ("+crush vintage %.2f\n", run (s, 4)); }
    { auto s = off; s.on[mWobble] = true; s.wobble = .5; s.dropRandom = .5; std::printf ("+wobble        %.2f\n", run (s, 4)); }
    { auto s = off; s.on[mSpeaker] = true; s.speaker = 1; std::printf ("+speaker       %.2f\n", run (s, 4)); }
    return 0;
}
