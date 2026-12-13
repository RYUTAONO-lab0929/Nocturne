// Integration tests: CC / NRPN parameter receive in the plug-in (NOC-MIDI-001,
// #57). MIDI goes through processBlock (audio thread, parsed and posted
// lock-free); applyMidiParameterChanges (message thread, the timer's job)
// writes the host parameters.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <utility>
#include <vector>

#include "midi/MidiParamMap.h"
#include "plugin/PluginProcessor.h"
#include "state/ParameterSchema.h"

using namespace nocturne;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

float value (NocturneProcessor& p, const char* id) { return p.getState().getRawParameterValue (id)->load(); }

void prepare (NocturneProcessor& p)
{
    p.setPlayConfigDetails (0, 2, 48000.0, 256);
    p.prepareToPlay (48000.0, 256);
}

/** One block carrying controller messages (channel, cc, value), spread over the block. */
void block (NocturneProcessor& p, const std::vector<std::array<int, 3>>& ccs)
{
    juce::AudioBuffer<float> buf (2, 256);
    buf.clear();
    juce::MidiBuffer midi;
    int pos = 0;
    for (const auto& c : ccs)
        midi.addEvent (juce::MidiMessage::controllerEvent (c[0], c[1], c[2]), pos++);
    p.processBlock (buf, midi);
}

std::vector<std::array<int, 3>> nrpn (int number, int v, int ch = 1)
{
    return { { ch, 99, number >> 7 }, { ch, 98, number & 127 }, { ch, 6, v >> 7 }, { ch, 38, v & 127 } };
}
} // namespace

TEST_CASE ("Plug-in: every mapped CC reaches its parameter", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    for (const auto& m : midi::kCcMap)
    {
        INFO ("CC " << m.cc << " -> " << m.paramId);
        const auto& spec = state::kParams[(size_t) midi::paramIndex (m.paramId)];
        block (p, { { 1, m.cc, 127 } });
        CHECK (p.applyMidiParameterChanges() == 1);
        CHECK (value (p, m.paramId) == spec.max);
        block (p, { { 1, m.cc, 0 } });
        CHECK (p.applyMidiParameterChanges() == 1);
        CHECK (value (p, m.paramId) == spec.min);
    }
}

TEST_CASE ("Plug-in: NRPN through processBlock, 14-bit, clamp and ignore", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);

    block (p, nrpn (46, 200)); // LPF resonance 0-255: needs the MSB
    CHECK (value (p, pid::lpfRes) != 200.0f); // not yet: the message thread writes it
    REQUIRE (p.applyMidiParameterChanges() == 1);
    CHECK (value (p, pid::lpfRes) == 200.0f);

    block (p, nrpn (31, 24)); // printed 0-24, clamps to 12 (REFERENCES #3)
    p.applyMidiParameterChanges();
    CHECK (value (p, pid::pbendRange) == 12.0f);

    block (p, nrpn (127, 13)); // FX B select full range (REFERENCES #1)
    p.applyMidiParameterChanges();
    CHECK (value (p, pid::fxBType) == 13.0f);

    block (p, nrpn (157, 6)); // unison mode 6 = Chord (REFERENCES #8)
    p.applyMidiParameterChanges();
    CHECK (value (p, pid::unisonMode) == 6.0f);

    block (p, nrpn (1041, 7)); // velocity curve 0-7 (REFERENCES #11)
    block (p, nrpn (1042, 7)); // aftertouch curve 0-7 (REFERENCES #5)
    CHECK (p.applyMidiParameterChanges() == 2);
    CHECK (value (p, pid::velCurve) == 7.0f);
    CHECK (value (p, pid::atCurve) == 7.0f);

    // Ignored: MIDI Clock / MIDI Out (REFERENCES #6), data entry with nothing
    // selected, data on another channel than the selection.
    block (p, nrpn (1027, 2));
    block (p, nrpn (1033, 1));
    block (p, { { 2, 6, 0 }, { 2, 38, 5 } });
    block (p, { { 3, 99, 0 }, { 3, 98, 45 }, { 4, 6, 0 }, { 4, 38, 9 } });
    CHECK (p.applyMidiParameterChanges() == 0);

    // CC 121 clears the channel's selection: later data entry is ignored.
    block (p, nrpn (45, 50));
    block (p, { { 1, 121, 0 }, { 1, 38, 60 } });
    p.applyMidiParameterChanges();
    CHECK (value (p, pid::lpfCutoff) == 50.0f);
}

TEST_CASE ("Plug-in: a burst keeps the newest value and increments add up before the write", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    block (p, { { 1, 69, 10 }, { 1, 69, 20 }, { 1, 69, 30 } });
    CHECK (p.applyMidiParameterChanges() == 1);
    CHECK (value (p, pid::osc1Level) == 30.0f);

    auto seq = nrpn (120, 40);
    seq.push_back ({ 1, 96, 0 });
    seq.push_back ({ 1, 96, 0 });
    seq.push_back ({ 1, 97, 0 });
    block (p, seq);
    p.applyMidiParameterChanges();
    CHECK (value (p, pid::fxAMix) == 41.0f);
}

TEST_CASE ("Plug-in: the received value reaches the sound engine", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    block (p, { { 1, 102, 0 } }); // LPF cutoff to 0
    p.applyMidiParameterChanges();
    block (p, {});
    const float low = p.getEngine().getParams().lpfCutoffHz;
    block (p, nrpn (45, 164)); // and back to the top
    p.applyMidiParameterChanges();
    block (p, {});
    const float high = p.getEngine().getParams().lpfCutoffHz;
    CHECK (high > low * 100.0f);
}

TEST_CASE ("Plug-in: a state restore drops values not yet written", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    juce::MemoryBlock saved;
    p.getStateInformation (saved);
    block (p, { { 1, 69, 5 } });
    p.setStateInformation (saved.getData(), (int) saved.getSize());
    CHECK (p.applyMidiParameterChanges() == 0);
    CHECK (value (p, pid::osc1Level) == state::defaultValue ((size_t) midi::paramIndex (pid::osc1Level)));
}
