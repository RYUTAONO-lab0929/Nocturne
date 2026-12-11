// Nocturne voice — one fully independent analog-style voice.
// Every voice owns its oscillator phases, filter states, envelopes, noise
// generator and parameter smoothers; nothing is shared between voices.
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
    static constexpr float kEnvOctaves = 7.0f;      // full-scale filter envelope range
    static constexpr double kSmoothSeconds = 0.005; // de-zipper time (NOC-DSP-SMOOTH-001)

    void prepare (double sr, uint32_t seed) noexcept
    {
        sampleRate = sr;
        osc1.prepare (sr);
        osc2.prepare (sr);
        sub.reset();
        lpf.prepare (sr);
        hpf.prepare (sr);
        filterEnv.prepare (sr);
        ampEnv.prepare (sr);
        noise.seed (seed);
        // Free-running VCOs: start each voice at a different, deterministic phase.
        Random r (seed * 2654435761u + 1u);
        osc1.setPhase (0.5 + 0.5 * r.nextBipolar());
        osc2.setPhase (0.5 + 0.5 * r.nextBipolar());
        for (auto& s : smooth)
            s.reset (sr, kSmoothSeconds / 4.6, 0.0f); // reset() takes a time constant
        smoothersPrimed = false;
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
        setSmootherTargets (p);
        if (! isActive())
        {
            for (auto& s : smooth)
                s.snap (s.getTarget());
            return;
        }

        filterEnv.setParams (p.filterEnv);
        ampEnv.setParams (p.ampEnv);

        const double baseNote = static_cast<double> (note) + p.pitchBendSemis;
        const double f1 = midiToHz (baseNote + p.osc1.semitones + p.osc1.fineCents * 0.01);
        const double f2 = midiToHz (baseNote + p.osc2.semitones + p.osc2.fineCents * 0.01);
        const double dt1 = clamp (f1 / sampleRate, 0.0, 0.49);
        const double keyOct = (note - 60) / 12.0 * p.lpfKeyTrack;

        for (int i = 0; i < n; ++i)
        {
            const float fe = filterEnv.process();
            const float ae = ampEnv.process();
            const float lvl1 = smooth[kLevel1].next(), lvl2 = smooth[kLevel2].next();
            const float sh1 = smooth[kShape1].next(), sh2 = smooth[kShape2].next();
            const float pw1 = smooth[kPw1].next(), pw2 = smooth[kPw2].next();
            const float subLvl = smooth[kSub].next(), noiseLvl = smooth[kNoise].next();
            const float cutLog2 = smooth[kCutoffLog2].next();
            const float res = smooth[kRes].next();
            const float hpLog2 = smooth[kHpfLog2].next(), hpRes = smooth[kHpfRes].next();
            const float envAmt = smooth[kEnvAmt].next();

            // Master first so its wrap can reset the slave on the next sample.
            const float o2 = osc2.process (f2, sh2, pw2);
            const float o1 = osc1.process (f1, sh1, pw1, pendingSync);
            pendingSync = p.osc1Sync ? osc2.getWrapFraction() : -1.0;

            double ph1 = osc1.getPhase() - dt1; // phase used for this sample
            ph1 -= std::floor (ph1);
            const float s = sub.process (ph1, dt1, osc1.getWrapFraction(), osc1.getLastSyncFraction(),
                                         osc1.getLastSyncPhaseBefore());

            float mix = lvl1 * o1 + lvl2 * o2 + subLvl * s;
            if (noiseLvl > 0.0f)
                mix += noiseLvl * noise.nextBipolar();

            // Mixer headroom (baseline): fixed gain. NOC-DSP-MIX-001 replaces
            // this with a justified mixer model.
            mix *= 0.5f;

            const double cutOct = keyOct + envAmt * kEnvOctaves * fe;
            const double cutoff = std::exp2 (static_cast<double> (cutLog2) + cutOct);
            float y = lpf.process (mix, cutoff, res);
            y = hpf.process (y, std::exp2 (static_cast<double> (hpLog2)), hpRes);

            out[i] += sanitize (y * ae * velocityGain());
        }
    }

private:
    enum SmoothIndex { kLevel1, kLevel2, kShape1, kShape2, kPw1, kPw2, kSub, kNoise, kCutoffLog2, kRes, kHpfLog2, kHpfRes, kEnvAmt, kNumSmooth };

    void setSmootherTargets (const SynthParams& p) noexcept
    {
        const float t[kNumSmooth] = { p.osc1.level, p.osc2.level, p.osc1.shape, p.osc2.shape, p.osc1.pulseWidth,
                                      p.osc2.pulseWidth, p.subLevel, p.noiseLevel,
                                      static_cast<float> (std::log2 (std::max (p.lpfCutoffHz, 1.0f))), p.lpfResonance,
                                      static_cast<float> (std::log2 (std::max (p.hpfCutoffHz, 1.0f))), p.hpfResonance,
                                      p.lpfEnvAmount };
        for (int i = 0; i < kNumSmooth; ++i)
        {
            smooth[i].setTarget (t[i]);
            if (! smoothersPrimed)
                smooth[i].snap (t[i]);
        }
        smoothersPrimed = true;
    }

    float velocityGain() const noexcept { return 0.3f + 0.7f * velocity; }

    double sampleRate = 48000.0;
    VcoOscillator osc1, osc2;
    SubOscillator sub;
    LadderLowpass lpf;
    SvfHighpass hpf;
    AdsrEnvelope filterEnv, ampEnv;
    Random noise;
    Smoother smooth[kNumSmooth];
    bool smoothersPrimed = false;
    double pendingSync = -1.0;
    int note = -1;
    float velocity = 0.0f;
    bool gate = false;
    uint64_t startedAt = 0;
};
} // namespace nocturne::dsp
