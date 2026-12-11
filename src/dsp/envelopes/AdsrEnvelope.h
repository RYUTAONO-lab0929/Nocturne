// Nocturne ADSR — analog-style exponential envelope (baseline, NOC-DSP-ENV-001).
//
// Model (INFERRED, not measured): each stage is a one-pole RC approach toward
// a target. Attack aims past 1.0 (overshoot target) so the curve is the
// familiar concave capacitor-charge shape and terminates in finite time.
// Decay and release approach their targets exponentially; "time" is the time
// to traverse ~99% of the stage (ln(100) time constants).
// Retrigger never resets the current level, which avoids clicks on voice
// stealing and legato.
#pragma once

#include "../core/DspMath.h"

namespace nocturne::dsp
{
class AdsrEnvelope
{
public:
    enum class Stage { idle, attack, decay, sustain, release };

    struct Params
    {
        float attack = 0.005f;  // seconds
        float decay = 0.3f;     // seconds
        float sustain = 0.7f;   // 0..1
        float release = 0.3f;   // seconds
    };

    void prepare (double sr) noexcept { sampleRate = sr; }
    /** Time changes apply to the stage in progress too (knob moves are heard
        immediately, and a voice's first note uses the current settings). */
    void setParams (const Params& p) noexcept
    {
        const bool timesChanged = p.attack != params.attack || p.decay != params.decay || p.release != params.release;
        params = p;
        if (! timesChanged)
            return;
        switch (stage)
        {
            case Stage::attack: coeff = coeffFor (params.attack, kAttackTimeConstants); break;
            case Stage::decay: coeff = coeffFor (params.decay, kDecayTimeConstants); break;
            case Stage::release: coeff = coeffFor (params.release, kDecayTimeConstants); break;
            case Stage::idle:
            case Stage::sustain: break;
        }
    }

    void noteOn() noexcept
    {
        stage = Stage::attack;
        coeff = coeffFor (params.attack, kAttackTimeConstants);
    }
    void noteOff() noexcept
    {
        if (stage != Stage::idle)
        {
            stage = Stage::release;
            coeff = coeffFor (params.release, kDecayTimeConstants);
        }
    }
    void reset() noexcept { stage = Stage::idle; level = 0.0f; }

    bool isActive() const noexcept { return stage != Stage::idle; }
    Stage getStage() const noexcept { return stage; }
    float getLevel() const noexcept { return level; }

    float process() noexcept
    {
        switch (stage)
        {
            case Stage::idle: return 0.0f;
            case Stage::attack:
                level += coeff * (kAttackTarget - level);
                if (level >= 1.0f)
                {
                    level = 1.0f;
                    stage = Stage::decay;
                    coeff = coeffFor (params.decay, kDecayTimeConstants);
                }
                break;
            case Stage::decay:
            {
                const float s = clamp (params.sustain, 0.0f, 1.0f);
                level += coeff * (s - level);
                if (std::abs (level - s) < 1.0e-4f)
                {
                    level = s;
                    stage = Stage::sustain;
                }
                break;
            }
            case Stage::sustain:
                // follow sustain-knob moves smoothly (~5 ms)
                level += sustainFollow * (clamp (params.sustain, 0.0f, 1.0f) - level);
                break;
            case Stage::release:
                level += coeff * (0.0f - level);
                if (level < 1.0e-4f)
                {
                    level = 0.0f;
                    stage = Stage::idle;
                }
                break;
        }
        return level;
    }

private:
    // Attack overshoot target: 1.0 is reached after ln(T/(T-1)) time constants.
    static constexpr float kAttackTarget = 1.3f;
    static constexpr double kAttackTimeConstants = 1.4663370687934272; // ln(1.3/0.3)
    static constexpr double kDecayTimeConstants = 4.605170185988091;   // ln(100)

    float coeffFor (float seconds, double timeConstants) const noexcept
    {
        const double t = std::max (static_cast<double> (seconds), 0.0005); // 0.5 ms anti-click floor
        return static_cast<float> (1.0 - std::exp (-timeConstants / (t * sampleRate)));
    }

    double sampleRate = 48000.0;
    Params params;
    Stage stage = Stage::idle;
    float level = 0.0f;
    float coeff = 0.0f;
    float sustainFollow = 0.004f;
};
} // namespace nocturne::dsp
