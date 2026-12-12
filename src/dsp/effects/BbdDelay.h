// Nocturne bucket-brigade delay (NOC-FX-BBD). Original clean-room model.
//
// DOCUMENTED (OM p.29, p.31-32): an emulation of a bucket-brigade delay —
// shorter times than the digital delay, loss of treble, warmer; Param 1 =
// delay time, Param 2 = feedback; Clock Sync picks a note length (synced times
// above 1 s halved until they fit).
// INFERRED (hardware ranges UNVERIFIED, EFFECTS_MODEL.md §4): free time
// 10 ms .. 500 ms (exponential knob curve); the treble loss follows the delay
// time like a BBD's clock: cutoff = 6 kHz * sqrt(20 ms / time), limited to
// 1 .. 9 kHz, applied by a one-pole filter before the line (anti-alias) and one
// after it (reconstruction), so every repeat gets darker (the exp-mapped
// one-pole is a little brighter near Nyquist at 44.1 kHz than at 192 kHz);
// the line input (signal + feedback) saturates softly (tanh) like an
// overdriven BBD chip, so feedback up to 0.98 stays below full scale — unity
// gain holds for small signals only (a full-scale input comes back ~-2.4 dB
// and compressed); 50 ms time glide as in the digital delay. Not modelled:
// clock noise, companding hiss.
#pragma once

#include <algorithm>
#include <cmath>

#include "../core/DspMath.h"
#include "DelayLine.h"
#include "EffectsChain.h"

namespace nocturne::dsp::fx
{
class BbdDelay final : public Processor
{
public:
    static constexpr double kMinSeconds = 0.010;
    static constexpr double kMaxFreeSeconds = 0.500;
    static constexpr double kMaxSeconds = 1.0; // synced lengths (OM p.31)
    static constexpr float kMaxFeedback = 0.98f;
    static constexpr double kGlideSeconds = 0.050;

    /** Free-running delay time for Param 1 (0..1): 10 ms * 50^p. */
    static double freeSeconds (float param1) noexcept
    {
        const double p = std::clamp (std::isfinite (param1) ? (double) param1 : 0.0, 0.0, 1.0);
        return kMinSeconds * std::pow (kMaxFreeSeconds / kMinSeconds, p);
    }
    static double timeSeconds (const SlotParams& p, const Clock& c) noexcept
    {
        return p.sync ? delaySyncSeconds (delaySyncIndex (p.param1), c.bpm) : freeSeconds (p.param1);
    }
    static float feedback (float param2) noexcept
    {
        return std::clamp (std::isfinite (param2) ? param2 : 0.0f, 0.0f, 1.0f) * kMaxFeedback;
    }
    /** Treble-loss cutoff for a delay time (darker for longer delays). */
    static double cutoffHz (double seconds) noexcept
    {
        return std::clamp (6000.0 * std::sqrt (0.020 / std::max (seconds, 1e-6)), 1000.0, 9000.0);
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
        glide.reset();
        inL = inR = outL = outR = 0.0f;
    }

    void process (float* l, float* r, int n, const SlotParams& p, const Clock& c) noexcept override
    {
        if (lineL.empty())
            return;
        const double seconds = std::clamp (timeSeconds (p, c), kMinSeconds, kMaxSeconds);
        glide.setTarget (seconds * sr);
        const float a = static_cast<float> (1.0 - std::exp (-kTwoPi * cutoffHz (seconds) / sr));
        const float fb = feedback (p.param2);
        for (int i = 0; i < n; ++i)
        {
            const double d = glide.next();
            outL = flushTiny (outL + a * (lineL.read (d) - outL)); // reconstruction filter
            outR = flushTiny (outR + a * (lineR.read (d) - outR));
            inL = flushTiny (inL + a * (l[i] - inL)); // anti-alias filter
            inR = flushTiny (inR + a * (r[i] - inR));
            lineL.push (std::tanh (inL + fb * outL)); // soft saturation in the loop
            lineR.push (std::tanh (inR + fb * outR));
            l[i] = outL;
            r[i] = outR;
        }
    }

    double currentDelaySamples() const noexcept { return glide.value(); }

private:
    DelayLine lineL, lineR;
    DelayGlide glide;
    float inL = 0.0f, inR = 0.0f, outL = 0.0f, outR = 0.0f;
    double sr = 48000.0;
};
} // namespace nocturne::dsp::fx
