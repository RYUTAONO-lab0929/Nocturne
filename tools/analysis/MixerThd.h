#pragma once
// SPDX-License-Identifier: AGPL-3.0-only
// THD of the mixer's summing stage as it drives the open LPF (NOC-DSP-MIX-001,
// #19). Shared by tools/analysis/mixer_thd.cpp and tests/unit/test_mixer_stage.cpp.
// Simulation of the model only; no hardware data.
#include <cmath>
#include <complex>
#include <vector>

#include "dsp/filters/LpfModels.h"
#include "dsp/mixer/MixerStage.h"

namespace nocturne::analysis
{
struct StageResult
{
    double gainDb = 0.0;  // fundamental out / in
    double thdDb = 0.0;   // harmonics 2.. in 20 Hz-20 kHz vs fundamental
    double evenDb = 0.0;  // even harmonics only
    double oddDb = 0.0;   // odd harmonics (3, 5, ...) only
    double aliasDb = 0.0; // everything that is not DC or a harmonic, vs fundamental
};

/** A sine of `amp` at exactly k cycles per L samples into the summing stage
    and the LPF (fully open, no resonance). With insideLpf the stage runs in
    the LPF's oversampled path, as in the Voice; otherwise at the base rate
    before it. gcd(k, L) = 1 keeps every alias off the harmonic grid. */
inline StageResult measureStage (double sr, double amp, int k, bool insideLpf = true, double fcHz = 20000.0, int L = 16384)
{
    dsp::NewtonLowpass lpf;
    lpf.prepare (sr);
    const int settle = 8192;
    std::vector<double> y ((size_t) L);
    const double w = 2.0 * 3.14159265358979323846 * k / L;
    for (int n = 0; n < settle + L; ++n)
    {
        const double x = amp * std::sin (w * n);
        const float v = insideLpf ? lpf.process ((float) x, fcHz, 0.0f, [] (double s) noexcept { return dsp::mixer::shape (s); })
                                  : lpf.process ((float) dsp::mixer::shape (x), fcHz, 0.0f);
        if (n >= settle)
            y[(size_t) (n - settle)] = v;
    }
    double mean = 0.0, total = 0.0;
    for (const double v : y)
        mean += v;
    mean /= L;
    for (const double v : y)
        total += (v - mean) * (v - mean);
    total /= L; // mean square without DC
    auto power = [&] (int bin) {
        std::complex<double> a;
        for (int n = 0; n < L; ++n)
            a += y[(size_t) n] * std::polar (1.0, -2.0 * 3.14159265358979323846 * (double) bin * n / L);
        const double mag = 2.0 * std::abs (a) / L;
        return mag * mag / 2.0;
    };
    const double p1 = power (k);
    double even = 0.0, odd = 0.0, harmonics = p1;
    for (int h = 2; h * k < L / 2; ++h)
    {
        const double p = power (h * k);
        harmonics += p;
        if (h * k * sr / L > 20000.0)
            continue;
        (h % 2 == 0 ? even : odd) += p;
    }
    auto db = [] (double r) { return 10.0 * std::log10 (std::max (r, 1e-30)); };
    StageResult r;
    r.gainDb = db (p1 / (amp * amp / 2.0));
    r.thdDb = db ((even + odd) / p1);
    r.evenDb = db (even / p1);
    r.oddDb = db (odd / p1);
    r.aliasDb = db (std::max (total - harmonics, 0.0) / p1);
    return r;
}
} // namespace nocturne::analysis
