// Integration test: the processor reports the LPF's fixed latency (NOC-DSP-LPF-002 part 2b).
#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include "plugin/PluginProcessor.h"
#include "state/ParameterSchema.h"

using namespace nocturne;

namespace
{
void setParam (NocturneProcessor& p, const char* id, float value)
{
    auto* param = p.getState().getParameter (id);
    REQUIRE (param != nullptr);
    param->setValueNotifyingHost (param->convertTo0to1 (value));
}
} // namespace

TEST_CASE ("The processor reports the voice LPF latency to the host, and its audio really is that late", "[plugin][latency]")
{
    {
        NocturneProcessor fresh;
        CHECK (fresh.getLatencySamples() == 47); // before prepareToPlay: the 2x value
    }
    // NOC-DSP-OSC-006: 2x (47 samples) below 176.4 kHz, 1x (0) from it up.
    for (const double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        const int latency = sr < 176400.0 ? 47 : 0;
        NocturneProcessor p;
        setParam (p, pid::aenvA, 0.0f);     // fastest attack
        setParam (p, pid::lpfCutoff, 164.0f); // fully open
        p.prepareToPlay (sr, 256);
        CHECK (p.getLatencySamples() == latency);
        CHECK (dsp::NewtonLowpass::latencySamplesAt (sr) == latency);

        // A note at sample 0: the voices' first audible output arrives within
        // a few samples after the reported latency (the half-band's centre),
        // with only the pre-ringing before it.
        juce::AudioBuffer<float> buf (2, 256);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 0);
        buf.clear();
        p.processBlock (buf, midi);
        int first = -1;
        float before = 0.0f;
        for (int i = 0; i < 256; ++i)
        {
            const float v = std::abs (buf.getSample (0, i));
            // Thresholds relative to the voice level (the engine applies the bus gain).
            if (first < 0 && v > 1e-2f * dsp::SynthEngine::kVoiceBusGain)
                first = i;
            if (i < latency - 4)
                before = std::max (before, v);
        }
        CAPTURE (sr, first, before);
        CHECK (first >= latency - 4);
        CHECK (first <= latency + 8);
        CHECK (before < 1e-3f * dsp::SynthEngine::kVoiceBusGain);
        p.releaseResources();
    }
}

TEST_CASE ("The processor reports the new latency when the host changes the sample rate", "[plugin][latency]")
{
    // One instance, prepared again at another rate (NOC-DSP-OSC-006): 47 at
    // 48 kHz, 0 at 192 kHz, and back. The first output moves with it.
    NocturneProcessor p;
    setParam (p, pid::aenvA, 0.0f);
    setParam (p, pid::lpfCutoff, 164.0f);
    for (const double sr : { 48000.0, 192000.0, 48000.0 })
    {
        const int latency = sr < 176400.0 ? 47 : 0;
        p.prepareToPlay (sr, 256);
        CHECK (p.getLatencySamples() == latency);
        juce::AudioBuffer<float> buf (2, 256);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 0);
        buf.clear();
        p.processBlock (buf, midi);
        int first = -1;
        for (int i = 0; i < 256 && first < 0; ++i)
            if (std::abs (buf.getSample (0, i)) > 1e-2f * dsp::SynthEngine::kVoiceBusGain)
                first = i;
        CAPTURE (sr, first);
        CHECK (first >= latency - 4);
        CHECK (first <= latency + 8);
        juce::MidiBuffer off;
        off.addEvent (juce::MidiMessage::allNotesOff (1), 0);
        buf.clear();
        p.processBlock (buf, off);
        p.releaseResources();
    }
}
