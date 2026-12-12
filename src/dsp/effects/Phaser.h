// Nocturne phasers 1/2/3 (NOC-FX-PH). Original clean-room models.
//
// DOCUMENTED (OM p.29, p.32-33): PH1 = vintage 6-stage phaser, high
// resonance; PH2 = vintage 6-stage phaser, lower resonance; PH3 = an
// emulation of an original Oberheim phaser. Param 1 = rate, Param 2 = depth.
//
// INFERRED (hardware values UNVERIFIED, EFFECTS_MODEL.md §4-5):
//   * a chain of first-order all-pass stages, all sharing one break
//     frequency; output = (1 - fb)/2 * (v + chain(v)), where v = input + fb *
//     chain(v), solved without a unit delay (the chain is affine in its input:
//     chain(v) = a^N v + c, c from the current states), so the response is
//     (1 - fb)(1 + A) / (2 (1 - fb A)) at every sample rate. Mixing v (not the
//     raw input) with the chain makes the notches exact wherever the chain's
//     phase is -180 deg, whatever the feedback; the peaks (A = 1) have gain
//     exactly 1, so "resonance" narrows the peaks between the notches instead
//     of boosting the level.
//   * PH1: 6 stages, feedback 0.7, sweep 150 Hz .. 5 kHz, stereo LFOs a
//     quarter cycle apart. PH2: same with feedback 0.3. PH3: 4 stages (two
//     notches; stage count UNVERIFIED), no feedback, sweep 100 Hz .. 2.5 kHz,
//     both channels in step (mono-style).
//   * sine LFO 0.05 .. 10 Hz (exponential in Param 1); the break frequency
//     moves exponentially around the sweep's geometric centre, by up to the
//     full range at depth 1 (linear in Param 2, smoothed over 20 ms, full
//     depth at once after a reset). Output is fully "wet" in that it is the
//     phaser's own dry+all-pass blend; the slot's Mix blends it with dry.
//   * Clock Sync does not apply (research §3: sync is for delays).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "../core/DspMath.h"
#include "DelayLine.h"
#include "EffectsChain.h"

namespace nocturne::dsp::fx
{
enum class PhaserModel
{
    ph1,
    ph2,
    ph3
};

struct PhaserVoicing
{
    int stages;
    double feedback;
    double minHz, maxHz;
    double stereoOffset; ///< right LFO phase lag, in cycles
};

constexpr PhaserVoicing phaserVoicing (PhaserModel m) noexcept
{
    switch (m)
    {
        case PhaserModel::ph1: return { 6, 0.7, 150.0, 5000.0, 0.25 };
        case PhaserModel::ph2: return { 6, 0.3, 150.0, 5000.0, 0.25 };
        case PhaserModel::ph3: return { 4, 0.0, 100.0, 2500.0, 0.0 };
    }
    return { 6, 0.0, 150.0, 5000.0, 0.25 };
}

class Phaser final : public Processor
{
public:
    static constexpr int kMaxStages = 6;
    static constexpr double kMinRateHz = 0.05, kMaxRateHz = 10.0;
    static constexpr double kDepthSmoothSeconds = 0.020;

    explicit Phaser (PhaserModel m) noexcept : model (m), voicing (phaserVoicing (m)) {}

    static double rateHz (float param1) noexcept
    {
        const double p = std::clamp (std::isfinite (param1) ? (double) param1 : 0.0, 0.0, 1.0);
        return kMinRateHz * std::pow (kMaxRateHz / kMinRateHz, p);
    }
    static double depth (float param2) noexcept
    {
        return std::clamp (std::isfinite (param2) ? (double) param2 : 0.0, 0.0, 1.0);
    }
    double centreHz() const noexcept { return std::sqrt (voicing.minHz * voicing.maxHz); }
    /** Break frequency for an LFO value in -1 .. 1 at a depth in 0 .. 1. */
    double breakHz (double lfo, double d) const noexcept
    {
        return centreHz() * std::pow (voicing.maxHz / voicing.minHz, 0.5 * d * lfo);
    }
    /** First-order all-pass coefficient: H(z) = (a + z^-1) / (1 + a z^-1),
        phase -90 deg at fHz. */
    static double coefficient (double fHz, double sampleRate) noexcept
    {
        const double t = std::tan (kPi * std::min (fHz, 0.45 * sampleRate) / sampleRate);
        return (t - 1.0) / (t + 1.0);
    }

    PhaserModel getModel() const noexcept { return model; }
    const PhaserVoicing& getVoicing() const noexcept { return voicing; }
    double lfoPhase() const noexcept { return phase; }
    double lastBreakHzLeft() const noexcept { return lastFL; }
    double lastBreakHzRight() const noexcept { return lastFR; }
    /** True when every filter state of both channels is exactly zero. */
    bool stateIsZero() const noexcept { return left.isZero() && right.isZero(); }

    void prepare (double sampleRate, int) override
    {
        sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        depthCoeff = 1.0 - std::exp (-1.0 / (kDepthSmoothSeconds * sr));
        prepared = true;
        reset();
    }

    void reset() noexcept override
    {
        left = {};
        right = {};
        phase = 0.0;
        depthPrimed = false;
        lastFL = lastFR = centreHz();
    }

    void process (float* l, float* r, int n, const SlotParams& p, const Clock&) noexcept override
    {
        if (! prepared)
            return;
        const double inc = rateHz (p.param1) / sr;
        const double target = depth (p.param2);
        if (! depthPrimed)
            smoothedDepth = target;
        depthPrimed = true;
        for (int i = 0; i < n; ++i)
        {
            smoothedDepth += depthCoeff * (target - smoothedDepth);
            double pr = phase - voicing.stereoOffset;
            if (pr < 0.0)
                pr += 1.0;
            lastFL = breakHz (std::sin (kTwoPi * phase), smoothedDepth);
            const double aL = coefficient (lastFL, sr);
            double aR = aL;
            if (voicing.stereoOffset != 0.0)
            {
                lastFR = breakHz (std::sin (kTwoPi * pr), smoothedDepth);
                aR = coefficient (lastFR, sr);
            }
            else
            {
                lastFR = lastFL;
            }
            l[i] = static_cast<float> (left.tick (l[i], aL, voicing));
            r[i] = static_cast<float> (right.tick (r[i], aR, voicing));
            phase += inc;
            if (phase >= 1.0)
                phase -= 1.0;
        }
    }

private:
    struct Channel
    {
        std::array<double, kMaxStages> s {};

        bool isZero() const noexcept
        {
            return std::all_of (s.begin(), s.end(), [] (double x) { return x == 0.0; });
        }

        double tick (double x, double a, const PhaserVoicing& v) noexcept
        {
            // chain(v) = g v + c: g = a^N, c = the chain's output for v = 0
            double g = 1.0, c = 0.0;
            for (int k = 0; k < v.stages; ++k)
            {
                c = a * c + s[(size_t) k];
                g *= a;
            }
            const double in = (x + v.feedback * c) / (1.0 - v.feedback * g); // v = x + fb (g v + c)
            double y = in;
            for (int k = 0; k < v.stages; ++k)
            {
                const double out = a * y + s[(size_t) k];
                s[(size_t) k] = flushTiny (y - a * out);
                y = out;
            }
            return 0.5 * (1.0 - v.feedback) * (in + y);
        }
    };

    PhaserModel model;
    PhaserVoicing voicing;
    Channel left, right;
    double sr = 48000.0, phase = 0.0, smoothedDepth = 0.0, depthCoeff = 1.0;
    double lastFL = 0.0, lastFR = 0.0;
    bool depthPrimed = false, prepared = false;
};
} // namespace nocturne::dsp::fx
