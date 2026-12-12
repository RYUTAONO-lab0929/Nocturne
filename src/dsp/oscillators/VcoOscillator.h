// Nocturne VCO — band-limited virtual analog oscillator.
//
// Baseline implementation (NOC-DSP-OSC-001, sync NOC-DSP-OSC-002):
//  * Saw and pulse use PolyBLEP step correction.
//  * Triangle uses PolyBLAMP slope correction.
//  * Shape 0..1 sweeps triangle -> saw -> pulse. The current sweep is an
//    equal-gain crossfade between adjacent band-limited waveforms. This is a
//    documented BASELINE only; NOC-DSP-OSC-005 tracks replacing it with a
//    continuous waveshape model evaluated against harmonic/phase criteria.
//  * Free-running phase: the phase is never reset on note-on.
//  * Hard sync: the oscillator can be reset at a sub-sample position. The
//    reset step is band-limited with a two-sided PolyBLEP, which needs one
//    sample of look-ahead, so EVERY oscillator output is delayed by exactly one
//    sample (constant, identical for all oscillators, so relative phase holds).
//    Known limitation: the slope discontinuity a reset causes in the triangle
//    component is not BLAMP-corrected (small; see OSCILLATOR_MODEL.md).
//  * Pulse falling edge (NOC-DSP-OSC-006): the edge sits where the phase meets
//    the pulse width. Between two samples, g = phase - width is taken as
//    linear; every time g passes a whole number the edge is crossed: forwards
//    (high -> low) when the phase overtakes the width, backwards (low -> high)
//    when a rising width overtakes the phase, at most twice per sample (width
//    jumps). Each crossing gets the same two-sided PolyBLEP as a sync reset,
//    placed at its exact fraction, on the samples either side. With a constant
//    width this is the plain PolyBLEP at speed dt. Width modulation (LFO,
//    audio-rate Poly Mod) previously used dt for an edge that moves at
//    dt - (change in width), which aliased badly (docs/validation/OSC_ALIASING.md).
//    A sync reset skips the edge check for that one sample.
#pragma once

#include "../core/DspMath.h"

namespace nocturne::dsp
{
class VcoOscillator
{
public:
    void prepare (double sr) noexcept
    {
        sampleRate = sr;
        delayed = 0.0;
        wrapFraction = -1.0;
        edgeValid = false;
    }
    void setPhase (double p) noexcept
    {
        phase = p - std::floor (p);
        edgeValid = false;
    }
    double getPhase() const noexcept { return phase; }

    /** After process(): if the phase wrapped while advancing to the next sample,
        the number of samples between the wrap and the next sample, in [0, 1).
        Otherwise -1. Used to drive hard sync of another oscillator. */
    double getWrapFraction() const noexcept { return wrapFraction; }

    /** After process(): if a sync reset was applied in this call, the reset's
        distance before the current sample (as passed in) and the phase the
        oscillator had at the reset instant; otherwise -1 and 0. */
    double getLastSyncFraction() const noexcept { return lastSyncFraction; }
    double getLastSyncPhaseBefore() const noexcept { return lastSyncBefore; }

    /** Generates one sample (output is delayed by one sample, see header).
        @param freqHz      instantaneous frequency (may change every sample)
        @param shape       0 = triangle, 0.5 = sawtooth, 1 = pulse
        @param pulseWidth  duty cycle of the pulse, clamped to [0.02, 0.98]
        @param syncReset   if >= 0, a master reset happened this many samples
                           before the current sample (from master getWrapFraction()) */
    float process (double freqHz, float shape, float pulseWidth, double syncReset = -1.0) noexcept
    {
        const double dt = clamp (freqHz / sampleRate, 0.0, 0.49);
        const double pw = clamp (static_cast<double> (pulseWidth), 0.02, 0.98);
        const Weights w = weightsFor (clamp (shape, 0.0f, 1.0f));

        double correctPrevious = 0.0, correctCurrent = 0.0;
        lastSyncFraction = -1.0;
        lastSyncBefore = 0.0;
        if (syncReset >= 0.0 && dt > 0.0)
        {
            const double d = clamp (syncReset, 0.0, 1.0);
            // Phase the oscillator had reached at the reset instant.
            double before = phase - d * dt;
            before -= std::floor (before);
            const double newPhase = d * dt;
            const double jump = naive (w, 0.0, pw) - naive (w, before, pw);
            // The regular per-waveform BLEP at phase 0 already corrects a
            // "natural" wrap step; only the difference needs extra correction.
            const double natural = w.saw * -2.0 + w.pulse * 2.0;
            correctPrevious = 0.5 * jump * d * d;
            correctCurrent = -0.5 * (jump - natural) * (1.0 - d) * (1.0 - d);
            phase = newPhase;
            lastSyncFraction = d;
            lastSyncBefore = before;
            edgeValid = false;
        }

        // Pulse falling edge: crossings of g = phase - pw between the previous
        // sample (edgeG, in this sample's phase frame) and this one.
        const double g = phase - pw;
        if (edgeValid && w.pulse != 0.0 && g != edgeG)
        {
            const double span = g - edgeG;
            const double h = (span > 0.0 ? -2.0 : 2.0) * w.pulse; // forwards: high -> low
            const double lo = std::min (g, edgeG), hi = std::max (g, edgeG);
            for (int k = (int) std::floor (lo) + 1; k <= hi; ++k)
            {
                const double frac = (k - edgeG) / span; // where between the samples, (0, 1]
                correctPrevious += 0.5 * h * (1.0 - frac) * (1.0 - frac);
                correctCurrent -= 0.5 * h * frac * frac;
            }
        }

        const double current = w.tri * triangle (dt) + w.saw * saw (dt) + w.pulse * pulse (dt, pw) + correctCurrent;
        const double out = delayed + correctPrevious;
        delayed = current;

        phase += dt;
        wrapFraction = -1.0;
        edgeG = g;
        edgeValid = true;
        if (phase >= 1.0)
        {
            phase -= 1.0;
            edgeG -= 1.0; // keep g continuous across the wrap
            wrapFraction = dt > 0.0 ? clamp (phase / dt, 0.0, 0.999999) : -1.0;
        }
        return static_cast<float> (out);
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

    /** Band-limited triangle at an arbitrary phase (rising -1..1 over [0,0.5)). */
    static double triangleAt (double ph, double dt) noexcept
    {
        double v = ph < 0.5 ? 4.0 * ph - 1.0 : 3.0 - 4.0 * ph;
        double t2 = ph + 0.5;
        if (t2 >= 1.0)
            t2 -= 1.0;
        v += 4.0 * dt * polyBlamp (ph, dt);
        v -= 4.0 * dt * polyBlamp (t2, dt);
        return v;
    }

private:
    struct Weights { double tri, saw, pulse; };

    static Weights weightsFor (float s) noexcept
    {
        if (s <= 0.5f)
        {
            const double m = s * 2.0; // 0 = tri, 1 = saw
            return { 1.0 - m, m, 0.0 };
        }
        const double m = (s - 0.5f) * 2.0; // 0 = saw, 1 = pulse
        return { 0.0, 1.0 - m, m };
    }

    static double naive (const Weights& w, double ph, double pw) noexcept
    {
        const double tri = ph < 0.5 ? 4.0 * ph - 1.0 : 3.0 - 4.0 * ph;
        const double sw = 2.0 * ph - 1.0;
        const double pl = (ph < pw ? 1.0 : -1.0) - (2.0 * pw - 1.0);
        return w.tri * tri + w.saw * sw + w.pulse * pl;
    }

    double saw (double dt) const noexcept { return 2.0 * phase - 1.0 - polyBlep (phase, dt); }

    double pulse (double dt, double pw) const noexcept
    {
        double v = phase < pw ? 1.0 : -1.0;
        v += polyBlep (phase, dt); // rising edge at the wrap; the falling edge is corrected in process()
        return v - (2.0 * pw - 1.0); // remove duty-cycle DC
    }

    double triangle (double dt) const noexcept { return triangleAt (phase, dt); }

    double sampleRate = 48000.0;
    double phase = 0.0;
    double delayed = 0.0;
    double edgeG = 0.0;     // phase - width of the previous sample, in this sample's phase frame
    bool edgeValid = false; // false after prepare(), setPhase() or a sync reset
    double wrapFraction = -1.0;
    double lastSyncFraction = -1.0;
    double lastSyncBefore = 0.0;
};

/** Sub-octave oscillator: triangle one octave below a parent oscillator
    (DOCUMENTED, OM p.21). Derived by dividing the parent's phase with a
    flip-flop (INFERRED, OSCILLATOR_MODEL.md), so it tracks every pitch
    modulation of the parent. A hard-sync reset of the parent clocks the
    divider like a wrap (INFERRED) and the resulting value step is corrected
    with the same two-sided PolyBLEP as the VCO. Output is delayed one sample
    to stay aligned with VcoOscillator. */
class SubOscillator
{
public:
    void reset() noexcept { flip = false; delayed = 0.0; }

    /** @param parentPhase  parent phase at the current sample (after any reset)
        @param parentDt     parent phase increment (cycles/sample)
        @param parentWrapFraction  parent getWrapFraction() after its process()
        @param syncFraction        parent getLastSyncFraction() (-1 if no reset)
        @param syncPhaseBefore     parent getLastSyncPhaseBefore() */
    float process (double parentPhase, double parentDt, double parentWrapFraction,
                   double syncFraction = -1.0, double syncPhaseBefore = 0.0) noexcept
    {
        double correctPrevious = 0.0, correctCurrent = 0.0;
        if (syncFraction >= 0.0)
        {
            const double d = syncFraction;
            const double subBefore = 0.5 * ((flip ? 1.0 : 0.0) + syncPhaseBefore);
            flip = ! flip;
            const double subAfter = 0.5 * (flip ? 1.0 : 0.0);
            const double jump = naiveTriangle (subAfter) - naiveTriangle (subBefore);
            correctPrevious = 0.5 * jump * d * d;
            correctCurrent = -0.5 * jump * (1.0 - d) * (1.0 - d);
        }
        const double subPhase = 0.5 * ((flip ? 1.0 : 0.0) + parentPhase);
        const double out = delayed + correctPrevious;
        delayed = VcoOscillator::triangleAt (subPhase, 0.5 * parentDt) + correctCurrent;
        if (parentWrapFraction >= 0.0)
            flip = ! flip;
        return static_cast<float> (out);
    }

private:
    static double naiveTriangle (double p) noexcept { return p < 0.5 ? 4.0 * p - 1.0 : 3.0 - 4.0 * p; }

    bool flip = false;
    double delayed = 0.0;
};
} // namespace nocturne::dsp
