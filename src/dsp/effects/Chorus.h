// Nocturne chorus (NOC-FX-CHO). Original clean-room model.
//
// DOCUMENTED (OM p.29, p.32): a vintage chorus; Param 1 = rate, Param 2 = depth.
// INFERRED (hardware values UNVERIFIED, EFFECTS_MODEL.md §4): one modulated
// delay per channel, centre 7 ms, swing up to +/-5 ms (depth, linear in
// Param 2, smoothed over 20 ms); triangle LFO 0.1 .. 10 Hz (exponential in
// Param 1); the right channel's LFO runs a quarter cycle behind the left for
// stereo width; no feedback, no filtering; output fully wet (the slot's Mix
// blends it with the dry signal, the classic chorus sound sits near half).
// Clock Sync does not apply (research: sync is for delays only, INFERRED).
#pragma once

#include <algorithm>
#include <cmath>

#include "DelayLine.h"
#include "EffectsChain.h"

namespace nocturne::dsp::fx
{
class Chorus final : public Processor
{
public:
    static constexpr double kCentreSeconds = 0.007;
    static constexpr double kMaxSwingSeconds = 0.005;
    static constexpr double kMinRateHz = 0.1, kMaxRateHz = 10.0;
    static constexpr double kDepthSmoothSeconds = 0.020;

    static double rateHz (float param1) noexcept
    {
        const double p = std::clamp (std::isfinite (param1) ? (double) param1 : 0.0, 0.0, 1.0);
        return kMinRateHz * std::pow (kMaxRateHz / kMinRateHz, p);
    }
    static double swingSeconds (float param2) noexcept
    {
        return std::clamp (std::isfinite (param2) ? (double) param2 : 0.0, 0.0, 1.0) * kMaxSwingSeconds;
    }
    /** Triangle, -1 .. 1, for a phase in [0, 1). */
    static double triangle (double phase) noexcept { return 1.0 - 4.0 * std::abs (phase - 0.5); }

    void prepare (double sampleRate, int) override
    {
        sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        lineL.prepare ((kCentreSeconds + kMaxSwingSeconds) * sr + 2.0);
        lineR.prepare ((kCentreSeconds + kMaxSwingSeconds) * sr + 2.0);
        depthCoeff = 1.0 - std::exp (-1.0 / (kDepthSmoothSeconds * sr));
        reset();
    }

    void reset() noexcept override
    {
        lineL.reset();
        lineR.reset();
        phase = 0.0;
        depthPrimed = false;
    }

    void process (float* l, float* r, int n, const SlotParams& p, const Clock&) noexcept override
    {
        if (lineL.empty())
            return;
        const double inc = rateHz (p.param1) / sr;
        const double target = swingSeconds (p.param2) * sr;
        if (! depthPrimed)
            swing = target;
        depthPrimed = true;
        const double centre = kCentreSeconds * sr;
        for (int i = 0; i < n; ++i)
        {
            swing += depthCoeff * (target - swing);
            double pr = phase + 0.75; // right: a quarter cycle behind
            if (pr >= 1.0)
                pr -= 1.0;
            const double dL = centre + swing * triangle (phase);
            const double dR = centre + swing * triangle (pr);
            lineL.push (l[i]);
            lineR.push (r[i]);
            l[i] = lineL.read (dL + 1.0); // +1: the sample just pushed is 1 behind the write position
            r[i] = lineR.read (dR + 1.0);
            phase += inc;
            if (phase >= 1.0)
                phase -= 1.0;
        }
    }

    double lfoPhase() const noexcept { return phase; }

private:
    DelayLine lineL, lineR;
    double sr = 48000.0, phase = 0.0, swing = 0.0, depthCoeff = 1.0;
    bool depthPrimed = false;
};
} // namespace nocturne::dsp::fx
