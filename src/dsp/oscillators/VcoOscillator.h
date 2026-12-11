// Nocturne VCO — band-limited virtual analog oscillator.
//
// Baseline implementation (issue NOC-DSP-OSC-001):
//  * Saw and pulse use PolyBLEP step correction.
//  * Triangle uses PolyBLAMP slope correction.
//  * Shape 0..1 sweeps triangle -> saw -> pulse. The current sweep is an
//    equal-gain crossfade between adjacent band-limited waveforms. This is a
//    documented BASELINE only; NOC-DSP-OSC-005 tracks replacing it with a
//    continuous waveshape model evaluated against harmonic/phase criteria.
//  * Free-running phase: the phase is never reset on note-on.
#pragma once

#include "../core/DspMath.h"

namespace nocturne::dsp
{
class VcoOscillator
{
public:
    void prepare (double sr) noexcept { sampleRate = sr; }
    void setPhase (double p) noexcept { phase = p - std::floor (p); }
    double getPhase() const noexcept { return phase; }

    /** Generates one sample.
        @param freqHz  instantaneous frequency (may change every sample)
        @param shape   0 = triangle, 0.5 = sawtooth, 1 = pulse
        @param pulseWidth  duty cycle of the pulse, clamped to [0.02, 0.98] */
    float process (double freqHz, float shape, float pulseWidth) noexcept
    {
        const double dt = clamp (freqHz / sampleRate, 0.0, 0.49);
        const double pw = clamp (static_cast<double> (pulseWidth), 0.02, 0.98);
        const float s = clamp (shape, 0.0f, 1.0f);

        float out;
        if (s <= 0.5f)
        {
            const float mix = s * 2.0f; // 0 = tri, 1 = saw
            out = (1.0f - mix) * triangle (dt) + mix * saw (dt);
        }
        else
        {
            const float mix = (s - 0.5f) * 2.0f; // 0 = saw, 1 = pulse
            out = (1.0f - mix) * saw (dt) + mix * pulse (dt, pw);
        }

        phase += dt;
        if (phase >= 1.0)
            phase -= 1.0;
        return out;
    }

    // PolyBLEP residual for a unit step at t = 0 (t, dt in cycles).
    static double polyBlep (double t, double dt) noexcept
    {
        if (t < dt)
        {
            t /= dt;
            return t + t - t * t - 1.0;
        }
        if (t > 1.0 - dt)
        {
            t = (t - 1.0) / dt;
            return t * t + t + t + 1.0;
        }
        return 0.0;
    }

    // PolyBLAMP residual (integrated PolyBLEP) for a unit slope change.
    static double polyBlamp (double t, double dt) noexcept
    {
        if (t < dt)
        {
            t = t / dt - 1.0;
            return -1.0 / 3.0 * t * t * t;
        }
        if (t > 1.0 - dt)
        {
            t = (t - 1.0) / dt + 1.0;
            return 1.0 / 3.0 * t * t * t;
        }
        return 0.0;
    }

private:
    float saw (double dt) const noexcept
    {
        double v = 2.0 * phase - 1.0;
        v -= polyBlep (phase, dt);
        return static_cast<float> (v);
    }

    float pulse (double dt, double pw) const noexcept
    {
        double v = phase < pw ? 1.0 : -1.0;
        v += polyBlep (phase, dt);
        double t2 = phase - pw;
        if (t2 < 0.0)
            t2 += 1.0;
        v -= polyBlep (t2, dt);
        // remove DC introduced by asymmetric duty cycle
        v -= (2.0 * pw - 1.0);
        return static_cast<float> (v);
    }

    float triangle (double dt) const noexcept
    {
        // Rising from -1 at phase 0 to +1 at 0.5, falling back to -1.
        double v = phase < 0.5 ? 4.0 * phase - 1.0 : 3.0 - 4.0 * phase;
        // Slope changes by -8 at phase 0.5 and +8 at phase 0 (per cycle units).
        double t2 = phase + 0.5;
        if (t2 >= 1.0)
            t2 -= 1.0;
        v += 4.0 * dt * polyBlamp (phase, dt);
        v -= 4.0 * dt * polyBlamp (t2, dt);
        return static_cast<float> (v);
    }

    double sampleRate = 48000.0;
    double phase = 0.0;
};
} // namespace nocturne::dsp
