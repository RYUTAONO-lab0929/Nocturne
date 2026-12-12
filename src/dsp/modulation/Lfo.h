// Nocturne LFO (NOC-MOD-LFO-001) — one global LFO shared by all voices.
//
// DOCUMENTED (OM p.34-35): shapes triangle, sawtooth, reverse sawtooth, square,
// random (sample & hold, one value per cycle); triangle and random are bipolar,
// saw / reverse saw / square are unipolar (positive only); the cycle restarts on
// a key press unless other notes are already held.
// INFERRED: single global LFO (fits the "unless other notes are held" rule),
// shape order = manual order, rate range 0.05-500 Hz (UNVERIFIED on hardware).
// Clock sync (OM p.35): processSynced() takes the phase from the musical clock.
// Hidden noise (OM p.34-35): Random with Freq fully clockwise -> processNoise().
#pragma once

#include "../core/DspMath.h"

namespace nocturne::dsp
{
class Lfo
{
public:
    enum class Shape { triangle = 0, sawtooth, reverseSawtooth, square, random };

    static constexpr float kMinHz = 0.05f, kMaxHz = 500.0f;

    void prepare (double sr, uint32_t seed) noexcept
    {
        sampleRate = sr;
        rng.seed (seed);
        reset();
    }

    /** Restart the cycle (key reset). Random picks a fresh value (INFERRED: the
        manual only says it holds one value per cycle). */
    void reset() noexcept
    {
        phase = 0.0;
        held = static_cast<float> (rng.nextBipolar());
    }

    static bool isBipolar (Shape s) noexcept { return s == Shape::triangle || s == Shape::random; }

    /** Value of the current sample, then advance. Bipolar shapes return -1..1, unipolar 0..1. */
    float process (Shape shape, float rateHz) noexcept
    {
        const float v = valueAt (shape, phase);
        phase += clamp (static_cast<double> (rateHz), (double) kMinHz, (double) kMaxHz) / sampleRate;
        if (phase >= 1.0)
        {
            phase -= std::floor (phase);
            held = static_cast<float> (rng.nextBipolar()); // new S&H value each cycle
        }
        return v;
    }

    /** Synced: value at a phase (0..1) of clock cycle number `cycle`. A new random
        value is drawn only when the cycle number changes (a new cycle, or a seek/loop
        into another one); small backward corrections inside a cycle, as hosts
        produce during tempo ramps, keep the held value. */
    float processSynced (Shape shape, double clockPhase, double cycle) noexcept
    {
        if (cycle != syncedCycle)
        {
            held = static_cast<float> (rng.nextBipolar());
            syncedCycle = cycle;
        }
        phase = clockPhase;
        return valueAt (shape, phase);
    }

    /** Hidden noise: a fresh uniform -1..1 value every sample (white noise). The
        phase does not move; leaving noise mode continues the cycle where it was. */
    float processNoise() noexcept { return held = static_cast<float> (rng.nextBipolar()); }

    double getPhase() const noexcept { return phase; }

private:
    float valueAt (Shape shape, double ph) const noexcept
    {
        switch (shape)
        {
            case Shape::triangle: // starts at 0, rising
                return static_cast<float> (ph < 0.25 ? 4.0 * ph : ph < 0.75 ? 2.0 - 4.0 * ph : 4.0 * ph - 4.0);
            case Shape::sawtooth: return static_cast<float> (ph);
            case Shape::reverseSawtooth: return static_cast<float> (1.0 - ph);
            case Shape::square: return ph < 0.5 ? 1.0f : 0.0f;
            case Shape::random: return held;
        }
        return 0.0f;
    }

    double sampleRate = 48000.0;
    double phase = 0.0;
    double syncedCycle = -1.0e300; // no cycle yet
    float held = 0.0f;
    Random rng;
};
} // namespace nocturne::dsp
