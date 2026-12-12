// Reproduces the tables in docs/architecture/MIXER_MODEL.md (NOC-DSP-MIX-001, #19).
// Build: cmake --build --preset dsp-only --target mixer_thd
// Usage: ./build/dsp-only/mixer_thd [baseRate]   (default 48000)
// Simulation of the model only; no hardware data.
#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "MixerThd.h"
#include "dsp/oscillators/VcoOscillator.h"

using namespace nocturne;

int main (int argc, char** argv)
{
    const double sr = argc > 1 ? std::atof (argv[1]) : 48000.0;
    const int L = 16384, k = 67; // ~196 Hz at 48 kHz
    std::printf ("Base rate %.0f Hz. Sine at %.1f Hz into the summing stage + open LPF (20 kHz, res 0).\n", sr, k * sr / L);
    std::printf ("| Stage input (peak) | Gain (dB) | THD (dB) | THD (%%) | Even (dB) | Odd (dB) |\n|---|---|---|---|---|---|\n");
    for (const double a : { 0.25, 0.5, 0.55, 0.6, 0.7, 0.8, 1.0, 1.25, 1.5, 2.0, 3.0 })
    {
        const auto r = analysis::measureStage (sr, a, k, true, 20000.0, L);
        std::printf ("| %.2f | %.2f | %.1f | %.3f | %.1f | %.1f |\n", a, r.gainDb, r.thdDb, 100.0 * std::pow (10.0, r.thdDb / 20.0), r.evenDb, r.oddDb);
    }

    const int kHigh = 1539; // ~4.5 kHz at 48 kHz; gcd(1539, 16384) = 1
    std::printf ("\nAliasing, sine at %.0f Hz (non-harmonic power vs fundamental, dB): stage inside the LPF's 2x path vs at the base rate before it\n", kHigh * sr / L);
    std::printf ("| Stage input (peak) | Inside (Voice) | Before, base rate |\n|---|---|---|\n");
    for (const double a : { 0.8, 1.0, 1.5, 2.0 })
        std::printf ("| %.2f | %.1f | %.1f |\n", a, analysis::measureStage (sr, a, kHigh, true, 20000.0, L).aliasDb,
                     analysis::measureStage (sr, a, kHigh, false, 20000.0, L).aliasDb);

    // Peak stage input for single sources at full level (after the 0.5 mixer gain).
    std::printf ("\nPeak summing-stage input, one oscillator at full level, 110 Hz (0.5 x oscillator peak)\n| Shape | Peak |\n|---|---|\n");
    for (const auto& [name, shape, pw] : { std::tuple { "Saw", 0.5f, 0.5f }, std::tuple { "Triangle", 0.0f, 0.5f },
                                           std::tuple { "Square", 1.0f, 0.5f }, std::tuple { "Pulse 25 %", 1.0f, 0.25f },
                                           std::tuple { "Pulse 10 %", 1.0f, 0.1f } })
    {
        dsp::VcoOscillator o;
        o.prepare (sr);
        double peak = 0.0;
        for (int n = 0; n < (int) sr; ++n)
            peak = std::max (peak, (double) std::abs (o.process (110.0, shape, pw)));
        std::printf ("| %s | %.3f |\n", name, 0.5 * peak);
    }
}
