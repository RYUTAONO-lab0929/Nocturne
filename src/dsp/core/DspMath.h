// Nocturne DSP core — small math helpers shared by all DSP blocks.
// This header must stay free of JUCE and allocation so the engine can be
// reused outside the plugin (tests, render CLI, future embedded targets).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace nocturne::dsp
{
inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 2.0 * kPi;

/** MIDI note (A4 = 69) to frequency in Hz, with optional reference tuning. */
inline double midiToHz (double note, double a4Hz = 440.0) noexcept
{
    return a4Hz * std::exp2 ((note - 69.0) / 12.0);
}

/** Replace NaN/Inf with 0 and flush very small values (denormal guard). */
inline float sanitize (float x) noexcept
{
    if (! std::isfinite (x))
        return 0.0f;
    return std::abs (x) < 1.0e-20f ? 0.0f : x;
}

template <typename T>
inline T clamp (T v, T lo, T hi) noexcept { return std::min (std::max (v, lo), hi); }

/** One-pole parameter smoother (exponential approach). Allocation free. */
class Smoother
{
public:
    void reset (double sampleRate, double timeSeconds, float initial) noexcept
    {
        coeff = timeSeconds <= 0.0 ? 1.0f
                                   : static_cast<float> (1.0 - std::exp (-1.0 / (timeSeconds * sampleRate)));
        current = target = initial;
    }
    void setTarget (float t) noexcept { target = t; }
    void snap (float v) noexcept { current = target = v; }
    float next() noexcept
    {
        current += coeff * (target - current);
        return current;
    }
    float value() const noexcept { return current; }
    float getTarget() const noexcept { return target; }

private:
    float coeff = 1.0f, current = 0.0f, target = 0.0f;
};

/** Deterministic xorshift PRNG (seedable for reproducible tests). */
class Random
{
public:
    explicit Random (uint32_t seed = 0x9E3779B9u) noexcept : state (seed ? seed : 1u) {}
    void seed (uint32_t s) noexcept { state = s ? s : 1u; }
    uint32_t nextU32() noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
    /** Uniform in [-1, 1). */
    float nextBipolar() noexcept { return static_cast<float> (nextU32()) * (2.0f / 4294967296.0f) - 1.0f; }

private:
    uint32_t state;
};
/** Standard normal deviate (Box-Muller). Control-rate / setup use only. */
inline double standardNormal (Random& rng) noexcept
{
    double u1 = 0.5 * (rng.nextBipolar() + 1.0);
    const double u2 = 0.5 * (rng.nextBipolar() + 1.0);
    u1 = std::max (u1, 1.0e-12);
    return std::sqrt (-2.0 * std::log (u1)) * std::cos (kTwoPi * u2);
}

} // namespace nocturne::dsp
