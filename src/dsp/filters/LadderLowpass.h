// Nocturne 4-pole (24 dB/oct) resonant low-pass — baseline (NOC-DSP-LPF-001).
//
// Topology: four cascaded one-pole TPT (zero-delay-feedback) integrators with a
// global resonance feedback loop, solved per sample. The feedback path is
// solved linearly (exact ZDF), then a soft saturation is applied on the input
// sum so that high resonance self-oscillates at a bounded amplitude.
//
// IMPORTANT: this is a generic cascaded-pole baseline. It is NOT claimed to
// match the Prophet-6 filter circuit. NOC-DSP-LPF-002 tracks the comparison of
// nonlinear candidate models (TPT w/ per-stage nonlinearity, state-space,
// circuit ODE) and NOC-CAL-* tracks hardware calibration.
#pragma once

#include "../core/DspMath.h"

namespace nocturne::dsp
{
class LadderLowpass
{
public:
    void prepare (double sr) noexcept
    {
        sampleRate = sr;
        reset();
    }
    void reset() noexcept { s[0] = s[1] = s[2] = s[3] = 0.0; }

    /** @param cutoffHz  clamped to [10 Hz, 0.45 * fs]
        @param resonance 0..1; ~0.95+ self-oscillates */
    float process (float in, double cutoffHz, float resonance) noexcept
    {
        const double fc = clamp (cutoffHz, 10.0, 0.45 * sampleRate);
        const double g = std::tan (kPi * fc / sampleRate);
        const double G = g / (1.0 + g);
        const double k = 4.2 * clamp (static_cast<double> (resonance), 0.0, 1.0);

        // Linear ZDF solve of y4 as a function of the input u:
        // y4 = G^4 u + S, where S collects the state contributions.
        const double b = 1.0 / (1.0 + g);
        const double S = G * G * G * s[0] * b + G * G * s[1] * b + G * s[2] * b + s[3] * b;
        const double G4 = G * G * G * G;
        double u = (in - k * S) / (1.0 + k * G4);

        // Soft limit on the summing node keeps self-oscillation bounded.
        u = softClip (u);

        double x = u;
        for (int i = 0; i < 4; ++i)
        {
            const double v = (x - s[i]) * G;
            const double y = v + s[i];
            s[i] = y + v;
            x = y;
        }
        for (double& st : s)
            if (! std::isfinite (st) || std::abs (st) < 1.0e-30)
                st = 0.0;
        // Pass-band gain compensation for resonance (partial, musical).
        return static_cast<float> (x * (1.0 + 0.5 * k / 4.2));
    }

private:
    static double softClip (double x) noexcept
    {
        // Rational soft clipper: ~linear below |x|<0.5, asymptote at +-1.5
        const double a = std::abs (x);
        if (a < 0.5)
            return x;
        const double sgn = x < 0 ? -1.0 : 1.0;
        const double over = a - 0.5;
        return sgn * (0.5 + over / (1.0 + over));
    }

    double sampleRate = 48000.0;
    double s[4] {};
};

// 2-pole (12 dB/oct) resonant high-pass, TPT state-variable form (NOC-DSP-HPF-001).
class SvfHighpass
{
public:
    void prepare (double sr) noexcept
    {
        sampleRate = sr;
        reset();
    }
    void reset() noexcept { ic1 = ic2 = 0.0; }

    float process (float in, double cutoffHz, float resonance) noexcept
    {
        return static_cast<float> (step (in, coeffs (cutoffHz, resonance, 0.45 * sampleRate)));
    }

    struct Coeffs { double k, a1, a2, a3; };

    /** Coefficients at the prepared rate, the cutoff clamped to [5 Hz, maxHz].
        Computed once per base sample when the filter runs at an oversampled
        rate (HPF before the LPF, NOC-DSP-HPF-002). */
    Coeffs coeffs (double cutoffHz, float resonance, double maxHz) const noexcept
    {
        const double fc = clamp (cutoffHz, 5.0, maxHz);
        const double g = std::tan (kPi * fc / sampleRate);
        // resonance 0..1 -> damping 2.0 (Q=0.5) .. 0.1 (Q=10)
        const double k = 2.0 - 1.9 * clamp (static_cast<double> (resonance), 0.0, 1.0);
        const double a1 = 1.0 / (1.0 + g * (g + k));
        const double a2 = g * a1;
        return { k, a1, a2, g * a2 };
    }

    double step (double in, const Coeffs& c) noexcept
    {
        const double v3 = in - ic2;
        const double v1 = c.a1 * ic1 + c.a2 * v3;
        const double v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
        ic1 = 2.0 * v1 - ic1;
        ic2 = 2.0 * v2 - ic2;
        if (! std::isfinite (ic1) || ! std::isfinite (ic2))
            reset();
        return in - c.k * v1 - v2;
    }

private:
    double sampleRate = 48000.0;
    double ic1 = 0.0, ic2 = 0.0;
};
} // namespace nocturne::dsp
