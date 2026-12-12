// Nocturne LFO (NOC-MOD-LFO-001) — one global LFO shared by all voices.
//
// DOCUMENTED (OM p.34-35): shapes triangle, sawtooth, reverse sawtooth, square,
// random (sample & hold, one value per cycle); triangle and random are bipolar,
// saw / reverse saw / square are unipolar (positive only); the cycle restarts on
// a key press unless other notes are already held.
// INFERRED: single global LFO (fits the "unless other notes are held" rule),
// shape order = manual order, rate range 0.05-500 Hz (UNVERIFIED on hardware).
// Not yet: clock sync (needs NOC-CLOCK-001), random-at-max-rate white noise.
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
        const double ph = phase;
        float v = 0.0f;
        switch (shape)
        {
            case Shape::triangle: // starts at 0, rising
                v = static_cast<float> (ph < 0.25 ? 4.0 * ph : ph < 0.75 ? 2.0 - 4.0 * ph : 4.0 * ph - 4.0);
                break;
            case Shape::sawtooth: v = static_cast<float> (ph); break;
            case Shape::reverseSawtooth: v = static_cast<float> (1.0 - ph); break;
            case Shape::square: v = ph < 0.5 ? 1.0f : 0.0f; break;
            case Shape::random: v = held; break;
        }
        phase += clamp (static_cast<double> (rateHz), (double) kMinHz, (double) kMaxHz) / sampleRate;
        if (phase >= 1.0)
        {
            phase -= std::floor (phase);
            held = static_cast<float> (rng.nextBipolar()); // new S&H value each cycle
        }
        return v;
    }

    double getPhase() const noexcept { return phase; }

private:
    double sampleRate = 48000.0;
    double phase = 0.0;
    float held = 0.0f;
    Random rng;
};
} // namespace nocturne::dsp
