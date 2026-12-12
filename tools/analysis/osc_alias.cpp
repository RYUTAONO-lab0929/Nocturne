// Reproduces the tables in docs/validation/OSC_ALIASING.md (NOC-DSP-OSC-006, #24).
// Build: cmake --build --preset dsp-only --target osc_alias
// Usage: ./build/dsp-only/osc_alias [baseRate]   (default 48000)
// Simulation of the models only; no hardware data.
#include <chrono>
#include <cstdio>
#include <cstdlib>

#include "OscAlias.h"

using namespace nocturne::analysis;

int main (int argc, char** argv)
{
    const double sr = argc > 1 ? std::atof (argv[1]) : 48000.0;
    const Case cases[] = { Case::saw, Case::pulse10, Case::sync, Case::syncPulse, Case::pwmAudio, Case::fmAudio, Case::pwmDeep, Case::pwmJump };
    const double pitches[] = { 110.0, 440.0, 1760.0, 3520.0 };
    const int factors[] = { 1, 2, 4, 8 };

    std::printf ("Base rate %.0f Hz. Alias / harmonic power in 20 Hz-20 kHz, dB (worst single alias vs strongest harmonic, dB)\n", sr);
    {
        const int m = fundamentalBins (sr, 440.0);
        const auto r = measure (render (Case::naiveSaw, sr, m, 1), sr, m);
        std::printf ("reference: naive saw (no BLEP) at %.1f Hz, 1x: %.1f (%.1f)\n", m * sr / kFftSize, r.ratioDb, r.worstDb);
    }
    for (const Case c : cases)
    {
        std::printf ("\n%s\n%10s", caseName (c), "f0 (Hz)");
        for (const int f : factors)
            std::printf (" | %17dx", f);
        std::printf ("\n");
        for (const double p : pitches)
        {
            const int m = fundamentalBins (sr, p);
            std::printf ("%10.1f", m * sr / kFftSize);
            for (const int f : factors)
            {
                const auto r = measure (render (c, sr, m, f), sr, m);
                std::printf (" | %7.1f (%7.1f)", r.ratioDb, r.worstDb);
            }
            std::printf ("\n");
        }
    }

    // CPU: render() cost per base-rate output sample (both oscillators where the
    // case uses two, plus the decimators). Best of 5 runs; this machine, this build.
    std::printf ("\nCPU, ns per base-rate sample (best of 5), f0 = 440 Hz\n%16s", "case");
    for (const int f : factors)
        std::printf (" | %6dx", f);
    std::printf ("\n");
    const int m = fundamentalBins (sr, 440.0);
    volatile double sink = 0.0;
    for (const Case c : cases)
    {
        std::printf ("%16s", caseName (c));
        for (const int f : factors)
        {
            double best = 1e30;
            for (int run = 0; run < 5; ++run)
            {
                const auto t0 = std::chrono::steady_clock::now();
                const auto y = render (c, sr, m, f);
                const auto t1 = std::chrono::steady_clock::now();
                sink = sink + y[100];
                best = std::min (best, std::chrono::duration<double, std::nano> (t1 - t0).count() / (kFftSize + 4096));
            }
            std::printf (" | %7.1f", best);
        }
        std::printf ("\n");
    }
    return 0;
}
