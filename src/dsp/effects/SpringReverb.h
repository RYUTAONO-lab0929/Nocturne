// Nocturne spring reverb (NOC-FX-SPRING). Original clean-room model.
//
// DOCUMENTED (OM p.30, p.32-33): slot B only; a guitar-amp style spring
// reverb; Param 1 = decay, Param 2 = tone.
//
// INFERRED (structure and ranges UNVERIFIED: EFFECTS_MODEL.md §5 "spring via
// dispersive all-pass chain", UNKNOWN_PARAMETERS.md U-FX-3):
//   * two springs (left 33.1 ms, right 41.7 ms) fed with the mono input
//     (L+R)/2. Each is a delay loop holding a chain of 40 first-order
//     all-pass filters, corner 3743 Hz (coefficient -0.6 at 48 kHz, set by
//     the bilinear map at other rates so the delays stay about the same in
//     seconds): low frequencies are delayed longer than high ones, so every
//     round trip smears into a chirp (the "boing" of a spring) — 250 Hz
//     ~1.7 ms behind 4 kHz per pass.
//   * a one-pole low-pass at 5 kHz inside the loop (DC gain 1): springs lose
//     treble on every pass.
//   * decay (Param 1): the loop gain makes the low band fall 60 dB in
//     0.5-4 s, exponential; the loop length counts the chain's DC delay.
//   * tone (Param 2): a one-pole low-pass on the output, 1-8 kHz,
//     exponential (dark .. bright).
//   * loop gain and tone glide (~50 ms one-pole, primed after reset). Clock
//     Sync does not apply.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "DelayLine.h"
#include "EffectsChain.h"

namespace nocturne::dsp::fx
{
class SpringReverb final : public Processor
{
public:
    static constexpr int kStages = 40;
    static constexpr double kCornerHz = 3742.998; ///< all-pass coefficient -0.6 at 48 kHz
    static constexpr double kLoopDampHz = 5000.0;
    static constexpr double kMinRt = 0.5, kMaxRt = 4.0;
    static constexpr double kMinToneHz = 1000.0, kMaxToneHz = 8000.0;
    static constexpr double kGlideSeconds = 0.050;
    static constexpr double kOutputGain = 0.5;
    static constexpr std::array<double, 2> kSpringMs { 33.1, 41.7 };

    static double unit (float v) noexcept { return std::clamp (std::isfinite (v) ? (double) v : 0.0, 0.0, 1.0); }
    static double rt60 (float param1) noexcept { return kMinRt * std::pow (kMaxRt / kMinRt, unit (param1)); }
    static double toneHz (float param2) noexcept { return kMinToneHz * std::pow (kMaxToneHz / kMinToneHz, unit (param2)); }
    /** All-pass coefficient for the corner frequency at this sample rate. */
    static double allpassCoeff (double sampleRate) noexcept
    {
        const double t = std::tan (3.141592653589793 * std::min (kCornerHz, 0.45 * sampleRate) / sampleRate);
        return (t - 1.0) / (t + 1.0);
    }
    /** Group delay (samples) of one all-pass stage with coefficient a at angular frequency w. */
    static double stageDelay (double a, double w) noexcept { return (1.0 - a * a) / (1.0 + 2.0 * a * std::cos (w) + a * a); }

    double coefficient() const noexcept { return apCoeff; }
    double springDelaySamples (int s) const noexcept { return delay[(size_t) s]; }
    /** Loop gain each spring currently uses (after the glide). */
    double loopGain (int s) const noexcept { return std::exp (lnGainPerSample * loopLength[(size_t) s]); }
    double currentToneHz() const noexcept { return -std::log (1.0 - toneCoeff) * sr / (2.0 * 3.141592653589793); }

    void prepare (double sampleRate, int) override
    {
        sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        apCoeff = allpassCoeff (sr);
        for (int s = 0; s < 2; ++s)
        {
            delay[(size_t) s] = std::max (1.0, std::round (kSpringMs[(size_t) s] * 0.001 * sr));
            loopLength[(size_t) s] = delay[(size_t) s] + kStages * stageDelay (apCoeff, 0.0);
            lines[(size_t) s].prepare (delay[(size_t) s] + 1.0);
        }
        dampCoeff = 1.0 - std::exp (-2.0 * 3.141592653589793 * kLoopDampHz / sr);
        glideCoeff = 1.0 - std::exp (-1.0 / (kGlideSeconds * sr));
        prepared = true;
        reset();
    }

    void reset() noexcept override
    {
        for (auto& l : lines)
            l.reset();
        for (auto& c : chain)
            c.fill (0.0);
        damp.fill (0.0);
        tone.fill (0.0);
        primed = false;
    }

    void process (float* l, float* r, int n, const SlotParams& p, const Clock&) noexcept override
    {
        if (! prepared)
            return;
        const double targetLn = -3.0 * std::log (10.0) / (rt60 (p.param1) * sr);
        const double targetTone = 1.0 - std::exp (-2.0 * 3.141592653589793 * toneHz (p.param2) / sr);
        if (! primed)
        {
            lnGainPerSample = targetLn;
            toneCoeff = targetTone;
        }
        primed = true;
        for (int i = 0; i < n; ++i)
        {
            lnGainPerSample += glideCoeff * (targetLn - lnGainPerSample);
            toneCoeff += glideCoeff * (targetTone - toneCoeff);
            const double x = 0.5 * ((double) l[i] + (double) r[i]);
            double out[2];
            for (int s = 0; s < 2; ++s)
            {
                // Read the spring, smear it through the all-pass chain, damp it.
                double v = lines[(size_t) s].read (delay[(size_t) s]);
                auto& st = chain[(size_t) s];
                for (int k = 0; k < kStages; ++k)
                {
                    const double y = apCoeff * v + st[(size_t) k];
                    st[(size_t) k] = flushTiny (v - apCoeff * y);
                    v = y;
                }
                damp[(size_t) s] = flushTiny (damp[(size_t) s] + dampCoeff * (v - damp[(size_t) s]));
                const double g = std::exp (lnGainPerSample * loopLength[(size_t) s]);
                lines[(size_t) s].push (static_cast<float> (x + g * damp[(size_t) s]));
                tone[(size_t) s] = flushTiny (tone[(size_t) s] + toneCoeff * (damp[(size_t) s] - tone[(size_t) s]));
                out[s] = kOutputGain * tone[(size_t) s];
            }
            l[i] = static_cast<float> (out[0]);
            r[i] = static_cast<float> (out[1]);
        }
    }

private:
    std::array<DelayLine, 2> lines;
    std::array<std::array<double, kStages>, 2> chain {};
    std::array<double, 2> delay {}, loopLength {}, damp {}, tone {};
    double apCoeff = -0.6;
    double sr = 48000.0, dampCoeff = 1.0, glideCoeff = 1.0;
    double lnGainPerSample = -1e-4, toneCoeff = 1.0;
    bool primed = false, prepared = false;
};
} // namespace nocturne::dsp::fx
