// Integration test: the plug-in's last stage keeps a known +14 dBFS patch
// below full scale on both channels (NOC-DSP-VCA-001 part 2, HEADROOM.md).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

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

/** Peak per channel over 2 s (after 0.2 s) of a 6-note cluster 40-45. */
std::pair<float, float> clusterPeaks (NocturneProcessor& p)
{
    p.prepareToPlay (48000.0, 512);
    juce::AudioBuffer<float> buf (2, 512);
    float peakL = 0.0f, peakR = 0.0f;
    for (int b = 0; b < 48000 * 2 / 512; ++b)
    {
        juce::MidiBuffer midi;
        if (b == 0)
            for (int n = 40; n <= 45; ++n)
                midi.addEvent (juce::MidiMessage::noteOn (1, n, 1.0f), 0);
        buf.clear();
        p.processBlock (buf, midi);
        if (b >= 19)
            for (int i = 0; i < 512; ++i)
            {
                peakL = std::max (peakL, std::abs (buf.getSample (0, i)));
                peakR = std::max (peakR, std::abs (buf.getSample (1, i)));
            }
    }
    p.releaseResources();
    return { peakL, peakR };
}
} // namespace

TEST_CASE ("Plug-in output stays below full scale for the loudest known patch", "[plugin][output]")
{
    // HEADROOM.md's HPF-resonance case (+14 dBFS at the engine output):
    // all sources at full level, pulse waves, LPF open, HPF ~100 Hz at full
    // resonance, Master Volume 1, effects off.
    JuceSession session;
    NocturneProcessor p;
    for (const char* id : { pid::osc1Level, pid::osc2Level, pid::subLevel, pid::noiseLevel })
        setParam (p, id, 127.0f);
    setParam (p, pid::osc1Shape, 254.0f);
    setParam (p, pid::osc2Shape, 254.0f);
    setParam (p, pid::lpfCutoff, 164.0f);
    setParam (p, pid::hpfCutoff, 72.0f); // 20 kHz * 2^((72 - 164) / 12) = ~99 Hz
    setParam (p, pid::hpfRes, 255.0f);
    setParam (p, pid::aenvA, 0.0f);
    setParam (p, pid::masterVolume, 1.0f);
    const auto [l, r] = clusterPeaks (p);
    CAPTURE (l, r);
    CHECK (l < 1.0f);
    CHECK (r < 1.0f);
    // The stage really worked: the input went far past the knee.
    CHECK (l > 0.98f);
    CHECK (r > 0.98f);
}
