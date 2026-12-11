// Nocturne Slop — slow per-oscillator pitch drift (NOC-VINT-001).
//
// DOCUMENTED (OM p.17, p.20): Slop adds randomized detuning, from barely
// perceptible to wildly out of tune; oscillators are otherwise stable.
// Model (INFERRED, VINTAGE_MODEL.md candidate M1): an Ornstein-Uhlenbeck
// process in cents, i.e. mean-reverting band-limited random drift — never
// per-sample white noise. It is advanced at a control rate (every
// kControlInterval samples) with exact OU discretisation and linearly
// interpolated in between, so the per-sample motion is smooth.
//   stationary RMS  = kMaxRmsCents * slop^2   (squared curve: subtle low end)
//   correlation time = kCorrelationSeconds
// Both constants are INFERRED placeholders pending hardware measurement (M10).
#pragma once

#include "../core/DspMath.h"

namespace nocturne::dsp
{
class SlopDrift
{
public:
    static constexpr float kMaxRmsCents = 25.0f;
    static constexpr double kCorrelationSeconds = 1.0;
    static constexpr int kControlInterval = 32;

    void prepare (double sr, uint32_t seed) noexcept
    {
        rng.seed (seed);
        const double controlDt = kControlInterval / sr;
        decay = std::exp (-controlDt / kCorrelationSeconds);
        innovation = std::sqrt (1.0 - decay * decay);
        // Start from the stationary distribution so drift is present immediately.
        state = gaussian();
        previous = target = state;
        counter = 0;
    }

    /** Returns the current detune in cents for the given slop amount (0..1). */
    float next (float slop) noexcept
    {
        if (counter == 0)
        {
            previous = target;
            state = decay * state + innovation * gaussian();
            target = state;
        }
        const double frac = (double) counter / kControlInterval;
        counter = (counter + 1) % kControlInterval;
        const double unit = previous + (target - previous) * frac; // unit-variance OU
        const float s = clamp (slop, 0.0f, 1.0f);
        return static_cast<float> (unit) * kMaxRmsCents * s * s;
    }

private:
    double gaussian() noexcept
    {
        // Box-Muller (control rate only, so the cost is negligible).
        double u1 = 0.5 * (rng.nextBipolar() + 1.0);
        const double u2 = 0.5 * (rng.nextBipolar() + 1.0);
        u1 = std::max (u1, 1.0e-12);
        return std::sqrt (-2.0 * std::log (u1)) * std::cos (kTwoPi * u2);
    }

    Random rng;
    double decay = 0.0, innovation = 1.0;
    double state = 0.0, previous = 0.0, target = 0.0;
    int counter = 0;
};
} // namespace nocturne::dsp
