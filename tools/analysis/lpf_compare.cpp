// Reproduces the tables in docs/architecture/LPF_MODELS.md (NOC-DSP-LPF-002).
// Build: cmake --build --preset dsp-only --target lpf_compare
// Simulation of the models only; no hardware data.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <random>
#include <vector>

#include "dsp/filters/LadderLowpass.h"
#include "dsp/filters/LpfModels.h"

using namespace nocturne::dsp;

namespace
{
constexpr double kPiD = 3.141592653589793;

double magnitudeAt (const std::vector<double>& x, size_t from, double hz, double sr)
{
    std::complex<double> acc;
    for (size_t i = from; i < x.size(); ++i)
        acc += x[i] * std::polar (1.0, -2.0 * kPiD * hz * (double) i / sr);
    return 2.0 * std::abs (acc) / (double) (x.size() - from);
}

template <typename F>
std::vector<double> sineThrough (F& f, double sr, double hz, double amp, double fc, float res, int n)
{
    f.prepare (sr);
    std::vector<double> y ((size_t) n);
    for (int i = 0; i < n; ++i)
        y[(size_t) i] = f.process ((float) (amp * std::sin (2.0 * kPiD * hz * i / sr)), fc, res);
    return y;
}

/** Self-oscillation (kick, then 1 s settle, 1 s measured): f/fc and peak. */
template <typename F>
void selfOsc (F& f, double sr, double fc, double& ratio, double& peak)
{
    f.prepare (sr);
    const int n = (int) (2 * sr);
    std::vector<double> y ((size_t) n);
    for (int i = 0; i < n; ++i)
        y[(size_t) i] = f.process (i == 0 ? 0.01f : 0.0f, fc, 1.0f);
    double first = -1.0, last = -1.0;
    int count = 0;
    peak = 0.0;
    for (int i = (int) sr + 1; i < n; ++i)
    {
        peak = std::max (peak, std::abs (y[(size_t) i]));
        if (y[(size_t) i - 1] < 0.0 && y[(size_t) i] >= 0.0)
        {
            const double t = i - 1 + y[(size_t) i - 1] / (y[(size_t) i - 1] - y[(size_t) i]);
            if (first < 0.0)
                first = t;
            last = t;
            ++count;
        }
    }
    ratio = count > 1 ? (count - 1) * sr / (last - first) / fc : 0.0;
}

template <typename F>
void row (const char* name)
{
    F f;
    std::printf ("%-8s response dB (fc 1k; res 0 | res 0.8):", name);
    for (const float r : { 0.0f, 0.8f })
        for (const double hz : { 100.0, 500.0, 1000.0, 2000.0, 4000.0 })
        {
            const auto y = sineThrough (f, 48000.0, hz, 1e-3, 1000.0, r, 24000);
            std::printf (" %6.1f", 20.0 * std::log10 (magnitudeAt (y, 12000, hz, 48000.0) / 1e-3));
        }
    std::printf ("\n%-8s THD 110 Hz into fc 150 (0.1 0.5 1 2):", name);
    for (const double a : { 0.1, 0.5, 1.0, 2.0 })
    {
        const auto y = sineThrough (f, 48000.0, 110.0, a, 150.0, 0.0f, 24000);
        double h = 0.0;
        for (int k = 2; k <= 10; ++k)
            h += std::pow (magnitudeAt (y, 4800, 110.0 * k, 48000.0), 2.0);
        std::printf (" %5.2f%%", 100.0 * std::sqrt (h) / magnitudeAt (y, 4800, 110.0, 48000.0));
    }
    for (const double sr : { 48000.0, 96000.0 })
    {
        std::printf ("\n%-8s self-osc f/fc / peak @%gk (220 1k 4k 6k 8k 10k):", name, sr / 1000);
        for (const double fc : { 220.0, 1000.0, 4000.0, 6000.0, 8000.0, 10000.0 })
        {
            double r, p;
            selfOsc (f, sr, fc, r, p);
            std::printf (" %5.3f/%4.2f", r, p);
        }
    }
    f.prepare (48000.0);
    double acc = 0.0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 4800000; ++i)
        acc += f.process ((float) std::sin (i * 0.01), 200.0 + 3000.0 * (0.5 + 0.5 * std::sin (i * 1e-4)), 0.7f);
    const double ns = std::chrono::duration<double, std::nano> (std::chrono::steady_clock::now() - t0).count() / 4800000.0;
    std::printf ("\n%-8s cost %.0f ns/sample%s\n\n", name, ns, acc == 12345.678 ? "!" : "");
}

void newtonIterations()
{
    std::printf ("Newton iterations, swept fc and res, 96000 samples of noise:\n");
    for (const float a : { 3.0f, 30.0f, 100.0f })
    {
        std::mt19937 rng (5);
        std::uniform_real_distribution<float> u (-a, a);
        lpf::Newton n;
        n.prepare (48000.0);
        std::vector<long> hist (lpf::Newton::kMaxIterations + 1, 0);
        long sum = 0;
        for (int i = 0; i < 96000; ++i)
        {
            n.process (u (rng), 50.0 + 15000.0 * (0.5 + 0.5 * std::sin (i * 1e-4)), (float) (0.5 + 0.5 * std::sin (i * 3e-5)));
            ++hist[(size_t) n.getLastIterations()];
            sum += n.getLastIterations();
        }
        std::printf ("  +-%-4g mean %.2f fallbacks %ld histogram(0..%d):", a, sum / 96000.0, n.getFallbacks(), lpf::Newton::kMaxIterations);
        for (const long h : hist)
            std::printf (" %ld", h);
        std::printf ("\n");
    }
    std::printf ("Newton, 110 Hz saw (square at 100) into 0.44 fs, res 1, 1 s:\n");
    for (const double sr : { 48000.0, 96000.0 })
        for (const double amp : { 1.0, 2.0, 5.0, 100.0 })
        {
            lpf::Newton n;
            n.prepare (sr);
            int mx = 0;
            for (int i = 0; i < (int) sr; ++i)
            {
                const double ph = std::fmod (110.0 * i / sr, 1.0);
                n.process ((float) (amp > 50.0 ? (ph < 0.5 ? amp : -amp) : amp * (2.0 * ph - 1.0)), 0.44 * sr, 1.0f);
                mx = std::max (mx, n.getLastIterations());
            }
            std::printf ("  %gk amp %-4g max iterations %d fallbacks %ld\n", sr / 1000, amp, mx, n.getFallbacks());
        }
}
void oversampling()
{
    std::printf ("Half-band at a 96 kHz rate, dB:");
    for (const double f : { 1000.0, 20000.0, 21000.0, 22000.0, 24000.0, 26000.0, 28000.0, 30000.0, 40000.0 })
    {
        HalfBand h;
        std::vector<double> y (19200);
        for (size_t i = 0; i < y.size(); ++i)
            y[i] = h.filter (std::sin (2.0 * kPiD * f * (double) i / 96000.0));
        std::printf (" %gk %.2f", f / 1000, 20.0 * std::log10 (magnitudeAt (y, 4800, f, 96000.0) + 1e-300));
    }
    std::printf ("\nOversampler2x latency: %d base-rate samples\n", Oversampler2x::latencySamples());

    // Loud sine into the filter at 48 kHz; components relative to the fundamental.
    struct Case { double f0, fc; std::vector<double> probes; };
    const Case cases[] = { { 7000.0, 15000.0, { 21000.0, 13000.0, 1000.0 } }, { 15000.0, 20000.0, { 3000.0, 21000.0 } } };
    for (const auto& c : cases)
        for (int mode = 0; mode < 2; ++mode)
        {
            lpf::Newton plain;
            NewtonLowpass over;
            plain.prepare (48000.0);
            over.prepare (48000.0);
            std::vector<double> y (48000);
            for (size_t i = 0; i < y.size(); ++i)
            {
                const float x = (float) (3.0 * std::sin (2.0 * kPiD * c.f0 * (double) i / 48000.0));
                y[i] = mode == 0 ? plain.process (x, c.fc, 0.3f) : over.process (x, c.fc, 0.3f);
            }
            const double fund = magnitudeAt (y, 4800, c.f0, 48000.0);
            std::printf ("%s 3 x %g kHz, fc %g kHz, res 0.3, dB re fundamental:", mode == 0 ? "1x" : "2x", c.f0 / 1000, c.fc / 1000);
            for (const double p : c.probes)
                std::printf (" @%gk %.1f", p / 1000, 20.0 * std::log10 (magnitudeAt (y, 4800, p, 48000.0) / fund));
            std::printf ("\n");
        }
    std::printf ("newton2x self-osc f/fc: 48k@15k ");
    double r, p;
    NewtonLowpass f;
    selfOsc (f, 48000.0, 15000.0, r, p);
    std::printf ("%.4f, 44.1k@10k ", r);
    selfOsc (f, 44100.0, 10000.0, r, p);
    std::printf ("%.4f, 96k@20k ", r);
    selfOsc (f, 96000.0, 20000.0, r, p);
    std::printf ("%.4f\n", r);
}
} // namespace

int main()
{
    row<LadderLowpass> ("baseline");
    row<lpf::TptNl> ("tptnl");
    row<lpf::Newton> ("newton");
    row<lpf::Ode> ("ode");
    row<NewtonLowpass> ("newton2x");
    newtonIterations();
    oversampling();
}
