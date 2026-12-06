// Runs one configuration for a fixed time so a sampling profiler can attach.
#include "../Source/dsp/Engine.h"
#include <chrono>
#include <cstdio>
#include <cstring>

using namespace silt;

int main (int argc, char** argv)
{
    Settings s;
    for (auto& o : s.on) o = false;
    s.ceilOn = false; s.speaker = 0; s.age = 0;
    const char* what = argc > 1 ? argv[1] : "speaker";
    if (std::strcmp (what, "speaker") == 0) { s.on[mSpeaker] = true; s.speaker = 1; }
    if (std::strcmp (what, "drive") == 0)   { s.on[mDrive] = true; }
    if (std::strcmp (what, "off") == 0)     { }
    Engine e;
    e.prepare (48000, 2, 4);
    e.setSettings (s);
    std::vector<double> l (512), r (512);
    const auto t0 = std::chrono::steady_clock::now();
    int64_t pos = 0;
    while (std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() < 8.0)
    {
        for (int i = 0; i < 512; ++i)
        {
            l[(size_t) i] = 0.1 * std::sin (0.01 * (double) (pos + i));
            r[(size_t) i] = l[(size_t) i] * 0.9;
        }
        double* io[2] = { l.data(), r.data() };
        e.process (io, 512, true, pos);
        pos += 512;
    }
    std::printf ("%s: %.2f%% of one core\n", what, 100.0 * 8.0 / ((double) pos / 48000.0));
    return 0;
}
