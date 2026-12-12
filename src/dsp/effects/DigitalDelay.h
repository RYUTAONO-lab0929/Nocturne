// Nocturne digital delay (NOC-FX-DDL). Original clean-room model.
//
// DOCUMENTED (OM p.29, p.31-32): Param 1 = delay time, Param 2 = feedback;
// Clock Sync picks a note length (EffectsChain.h table) and longer synced times
// are halved until they fit in 1 s; maximum delay 1 s.
// INFERRED (no hardware measurement): full bandwidth (no filter in the loop,
// unlike the BBD); free time 5 ms .. 1 s on an exponential knob curve; feedback
// 0 .. 0.95 linear, kept below 1 so the repeats always die away (and are
// flushed to 0 below -300 dB); stereo in, independent left/right lines with the
// same time; time changes glide over ~50 ms (pitch bends like a tape delay, no
// clicks; a large jump reads the line fast, even backwards, and may alias —
// accepted, like sweeping a delay knob). The hardware's ranges are UNVERIFIED
// (EFFECTS_MODEL.md §4); these values are Nocturne's choice.
#pragma once

#include <algorithm>
#include <cmath>

#include "DelayLine.h"
#include "EffectsChain.h"

namespace nocturne::dsp::fx
{
class DigitalDelay final : public Processor
{
public:
    static constexpr double kMinSeconds = 0.005;
    static constexpr double kMaxSeconds = 1.0;
    static constexpr float kMaxFeedback = 0.95f;
    static constexpr double kGlideSeconds = 0.050;

    /** Free-running delay time for Param 1 (0..1): 5 ms * 200^p. */
    static double freeSeconds (float param1) noexcept
    {
        const double p = std::clamp (std::isfinite (param1) ? (double) param1 : 0.0, 0.0, 1.0);
        return kMinSeconds * std::pow (kMaxSeconds / kMinSeconds, p);
    }
    /** Delay time for the slot settings (sync uses the clock tempo). */
    static double timeSeconds (const SlotParams& p, const Clock& c) noexcept
    {
        return p.sync ? delaySyncSeconds (delaySyncIndex (p.param1), c.bpm) : freeSeconds (p.param1);
    }
    static float feedback (float param2) noexcept
    {
        return std::clamp (std::isfinite (param2) ? param2 : 0.0f, 0.0f, 1.0f) * kMaxFeedback;
    }

    void prepare (double sampleRate, int) override
    {
        sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        lineL.prepare (kMaxSeconds * sr);
        lineR.prepare (kMaxSeconds * sr);
        glide.prepare (sr, kGlideSeconds);
        reset();
    }

    void reset() noexcept override
    {
        lineL.reset();
        lineR.reset();
        glide.reset(); // next process() starts at the target time, no glide
    }

    void process (float* l, float* r, int n, const SlotParams& p, const Clock& c) noexcept override
    {
        if (lineL.empty())
            return;
        glide.setTarget (std::clamp (timeSeconds (p, c), kMinSeconds, kMaxSeconds) * sr);
        const float fb = feedback (p.param2);
        for (int i = 0; i < n; ++i)
        {
            const double d = glide.next();
            const float dl = lineL.read (d), dr = lineR.read (d);
            lineL.push (l[i] + fb * dl);
            lineR.push (r[i] + fb * dr);
            l[i] = dl;
            r[i] = dr;
        }
    }

    double currentDelaySamples() const noexcept { return glide.value(); }

private:
    DelayLine lineL, lineR;
    DelayGlide glide;
    double sr = 48000.0;
};
} // namespace nocturne::dsp::fx
