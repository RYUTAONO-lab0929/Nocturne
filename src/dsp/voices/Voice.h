// Nocturne voice — one fully independent analog-style voice.
// Every voice owns its oscillator phases, filter states, envelopes and noise
// generator; nothing is shared between voices.
#pragma once

#include "../core/DspMath.h"
#include "../envelopes/AdsrEnvelope.h"
#include "../filters/LadderLowpass.h"
#include "../oscillators/VcoOscillator.h"
#include "SynthParams.h"

namespace nocturne::dsp
{
class Voice
{
public:
    static constexpr float kEnvOctaves = 7.0f; // full-scale filter envelope range

    void prepare (double sr, uint32_t seed) noexcept
    {
        sampleRate = sr;
        osc1.prepare (sr);
        osc2.prepare (sr);
        sub.prepare (sr);
        lpf.prepare (sr);
        hpf.prepare (sr);
        filterEnv.prepare (sr);
        ampEnv.prepare (sr);
        noise.seed (seed);
        // Free-running VCOs: start each voice at a different, deterministic phase.
        Random r (seed * 2654435761u + 1u);
        osc1.setPhase (0.5 + 0.5 * r.nextBipolar());
        osc2.setPhase (0.5 + 0.5 * r.nextBipolar());
        sub.setPhase (0.0);
        reset();
    }

    void reset() noexcept
    {
        lpf.reset();
        hpf.reset();
        filterEnv.reset();
        ampEnv.reset();
        note = -1;
        gate = false;
    }

    void start (int midiNote, float vel, uint64_t timestamp) noexcept
    {
        note = midiNote;
        velocity = clamp (vel, 0.0f, 1.0f);
        gate = true;
        startedAt = timestamp;
        filterEnv.noteOn();
        ampEnv.noteOn();
    }

    void release() noexcept
    {
        gate = false;
        filterEnv.noteOff();
        ampEnv.noteOff();
    }

    bool isActive() const noexcept { return ampEnv.isActive(); }
    bool isGateOn() const noexcept { return gate; }
    int getNote() const noexcept { return note; }
    uint64_t getStartTime() const noexcept { return startedAt; }
    float getAmpLevel() const noexcept { return ampEnv.getLevel(); }

    /** Adds this voice's output into out[0..n). */
    void render (const SynthParams& p, float* out, int n) noexcept
    {
        if (! isActive())
            return;

        filterEnv.setParams (p.filterEnv);
        ampEnv.setParams (p.ampEnv);

        const double baseNote = static_cast<double> (note) + p.pitchBendSemis;
        const double f1 = midiToHz (baseNote + p.osc1.semitones + p.osc1.fineCents * 0.01);
        const double f2 = midiToHz (baseNote + p.osc2.semitones + p.osc2.fineCents * 0.01);
        const double keyOct = (note - 60) / 12.0 * p.lpfKeyTrack;

        for (int i = 0; i < n; ++i)
        {
            const float fe = filterEnv.process();
            const float ae = ampEnv.process();

            float mix = p.osc1.level * osc1.process (f1, p.osc1.shape, p.osc1.pulseWidth)
                      + p.osc2.level * osc2.process (f2, p.osc2.shape, p.osc2.pulseWidth);
            if (p.subLevel > 0.0f)
                mix += p.subLevel * sub.process (f1 * 0.5, 1.0f, 0.5f);
            else
                sub.process (f1 * 0.5, 1.0f, 0.5f); // keep the sub phase-locked
            if (p.noiseLevel > 0.0f)
                mix += p.noiseLevel * noise.nextBipolar();

            // Mixer headroom (baseline): gentle level-dependent compression.
            // NOC-DSP-MIX-001 replaces this with a justified mixer model.
            mix *= 0.5f;

            const double cutOct = keyOct + p.lpfEnvAmount * kEnvOctaves * fe;
            const double cutoff = p.lpfCutoffHz * std::exp2 (cutOct);
            float y = lpf.process (mix, cutoff, p.lpfResonance);
            y = hpf.process (y, p.hpfCutoffHz, p.hpfResonance);

            out[i] += sanitize (y * ae * velocityGain());
        }
    }

private:
    float velocityGain() const noexcept { return 0.3f + 0.7f * velocity; }

    double sampleRate = 48000.0;
    VcoOscillator osc1, osc2, sub;
    LadderLowpass lpf;
    SvfHighpass hpf;
    AdsrEnvelope filterEnv, ampEnv;
    Random noise;
    int note = -1;
    float velocity = 0.0f;
    bool gate = false;
    uint64_t startedAt = 0;
};
} // namespace nocturne::dsp
