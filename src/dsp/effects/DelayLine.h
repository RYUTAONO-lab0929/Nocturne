// Shared delay-line building blocks for the delay effects (NOC-FX-DDL, NOC-FX-BBD).
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace nocturne::dsp::fx
{
/** Values below -300 dB become exactly 0: repeats really end, and no denormals
    linger in feedback loops (src/dsp must not rely on the host's FTZ). */
inline float flushTiny (float x) noexcept { return std::abs (x) < 1.0e-15f ? 0.0f : x; }
inline double flushTiny (double x) noexcept { return std::abs (x) < 1.0e-15 ? 0.0 : x; }

/** Mono circular delay line with a linear-interpolated fractional read.
    Memory is allocated in prepare() only. */
class DelayLine
{
public:
    /** Room for at least `maxDelaySamples` (+ interpolation margin). */
    void prepare (double maxDelaySamples)
    {
        const auto need = static_cast<size_t> (std::ceil (std::max (1.0, maxDelaySamples))) + 4;
        size_t n = 1;
        while (n < need)
            n <<= 1;
        buffer.assign (n, 0.0f);
        mask = n - 1;
        reset();
    }
    void reset() noexcept
    {
        std::fill (buffer.begin(), buffer.end(), 0.0f);
        write = 0;
    }
    bool empty() const noexcept { return buffer.empty(); }

    /** Linear interpolation `delay` samples behind the next write position. */
    float read (double delay) const noexcept
    {
        const double pos = static_cast<double> (write) - delay;
        const double fl = std::floor (pos);
        const auto i0 = static_cast<size_t> (static_cast<long long> (fl)) & mask;
        const auto i1 = (i0 + 1) & mask;
        const float frac = static_cast<float> (pos - fl);
        return buffer[i0] + (buffer[i1] - buffer[i0]) * frac;
    }
    /** Store one sample (flushed when tiny) and advance. */
    void push (float x) noexcept
    {
        buffer[write] = flushTiny (x);
        write = (write + 1) & mask;
    }

private:
    std::vector<float> buffer;
    size_t mask = 0, write = 0;
};

/** Delay time in samples that glides toward its target (one-pole, ~`seconds`). */
class DelayGlide
{
public:
    void prepare (double sampleRate, double seconds) noexcept
    {
        coeff = 1.0 - std::exp (-1.0 / (seconds * sampleRate));
        primed = false;
    }
    /** After a reset, the next target is taken at once (no glide from 0). */
    void reset() noexcept { primed = false; }
    void setTarget (double samples) noexcept
    {
        target = samples;
        if (! primed)
            current = samples;
        primed = true;
    }
    double next() noexcept { return current += coeff * (target - current); }
    double value() const noexcept { return current; }

private:
    double coeff = 1.0, current = 0.0, target = 0.0;
    bool primed = false;
};
} // namespace nocturne::dsp::fx
