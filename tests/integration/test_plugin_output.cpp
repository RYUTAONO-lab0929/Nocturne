// Integration tests: the plug-in's output stage is its last block, after the
// effects, on stereo and mono buses (NOC-DSP-VCA-001 part 2, HEADROOM.md).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "plugin/PluginProcessor.h"
#include "state/ParameterSchema.h"

using namespace nocturne;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

void setParam (NocturneProcessor& p, const char* id, float value)
{
    auto* param = p.getState().getParameter (id);
    REQUIRE (param != nullptr);
    param->setValueNotifyingHost (param->convertTo0to1 (value));
}

/** Renders `seconds` of the notes held at velocity 1; returns the whole output. */
juce::AudioBuffer<float> renderHeld (NocturneProcessor& p, int channels, const std::vector<int>& notes, int seconds,
                                     float velocity = 1.0f, int pressure = -1)
{
    p.setPlayConfigDetails (0, channels, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    const int blocks = 48000 * seconds / 512;
    juce::AudioBuffer<float> out (channels, blocks * 512);
    juce::AudioBuffer<float> buf (channels, 512);
    for (int b = 0; b < blocks; ++b)
    {
        juce::MidiBuffer midi;
        if (b == 0)
            for (const int n : notes)
                midi.addEvent (juce::MidiMessage::noteOn (1, n, velocity), 0);
        if (b == 0 && pressure >= 0)
            midi.addEvent (juce::MidiMessage::channelPressureChange (1, pressure), 0);
        buf.clear();
        p.processBlock (buf, midi);
        for (int ch = 0; ch < channels; ++ch)
            out.copyFrom (ch, b * 512, buf, ch, 0, 512);
    }
    p.releaseResources();
    return out;
}

/** Peak of one channel after a 0.2 s onset. */
float peakAfterOnset (const juce::AudioBuffer<float>& b, int ch)
{
    const int start = 9600;
    return b.getMagnitude (ch, start, b.getNumSamples() - start);
}

/** Test stand-in for an effect in slot A's Chorus position: L -> 3 L, R -> R / 2. */
struct Uneven final : dsp::fx::Processor
{
    void prepare (double, int) override {}
    void reset() noexcept override {}
    void process (float* l, float* r, int n, const dsp::fx::SlotParams&, const dsp::fx::Clock&) noexcept override
    {
        for (int i = 0; i < n; ++i)
        {
            l[i] *= 3.0f;
            r[i] *= 0.5f;
        }
    }
};

void allSourcesOpen (NocturneProcessor& p)
{
    for (const char* id : { pid::osc1Level, pid::osc2Level, pid::subLevel, pid::noiseLevel })
        setParam (p, id, 127.0f);
    setParam (p, pid::lpfCutoff, 164.0f);
    setParam (p, pid::aenvA, 0.0f);
}

const std::vector<int> kChord { 48, 52, 55, 60, 64, 67 }; // the reference chord's notes (not its saw patch)
} // namespace

TEST_CASE ("Plug-in output stays below full scale for the loudest known patch, stereo and mono", "[plugin][output]")
{
    // HEADROOM.md's HPF-resonance case (+14 dBFS at the engine output):
    // all sources at full level, pulse waves, LPF open, HPF ~100 Hz at full
    // resonance, Master Volume 1, effects off.
    JuceSession session;
    for (const int channels : { 2, 1 })
    {
        INFO ("channels " << channels);
        NocturneProcessor p;
        allSourcesOpen (p);
        setParam (p, pid::osc1Shape, 254.0f);
        setParam (p, pid::osc2Shape, 254.0f);
        setParam (p, pid::hpfCutoff, 72.0f); // 20 kHz * 2^((72 - 164) / 12) = ~99 Hz
        setParam (p, pid::hpfRes, 255.0f);
        setParam (p, pid::masterVolume, 1.0f);
        const auto out = renderHeld (p, channels, { 40, 41, 42, 43, 44, 45 }, 2);
        for (int ch = 0; ch < channels; ++ch)
        {
            const float peak = peakAfterOnset (out, ch);
            CAPTURE (ch, peak);
            CHECK (peak < 1.0f);
            CHECK (peak > 0.98f); // the input went far past the knee: the stage really worked
        }
    }
}

TEST_CASE ("Plug-in output stage runs after the effects, stereo and mono", "[plugin][output][fx]")
{
    // All sources open on the init patch (init oscillator shape, not
    // HEADROOM.md's saw reference; this patch is already at the knee at the
    // default Master 0.7), six notes at Master Volume 0.5: under the knee dry.
    // A test effect then lifts the left channel x3 (past full scale) and
    // halves the right. The stage must come after it: left (and the mono
    // fold, 1.75 x dry) end just under full scale; right stays equal to
    // half the dry signal within 1e-6.
    JuceSession session;
    for (const int channels : { 2, 1 })
    {
        INFO ("channels " << channels);
        NocturneProcessor dry, wet;
        wet.setEffectFactory ([] (dsp::fx::Type t) -> std::unique_ptr<dsp::fx::Processor> {
            return t == dsp::fx::Type::chorus ? std::make_unique<Uneven>() : nullptr;
        });
        for (auto* p : { &dry, &wet })
        {
            allSourcesOpen (*p);
            setParam (*p, pid::fxAType, 3.0f); // slot A Chorus position = the test effect
            setParam (*p, pid::fxAMix, 127.0f);
            setParam (*p, pid::masterVolume, 0.5f);
        }
        setParam (wet, pid::fxOn, 1.0f);
        const auto a = renderHeld (dry, channels, kChord, 2);
        const auto b = renderHeld (wet, channels, kChord, 2);
        const float dryPeak = peakAfterOnset (a, 0), wetPeak = peakAfterOnset (b, 0);
        CAPTURE (dryPeak, wetPeak);
        REQUIRE (dryPeak > 0.4f);                       // x1.75 or x3 is past the knee
        REQUIRE (dryPeak < dsp::OutputStage::kKnee);    // dry is untouched by the stage
        CHECK (wetPeak < 1.0f);
        CHECK (wetPeak > 0.98f);
        if (channels == 2)
        {
            // Right = dry / 2: under the knee, so the stage leaves it alone
            // (after the chain's 10 ms fade-in; same tolerance as test_plugin_fx.cpp).
            bool same = true;
            for (int i = 9600; i < a.getNumSamples(); ++i)
                same = same && std::abs (b.getSample (1, i) - 0.5f * a.getSample (1, i)) <= 1e-6f;
            CHECK (same);
        }
    }
}

TEST_CASE ("Plug-in Pan Spread places voices in the stereo output; one channel stays mono", "[plugin][output][pan]")
{
    // NOC-STEREO-001: one note (voice 0) at full spread is left only; distortion
    // and effects off, Master Volume low (under the output stage's knee).
    JuceSession session;
    NocturneProcessor p;
    setParam (p, pid::masterVolume, 0.3f);
    setParam (p, pid::panSpread, 127.0f);
    const auto out = renderHeld (p, 2, { 57 }, 1);
    const float leftPeak = peakAfterOnset (out, 0), rightPeak = peakAfterOnset (out, 1);
    CAPTURE (leftPeak, rightPeak);
    CHECK (leftPeak > 0.01f);
    CHECK (rightPeak == 0.0f);

    // Spread 0: both channels carry the same mono sum.
    NocturneProcessor centred;
    setParam (centred, pid::masterVolume, 0.3f);
    const auto c = renderHeld (centred, 2, { 57 }, 1);
    for (int i = 0; i < c.getNumSamples(); ++i)
        REQUIRE (c.getSample (0, i) == c.getSample (1, i));
    CHECK (peakAfterOnset (c, 0) == Catch::Approx (leftPeak).epsilon (1e-5)); // near side stays at unity

    // One output channel: spread is ignored, the mono sum is unchanged.
    NocturneProcessor mono;
    setParam (mono, pid::masterVolume, 0.3f);
    setParam (mono, pid::panSpread, 127.0f);
    const auto m = renderHeld (mono, 1, { 57 }, 1);
    for (int i = 0; i < m.getNumSamples(); ++i)
        REQUIRE (m.getSample (0, i) == c.getSample (0, i));
}

namespace
{
/** Frequency of channel 0 from upward zero crossings after the first 0.2 s. */
double zeroCrossingHz (const juce::AudioBuffer<float>& out)
{
    double first = -1.0, last = -1.0;
    int count = 0;
    for (int i = 9601; i < out.getNumSamples(); ++i)
    {
        const float a = out.getSample (0, i - 1), b = out.getSample (0, i);
        if (a < 0.0f && b >= 0.0f)
        {
            const double t = (double) (i - 1) + a / (double) (a - b);
            if (first < 0.0)
                first = t;
            else
                ++count;
            last = t;
        }
    }
    return count > 10 ? 48000.0 * count / (last - first) : 0.0;
}
} // namespace

TEST_CASE ("Plug-in Unison: a 1-voice unison plays only the newest key of a chord", "[plugin][output][unison]")
{
    // NOC-VOICE-002: the processor's MIDI reaches the engine's unison stack.
    // Notes 57 (220 Hz) then 64 (~329.6 Hz) in the same block: only 64 sounds.
    JuceSession session;
    NocturneProcessor p;
    setParam (p, pid::masterVolume, 0.3f);
    setParam (p, pid::unisonOn, 1.0f);
    setParam (p, pid::unisonMode, 0.0f); // 1 voice
    const auto out = renderHeld (p, 1, { 57, 64 }, 1);
    double first = -1.0, last = -1.0;
    int count = 0;
    for (int i = 9601; i < out.getNumSamples(); ++i)
    {
        const float a = out.getSample (0, i - 1), b = out.getSample (0, i);
        if (a < 0.0f && b >= 0.0f)
        {
            const double t = (double) (i - 1) + a / (double) (a - b);
            if (first < 0.0)
                first = t;
            else
                ++count;
            last = t;
        }
    }
    REQUIRE (count > 10);
    const double hz = 48000.0 * count / (last - first);
    CAPTURE (hz);
    CHECK (std::abs (hz - 329.63) < 1.0);
}

TEST_CASE ("Plug-in Key Mode: Low plays the lowest held key in unison", "[plugin][output][keymode]")
{
    // NOC-VOICE-004: 57 (220 Hz) then 64 in one block; Last Retrig (the
    // default) would play 64, Low plays 57.
    JuceSession session;
    NocturneProcessor p;
    setParam (p, pid::masterVolume, 0.3f);
    setParam (p, pid::unisonOn, 1.0f);
    setParam (p, pid::unisonMode, 0.0f); // 1 voice
    setParam (p, pid::keyMode, 0.0f);    // Low
    const double hz = zeroCrossingHz (renderHeld (p, 1, { 57, 64 }, 1));
    CAPTURE (hz);
    CHECK (std::abs (hz - 220.0) < 1.0);
}

TEST_CASE ("Master Volume sets the output level only: it does not drive the distortion", "[plugin][output][volume]")
{
    // NOC-DSP-VOL-001 (#150): Master Volume is at the outputs (OM p.15), after
    // the distortion. Halving it halves the output, sample for sample, with the
    // distortion at full: the harmonic content does not change. (Before, it sat
    // before the distortion, so at half volume the distortion was driven less.)
    JuceSession session;
    for (const int channels : { 2, 1 })
    {
        INFO ("channels " << channels);
        auto run = [channels] (float volume) {
            NocturneProcessor p;
            allSourcesOpen (p);
            setParam (p, pid::distortion, 127.0f);
            setParam (p, pid::masterVolume, volume);
            return renderHeld (p, channels, kChord, 1);
        };
        // Low levels: under the old order (volume before the distortion) the
        // difference check fails on its own (diff 0.49), not only the knee
        // precondition.
        const auto full = run (0.25f), half = run (0.125f);
        CHECK (peakAfterOnset (full, 0) < dsp::OutputStage::kKnee); // the output stage stays out of it
        CHECK (peakAfterOnset (full, 0) > 0.1f);
        float diff = 0.0f;
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < full.getNumSamples(); ++i)
                diff = std::max (diff, std::abs (half.getSample (ch, i) - 0.5f * full.getSample (ch, i)));
        CHECK (diff == 0.0f); // constant volume (no fade-in), x 0.5 is exact, both stages below the knee are the identity
    }
}

TEST_CASE ("Master Volume after the effects: a nonlinear effect sees the same drive at any volume", "[plugin][output][volume]")
{
    // An effect that saturates (stand-in: tanh of 4x the input) is driven the
    // same whatever the volume; the volume scales what comes out of it.
    struct Saturate final : dsp::fx::Processor
    {
        void prepare (double, int) override {}
        void reset() noexcept override {}
        void process (float* l, float* r, int n, const dsp::fx::SlotParams&, const dsp::fx::Clock&) noexcept override
        {
            for (int i = 0; i < n; ++i)
            {
                l[i] = 0.25f * std::tanh (4.0f * l[i]);
                r[i] = 0.25f * std::tanh (4.0f * r[i]);
            }
        }
    };
    JuceSession session;
    auto run = [] (float volume) {
        NocturneProcessor p;
        p.setEffectFactory ([] (dsp::fx::Type) -> std::unique_ptr<dsp::fx::Processor> { return std::make_unique<Saturate>(); });
        allSourcesOpen (p);
        setParam (p, pid::fxAType, 3.0f);
        setParam (p, pid::fxAMix, 127.0f);
        setParam (p, pid::fxOn, 1.0f);
        setParam (p, pid::masterVolume, volume);
        return renderHeld (p, 2, kChord, 1);
    };
    const auto a = run (1.0f), b = run (0.5f);
    CHECK (peakAfterOnset (a, 0) < dsp::OutputStage::kKnee);
    CHECK (peakAfterOnset (a, 0) > 0.1f);
    float diff = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < a.getNumSamples(); ++i)
            diff = std::max (diff, std::abs (b.getSample (ch, i) - 0.5f * a.getSample (ch, i)));
    CHECK (diff == 0.0f);
}

TEST_CASE ("Plug-in Stereo/Mono: Mono centres the voices whatever Pan Spread is", "[plugin][output][pan][stereomono]")
{
    // NOC-STEREO-001 part 2 (OM p.17): in global Mono the voices are centred
    // regardless of Pan Spread; the output is the centred mono sum, bit for bit.
    JuceSession session;
    NocturneProcessor monoSet, centred;
    for (auto* p : { &monoSet, &centred })
        setParam (*p, pid::masterVolume, 0.3f);
    setParam (monoSet, pid::panSpread, 127.0f);
    setParam (monoSet, pid::stereoMono, 1.0f);
    const auto m = renderHeld (monoSet, 2, { 57, 64 }, 1);
    const auto c = renderHeld (centred, 2, { 57, 64 }, 1);
    CHECK (peakAfterOnset (m, 1) > 0.01f); // the right channel is not silent (with spread it would hold only voice 1)
    bool same = true, lr = true;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < m.getNumSamples(); ++i)
            same = same && m.getSample (ch, i) == c.getSample (ch, i);
    for (int i = 0; i < m.getNumSamples(); ++i)
        lr = lr && m.getSample (0, i) == m.getSample (1, i);
    CHECK (same);
    CHECK (lr); // with the spread, voice 0 would be left only and voice 1 right only
}

TEST_CASE ("Plug-in velocity and aftertouch curves shape the MIDI input", "[plugin][output][curves]")
{
    // NOC-MOD-EXP-001 part 2 (#29): vel_curve (OM p.16) and at_curve (ADD p.5).
    // Curve 8 (index 7) is x^4 (INFERRED, U-VEL-1 / U-AT-1).
    JuceSession session;
    auto peakAt = [] (float velocity, float velCurve) {
        NocturneProcessor p;
        setParam (p, pid::masterVolume, 0.3f);
        setParam (p, pid::velCurve, velCurve);
        return peakAfterOnset (renderHeld (p, 2, { 57 }, 1, velocity), 0);
    };
    const float linear = peakAt (0.5f, 3.0f), hard = peakAt (0.5f, 7.0f);
    const float v = juce::MidiMessage::floatValueToMidiByte (0.5f) / 127.0f; // as the plug-in receives it
    CAPTURE (linear, hard, v);
    REQUIRE (linear > 0.01f);
    // The amp follows 0.3 + 0.7 v (docs/architecture/VCA.md): the ratio follows the curved velocity.
    CHECK (hard / linear == Catch::Approx ((0.3 + 0.7 * std::pow (v, 4.0)) / (0.3 + 0.7 * v)).epsilon (0.02));
    CHECK (peakAt (1.0f, 7.0f) == Catch::Approx (peakAt (1.0f, 3.0f)).epsilon (1e-6)); // full velocity: same

    // Aftertouch amount full, to the amp (adds to Amp Env Amount); pressure 64.
    auto atPeak = [] (float atCurve) {
        NocturneProcessor p;
        setParam (p, pid::masterVolume, 0.3f);
        setParam (p, pid::aenvAmount, 0.0f);
        setParam (p, pid::atAmount, 254.0f);
        setParam (p, pid::atAmp, 1.0f);
        setParam (p, pid::atCurve, atCurve);
        return peakAfterOnset (renderHeld (p, 2, { 57 }, 1, 1.0f, 64), 0);
    };
    const float atLinear = atPeak (3.0f), atHard = atPeak (7.0f);
    CAPTURE (atLinear, atHard);
    REQUIRE (atLinear > 0.01f);
    // Amp Env Amount 0: the level follows the pressure, (64/127)^4 against 64/127.
    const double pr = 64.0 / 127.0;
    CHECK (atHard / atLinear == Catch::Approx (std::pow (pr, 4.0) / pr).epsilon (0.05));
}
