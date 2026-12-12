// Integration test: the processor reports the LPF's fixed latency (NOC-DSP-LPF-002 part 2b).
#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include "plugin/PluginProcessor.h"

using namespace nocturne;

TEST_CASE ("The processor reports the voice LPF latency to the host, and its audio really is that late", "[plugin][latency]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        NocturneProcessor p;
        p.prepareToPlay (sr, 256);
        CHECK (p.getLatencySamples() == 47);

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
            if (first < 0 && v > 1e-2f)
                first = i;
            if (i < 47 - 4)
                before = std::max (before, v);
        }
        CAPTURE (sr, first, before);
        CHECK (first >= 47 - 4);
        CHECK (first <= 47 + 8);
        CHECK (before < 1e-3f);
        p.releaseResources();
    }
}
