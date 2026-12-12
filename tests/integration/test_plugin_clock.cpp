// Integration test: the processor feeds the host transport into its clock (NOC-CLOCK-001).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include "plugin/PluginProcessor.h"

using namespace nocturne;

namespace
{
struct FakeHead final : juce::AudioPlayHead
{
    juce::Optional<PositionInfo> getPosition() const override
    {
        if (! present)
            return {};
        PositionInfo p;
        if (hasBpm)
            p.setBpm (bpm);
        if (hasPpq)
            p.setPpqPosition (ppq);
        p.setIsPlaying (playing);
        return p;
    }
    bool present = true, hasBpm = true, hasPpq = true, playing = true;
    double bpm = 100.0, ppq = 0.0;
};

void processOneBlock (NocturneProcessor& p, int n)
{
    juce::AudioBuffer<float> buf (2, n);
    juce::MidiBuffer midi;
    p.processBlock (buf, midi);
}
} // namespace

TEST_CASE ("Processor clock follows the host play head", "[plugin][clock]")
{
    juce::ScopedJuceInitialiser_GUI init;
    NocturneProcessor p;
    p.setPlayConfigDetails (0, 2, 48000.0, 256);
    p.prepareToPlay (48000.0, 256);
    FakeHead head;
    p.setPlayHead (&head);

    head.ppq = 8.5;
    processOneBlock (p, 256);
    CHECK (p.getClock().isFollowingHost());
    CHECK (p.getClock().getBpm() == 100.0);
    CHECK (p.getClock().ppqAt (0) == 8.5);
    CHECK (p.getClock().ppqAt (256) == Catch::Approx (8.5 + 256 * 100.0 / (60.0 * 48000.0)));

    // Host stops: internal clock continues from where it was, at the last tempo.
    head.playing = false;
    head.ppq = 0.0;
    processOneBlock (p, 256);
    CHECK_FALSE (p.getClock().isFollowingHost());
    CHECK (p.getClock().ppqAt (0) == Catch::Approx (8.5 + 256 * 100.0 / (60.0 * 48000.0)));

    // Host without tempo or position (e.g. a plain standalone): free-running clock.
    head.hasBpm = head.hasPpq = false;
    head.playing = true;
    processOneBlock (p, 256);
    CHECK_FALSE (p.getClock().isFollowingHost());
    CHECK (p.getClock().getBpm() == 100.0);

    // No play head at all must not crash and keeps the clock running.
    p.setPlayHead (nullptr);
    const double before = p.getClock().ppqAt (256);
    processOneBlock (p, 256);
    CHECK (p.getClock().ppqAt (0) == Catch::Approx (before));
}

namespace
{
void setHw (NocturneProcessor& p, const char* id, float hardwareValue)
{
    for (auto* param : p.getParameters())
        if (auto* withId = dynamic_cast<juce::RangedAudioParameter*> (param); withId != nullptr && withId->paramID == id)
        {
            withId->setValueNotifyingHost (withId->convertTo0to1 (hardwareValue));
            return;
        }
    FAIL ("no parameter " << id);
}
} // namespace

TEST_CASE ("LFO Sync locks the LFO phase to the host position", "[plugin][clock][lfosync]")
{
    juce::ScopedJuceInitialiser_GUI init;
    NocturneProcessor p;
    p.setPlayConfigDetails (0, 2, 48000.0, 256);
    p.prepareToPlay (48000.0, 256);
    FakeHead head;
    head.bpm = 120.0;
    p.setPlayHead (&head);
    setHw (p, "lfo_sync", 1.0f);
    setHw (p, "lfo_freq", 108.0f); // quarter-note division
    const double rate = 120.0 / (60.0 * 48000.0);
    for (double start : { 3.25, 10.6, 0.0 }) // includes a jump back (loop)
    {
        head.ppq = start;
        processOneBlock (p, 256);
        const double last = start + 255 * rate;
        CHECK (p.getEngine().getLfoPhase() == Catch::Approx (last - std::floor (last)).margin (1e-9));
    }
    // Another division through the real parameter: 1/16 (period 0.25 quarter notes).
    setHw (p, "lfo_freq", 190.0f);
    head.ppq = 3.3;
    processOneBlock (p, 256);
    {
        const double cycles = (3.3 + 255 * rate) / 0.25;
        CHECK (p.getEngine().getLfoPhase() == Catch::Approx (cycles - std::floor (cycles)).margin (1e-9));
    }
    setHw (p, "lfo_freq", 108.0f);

    // Sync off: the LFO no longer follows the host position.
    setHw (p, "lfo_sync", 0.0f);
    head.ppq = 3.25;
    processOneBlock (p, 256);
    const double last = 3.25 + 255 * rate;
    CHECK (p.getEngine().getLfoPhase() != Catch::Approx (last - std::floor (last)).margin (1e-6));
}
