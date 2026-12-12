// Nocturne ring modulator (NOC-FX-RING). Original clean-room model.
//
// DOCUMENTED (OM p.29, p.33): a ring modulator (emulating an Oberheim design);
// Param 1 = modulation frequency, Param 2 = low-note pitch tracking on/off.
//
// INFERRED (behaviour and ranges UNVERIFIED, EFFECTS_MODEL.md §2, §4):
//   * balanced modulation: out = in * sin(carrier). A sine input at f gives
//     only f - fc and f + fc (half amplitude each), none of f itself.
//   * tracking off (Param 2 < 0.5): carrier 10 Hz .. 5 kHz, exponential in
//     Param 1.
//   * tracking on: carrier = the lowest held note's frequency (A4 = 440 Hz,
//     equal temperament) shifted by Param 1 over +/-2 octaves (0.5 = unison),
//     capped at 5 kHz like the free range (no oversampling: higher carriers
//     would fold many sidebands back). With no note held it keeps the last
//     held note, remembered whether tracking is on or off, so release tails do
//     not jump; before any note it uses the free frequency. The note arrives
//     once per block (lowest held at any moment of it).
//   * the carrier glides in log-frequency over ~10 ms (no clicks on knob or
//     note changes), starts at its target after a reset; both channels share
//     one carrier. Clock Sync does not apply (research §3).
#pragma once

#include <algorithm>
#include <cmath>

#include "../core/DspMath.h"
#include "EffectsChain.h"

namespace nocturne::dsp::fx
{
class RingModulator final : public Processor
{
public:
    static constexpr double kMinHz = 10.0, kMaxHz = 5000.0;
    static constexpr double kTrackOctaves = 2.0;
    static constexpr double kGlideSeconds = 0.010;

    static double unit (float v) noexcept { return std::clamp (std::isfinite (v) ? (double) v : 0.0, 0.0, 1.0); }
    static double freeHz (float param1) noexcept { return kMinHz * std::pow (kMaxHz / kMinHz, unit (param1)); }
    static double noteHz (int note) noexcept { return 440.0 * std::pow (2.0, (note - 69) / 12.0); }
    static double trackedHz (int note, float param1) noexcept
    {
        return noteHz (note) * std::pow (2.0, kTrackOctaves * (2.0 * unit (param1) - 1.0));
    }
    static bool tracking (float param2) noexcept { return unit (param2) >= 0.5; }

    double carrierHz() const noexcept { return std::exp2 (logHz); }
    double carrierPhase() const noexcept { return phase; }

    void prepare (double sampleRate, int) override
    {
        sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        glideCoeff = 1.0 - std::exp (-1.0 / (kGlideSeconds * sr));
        prepared = true;
        reset();
    }

    void reset() noexcept override
    {
        phase = 0.0;
        primed = false;
        haveNote = false;
    }

    void process (float* l, float* r, int n, const SlotParams& p, const Clock& c) noexcept override
    {
        if (! prepared)
            return;
        if (c.lowestNote >= 0 && c.lowestNote <= 127) // remembered even while tracking is off
        {
            lastNote = c.lowestNote;
            haveNote = true;
        }
        double target = freeHz (p.param1);
        if (tracking (p.param2) && haveNote)
            target = std::min (trackedHz (lastNote, p.param1), kMaxHz);
        target = std::min (target, 0.45 * sr);
        const double targetLog = std::log2 (target);
        if (! primed)
            logHz = targetLog;
        primed = true;
        for (int i = 0; i < n; ++i)
        {
            logHz += glideCoeff * (targetLog - logHz);
            const float m = static_cast<float> (std::sin (kTwoPi * phase));
            l[i] *= m;
            r[i] *= m;
            phase += std::exp2 (logHz) / sr;
            phase -= std::floor (phase);
        }
    }

private:
    double sr = 48000.0, phase = 0.0, logHz = 0.0, glideCoeff = 1.0;
    int lastNote = -1;
    bool primed = false, haveNote = false, prepared = false;
};
} // namespace nocturne::dsp::fx
