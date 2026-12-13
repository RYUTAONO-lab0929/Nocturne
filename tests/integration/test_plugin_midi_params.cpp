// Integration tests: CC / NRPN parameter receive in the plug-in (NOC-MIDI-001,
// #57). MIDI goes through processBlock: the audio thread plays the value from
// the event on (live values) and posts it lock-free; the message timer then
// writes the host parameter without a change gesture.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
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

/** The host parameter's value (what the host, editor and saved state see). */
float value (NocturneProcessor& p, const char* id) { return p.getState().getRawParameterValue (id)->load(); }

void prepare (NocturneProcessor& p, int blockSize = 256)
{
    p.setPlayConfigDetails (0, 2, 48000.0, blockSize);
    p.prepareToPlay (48000.0, blockSize);
}

using Cc = std::array<int, 3>; // channel, controller, value

/** One block carrying controller messages, one per sample from sample 0. */
void block (NocturneProcessor& p, const std::vector<Cc>& ccs)
{
    juce::AudioBuffer<float> buf (2, 256);
    buf.clear();
    juce::MidiBuffer midi;
    int pos = 0;
    for (const auto& c : ccs)
        midi.addEvent (juce::MidiMessage::controllerEvent (c[0], c[1], c[2]), pos++);
    p.processBlock (buf, midi);
}

std::vector<Cc> nrpn (int number, int v, int ch = 1)
{
    return { { ch, 99, number >> 7 }, { ch, 98, number & 127 }, { ch, 6, v >> 7 }, { ch, 38, v & 127 } };
}

/** The message timer's tick, as the message loop would run it. */
void tick (NocturneProcessor& p) { p.getMessageTimer().timerCallback(); }

/** Counts change gestures on one parameter. */
struct GestureCounter final : juce::AudioProcessorParameter::Listener
{
    int begins = 0, ends = 0, values = 0;
    void parameterValueChanged (int, float) override { ++values; }
    void parameterGestureChanged (int, bool starting) override { ++(starting ? begins : ends); }
};

/** Renders `total` samples in blocks of `blockSize`; events at absolute sample positions. */
std::vector<float> render (int blockSize, const std::vector<std::pair<int, juce::MidiMessage>>& events, int total)
{
    NocturneProcessor p;
    prepare (p, blockSize);
    std::vector<float> out;
    for (int start = 0; start < total; start += blockSize)
    {
        const int n = std::min (blockSize, total - start);
        juce::AudioBuffer<float> buf (2, n);
        buf.clear();
        juce::MidiBuffer midi;
        for (const auto& [at, m] : events)
            if (at >= start && at < start + n)
                midi.addEvent (m, at - start);
        p.processBlock (buf, midi);
        out.insert (out.end(), buf.getReadPointer (0), buf.getReadPointer (0) + n);
    }
    return out;
}

double rms (const std::vector<float>& x, std::size_t from, std::size_t to)
{
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += (double) x[i] * x[i];
    return std::sqrt (s / (double) (to - from));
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
        CHECK (p.getLiveValue (m.paramId) == spec.max); // the sound has it at once
        tick (p);
        CHECK (value (p, m.paramId) == spec.max); // the host after the timer
        block (p, { { 1, m.cc, 0 } });
        CHECK (p.getLiveValue (m.paramId) == spec.min);
        tick (p);
        CHECK (value (p, m.paramId) == spec.min);
    }
}

TEST_CASE ("Plug-in: the message timer delivers received values to the host", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    CHECK (p.getMessageTimer().isTimerRunning());
    block (p, { { 1, 69, 42 } });
    CHECK (value (p, pid::osc1Level) != 42.0f); // not yet: the message thread writes it
    tick (p);                                    // no manual applyMidiParameterChanges()
    CHECK (value (p, pid::osc1Level) == 42.0f);
    auto* prm = p.getState().getParameter (pid::osc1Level);
    CHECK (prm->convertFrom0to1 (prm->getValue()) == 42.0f); // the parameter object, not only the raw value
}

TEST_CASE ("Plug-in: NRPN through processBlock, 14-bit, clamp and ignore", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);

    block (p, nrpn (46, 200)); // LPF resonance 0-255: needs the MSB
    CHECK (p.getLiveValue (pid::lpfRes) == 200.0f);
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
    CHECK (p.getLiveValue (pid::lpfCutoff) == 50.0f);
}

TEST_CASE ("Plug-in: a burst keeps the newest value and steps add up before the write", "[plugin][midi]")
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
    block (p, { { 1, 96, 0 } }); // a later block, still before the timer
    p.applyMidiParameterChanges();
    CHECK (value (p, pid::fxAMix) == 42.0f);
}

TEST_CASE ("Plug-in: received values play without a message loop", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    // No timer tick and no applyMidiParameterChanges() anywhere below.
    block (p, { { 1, 102, 0 } }); // LPF cutoff to 0
    block (p, {});
    const float low = p.getEngine().getParams().lpfCutoffHz;
    block (p, nrpn (45, 164)); // and back to the top
    const float high = p.getEngine().getParams().lpfCutoffHz;
    CHECK (high > low * 100.0f);
    CHECK (value (p, pid::lpfCutoff) != 0.0f); // the host parameter was never written

    // The sound follows: a held note through a closed vs an open filter.
    const std::vector<std::pair<int, juce::MidiMessage>> closed = {
        { 0, juce::MidiMessage::controllerEvent (1, 102, 0) }, { 0, juce::MidiMessage::noteOn (1, 48, 1.0f) }
    };
    const std::vector<std::pair<int, juce::MidiMessage>> open = {
        { 0, juce::MidiMessage::controllerEvent (1, 102, 127) }, { 0, juce::MidiMessage::noteOn (1, 48, 1.0f) }
    };
    const auto a = render (256, closed, 9600);
    const auto b = render (256, open, 9600);
    CHECK (rms (b, 4800, 9600) > 4.0 * rms (a, 4800, 9600));
}

TEST_CASE ("Plug-in: the same MIDI clip renders the same at any block size", "[plugin][midi]")
{
    JuceSession session;
    // Voice parameters change at the event's sample, so the block size does
    // not matter (distortion and effects take values per block: kept off here).
    std::vector<std::pair<int, juce::MidiMessage>> clip = {
        { 0, juce::MidiMessage::noteOn (1, 48, 1.0f) },
        { 0, juce::MidiMessage::noteOn (1, 55, 0.8f) },
    };
    int at = 37;
    for (int v = 127; v >= 0; v -= 9, at += 211) // a cutoff sweep, off any block grid
        clip.push_back ({ at, juce::MidiMessage::controllerEvent (1, 102, v) });
    for (int step = 0; step < 6; ++step, at += 173) // NRPN osc 1 level, one message at a time
        for (const auto& c : nrpn (2, 20 * step))
            clip.push_back ({ at++, juce::MidiMessage::controllerEvent (c[0], c[1], c[2]) });
    const int total = at + 2000;
    const auto a = render (64, clip, total);
    const auto b = render (500, clip, total);
    const auto c = render (1024, clip, total);
    REQUIRE (a.size() == b.size());
    REQUIRE (a.size() == c.size());
    float maxDiff = 0.0f;
    for (std::size_t i = 0; i < a.size(); ++i)
        maxDiff = std::max ({ maxDiff, std::abs (a[i] - b[i]), std::abs (a[i] - c[i]) });
    CHECK (maxDiff < 1.0e-6f);
    CHECK (rms (a, 0, a.size()) > 1.0e-3); // and it is not silence
}

TEST_CASE ("Plug-in: MIDI-driven writes open no gesture and keep the user's", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    auto* prm = p.getState().getParameter (pid::osc1Level);
    GestureCounter g;
    prm->addListener (&g);

    block (p, { { 1, 69, 30 } });
    tick (p);
    CHECK (g.values == 1);
    CHECK (g.begins == 0);
    CHECK (g.ends == 0);

    // The user is dragging the same knob: MIDI writes must not end that touch.
    prm->beginChangeGesture();
    block (p, { { 1, 69, 31 } });
    tick (p);
    block (p, { { 1, 69, 32 } });
    tick (p);
    CHECK (g.begins == 1);
    CHECK (g.ends == 0);
    CHECK (value (p, pid::osc1Level) == 32.0f);
    prm->endChangeGesture();
    CHECK (g.ends == 1);
    prm->removeListener (&g);
}

TEST_CASE ("Plug-in: a host change wins over an earlier MIDI value", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    block (p, { { 1, 69, 30 } });
    tick (p);
    auto* prm = p.getState().getParameter (pid::osc1Level);
    prm->setValueNotifyingHost (prm->convertTo0to1 (90.0f)); // automation / editor
    block (p, {});
    CHECK (p.getLiveValue (pid::osc1Level) == 90.0f);
}

TEST_CASE ("Plug-in: a state restore wins over received values", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    const float def = state::defaultValue ((size_t) midi::paramIndex (pid::osc1Level));
    juce::MemoryBlock saved;
    p.getStateInformation (saved);
    block (p, { { 1, 69, 5 } }); // not delivered: the restore must drop it
    CHECK (p.getLiveValue (pid::osc1Level) == 5.0f);
    p.setStateInformation (saved.getData(), (int) saved.getSize());
    CHECK (p.applyMidiParameterChanges() == 0);
    CHECK (value (p, pid::osc1Level) == def);
    block (p, {});
    CHECK (p.getLiveValue (pid::osc1Level) == def); // the host value did not change, the sound still returns
}

TEST_CASE ("Plug-in: a pending MIDI value wins over a host write made before the timer", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    block (p, { { 1, 69, 30 } }); // no tick: the value is pending
    auto* prm = p.getState().getParameter (pid::osc1Level);
    prm->setValueNotifyingHost (prm->convertTo0to1 (90.0f));
    block (p, {});
    CHECK (p.getLiveValue (pid::osc1Level) == 30.0f);
    tick (p); // the timer writes the MIDI value into the host
    CHECK (value (p, pid::osc1Level) == 30.0f);
    block (p, {});
    CHECK (p.getLiveValue (pid::osc1Level) == 30.0f);
}

TEST_CASE ("Plug-in: effects and pitch-bend range take a mid-block value in the same block", "[plugin][midi]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    block (p, {});
    const float before = p.getEffects().getSlot (0).mix;
    // Effect A mix (NRPN 120) to the top, sent from sample 10 on.
    juce::AudioBuffer<float> buf (2, 256);
    buf.clear();
    juce::MidiBuffer midi;
    int pos = 10;
    for (const auto& c : nrpn (120, 127))
        midi.addEvent (juce::MidiMessage::controllerEvent (c[0], c[1], c[2]), pos++);
    p.processBlock (buf, midi);
    const float after = p.getEffects().getSlot (0).mix; // this block's value, no tick
    CHECK (after != before);
    block (p, {});
    CHECK (p.getEffects().getSlot (0).mix == after); // already final, not one block late

    // Pitch wheel held up, then NRPN 31 = 12 in the same block: the bend follows at once.
    std::vector<Cc> seq = nrpn (31, 12);
    juce::MidiBuffer wheel;
    wheel.addEvent (juce::MidiMessage::pitchWheel (1, 16383), 0);
    int at = 1;
    for (const auto& c : seq)
        wheel.addEvent (juce::MidiMessage::controllerEvent (c[0], c[1], c[2]), at++);
    buf.clear();
    p.processBlock (buf, wheel);
    CHECK (p.getEngine().getParams().pitchBendSemis > 11.9f);
}
