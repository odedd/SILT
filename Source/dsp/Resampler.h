// Linear-phase half-band resampling in power-of-two stages, padded so the
// round trip is an exact whole number of base-rate samples (40 for 4x and 8x).
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace silt
{
// Dot product the compiler is allowed to vectorise (reassociation changes the
// rounding, but identically on every run of the same build).
inline double dotProduct (const double* a, const double* b, int n) noexcept
{
   #if defined (__clang__)
    #pragma clang fp reassociate (on) contract (fast)
   #endif
    double acc = 0.0;
    for (int i = 0; i < n; ++i)
        acc += a[i] * b[i];
    return acc;
}

// One half-band FIR, N = 4k + 3 taps, Kaiser-windowed sinc.
// Only the even-indexed taps g[i] = h[2i] are stored; the centre tap is 0.5.
struct HalfbandDesign
{
    std::vector<double> g;
    int k = 0;      // centre tap index c = 2k + 1

    static double besselI0 (double x) noexcept
    {
        double sum = 1.0, term = 1.0;
        for (int i = 1; i < 40; ++i)
        {
            term *= (x / (2.0 * i)) * (x / (2.0 * i));
            sum += term;
        }
        return sum;
    }

    void design (int numTaps, double beta)
    {
        k = (numTaps - 3) / 4;
        const int c = 2 * k + 1;
        const int m = 2 * k + 2;
        g.assign ((size_t) m, 0.0);
        double sum = 0.0;
        for (int i = 0; i < m; ++i)
        {
            const int n = 2 * i;
            const double d = (double) (n - c);
            const double sinc = std::sin (M_PI * d * 0.5) / (M_PI * d);
            const double r = d / (double) c;
            const double w = besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / besselI0 (beta);
            g[(size_t) i] = sinc * w;
            sum += g[(size_t) i];
        }
        for (auto& v : g)
            v *= 0.5 / sum;     // unity DC gain together with the 0.5 centre tap
    }
};

class Up2
{
public:
    void prepare (const HalfbandDesign& d)
    {
        des = &d;
        m = (int) d.g.size();
        hist.assign ((size_t) (2 * m), 0.0);
        pos = 0;
    }
    void reset() { std::fill (hist.begin(), hist.end(), 0.0); pos = 0; }

    // n input samples -> 2n output samples
    void process (const double* in, double* out, int n) noexcept
    {
        const double* g = des->g.data();
        const int k = des->k;
        for (int s = 0; s < n; ++s)
        {
            pos = (pos == 0 ? m : pos) - 1;
            hist[(size_t) pos] = hist[(size_t) (pos + m)] = in[s];
            const double* h = hist.data() + pos;      // h[i] = x[n - i]
            out[2 * s] = 2.0 * dotProduct (g, h, m);
            out[2 * s + 1] = h[k];
        }
    }

private:
    const HalfbandDesign* des = nullptr;
    std::vector<double> hist;
    int m = 0, pos = 0;
};

class Down2
{
public:
    void prepare (const HalfbandDesign& d)
    {
        des = &d;
        m = (int) d.g.size();
        even.assign ((size_t) (2 * m), 0.0);
        odd.assign ((size_t) (2 * m), 0.0);
        pos = 0;
    }
    void reset()
    {
        std::fill (even.begin(), even.end(), 0.0);
        std::fill (odd.begin(), odd.end(), 0.0);
        pos = 0;
    }

    // 2n input samples -> n output samples
    void process (const double* in, double* out, int n) noexcept
    {
        const double* g = des->g.data();
        const int k = des->k;
        for (int s = 0; s < n; ++s)
        {
            pos = (pos == 0 ? m : pos) - 1;
            even[(size_t) pos] = even[(size_t) (pos + m)] = in[2 * s];
            const double* e = even.data() + pos;      // e[i] = v[2(n - i)]
            const double* o = odd.data() + pos;       // o[i] = v[2(n - i) + 1], o[0] not yet written
            out[s] = dotProduct (g, e, m) + 0.5 * o[k + 1];
            odd[(size_t) pos] = odd[(size_t) (pos + m)] = in[2 * s + 1];
        }
    }

private:
    const HalfbandDesign* des = nullptr;
    std::vector<double> even, odd;
    int m = 0, pos = 0;
};

// Factor must be a power of two >= 2.
class Resampler
{
public:
    void prepare (int factorToUse, int numChannels, int maxBaseBlock)
    {
        factor = factorToUse;
        stages = 0;
        for (int f = factor; f > 1; f >>= 1)
            ++stages;

        designs.resize ((size_t) stages);
        int latencyOs = 0;
        for (int s = 0; s < stages; ++s)
        {
            const int taps = s == 0 ? 63 : (s == 1 ? 23 : 19);
            designs[(size_t) s].design (taps, s == 0 ? 8.0 : 9.0);
            const int c = 2 * designs[(size_t) s].k + 1;
            latencyOs += 2 * c * (factor >> (s + 1));
        }
        const int minBase = 40;
        latencyBase = std::max (minBase, (latencyOs + factor - 1) / factor);
        padOs = latencyBase * factor - latencyOs;

        up.assign ((size_t) numChannels, std::vector<Up2> ((size_t) stages));
        down.assign ((size_t) numChannels, std::vector<Down2> ((size_t) stages));
        for (auto& ch : up)
            for (int s = 0; s < stages; ++s)
                ch[(size_t) s].prepare (designs[(size_t) s]);
        for (auto& ch : down)
            for (int s = 0; s < stages; ++s)
                ch[(size_t) s].prepare (designs[(size_t) s]);

        tmpA.assign ((size_t) (maxBaseBlock * factor), 0.0);
        tmpB.assign ((size_t) (maxBaseBlock * factor), 0.0);
    }

    void reset()
    {
        for (auto& ch : up)   for (auto& s : ch) s.reset();
        for (auto& ch : down) for (auto& s : ch) s.reset();
    }

    int getFactor() const noexcept        { return factor; }
    int getLatencyBase() const noexcept   { return latencyBase; }
    int getPadOs() const noexcept         { return padOs; }

    void upsample (int channel, const double* in, double* out, int n) noexcept
    {
        auto& st = up[(size_t) channel];
        if (stages == 1) { st[0].process (in, out, n); return; }
        const double* src = in;
        int len = n;
        for (int s = 0; s < stages; ++s)
        {
            double* dst = (s == stages - 1) ? out : ((s & 1) ? tmpB.data() : tmpA.data());
            st[(size_t) s].process (src, dst, len);
            src = dst;
            len *= 2;
        }
    }

    void downsample (int channel, const double* in, double* out, int n) noexcept
    {
        auto& st = down[(size_t) channel];
        if (stages == 1) { st[0].process (in, out, n); return; }
        const double* src = in;
        int len = n * (factor >> 1);
        for (int s = stages - 1; s >= 0; --s)
        {
            double* dst = (s == 0) ? out : ((s & 1) ? tmpB.data() : tmpA.data());
            st[(size_t) s].process (src, dst, len);
            src = dst;
            len >>= 1;
        }
    }

private:
    int factor = 4, stages = 2, latencyBase = 40, padOs = 0;
    std::vector<HalfbandDesign> designs;
    std::vector<std::vector<Up2>> up;
    std::vector<std::vector<Down2>> down;
    std::vector<double> tmpA, tmpB;
};
} // namespace silt
