// Waveshape morph study (NOC-DSP-OSC-005, #18): compares four ways to sweep
// Shape 0..1 (triangle -> saw -> pulse). Used by tools/analysis/osc_morph.cpp
// and tests/unit/test_osc_morph.cpp. Simulation only; no hardware data.
//
// The methods:
//   linear      the old baseline: linear crossfades tri <-> saw <-> pulse, the
//               pulse high first (opposite phase to the saw)
//   equalPower  the same waves, sin/cos (equal-power) crossfades
//   aligned     linear crossfades, with the pulse low first so it falls with
//               the saw at the wrap (in phase)
//   skew        adopted: tri -> saw as one skewed triangle whose peak moves to
//               the end of the cycle, then the aligned saw -> pulse crossfade
//
// Naive (continuous) waveforms give the harmonic trajectories. Band-limited
// renders: `skew` is VcoOscillator itself; the crossfades are built from
// VcoOscillators at the end shapes (triangle, saw, pulse), which is what the
// old one-oscillator crossfade computed: its corrections were linear in the
// weights. (Its triangle is today's bit for bit, its saw to within 1e-6, its
// pulse today's turned over at width 1 - pw.) No sync here.
#pragma once

#include <array>
#include <cmath>
#include <vector>

#include "OscAlias.h"
#include "dsp/oscillators/VcoOscillator.h"

namespace nocturne::analysis::morph
{
enum class Method { linear, equalPower, aligned, skew };

inline const char* methodName (Method m)
{
    switch (m)
    {
        case Method::linear: return "linear (old baseline)";
        case Method::equalPower: return "equal-power";
        case Method::aligned: return "linear, pulse in phase";
        case Method::skew: return "skew + in-phase pulse (adopted)";
    }
    return "?";
}

inline double wrap01 (double p) { return p - std::floor (p); }
inline double triWave (double p) { p = wrap01 (p); return p < 0.5 ? 4.0 * p - 1.0 : 3.0 - 4.0 * p; }
inline double sawWave (double p) { return 2.0 * wrap01 (p) - 1.0; }
/** Pulse high for the last `pw` of the cycle (the adopted polarity), DC removed. */
inline double pulseLate (double p, double pw) { return (wrap01 (p) >= 1.0 - pw ? 1.0 : -1.0) - (2.0 * pw - 1.0); }
/** The old pulse: high for the first `pw` of the cycle, DC removed. */
inline double pulseEarly (double p, double pw) { return (wrap01 (p) < pw ? 1.0 : -1.0) - (2.0 * pw - 1.0); }
inline double skewWave (double p, double a)
{
    p = wrap01 (p);
    return p < a ? -1.0 + 2.0 * p / a : 1.0 - 2.0 * (p - a) / (1.0 - a);
}

/** Weights of (first wave, second wave) for one half of the sweep, m in [0, 1]. */
inline std::array<double, 2> fade (Method method, double m)
{
    if (method == Method::equalPower)
        return { std::cos (0.25 * kTwoPi * m), std::sin (0.25 * kTwoPi * m) };
    return { 1.0 - m, m };
}

/** The continuous (not band-limited) waveform. */
inline double naive (Method method, double phase, double shape, double pw)
{
    const bool early = method == Method::linear || method == Method::equalPower;
    if (shape < 0.5)
    {
        if (method == Method::skew)
            return skewWave (phase, std::min (0.5 + shape, 1.0 - dsp::VcoOscillator::kMinFall));
        const auto w = fade (method, 2.0 * shape);
        return w[0] * triWave (phase) + w[1] * sawWave (phase);
    }
    const auto w = fade (method, 2.0 * shape - 1.0);
    return w[0] * sawWave (phase) + w[1] * (early ? pulseEarly (phase, pw) : pulseLate (phase, pw));
}

struct Spectrum
{
    std::array<double, 9> h {}; // h[k] = amplitude of harmonic k (k = 1..8)
    double rms = 0.0;
};

/** Fourier series of the naive waveform (one cycle, dense midpoint sum). */
inline Spectrum spectrum (Method method, double shape, double pw, int points = 16384)
{
    Spectrum s;
    std::vector<double> v (static_cast<size_t> (points));
    for (int n = 0; n < points; ++n)
    {
        v[(size_t) n] = naive (method, (n + 0.5) / points, shape, pw);
        s.rms += v[(size_t) n] * v[(size_t) n];
    }
    s.rms = std::sqrt (s.rms / points);
    for (int k = 1; k < (int) s.h.size(); ++k)
    {
        double re = 0.0, im = 0.0;
        for (int n = 0; n < points; ++n)
        {
            const double x = kTwoPi * k * (n + 0.5) / points;
            re += v[(size_t) n] * std::cos (x);
            im += v[(size_t) n] * std::sin (x);
        }
        s.h[(size_t) k] = 2.0 * std::sqrt (re * re + im * im) / points;
    }
    return s;
}

/** Band-limited render at the base rate: shape(n) per sample. */
template <typename ShapeAt>
std::vector<double> render (Method method, double sr, double hz, double pw, int samples, ShapeAt shapeAt, int skip = 4096)
{
    std::vector<double> y;
    y.reserve ((size_t) samples);
    if (method == Method::skew)
    {
        dsp::VcoOscillator o;
        o.prepare (sr);
        for (int n = 0; n < skip + samples; ++n)
        {
            const double v = o.process (hz, (float) shapeAt (n), (float) pw);
            if (n >= skip)
                y.push_back (v);
        }
        return y;
    }
    // Crossfades: end-shape oscillators, all in phase (same start, same rate).
    // The old pulse (high first, width pw) is the adopted pulse at width
    // 1 - pw, negated.
    const bool early = method == Method::linear || method == Method::equalPower;
    dsp::VcoOscillator tri, saw, pul;
    tri.prepare (sr);
    saw.prepare (sr);
    pul.prepare (sr);
    for (int n = 0; n < skip + samples; ++n)
    {
        const double shape = shapeAt (n);
        const double t = tri.process (hz, 0.0f, 0.5f);
        const double s = saw.process (hz, 0.5f, 0.5f);
        const double p = early ? -(double) pul.process (hz, 1.0f, (float) (1.0 - pw)) : (double) pul.process (hz, 1.0f, (float) pw);
        double v;
        if (shape < 0.5)
        {
            const auto w = fade (method, 2.0 * shape);
            v = w[0] * t + w[1] * s;
        }
        else
        {
            const auto w = fade (method, 2.0 * shape - 1.0);
            v = w[0] * s + w[1] * p;
        }
        if (n >= skip)
            y.push_back (v);
    }
    return y;
}

/** Aliasing (dB, non-harmonic vs harmonic power) at a fixed shape. */
inline double staticAliasDb (Method method, double sr, double nominalHz, double shape, double pw = 0.5)
{
    const int m = fundamentalBins (sr, nominalHz);
    const double hz = m * sr / kFftSize;
    return measure (render (method, sr, hz, pw, kFftSize, [shape] (int) { return shape; }), sr, m).ratioDb;
}

/** Aliasing with the shape swept at audio rate, phase-locked to the
    oscillator (so the result stays periodic): shape = centre + depth sin. */
inline double modulatedAliasDb (Method method, double sr, double nominalHz, double centre, double depth, double pw = 0.5)
{
    const int m = fundamentalBins (sr, nominalHz);
    const double hz = m * sr / kFftSize;
    const double w = kTwoPi * hz / sr;
    return measure (render (method, sr, hz, pw, kFftSize, [=] (int n) { return centre + depth * std::sin (w * n); }), sr, m).ratioDb;
}
} // namespace nocturne::analysis::morph
