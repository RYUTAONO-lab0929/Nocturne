// Nocturne — output stage (NOC-DSP-VCA-001 part 2, refs #20).
//
// The last block of the plug-in, after the effects. Below the knee (-1 dBFS)
// it is the identity, bit for bit, so every patch that stays under it sounds
// exactly as before. Above the knee it rounds peaks off toward full scale,
// like an analog output amplifier running into its rails, instead of letting
// float output run past 0 dBFS (+14 dBFS was simulated, docs/architecture/HEADROOM.md).
//
// Alternatives (full argument in HEADROOM.md Part 2): no stage at all, a
// blanket tanh, a gain-riding limiter, an oversampled clipper, per-voice VCA
// saturation, a user switch. The knee shape and level are INFERRED (no
// hardware measurement, U-OUT-2). The soft region is narrow: the output is
// >= 0.999 from +1.6 dBFS in and at the float ceiling from +4.6 dBFS in.
//
// Stateless and allocation-free; no JUCE.
#pragma once

#include <algorithm>
#include <cmath>

namespace nocturne::dsp
{
struct OutputStage
{
    static constexpr float kKnee = 0.8912509f;   // -1 dBFS: identity up to here
    static constexpr float kCeiling = 1.0f;      // the curve approaches full scale, never reaches it

    /** y = x for |x| <= kKnee; above, kKnee + w * tanh ((|x| - kKnee) / w) with
        w = kCeiling - kKnee: slope 1 at the knee (no corner), monotonic, odd,
        |y| < kCeiling. Non-finite input gives 0. */
    static float process (float x) noexcept
    {
        if (std::isnan (x))
            return 0.0f;
        const float a = std::abs (x);
        if (a <= kKnee)
            return x;
        constexpr float w = kCeiling - kKnee;
        const float y = kKnee + w * std::tanh ((a - kKnee) / w); // tanh(inf) = 1: inf maps to the ceiling
        return std::copysign (std::min (y, std::nextafter (kCeiling, 0.0f)), x);
    }

    static void process (float* x, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
            x[i] = process (x[i]);
    }
};
} // namespace nocturne::dsp
