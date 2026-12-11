// Nocturne Vintage mode — static voice-to-voice differences (NOC-VINT-002).
//
// DOCUMENTED (ADD p.1, p.5): Vintage mode is a global on/off; with it on, the
// Slop amount progressively increases the variation of each voice's
// oscillators, filters, envelopes and amplifiers (Prophet-5 Rev 4 style).
// Model (INFERRED, VINTAGE_MODEL.md candidate M3): every voice draws fixed
// N(0,1) deviates once; the effective deviation is deviate * k_q * slop.
// Static (not drifting) because inter-voice spread on analog hardware comes
// mainly from component tolerances. All k_q are INFERRED placeholders.
#pragma once

#include "../core/DspMath.h"

namespace nocturne::dsp
{
struct VintageSpread
{
    // Full-slop standard deviations (INFERRED).
    static constexpr double kPitchCents = 8.0;     // per oscillator
    static constexpr double kCutoffOctaves = 0.15; // ~1.8 semitones
    static constexpr double kEnvTimeLog = 0.15;    // env times x e^(0.15 z), ~ +-16 %
    static constexpr double kAmpDb = 0.75;         // VCA gain

    enum Index { kOsc1, kOsc2, kCutoff, kFA, kFD, kFR, kAA, kAD, kAR, kAmp, kCount };
    double z[kCount] {};

    void draw (uint32_t seed) noexcept
    {
        Random r (seed);
        for (auto& v : z)
            v = standardNormal (r);
    }

    double pitchCents (Index osc, float slop) const noexcept { return z[osc] * kPitchCents * slop; }
    double cutoffOctaves (float slop) const noexcept { return z[kCutoff] * kCutoffOctaves * slop; }
    double timeScale (Index stage, float slop) const noexcept { return std::exp (z[stage] * kEnvTimeLog * slop); }
    double ampGain (float slop) const noexcept { return std::pow (10.0, z[kAmp] * kAmpDb * slop / 20.0); }
};
} // namespace nocturne::dsp
