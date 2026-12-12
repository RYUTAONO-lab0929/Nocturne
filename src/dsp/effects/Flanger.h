// Nocturne flangers 1/2 (NOC-FX-FL). Original clean-room models.
//
// DOCUMENTED (OM p.29-30): FL1 = vintage flanger, high resonance; FL2 =
// vintage flanger, low resonance. What Param 1 and Param 2 do is not
// documented (UNVERIFIED, U-FX-2); Nocturne uses rate and depth like the
// other modulation effects (INFERRED).
//
// INFERRED (hardware values UNVERIFIED, EFFECTS_MODEL.md §4):
//   * one short modulated delay per channel with feedback: w = x + fb * w(t-D),
//     output (1 - fb)/2 * (w + w(t-D)). For a whole-sample, still delay the
//     response is (1 - fb)(1 + z^-D) / (2 (1 - fb z^-D)): a comb of notches
//     exactly at odd multiples of 1/(2D) whatever the feedback, peaks at
//     multiples of 1/D with gain exactly 1 (DC included), so resonance
//     sharpens the comb instead of raising the level. Fractional delays are
//     read with linear interpolation, a gentle low-pass inside the loop: high
//     notches get shallower and high peaks lower (reviewer measured, 48 kHz,
//     D = 22.25: FL1's 19th notch -22 dB, 10th peak 0.165; FL2 0.589). DC gain
//     stays 1.
//   * FL1 feedback 0.85, FL2 feedback 0.3; delay sweeps exponentially around
//     2 ms between 0.5 and 8 ms at full depth (linear in Param 2, smoothed over
//     20 ms, full depth at once after a reset); triangle LFO 0.05 .. 10 Hz
//     (exponential in Param 1); right channel a quarter cycle behind.
//   * Clock Sync does not apply (research §3: sync is for delays).
#pragma once

#include <algorithm>
#include <cmath>

#include "DelayLine.h"
#include "EffectsChain.h"

namespace nocturne::dsp::fx
{
enum class FlangerModel
{
    fl1,
    fl2
};

constexpr double flangerFeedback (FlangerModel m) noexcept { return m == FlangerModel::fl1 ? 0.85 : 0.3; }

class Flanger final : public Processor
{
public:
    static constexpr double kMinDelaySeconds = 0.0005, kMaxDelaySeconds = 0.008;
    static constexpr double kMinRateHz = 0.05, kMaxRateHz = 10.0;
    static constexpr double kDepthSmoothSeconds = 0.020;
    static constexpr double kStereoOffset = 0.25; ///< right LFO lag, in cycles

    explicit Flanger (FlangerModel m) noexcept : model (m), feedback (flangerFeedback (m)) {}

    static double rateHz (float param1) noexcept
    {
        const double p = std::clamp (std::isfinite (param1) ? (double) param1 : 0.0, 0.0, 1.0);
        return kMinRateHz * std::pow (kMaxRateHz / kMinRateHz, p);
    }
    static double depth (float param2) noexcept
    {
        return std::clamp (std::isfinite (param2) ? (double) param2 : 0.0, 0.0, 1.0);
    }
    static double centreSeconds() noexcept { return std::sqrt (kMinDelaySeconds * kMaxDelaySeconds); }
    /** Delay for an LFO value in -1 .. 1 at a depth in 0 .. 1. */
    static double delaySeconds (double lfo, double d) noexcept
    {
        return centreSeconds() * std::pow (kMaxDelaySeconds / kMinDelaySeconds, 0.5 * d * lfo);
    }
    /** Triangle, -1 .. 1, for a phase in [0, 1). */
    static double triangle (double phase) noexcept { return 1.0 - 4.0 * std::abs (phase - 0.5); }

    FlangerModel getModel() const noexcept { return model; }
    double getFeedback() const noexcept { return feedback; }
    double lfoPhase() const noexcept { return phase; }
    double lastDelaySamplesLeft() const noexcept { return lastDL; }
    double lastDelaySamplesRight() const noexcept { return lastDR; }

    void prepare (double sampleRate, int) override
    {
        sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        lineL.prepare (kMaxDelaySeconds * sr + 2.0);
        lineR.prepare (kMaxDelaySeconds * sr + 2.0);
        depthCoeff = 1.0 - std::exp (-1.0 / (kDepthSmoothSeconds * sr));
        reset();
    }

    void reset() noexcept override
    {
        lineL.reset();
        lineR.reset();
        phase = 0.0;
        depthPrimed = false;
        lastDL = lastDR = centreSeconds() * sr;
    }

    void process (float* l, float* r, int n, const SlotParams& p, const Clock&) noexcept override
    {
        if (lineL.empty())
            return;
        const double inc = rateHz (p.param1) / sr;
        const double target = depth (p.param2);
        if (! depthPrimed)
            smoothedDepth = target;
        depthPrimed = true;
        const double gain = 0.5 * (1.0 - feedback);
        for (int i = 0; i < n; ++i)
        {
            smoothedDepth += depthCoeff * (target - smoothedDepth);
            double pr = phase - kStereoOffset;
            if (pr < 0.0)
                pr += 1.0;
            lastDL = delaySeconds (triangle (phase), smoothedDepth) * sr;
            lastDR = delaySeconds (triangle (pr), smoothedDepth) * sr;
            const float dl = lineL.read (lastDL);
            const float dr = lineR.read (lastDR);
            const float wl = l[i] + static_cast<float> (feedback) * dl;
            const float wr = r[i] + static_cast<float> (feedback) * dr;
            lineL.push (wl);
            lineR.push (wr);
            l[i] = static_cast<float> (gain * ((double) wl + dl));
            r[i] = static_cast<float> (gain * ((double) wr + dr));
            phase += inc;
            if (phase >= 1.0)
                phase -= 1.0;
        }
    }

private:
    FlangerModel model;
    double feedback;
    DelayLine lineL, lineR;
    double sr = 48000.0, phase = 0.0, smoothedDepth = 0.0, depthCoeff = 1.0;
    double lastDL = 0.0, lastDR = 0.0;
    bool depthPrimed = false;
};
} // namespace nocturne::dsp::fx
