// Nocturne engine — 6-voice polyphonic engine, JUCE-free.
#pragma once

#include <array>

#include "Voice.h"

namespace nocturne::dsp
{
class SynthEngine
{
public:
    static constexpr int kNumVoices = 6;

    void prepare (double sr, int maxBlockSize) noexcept
    {
        sampleRate = sr;
        maxBlock = maxBlockSize;
        for (int v = 0; v < kNumVoices; ++v)
            voices[(size_t) v].prepare (sr, 0x1234u + 7919u * (uint32_t) v);
        volume.reset (sr, 0.02, params.masterVolume);
        clock = 0;
        sustainDown = false;
        sustained.fill (false);
    }

    void setParams (const SynthParams& p) noexcept
    {
        params = p;
        volume.setTarget (p.masterVolume);
    }
    const SynthParams& getParams() const noexcept { return params; }

    void noteOn (int note, float velocity) noexcept
    {
        if (velocity <= 0.0f)
        {
            noteOff (note);
            return;
        }
        const int v = pickVoice (note);
        sustained[(size_t) v] = false;
        voices[(size_t) v].start (note, velocity, ++clock);
    }

    void noteOff (int note) noexcept
    {
        for (int v = 0; v < kNumVoices; ++v)
        {
            auto& voice = voices[(size_t) v];
            if (voice.isGateOn() && voice.getNote() == note)
            {
                if (sustainDown)
                    sustained[(size_t) v] = true;
                else
                    voice.release();
            }
        }
    }

    void setSustain (bool down) noexcept
    {
        sustainDown = down;
        if (! down)
            for (int v = 0; v < kNumVoices; ++v)
                if (sustained[(size_t) v])
                {
                    sustained[(size_t) v] = false;
                    voices[(size_t) v].release();
                }
    }

    void allNotesOff() noexcept
    {
        sustained.fill (false);
        for (auto& v : voices)
            if (v.isGateOn())
                v.release();
    }

    void allSoundOff() noexcept
    {
        sustained.fill (false);
        for (auto& v : voices)
            v.reset();
    }

    int activeVoiceCount() const noexcept
    {
        int c = 0;
        for (auto& v : voices)
            c += v.isActive() ? 1 : 0;
        return c;
    }
    const Voice& getVoice (int i) const noexcept { return voices[(size_t) i]; }

    /** Renders mono-summed voices into L and R (overwrites). n <= maxBlockSize is not required. */
    void render (float* left, float* right, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
            left[i] = 0.0f;
        for (auto& v : voices)
            v.render (params, left, n);
        for (int i = 0; i < n; ++i)
        {
            const float s = sanitize (left[i] * volume.next());
            left[i] = s;
            right[i] = s;
        }
    }

private:
    /** Voice allocation (baseline NOC-DSP-VOICE-001):
        1. a voice already playing this note (same-note retrigger),
        2. a free voice,
        3. the oldest released voice,
        4. the oldest held voice.
        Envelopes restart from their current level, so stealing does not click. */
    int pickVoice (int note) const noexcept
    {
        for (int v = 0; v < kNumVoices; ++v)
            if (voices[(size_t) v].isActive() && voices[(size_t) v].getNote() == note)
                return v;
        for (int v = 0; v < kNumVoices; ++v)
            if (! voices[(size_t) v].isActive())
                return v;
        int best = -1;
        for (int v = 0; v < kNumVoices; ++v)
            if (! voices[(size_t) v].isGateOn()
                && (best < 0 || voices[(size_t) v].getStartTime() < voices[(size_t) best].getStartTime()))
                best = v;
        if (best >= 0)
            return best;
        best = 0;
        for (int v = 1; v < kNumVoices; ++v)
            if (voices[(size_t) v].getStartTime() < voices[(size_t) best].getStartTime())
                best = v;
        return best;
    }

    double sampleRate = 48000.0;
    int maxBlock = 512;
    std::array<Voice, kNumVoices> voices;
    std::array<bool, kNumVoices> sustained {};
    SynthParams params;
    Smoother volume;
    uint64_t clock = 0;
    bool sustainDown = false;
};
} // namespace nocturne::dsp
