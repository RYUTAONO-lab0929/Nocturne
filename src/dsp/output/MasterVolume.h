// Nocturne — Master Volume at the outputs (NOC-DSP-VOL-001, #150).
//
// Master Volume is global and sits at the L/R outputs (OM p.15,
// docs/specs/SIGNAL_FLOW.md section 4): after the distortion and the effects,
// before the output stage. Here it only sets the level; it does not change
// how hard the distortion or the effects are driven. Smoothed over 20 ms, as
// it was inside SynthEngine, so automation does not zipper.
//
// Stateless apart from the smoother; allocation-free; no JUCE.
#pragma once

#include "dsp/core/DspMath.h"

namespace nocturne::dsp
{
class MasterVolume
{
public:
    static constexpr double kSmoothSeconds = 0.02;

    /** Starts at `initial` (no fade-in). */
    void prepare (double sampleRate, float initial) noexcept { gain.reset (sampleRate, kSmoothSeconds, initial); }
    void setTarget (float v) noexcept { gain.setTarget (v); }
    float value() const noexcept { return gain.value(); }

    /** Scales left and right by the smoothed gain, one smoother step per
        sample. right may alias left (a mono bus): then it is scaled once. */
    void process (float* left, float* right, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            const float g = gain.next();
            left[i] *= g;
            if (right != left)
                right[i] *= g;
        }
    }

private:
    Smoother gain;
};
} // namespace nocturne::dsp
