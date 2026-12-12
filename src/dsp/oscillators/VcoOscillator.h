// Nocturne VCO — band-limited virtual analog oscillator.
//
// Baseline implementation (NOC-DSP-OSC-001, sync NOC-DSP-OSC-002), waveshape
// (NOC-DSP-OSC-005; the study and the choice: docs/architecture/OSC_MORPH.md):
//  * Shape 0 .. 0.5: one skewed triangle whose peak moves from mid-cycle
//    (0 = triangle) to the end of the cycle (0.5 = rising saw).
//    The same level (RMS) all the way and no harmonic cancels, unlike a
//    crossfade of triangle and saw (which dips about 3 dB).
//  * Shape 0.5 .. 1: crossfade from that saw to the pulse. The pulse is low,
//    then high for the last Pulse Width of the cycle, so it falls together with
//    the saw at the wrap (in phase; as from a comparator on the saw, INFERRED).
//    The old crossfade had them in opposite phase: the fundamental nearly
//    cancelled near shape 0.65 (about -9 dB in level).
//  * Band-limiting: the pulse uses PolyBLEP steps. The skewed triangle (and so
//    the saw) is drawn as straight lines between its corners, the wrap and the
//    peak: each corner is placed where it really falls between two samples and
//    gets a two-sided PolyBLAMP for its slope change, with the slopes of the
//    phase step that really happened. A falling side shorter than two samples
//    uses one average slope at both its corners, so their corrections stay
//    equal and opposite and merge into the saw's PolyBLEP step. While the phase
//    is on the falling side, the peak position stays where it was at the peak
//    (shape changes reach the falling side at the next cycle): moving it live
//    would squeeze the falling side into a near-step at no corner when the
//    shape is swept at audio rate. With a constant shape and pitch the
//    triangle is the plain PolyBLAMP triangle, bit for bit (after the first
//    sample), and the saw the plain PolyBLEP saw to within 1e-6.
//  * Free-running phase: the phase is never reset on note-on.
//  * Hard sync: the oscillator can be reset at a sub-sample position. The
//    reset step is band-limited with a two-sided PolyBLEP, which needs one
//    sample of look-ahead, so EVERY oscillator output is delayed by exactly one
//    sample (constant, identical for all oscillators, so relative phase holds).
//    The slope change a reset causes in the skewed triangle gets its own
//    two-sided PolyBLAMP (from the slope it had to the rising one).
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
        skewValid = false;
    }
    void setPhase (double p) noexcept
    {
        phase = p - std::floor (p);
        edgeValid = false;
        skewValid = false;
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
        @param pulseWidth  duty cycle of the pulse (share of the cycle it is high,
                           at the end of the cycle), clamped to [0.02, 0.98]
        @param syncReset   if >= 0, a master reset happened this many samples
                           before the current sample (from master getWrapFraction()) */
    float process (double freqHz, float shape, float pulseWidth, double syncReset = -1.0) noexcept
    {
        const double dt = clamp (freqHz / sampleRate, 0.0, 0.49);
        // The pulse is high for the last pulseWidth of the cycle (in phase with
        // the saw). Internally: the high-first pulse with the edge at 1 - width,
        // negated through its weight (weightsFor).
        const double pw = 1.0 - clamp (static_cast<double> (pulseWidth), 0.02, 0.98);
        const Weights w = weightsFor (clamp (shape, 0.0f, 1.0f));

        double correctPrevious = 0.0, correctCurrent = 0.0;
        lastSyncFraction = -1.0;
        lastSyncBefore = 0.0;
        if (syncReset >= 0.0 && dt > 0.0)
        {
            // Up to 0.999999, as getWrapFraction() reports: some of the step is
            // always left before the reset.
            const double d = clamp (syncReset, 0.0, 0.999999);
            // Phase the oscillator had reached at the reset instant, in this
            // sample's frame. It follows the step the phase really took (the
            // previous sample's pitch, as the wrap time does), not this
            // sample's dt: with a pitch jump the two differ, and near Shape 1
            // the peak and the wrap are two huge opposite corners that must
            // stay at the same time to cancel.
            const double resetFrame = skewValid ? skewPhase + (1.0 - d) * (phase - skewPhase) : phase - d * dt;
            const double before = resetFrame - std::floor (resetFrame);
            const double newPhase = d * dt;
            // Edges and corners the wave passed between the previous sample and
            // the reset (the first 1 - d of the step) are corrected at their
            // own place; only those after it are cut off.
            if (edgeValid && (w.pulse != 0.0 || prevPulseWeight != 0.0))
                pulseEdges (resetFrame - pw, 1.0 - d, w.pulse, correctPrevious, correctCurrent);
            if (skewValid)
            {
                const bool wrapped = skewWrapAt >= 0.0 && skewWrapAt <= 1.0 - d;
                const double latched = fallActive && ! wrapped ? fallA : w.a;
                skewCorners (dt, w, resetFrame - latched, resetFrame, 1.0 - d, correctPrevious, correctCurrent);
            }
            Weights wb = w; // the wave just before the reset: its falling side may be latched
            if (fallActive)
                wb.a = fallA;
            const double jump = naive (w, 0.0, pw) - naive (wb, before, pw);
            // The pulse's regular BLEP at phase 0 already corrects a "natural"
            // wrap step; only the difference needs extra correction. (The
            // skewed triangle's corners are skipped on this sample.)
            const double natural = w.pulse * 2.0;
            correctPrevious += 0.5 * jump * d * d;
            correctCurrent += -0.5 * (jump - natural) * (1.0 - d) * (1.0 - d);
            // Skewed triangle: the slope jumps from the side the wave is on at
            // the reset (corners before it were just tracked) to the rising side.
            if (skewValid)
            {
                const double step = std::max (phase - skewPhase, 0.0); // 0 after a 0 Hz sample
                const double was = fallActive ? fallSlope (step) : 2.0 * (step - (w.a - skewA)) / w.a;
                skewCorner (was, 2.0 * dt / w.a, 1.0 - d, w.skew, correctPrevious, correctCurrent);
            }
            phase = newPhase;
            lastSyncFraction = d;
            lastSyncBefore = before;
            edgeValid = false;
        }

        // Pulse mid-cycle edge (internal frame: the falling edge of the
        // high-first pulse): crossings of g = phase - pw between the previous
        // sample (edgeG, in this sample's phase frame) and this one.
        const double g = phase - pw;
        if (edgeValid && (w.pulse != 0.0 || prevPulseWeight != 0.0))
            pulseEdges (g, 1.0, w.pulse, correctPrevious, correctCurrent);

        // Skewed triangle corners (the wrap and the peak) between the previous
        // sample and this one, in time order. On the falling side the peak
        // position stays where it was at the peak until the wrap: shape changes
        // reach the rising side at once and the falling side from the next
        // cycle. So the wave is always straight lines between corners that are
        // known exactly, even when the shape is swept at audio rate (moving the
        // peak live would squeeze the falling side, with the phase inside it,
        // into a near-step at no corner).
        if (! skewValid || lastSyncFraction >= 0.0)
        {
            fallActive = lastSyncFraction < 0.0 && phase >= w.a;
            fallA = w.a;
            skewStep = dt;
            if (! skewValid)
                fallLength = 1.0 - w.a;
        }
        const double latched = fallActive && skewWrapAt < 0.0 ? fallA : w.a;
        const double gs = phase - latched;
        if (skewValid && lastSyncFraction < 0.0)
            skewCorners (dt, w, gs, phase, 1.0, correctPrevious, correctCurrent);
        skewPeak = fallActive ? fallA : w.a;

        double current = correctCurrent;
        if (w.skew != 0.0)
        {
            current += w.skew * naiveSkew (phase, skewPeak);
        }
        if (w.pulse != 0.0)
            current += w.pulse * pulse (dt, pw);
        const double out = delayed + correctPrevious;
        delayed = current;

        skewG = gs;
        skewA = w.a;
        prevSkewWeight = w.skew;
        prevPulseWeight = w.pulse;
        skewPhase = phase;
        skewValid = true;
        skewWrapAt = -1.0;
        phase += dt;
        wrapFraction = -1.0;
        edgeG = g;
        edgeValid = true;
        if (phase >= 1.0)
        {
            phase -= 1.0;
            edgeG -= 1.0; // keep g continuous across the wrap
            skewG -= 1.0;
            skewPhase -= 1.0;
            wrapFraction = dt > 0.0 ? clamp (phase / dt, 0.0, 0.999999) : -1.0;
            skewWrapAt = dt > 0.0 ? clamp (1.0 - phase / dt, 0.0, 1.0) : 1.0; // unclamped by the sync API's [0, 1)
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

    /** Shortest falling side of the skewed triangle, in cycles. Keeps the
        corner corrections finite; at shape 0.5 the wave is the saw to within about 1e-7. */
    static constexpr double kMinFall = 1.0e-9;

private:
    // skew: weight of the skewed triangle with its peak at a. pulse is
    // negative: the high-first pulse (at width 1 - Pulse Width) turned over,
    // so it runs low, then high, in phase with the rising saw.
    struct Weights { double skew, pulse, a; };

    static Weights weightsFor (float s) noexcept
    {
        if (s < 0.5f)
            return { 1.0, 0.0, std::min (0.5 + static_cast<double> (s), 1.0 - kMinFall) };
        // The saw is the skewed triangle at its end position: one representation
        // (and one set of corrections) across the whole sweep, so sweeping the
        // shape across 0.5 needs no hand-over between two.
        const double m = (s - 0.5f) * 2.0; // 0 = saw, 1 = pulse
        return { 1.0 - m, -m, 1.0 - kMinFall };
    }

    static double naiveSkew (double ph, double a) noexcept
    {
        return ph < a ? -1.0 + 2.0 * ph / a : 1.0 - 2.0 * (ph - a) / (1.0 - a);
    }

    /** Pulse mid-cycle edge (internal frame: the falling edge of the high-first
        pulse): crossings of g = phase - width between the previous sample
        (edgeG, in this sample's phase frame) and gEnd, reached `length` of the
        way to this sample. Each gets a two-sided PolyBLEP at its fraction. */
    void pulseEdges (double gEnd, double length, double weight, double& prev, double& cur) const noexcept
    {
        if (gEnd == edgeG)
            return;
        const double span = gEnd - edgeG;
        const double h = span > 0.0 ? -2.0 : 2.0; // forwards: high -> low
        const double lo = std::min (gEnd, edgeG), hi = std::max (gEnd, edgeG);
        for (int k = (int) std::floor (lo) + 1; k <= hi; ++k)
        {
            const double frac = length * (k - edgeG) / span; // where between the samples, (0, 1]
            prev += 0.5 * h * prevPulseWeight * (1.0 - frac) * (1.0 - frac); // weighted like the sample it lands on
            cur -= 0.5 * h * weight * frac * frac;
        }
    }

    /** One corner of the skewed triangle `frac` of the way from the previous
        sample to this one: the slope (per sample) changes from `was` to
        `after`. Two-sided PolyBLAMP of half the change, weighted. */
    void skewCorner (double was, double after, double frac, double weight, double& prev, double& cur) const noexcept
    {
        // Each side is weighted like the sample it lands on (the shape weights
        // can change between the two).
        const double half = 0.5 * (after - was);
        const double b = 1.0 - frac;
        prev += half * prevSkewWeight * b * b * b / 3.0;
        cur += half * weight * frac * frac * frac / 3.0;
    }

    /** Slope per sample of the falling side at phase step dt. When the pitch
        changes during a fall, skewCorners bends it at the sample (so a short
        fall's peak and wrap corrections still add up to the saw's step). */
    double fallSlope (double dt) const noexcept
    {
        return -2.0 * dt / fallLength;
    }

    /** The skewed triangle's corners (the wrap at phase 0 and the peak at
        phase a) between the previous sample and this one, in time order. Each
        is placed where it really falls (the peak moves when the shape is
        modulated, at speed dt - da) and corrected for the slope change there
        (the slopes include the movement). */
    void skewCorners (double dt, const Weights& w, double g, double end, double length, double& prev, double& cur) noexcept
    {
        // The path runs from the previous sample (skewG, skewPhase) to g / end,
        // over the first `length` of the step (1, or up to a sync reset).
        struct Event { double frac; int kind; }; // kind: 0 wrap, 1 peak forwards, 2 peak backwards
        Event ev[2];
        int n = 0;
        if (skewWrapAt >= 0.0 && skewWrapAt <= length)
            ev[n++] = { skewWrapAt, 0 };
        const double span = g - skewG;
        if (span != 0.0)
        {
            const double lo = std::min (g, skewG), hi = std::max (g, skewG);
            for (int k = (int) std::floor (lo) + 1; k <= hi && n < 2; ++k)
                ev[n++] = { length * (k - skewG) / span, span > 0.0 ? 1 : 2 };
        }
        // At most two events: g moves by less than 1 per step (|step - change
        // of the peak| < 0.49 + 0.5), so it crosses at most one whole number.
        if (n > 1 && ev[1].frac < ev[0].frac) std::swap (ev[0], ev[1]);
        // Slopes between these two samples follow the phase step that really
        // happened (the previous sample's pitch), not this sample's dt.
        // (0 after a 0 Hz sample. length > 0: a reset leaves some of the step.)
        const double step = std::max (end - skewPhase, 0.0) / length;
        const double da = w.a - skewA;
        const double rise = 2.0 * (step - da) / w.a; // rising side at the peak
        // On the falling side the slope per sample is -2 step / its length, so
        // a pitch change bends it at the previous sample. A short fall makes
        // that bend large: correct it there, so the corners stay consistent
        // with the wave actually drawn.
        if (fallActive && step != skewStep)
            skewCorner (fallSlope (skewStep), fallSlope (step), 0.0, w.skew, prev, cur);
        skewStep = step;
        for (int i = 0; i < n; ++i)
        {
            if (ev[i].kind == 0)
            {
                skewCorner (fallSlope (step), 2.0 * step / w.a, ev[i].frac, w.skew, prev, cur);
                fallActive = false;
            }
            else if (ev[i].kind == 1)
            {
                // Falling side from here to the next wrap (this frame: at 0 if
                // the phase wrapped in this step after the peak, else at 1).
                const double at = skewPhase + ev[i].frac / length * (end - skewPhase);
                const double left = std::max ((at < 0.0 ? 0.0 : 1.0) - at, kMinFall);
                const double fall = -2.0 * step / left;
                skewCorner (rise, fall, ev[i].frac, w.skew, prev, cur);
                fallLength = left;
                fallActive = true;
                fallA = 1.0 - left;
            }
            else
            {
                skewCorner (fallSlope (step), rise, ev[i].frac, w.skew, prev, cur);
                fallActive = false;
            }
        }
    }

    static double naive (const Weights& w, double ph, double pw) noexcept
    {
        const double pl = (ph < pw ? 1.0 : -1.0) - (2.0 * pw - 1.0);
        return w.skew * naiveSkew (ph, w.a) + w.pulse * pl;
    }


    double pulse (double dt, double pw) const noexcept
    {
        double v = phase < pw ? 1.0 : -1.0;
        v += polyBlep (phase, dt); // rising edge at the wrap; the falling edge is corrected in process()
        return v - (2.0 * pw - 1.0); // remove duty-cycle DC
    }

    double sampleRate = 48000.0;
    double phase = 0.0;
    double delayed = 0.0;
    double edgeG = 0.0;     // phase - width of the previous sample, in this sample's phase frame
    double skewG = 0.0;     // phase - peak position of the previous sample, in this sample's phase frame
    double skewPhase = 0.0; // phase of the previous sample, in this sample's phase frame
    double skewA = 0.5;     // peak position of the previous sample
    double skewStep = 0.0;    // phase step between the last two samples (see skewCorners)
    double fallLength = 0.5;  // length (in phase) of the falling side, set at the peak
    double fallA = 0.5;       // peak position latched for the falling side
    double skewPeak = 0.5;    // peak position the current sample is drawn with
    bool fallActive = false;  // between a peak and the next wrap
    double prevSkewWeight = 0.0, prevPulseWeight = 0.0; // weights the previous sample was drawn with
    double skewWrapAt = -1.0; // where the last wrap fell between the previous sample and this one, or -1
    bool skewValid = false;   // false after prepare() or setPhase()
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
