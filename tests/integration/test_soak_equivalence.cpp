// Integration test: the stress soak's JUCE-free copy of the audio path
// (soak::Chain, tools/stress/SoakRig.h) must produce exactly the output of
// NocturneProcessor for the same parameters and MIDI (NOC-QA-003, #64). If the
// processor's processBlock, handleMidi or parameter reading changes, this fails
// until the rig is brought back in step, so the soak keeps testing the real path.
//
// Parameter CCs and NRPNs (NOC-MIDI-001) are part of the stream, on random
// channels (ParamReceiver keeps an NRPN selection per channel), and so are the
// sequence-data NRPNs (169 length, 256-1023 steps, #205). Nothing here
// runs a message loop, so the processor's message timer never fires by itself:
// at random block boundaries the test does its job on both sides
// (applyMidiParameterChanges / deliverMidi) and requires the host values (APVTS
// raw values / rig values) to match bit for bit. Between deliveries received
// values stay pending and host writes to them are skipped; after a delivery a
// host write to a delivered parameter (often back to its old value) must reach
// the sound again (#194).
//
// A host play head (#192) feeds both sides the same transport: tempo (out of
// range included, which the clock clamps), PPQ position, play / stop, locates,
// missing fields, a head with no position and no head at all. So the tempo-
// synced paths (host clock, arpeggiator, sequencer, LFO sync, the effects'
// clock) are compared too. Halfway through, both are prepared again at a new
// sample rate and maximum block size, as a host does.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "../../tools/stress/SoakRig.h"
#include "dsp/sequencing/HostClock.h"
#include "plugin/PluginProcessor.h"

using namespace nocturne;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

/** Sets a parameter through the APVTS, then copies the value the processor will read into the rig. */
void setBoth (NocturneProcessor& p, soak::Chain& c, std::size_t i, float v)
{
    auto* param = p.getState().getParameter (state::kParams[i].id);
    param->setValueNotifyingHost (param->convertTo0to1 (v));
    c.values[i] = p.getState().getRawParameterValue (state::kParams[i].id)->load();
}

float randomValue (soak::Rng& rng, std::size_t i)
{
    const auto& s = state::kParams[i];
    const double u = rng.uniform();
    return u < 0.15 ? s.min : u < 0.3 ? s.max : (float) rng.range (s.min, s.max);
}

/** A channel's NRPN selection as the stream left it (ParamReceiver's state). */
struct NrpnSelection
{
    bool selected = false;
    int number = 0, dataMsb = 0;
};
using Selections = std::array<NrpnSelection, 16>;

/** One random MIDI event, as a JUCE message and as the rig's event. */
void randomEvent (soak::Rng& rng, int pos, juce::MidiBuffer& midi, std::vector<soak::Event>& ev, Selections& selection,
                  const soak::StreamDomain& rows)
{
    using E = soak::Event;
    const int note = rng.intIn (30, 90), v7 = rng.intIn (0, 127);
    switch (rng.intIn (0, 12))
    {
        case 0: case 1: case 2:
        {
            const auto m = juce::MidiMessage::noteOn (1, note, (juce::uint8) v7);
            midi.addEvent (m, pos);
            ev.push_back ({ pos, E::noteOn, note, m.getFloatVelocity() }); // as handleMidi reads it
        }
            break;
        case 3: case 4:
            midi.addEvent (juce::MidiMessage::noteOff (1, note), pos);
            ev.push_back ({ pos, E::noteOff, note, 0.0f });
            break;
        case 5:
        {
            const int w = rng.intIn (0, 16383);
            midi.addEvent (juce::MidiMessage::pitchWheel (1, w), pos);
            ev.push_back ({ pos, E::pitchWheel, 0, static_cast<float> ((w - 8192) / 8192.0) });
            break;
        }
        case 6:
            midi.addEvent (juce::MidiMessage::controllerEvent (1, 1, v7), pos);
            ev.push_back ({ pos, E::modWheel, 0, static_cast<float> (v7) / 127.0f });
            break;
        case 7:
            midi.addEvent (juce::MidiMessage::channelPressureChange (1, v7), pos);
            ev.push_back ({ pos, E::pressure, 0, static_cast<float> (v7) / 127.0f });
            break;
        case 8:
            midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, v7), pos);
            ev.push_back ({ pos, v7 >= 64 ? E::sustainOn : E::sustainOff, 0, 0.0f });
            break;
        case 10: case 11: case 12:
        {
            // Parameter MIDI: a documented CC, a 14-bit NRPN, a data step or a
            // stray data byte, on any channel (each keeps its own NRPN selection;
            // MPE is off, so every channel reaches the receiver). Channel 1 half
            // the time, so selections are often reused.
            const int ch = rng.chance (0.5) ? 1 : rng.intIn (2, 16);
            auto cc = [&] (int number, int value) {
                midi.addEvent (juce::MidiMessage::controllerEvent (ch, number, value), pos);
                ev.push_back ({ pos, E::controller, number, (float) value, ch });
            };
            const double u = rng.uniform();
            if (u < 0.35)
                cc (midi::kCcMap[rows.cc.draw (rng)].cc, v7); // the main stream's rows (#261)
            else if (u < 0.8)
            {
                const auto& m = midi::kNrpnMap[rows.nrpn.draw (rng)];
                const int v = rng.chance (0.2) ? rng.intIn (0, 16383) : rng.intIn (0, 300);
                cc (99, m.number >> 7);
                cc (98, m.number & 127);
                cc (6, v >> 7);
                cc (38, v & 127);
                selection[(size_t) (ch - 1)] = { true, m.number, v >> 7 };
            }
            else if (u < 0.95)
                cc (rng.chance (0.5) ? 96 : 97, 0);
            else
                cc (38, v7);
            break;
        }
        default:
        {
            // Any channel: with MPE off they act on every channel; Reset All
            // Controllers also clears that channel's NRPN selection.
            const int k = rng.intIn (0, 2), ch = rng.chance (0.5) ? 1 : rng.intIn (2, 16);
            midi.addEvent (k == 0 ? juce::MidiMessage::allSoundOff (ch)
                           : k == 1 ? juce::MidiMessage::controllerEvent (ch, 121, 0) : juce::MidiMessage::allNotesOff (ch), pos);
            ev.push_back ({ pos, k == 0 ? E::allSoundOff : k == 1 ? E::resetControllers : E::allNotesOff, 0, 0.0f, ch });
            if (k == 1)
                selection[(size_t) (ch - 1)] = {}; // CC 121 clears the NRPN selection
            break;
        }
    }
}

/** An NRPN (99, 98, 6, 38) on channel ch at pos, then the channel's selection
    as the main stream left it (or the null number), so the main stream's
    later data steps and stray data bytes act as before. */
void nrpnThenRestore (int ch, int number, int v, int pos, juce::MidiBuffer& midi, std::vector<soak::Event>& ev,
                      const Selections& selection)
{
    auto cc = [&] (int cn, int value) {
        midi.addEvent (juce::MidiMessage::controllerEvent (ch, cn, value), pos);
        ev.push_back ({ pos, soak::Event::controller, cn, (float) value, ch });
    };
    cc (99, number >> 7);
    cc (98, number & 127);
    cc (6, v >> 7);
    cc (38, v & 127);
    const auto& was = selection[(size_t) (ch - 1)];
    cc (99, was.selected ? was.number >> 7 : 127);
    cc (98, was.selected ? was.number & 127 : 127);
    if (was.selected)
        cc (6, was.dataMsb);
}

/** Sequence data (169 length, 256-1023 steps, #205) from its own random
    stream, at the block's last sample after the other events. */
void sequenceNrpn (soak::Rng& seqRng, int pos, juce::MidiBuffer& midi, std::vector<soak::Event>& ev, const Selections& selection)
{
    const int ch = seqRng.chance (0.5) ? 1 : seqRng.intIn (2, 16);
    const int pick = seqRng.intIn (0, 800);
    const int number = pick >= 768 ? midi::kSeqLengthNrpn : midi::kSeqStepFirstNrpn + pick;
    // Mostly in range (lengths 0-63, notes, velocities), sometimes far beyond (the clamps).
    const int v = seqRng.chance (0.1) ? seqRng.intIn (0, 16383) : seqRng.intIn (0, number == midi::kSeqLengthNrpn ? 70 : 130);
    nrpnThenRestore (ch, number, v, pos, midi, ev, selection);
}

/** A parameter CC or NRPN for a parameter appended after the stream domain
    (#261), from the side stream, at the block's last sample (an NRPN puts the
    channel's selection back, as sequenceNrpn). `rows` is not empty. */
void appendedMidi (soak::Rng& sideRng, int pos, juce::MidiBuffer& midi, std::vector<soak::Event>& ev,
                   const Selections& selection, const soak::StreamDomain& rows)
{
    const int ch = sideRng.chance (0.5) ? 1 : sideRng.intIn (2, 16);
    if (rows.nrpn.empty() || (! rows.cc.empty() && sideRng.chance (0.4)))
    {
        const int number = midi::kCcMap[rows.cc.draw (sideRng)].cc, v7 = sideRng.intIn (0, 127);
        midi.addEvent (juce::MidiMessage::controllerEvent (ch, number, v7), pos);
        ev.push_back ({ pos, soak::Event::controller, number, (float) v7, ch });
        return;
    }
    const auto& m = midi::kNrpnMap[rows.nrpn.draw (sideRng)];
    const int v = sideRng.chance (0.2) ? sideRng.intIn (0, 16383) : sideRng.intIn (0, 300);
    nrpnThenRestore (ch, m.number, v, pos, midi, ev, selection);
}

/** Variations of the run that change only the random stream or pin a setting
    (#250): the committed sections use none; the sweep below uses them all. */
struct Variant
{
    bool lfoSyncOff = false; // LFO sync held off, so the parameter stream shifts
    // Clock Value held at this index in the first forced sequencer window (9: 32nd
    // notes, 6: 16th notes; negative: not held). Holding it draws no random
    // numbers. The sweep holds 32nd notes, and 16th notes only for a seed whose
    // 32nd-note run plays exactly its plain run (#253: seed 10 until #260
    // shifted the stream; no seed since).
    float clockPin = -1.0f;
    bool floors = true;      // the per-path floors, measured for the committed seeds only
    // A forced window just after the re-prepare (blocks 200-279), so the second
    // half is audible too (#256): the sequencer, or the arpeggiator with the
    // sequencer off. Draws no random numbers.
    enum class Window { none, sequencer, arpeggiator };
    Window postWindow = Window::none;
    // #261: this parameter is treated as appended after the stream domain (as
    // if its index were soak::kStreamParamCount or later): the main stream
    // never draws it, the side stream does. With sideOff the side stream
    // writes nothing, as if the parameter did not exist yet. The appended-
    // parameter test compares the two.
    int appended = -1;
    bool sideOff = false;
};

/** What a run played, for the sweep's liveness and variant checks (#253). */
struct RunStats
{
    /** A block is audible when its output peak is above this (-80 dBFS). */
    static constexpr float kAudiblePeak = 1.0e-4f;
    double energy = 0.0;
    int audibleBlocks = 0;
    int audibleAfter = 0; // of them, from the re-prepare at block 200 on (#256)
    std::uint64_t outputHash = 14695981039346656037ull; // FNV-1a over the output's bits
    // The per-path counts (the floors' inputs), and the side stream's writes (#261).
    int pendingBlocks = 0, deliveries = 0, deliveredValues = 0, resyncs = 0;
    int arpBlocks = 0, seqBlocks = 0, lfoBlocks = 0, delayBlocks = 0, transportChanges = 0, headlessBlocks = 0, seqNrpns = 0;
    int sideWrites = 0, sideMidi = 0, sideResyncs = 0;
};

bool keepAudible (std::size_t i, const Variant& v)
{
    if (v.lfoSyncOff && i == *state::indexOf (pid::lfoSync))
        return true;
    for (const char* id : { pid::osc1Level, pid::lpfCutoff, pid::aenvS, pid::aenvAmount, pid::masterVolume })
        if (i == *state::indexOf (id))
            return true;
    return false;
}

/** Effect A held as a tempo-synced delay, so the effects' clock is compared.
    Only the effects read fx::Clock's tempo (and of them only the delays); the
    arpeggiator, sequencer and LFO sync follow the HostClock itself, which every
    section compares. Random values rarely line a synced delay up. */
constexpr const char* kSyncedDelayA[] = { pid::fxOn, pid::fxAType, pid::fxASync, pid::fxAMix };

bool keepSyncedDelay (std::size_t i)
{
    for (const char* id : kSyncedDelayA)
        if (i == *state::indexOf (id))
            return true;
    return false;
}

/** A float at full precision and as its bits, so a failure shows an ulp difference. */
std::string exact (float x)
{
    char text[48];
    std::snprintf (text, sizeof text, "%.9g (0x%08x)", (double) x, (unsigned) std::bit_cast<std::uint32_t> (x));
    return text;
}

/** The host's play head. The rig gets the transport processBlock builds from
    it: a missing head or position leaves dsp::HostClock::Transport at its
    defaults, a missing tempo or PPQ leaves that field at its default. */
struct TestHead final : juce::AudioPlayHead
{
    juce::Optional<PositionInfo> getPosition() const override
    {
        if (! reports)
            return {};
        PositionInfo pos;
        if (t.hasTempo)
            pos.setBpm (t.bpm);
        if (t.hasPosition)
            pos.setPpqPosition (t.ppq);
        pos.setIsPlaying (t.playing);
        return pos;
    }

    dsp::HostClock::Transport seen (bool attached) const noexcept
    {
        dsp::HostClock::Transport out;
        if (! attached || ! reports)
            return out;
        if (t.hasTempo)
        {
            out.hasTempo = true;
            out.bpm = t.bpm;
        }
        if (t.hasPosition)
        {
            out.hasPosition = true;
            out.ppq = t.ppq;
        }
        out.playing = t.playing;
        return out;
    }

    /** A host change: tempo, play state, a locate, a missing field (as SoakRig's randomTransport). */
    void randomise (soak::Rng& rng) noexcept
    {
        t.hasTempo = rng.chance (0.85);
        t.bpm = rng.chance (0.1) ? (rng.chance (0.5) ? 5.0 : 1000.0) : rng.range (30.0, 250.0); // out of range: clamped
        t.hasPosition = rng.chance (0.85);
        t.playing = rng.chance (0.75);
        if (rng.chance (0.5))
            t.ppq = rng.range (0.0, 1.0e4); // a loop or locate
    }

    void advance (int n, double rate) noexcept
    {
        if (t.playing)
            t.ppq += n / rate * t.bpm / 60.0;
    }

    bool reports = true; // false: getPosition() returns nothing this block
    dsp::HostClock::Transport t { true, 97.0, true, 0.0, true };
};

struct NoTap : soak::StageTap
{
    void stage (int, float*, float*, int) noexcept override {}
};

/** Returns the index of the first block whose output differs, or -1. At block
    200 both sides are prepared again at rate2 / maxBlock2. */
int firstMismatch (double rate, int maxBlock, int channels, uint64_t seed, double rate2, int maxBlock2, bool holdDelay,
                   const Variant& variant = {}, RunStats* stats = nullptr)
{
    NocturneProcessor p;
    soak::Chain c;
    soak::Rng rng (seed);
    // #261: the main stream draws parameters (values, host writes, CC and NRPN
    // rows) from the stream domain only, so appending a parameter does not
    // shift it or any count below. Appended parameters get theirs from the
    // side stream, to both sides as well. With none appended (kParamCount ==
    // kStreamParamCount) the side stream writes nothing and the run is as
    // before #261.
    soak::Rng sideRng (seed ^ 0x261a99e4d3ull);
    auto inMain = [&] (std::size_t i) { return i < soak::kStreamParamCount && (int) i != variant.appended; };
    auto inSide = [&] (std::size_t i) { return ! inMain (i) && ! variant.sideOff; };
    const auto mainDomain = soak::streamDomain (inMain), sideDomain = soak::streamDomain (inSide);
    RunStats run;
    const auto learn = *state::indexOf (pid::chordLearn);
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        if (i != learn && (inMain (i) || inSide (i)))
            setBoth (p, c, i, randomValue (inMain (i) ? rng : sideRng, i));
    // Keep the patch audible (random values often close the filter or the VCA), so
    // equality is checked on real signal; every other parameter stays random.
    setBoth (p, c, *state::indexOf (pid::osc1Level), 110.0f);
    setBoth (p, c, *state::indexOf (pid::lpfCutoff), 140.0f);
    setBoth (p, c, *state::indexOf (pid::aenvS), 127.0f);
    setBoth (p, c, *state::indexOf (pid::aenvAmount), 127.0f);
    setBoth (p, c, *state::indexOf (pid::masterVolume), 0.8f);
    if (variant.lfoSyncOff)
        setBoth (p, c, *state::indexOf (pid::lfoSync), 0.0f);
    if (holdDelay)
    {
        setBoth (p, c, *state::indexOf (pid::fxOn), 1.0f);
        setBoth (p, c, *state::indexOf (pid::fxAType), (float) dsp::fx::Type::ddl);
        setBoth (p, c, *state::indexOf (pid::fxASync), 1.0f);
        setBoth (p, c, *state::indexOf (pid::fxAMix), 100.0f);
    }
    p.setPlayConfigDetails (0, channels, rate, maxBlock);
    p.prepareToPlay (rate, maxBlock);
    c.prepare (rate, maxBlock, channels == 1);

    // The transport has its own random stream, so its changes do not shift the
    // parameter and MIDI stream.
    TestHead head;
    soak::Rng transportRng (seed ^ 0x7e3a9c15u);
    // Sequence-data NRPNs too (#205), for the same reason.
    soak::Rng seqRng (seed ^ 0x5e90da7au);
    Selections selection {};
    int seqNrpns = 0;
    bool attached = true;
    p.setPlayHead (&head);
    int headlessBlocks = 0, transportChanges = 0;
    // Blocks played at a host tempo the internal clock does not have, per path
    // that follows it (what plays: the live values).
    int arpBlocks = 0, seqBlocks = 0, lfoBlocks = 0, delayBlocks = 0;
    auto live = [&] (const char* id) { return c.liveValue (*state::indexOf (id)); };
    auto on = [&] (const char* id) { return live (id) >= 0.5f; };
    auto syncedDelay = [&] (const char* type, const char* sync) {
        const int t = (int) std::lround (live (type));
        return on (sync) && (t == (int) dsp::fx::Type::bbd || t == (int) dsp::fx::Type::ddl);
    };
    // Blocks 120-199: the sequencer plays a pattern of notes at 250 BPM up to
    // the re-prepare at block 200, so its state there is not the reset one and
    // both prepares must reset it (a rig that skips seq.reset() fails).
    constexpr int kSeqFrom = 120;
    // With Variant::postWindow (the sweep), blocks 200-279 are forced too
    // (#256), so the half after the re-prepare is audible in every run: the
    // head attached and playing at 250 BPM, located at block 200 to the next
    // beat so the first step sounds at once (the 192 kHz / 64 setup's second
    // half lasts about 50 ms, less than two 32nd notes at 250 BPM), and the
    // patch held audible (kPostWindowPatch: MIDI and host writes often leave it
    // silent, with a closed HPF, a slow amp attack or sustain 0).
    // - Window::sequencer: the sequencer plays on from the state the prepare
    //   left. The pattern is not loaded again: a load resets the position and
    //   would hide a prepare that skips seq.reset().
    // - Window::arpeggiator (the LFO-sync-off variant): Arp on, Sequencer off,
    //   and key 60 pressed at block 200, so the arpeggiator runs from the state
    //   the prepare left. A prepare that skips arp.reset() fails 7 of the 72
    //   runs, against 1 with the sequencer window in every variant (the
    //   sequencer excludes the arpeggiator) and none in the committed
    //   sections. The cost is in seq.reset() kills: 29 runs, against 43 with
    //   the sequencer window in every variant and 10 with no second window.
    // None of it draws random numbers; the committed sections do not use it.
    constexpr int kPostSeqTo = 280;
    constexpr std::pair<const char*, float> kPostWindowPatch[] = {
        { pid::osc1Level, 110.0f }, { pid::lpfCutoff, 140.0f },   { pid::aenvS, 127.0f },     { pid::aenvAmount, 127.0f },
        { pid::masterVolume, 0.8f }, { pid::aenvA, 0.0f },        { pid::hpfCutoff, 0.0f },
    };

    NoTap tap;
    juce::AudioBuffer<float> buf (channels, std::max (maxBlock, maxBlock2));
    auto& energy = run.energy;

    std::array<std::atomic<float>*, state::kParamCount> raw {};
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        raw[i] = p.getState().getRawParameterValue (state::kParams[i].id);
    auto hostsAgree = [&] {
        for (std::size_t i = 0; i < state::kParamCount; ++i)
            if (std::bit_cast<std::uint32_t> (c.values[i]) != std::bit_cast<std::uint32_t> (raw[i]->load()))
                return false;
        return true;
    };
    // Parameters a delivery changed, with their host value before it: a later
    // host write puts that value back (the resync after delivery).
    std::vector<std::size_t> delivered, sideDelivered;
    std::array<float, state::kParamCount> beforeDelivery {};
    int deliveries = 0, deliveredValues = 0, resyncs = 0, pendingBlocks = 0;
    // The message timer on both sides; false when the counts or host values differ.
    auto deliverBoth = [&] {
        const auto before = c.values;
        int sidePending = 0; // appended parameters' values are not counted (#261)
        for (std::size_t i = 0; i < state::kParamCount; ++i)
            sidePending += ! inMain (i) && c.pending (i) ? 1 : 0;
        const int fromProcessor = p.applyMidiParameterChanges();
        const int fromRig = c.deliverMidi();
        if (fromProcessor != fromRig || ! hostsAgree())
            return false;
        ++deliveries;
        deliveredValues += fromRig - sidePending;
        for (std::size_t i = 0; i < state::kParamCount; ++i)
        {
            auto& list = inMain (i) ? delivered : sideDelivered; // appended ones resync from the side stream (#261)
            if (c.values[i] != before[i] && std::find (list.begin(), list.end(), i) == list.end())
            {
                list.push_back (i);
                beforeDelivery[i] = before[i];
            }
        }
        return true;
    };

    for (int b = 0; b < 400; ++b)
    {
        if (b == 200) // a host prepares again: new rate and maximum block, notes and tails cut
        {
            rate = rate2;
            maxBlock = maxBlock2;
            p.setPlayConfigDetails (0, channels, rate, maxBlock);
            p.prepareToPlay (rate, maxBlock);
            c.prepare (rate, maxBlock, channels == 1);
        }
        if (transportRng.chance (0.06))
        {
            head.randomise (transportRng);
            ++transportChanges;
        }
        if (transportRng.chance (0.03)) // the head disappears, or comes back
        {
            attached = ! attached;
            p.setPlayHead (attached ? &head : nullptr);
        }
        head.reports = ! transportRng.chance (0.03); // a host with no position this block
        const bool preWindow = b >= kSeqFrom && b < 200;
        const bool postWindow = variant.postWindow != Variant::Window::none && b >= 200 && b < kPostSeqTo;
        const bool postArp = postWindow && variant.postWindow == Variant::Window::arpeggiator;
        const bool forceSeq = preWindow || (postWindow && ! postArp);
        if (forceSeq || postArp) // playing at 250 BPM (the clock's maximum), head attached
        {
            head.t.hasTempo = head.t.hasPosition = head.t.playing = head.reports = true;
            head.t.bpm = 250.0;
            if (postWindow && b == 200)
                head.t.ppq = std::ceil (head.t.ppq); // a locate to the next beat
            if (! attached)
                p.setPlayHead (&head);
            attached = true;
        }
        const auto transport = head.seen (attached);
        headlessBlocks += attached && head.reports ? 0 : 1;
        if (transport.hasTempo && transport.playing && transport.bpm != dsp::HostClock::kDefaultBpm)
        {
            seqBlocks += on (pid::seqOn) ? 1 : 0;
            arpBlocks += on (pid::arpOn) && ! on (pid::seqOn) ? 1 : 0; // the sequencer excludes the arpeggiator
            lfoBlocks += on (pid::lfoSync) && live (pid::lfoInitialAmt) > 0.0f ? 1 : 0;
            delayBlocks += on (pid::fxOn) && (syncedDelay (pid::fxAType, pid::fxASync) || syncedDelay (pid::fxBType, pid::fxBSync)) ? 1 : 0;
        }

        const int n = rng.chance (0.5) ? maxBlock : rng.intIn (1, maxBlock); // odd sizes included
        // About every fourth block boundary, before or after this block's host writes.
        const bool deliver = rng.chance (0.25), deliverFirst = rng.chance (0.5);
        if (deliver && deliverFirst && ! deliverBoth())
            return b;
        for (int k = rng.intIn (0, 3); k > 0; --k)
        {
            const auto i = mainDomain.params.draw (rng);
            if (state::kParams[i].automatable && ! keepAudible (i, variant) && ! (holdDelay && keepSyncedDelay (i)))
                setBoth (p, c, i, randomValue (rng, i));
        }
        // Appended parameters (#261): host writes from the side stream.
        if (! sideDomain.params.empty() && sideRng.chance (0.25))
        {
            const auto i = sideDomain.params.draw (sideRng);
            if (state::kParams[i].automatable && ! keepAudible (i, variant) && ! (holdDelay && keepSyncedDelay (i)))
            {
                setBoth (p, c, i, randomValue (sideRng, i));
                ++run.sideWrites;
            }
        }
        // A host write to a parameter MIDI moved: usually back to its value
        // before the delivery (the processor's live value must follow it, as a
        // host value that "did not change" would not), else a random one.
        if (! delivered.empty() && rng.chance (0.3))
        {
            const auto at = (std::size_t) rng.intIn (0, (int) delivered.size() - 1);
            const auto i = delivered[at];
            delivered.erase (delivered.begin() + (std::ptrdiff_t) at);
            setBoth (p, c, i, rng.chance (0.7) ? beforeDelivery[i] : randomValue (rng, i));
            ++resyncs;
        }
        if (! sideDelivered.empty() && sideRng.chance (0.3)) // the same for appended parameters (#261)
        {
            const auto at = (std::size_t) sideRng.intIn (0, (int) sideDelivered.size() - 1);
            const auto i = sideDelivered[at];
            sideDelivered.erase (sideDelivered.begin() + (std::ptrdiff_t) at);
            setBoth (p, c, i, sideRng.chance (0.7) ? beforeDelivery[i] : randomValue (sideRng, i));
            ++run.sideResyncs;
        }
        if (deliver && ! deliverFirst && ! deliverBoth())
            return b;
        // The sequencer's actions (not automatable, so skipped above) and
        // sequence loads, on both sides (NOC-SEQ-002).
        if (rng.chance (0.1))
        {
            const char* ids[] = { pid::seqRecord, pid::seqRestTie, pid::seqStepBack, pid::seqOn };
            const auto i = *state::indexOf (ids[rng.intIn (0, 3)]);
            setBoth (p, c, i, c.values[i] >= 0.5f ? 0.0f : 1.0f);
        }
        if (rng.chance (0.03))
        {
            dsp::SeqPattern seq;
            seq.length = rng.intIn (1, 16);
            for (int s = 0; s < seq.length; ++s)
                if (rng.chance (0.25))
                    seq.steps[(size_t) s] = dsp::SeqStep::makeTie();
                else
                    for (int k = rng.intIn (0, 6); k > 0; --k)
                        seq.steps[(size_t) s].addNote (rng.intIn (30, 90), rng.intIn (1, 127));
            if (! forceSeq)
            {
                p.setSequence (seq);
                c.loadSequence (seq);
            }
        }
        if (forceSeq)
        {
            if (b == kSeqFrom)
            {
                dsp::SeqPattern seq;
                seq.length = 16;
                for (int s = 0; s < seq.length; ++s)
                    seq.steps[(size_t) s].addNote (48 + s, 100);
                p.setSequence (seq);
                c.loadSequence (seq);
            }
            for (const auto& [id, v] : { std::pair { pid::seqOn, 1.0f }, std::pair { pid::seqRecord, 0.0f } })
                if (c.values[*state::indexOf (id)] != v)
                    setBoth (p, c, *state::indexOf (id), v);
            if (preWindow && variant.clockPin >= 0.0f && c.values[*state::indexOf (pid::clockValue)] != variant.clockPin)
                setBoth (p, c, *state::indexOf (pid::clockValue), variant.clockPin);
        }
        if (postWindow) // a received value that is still pending wins until the next delivery
        {
            for (const auto& [id, v] : kPostWindowPatch)
                if (c.values[*state::indexOf (id)] != v)
                    setBoth (p, c, *state::indexOf (id), v);
            if (postArp)
                for (const auto& [id, v] : { std::pair { pid::arpOn, 1.0f }, std::pair { pid::seqOn, 0.0f } })
                    if (c.values[*state::indexOf (id)] != v)
                        setBoth (p, c, *state::indexOf (id), v);
        }
        juce::MidiBuffer midi;
        std::vector<soak::Event> ev;
        if (postArp && b == 200) // a key for the arpeggiator, before the block's random events
        {
            const auto m = juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100);
            midi.addEvent (m, 0);
            ev.push_back ({ 0, soak::Event::noteOn, 60, m.getFloatVelocity() });
        }
        std::vector<int> pos;
        for (int k = rng.intIn (0, 4); k > 0; --k)
            pos.push_back (rng.intIn (0, n - 1));
        std::sort (pos.begin(), pos.end());
        for (int at : pos)
            randomEvent (rng, at, midi, ev, selection, mainDomain);
        if (seqRng.chance (0.3))
        {
            sequenceNrpn (seqRng, n - 1, midi, ev, selection);
            ++seqNrpns;
        }
        if ((! sideDomain.cc.empty() || ! sideDomain.nrpn.empty()) && sideRng.chance (0.1))
        {
            appendedMidi (sideRng, n - 1, midi, ev, selection, sideDomain);
            ++run.sideMidi;
        }

        buf.setSize (channels, n, false, false, true);
        buf.clear();
        p.processBlock (buf, midi);
        {
            const bench::ScopedFlushToZero ftz; // as juce::ScopedNoDenormals in processBlock
            c.process (n, ev.data(), (int) ev.size(), transport, tap);
        }
        head.advance (n, rate);
        float peak = 0.0f;
        for (int ch = 0; ch < channels; ++ch)
        {
            const float* want = buf.getReadPointer (ch);
            const float* got = ch == 0 ? c.outLeft() : c.outRight();
            if (std::memcmp (want, got, sizeof (float) * (size_t) n) != 0)
                return b;
            for (int i = 0; i < n; ++i)
            {
                energy += (double) want[i] * want[i];
                peak = std::max (peak, std::abs (want[i]));
                run.outputHash = (run.outputHash ^ std::bit_cast<std::uint32_t> (want[i])) * 1099511628211ull;
            }
        }
        run.audibleBlocks += peak > RunStats::kAudiblePeak ? 1 : 0;
        run.audibleAfter += b >= 200 && peak > RunStats::kAudiblePeak ? 1 : 0;
        // Received values the host side (APVTS / rig values) does not have yet.
        for (std::size_t i = 0; i < state::kParamCount; ++i)
            if (inMain (i) && p.getLiveValue (state::kParams[i].id) != raw[i]->load())
            {
                ++pendingBlocks;
                break;
            }
    }
    if (variant.appended >= 0 && variant.sideOff) // not appended yet: no stream wrote it (#261)
    {
        const auto i = (std::size_t) variant.appended;
        REQUIRE (c.values[i] == state::defaults()[i]);
        REQUIRE (p.getLiveValue (state::kParams[i].id) == state::defaults()[i]);
    }
    run.pendingBlocks = pendingBlocks;
    run.deliveries = deliveries;
    run.deliveredValues = deliveredValues;
    run.resyncs = resyncs;
    run.arpBlocks = arpBlocks;
    run.seqBlocks = seqBlocks;
    run.lfoBlocks = lfoBlocks;
    run.delayBlocks = delayBlocks;
    run.transportChanges = transportChanges;
    run.headlessBlocks = headlessBlocks;
    run.seqNrpns = seqNrpns;
    if (stats != nullptr)
        *stats = run;
    if (! variant.floors)
    {
        // Something was played. Summed energy depends on a few loud notes (the
        // quietest of the sweep's 72 runs: 1.63, seed 11 with Clock Value
        // pinned (1.64 before #202's bpm in the side stream); 0.14 without
        // #256's second window), so the run must also be audible in many
        // blocks: at least 80 of the 400 in every run of the sweep (seed 20
        // with Clock Value pinned; 79 before bpm; 71 without the second
        // window); a run that is silent, or audible only now and then, fails
        // (#253). The energy floor is a backstop only.
        INFO ("audible blocks " << run.audibleBlocks << ", energy " << energy);
        REQUIRE (run.audibleBlocks >= 20);
        if (variant.postWindow != Variant::Window::none)
        {
            // Each half on its own (#256): a run silent from the re-prepare on,
            // or up to it, fails. Fewest over the sweep's 72 runs: 9 before
            // block 200 (seed 24, LFO sync held off) and 9 from it (seed 19,
            // plain; 0 in 3 runs without the second window), so a floor of 4
            // keeps a margin of 2.25x. An appended parameter no longer shifts
            // the stream (#261), but it can still move the output: re-measure
            // the audible floors if the output changes.
            INFO ("audible blocks before block 200 " << run.audibleBlocks - run.audibleAfter << ", from it " << run.audibleAfter);
            REQUIRE (run.audibleBlocks - run.audibleAfter >= 4);
            REQUIRE (run.audibleAfter >= 4);
        }
        REQUIRE (energy > 0.001);
        // The upper bound of the committed sections, which holds for every seed.
        CHECK (resyncs <= deliveredValues);
        for (std::size_t i = 0; i < state::kParamCount; ++i)
            REQUIRE (c.liveValue (i) == p.getLiveValue (state::kParams[i].id));
        REQUIRE (deliverBoth());
        REQUIRE (c.sequence() == p.getSequence());
        return -1;
    }
    REQUIRE (energy > 1.0); // something was played, so equality means something
    // Every path ran: values played while pending, deliveries that wrote
    // received values to the host, and host writes after a delivery. The seeds
    // above give at least 256 / 86 / 156 / 102 (248 / 101 / 155 / 105 before
    // arp_beat_sync, #202, shifted the parameter stream); these limits keep a margin
    // and still catch a path that runs several times less often (#243).
    // Re-measure the per-seed counts if the loop's RNG consumption changes.
    CHECK (pendingBlocks >= 100);
    CHECK (deliveries >= 80);
    CHECK (deliveredValues >= 80);
    CHECK (resyncs >= 50);
    // An upper bound that always holds, so an over-count fails too: each resync
    // takes a parameter that a delivery changed (counted in deliveredValues).
    CHECK (resyncs <= deliveredValues);
    // The play head path ran: tempo-synced blocks at a host tempo, host
    // changes, and blocks with no head or no position.
    INFO ("arp " << arpBlocks << ", seq " << seqBlocks << ", LFO sync " << lfoBlocks << ", synced delay " << delayBlocks
          << ", transport changes " << transportChanges << ", headless " << headlessBlocks);
    // Per path, with these seeds at least: arpeggiator 20, sequencer 127, LFO
    // sync 35, synced delay 157 (sections 1 and 2; 0 in section 3, where every
    // effect setting is random); transport changes 21, headless blocks 111
    // (before #202: 20, 107, 24, 32, 21, 111).
    // The limits keep a margin.
    CHECK (arpBlocks >= 10);
    CHECK (seqBlocks >= 50);
    CHECK (lfoBlocks >= 10);
    if (holdDelay)
        CHECK (delayBlocks >= 15);
    CHECK (transportChanges >= 10);
    CHECK (headlessBlocks >= 50);
    INFO ("sequence NRPNs " << seqNrpns);
    // Sequence-data NRPNs (#205), about 0.3 per block: 128 / 135 / 117 with these seeds.
    CHECK (seqNrpns >= 60);
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        REQUIRE (c.liveValue (i) == p.getLiveValue (state::kParams[i].id));
    REQUIRE (deliverBoth()); // what is still pending, then every host value agrees
    REQUIRE (c.sequence() == p.getSequence()); // recordings and loads agree too
    return -1;
}
} // namespace

TEST_CASE ("Soak rig output is bit-identical to NocturneProcessor", "[plugin][soak]")
{
    JuceSession session;
    // Effect A is a synced delay in the first two sections; in the third every effect setting is random.
    SECTION ("48 kHz, max block 128, then 44.1 kHz, 512; stereo") { CHECK (firstMismatch (48000.0, 128, 2, 11, 44100.0, 512, true) == -1); }
    SECTION ("96 kHz, max block 333, then 192 kHz, 64; stereo") { CHECK (firstMismatch (96000.0, 333, 2, 12, 192000.0, 64, true) == -1); }
    SECTION ("44.1 kHz, max block 64, then 176.4 kHz, 200; mono bus") { CHECK (firstMismatch (44100.0, 64, 1, 13, 176400.0, 200, false) == -1); }
}

TEST_CASE ("Soak main stream does not move when a parameter is appended (#261)", "[plugin][soak]")
{
    // The floors above were measured with kStreamParamCount parameters in the
    // main stream; raising it re-measures them (an owner decision), so it does
    // not follow kParamCount.
    STATIC_REQUIRE (soak::kStreamParamCount == 104);
    STATIC_REQUIRE (state::kParamCount >= soak::kStreamParamCount);
    // An appended parameter, simulated: Velocity Curve (NRPN 1041; no path
    // count reads it) is taken out of the main stream in both runs. Before it
    // is "appended" nothing writes it; after, the side stream does (initial
    // value, host writes and NRPNs, to both sides). Every count the floors
    // read must be the same, the output must differ (the side stream did
    // something), and the equivalence must hold in both.
    JuceSession session;
    struct Setup
    {
        double rate;
        int block, channels;
        uint64_t seed;
        double rate2;
        int block2;
        bool holdDelay;
    };
    constexpr Setup setups[] = { { 48000.0, 128, 2, 11, 44100.0, 512, true },
                                 { 96000.0, 333, 2, 12, 192000.0, 64, true },
                                 { 44100.0, 64, 1, 13, 176400.0, 200, false } };
    const auto velCurve = *state::indexOf (pid::velCurve);
    for (const auto& s : setups)
    {
        INFO ("seed " << s.seed);
        auto run = [&] (bool sideOff, RunStats& stats) {
            Variant v;
            v.floors = false;
            v.appended = (int) velCurve;
            v.sideOff = sideOff;
            return firstMismatch (s.rate, s.block, s.channels, s.seed, s.rate2, s.block2, s.holdDelay, v, &stats);
        };
        RunStats before, after;
        REQUIRE (run (true, before) == -1);
        REQUIRE (run (false, after) == -1);
        CHECK (before.sideWrites + before.sideMidi == 0);
        CHECK (after.sideWrites >= 20);
        CHECK (after.sideMidi >= 10);
        CHECK (after.sideResyncs >= 5);
        CHECK (after.outputHash != before.outputHash);
        CHECK (after.pendingBlocks == before.pendingBlocks);
        CHECK (after.deliveries == before.deliveries);
        CHECK (after.deliveredValues == before.deliveredValues);
        CHECK (after.resyncs == before.resyncs);
        CHECK (after.arpBlocks == before.arpBlocks);
        CHECK (after.seqBlocks == before.seqBlocks);
        CHECK (after.lfoBlocks == before.lfoBlocks);
        CHECK (after.delayBlocks == before.delayBlocks);
        CHECK (after.transportChanges == before.transportChanges);
        CHECK (after.headlessBlocks == before.headlessBlocks);
        CHECK (after.seqNrpns == before.seqNrpns);
    }
}

TEST_CASE ("Soak rig host write equals the APVTS after applyMidiParameterChanges", "[plugin][soak]")
{
    // soak::Chain::hostValueAfterWrite against the real parameters, for every
    // parameter: the write applyMidiParameterChanges makes (copied here, as no
    // MIDI is needed to call it) over old values far from, equal to and within
    // a few ulps of the new one, where the APVTS keeps the old value. The soak
    // workload above rarely reaches those cases (#194).
    JuceSession session;
    NocturneProcessor p;
    soak::Rng rng (21);
    int keptOld = 0, moved = 0;
    for (std::size_t i = 0; i < state::kParamCount; ++i)
    {
        auto* prm = p.getState().getParameter (state::kParams[i].id);
        auto* raw = p.getState().getRawParameterValue (state::kParams[i].id);
        const auto& s = state::kParams[i];
        auto write = [&] (float v) { prm->setValueNotifyingHost (prm->convertTo0to1 (v)); };
        for (int k = 0; k < 300; ++k)
        {
            // Received values: integers for discrete kinds, any in-range float otherwise.
            float v = k == 0 ? s.min : k == 1 ? s.max : (float) rng.range (s.min, s.max);
            if (s.kind != state::Kind::continuous)
                v = std::round (v);
            write (rng.chance (0.5) ? (float) rng.range (s.min, s.max) : v);
            if (rng.chance (0.5)) // the old value a few ulps from the new one
            {
                const float near = soak::Chain::hostValueAfterWrite (i, v, raw->load());
                float o = near;
                for (int u = rng.intIn (-3, 3); u != 0; u += u > 0 ? -1 : 1)
                    o = std::nextafter (o, u > 0 ? s.max : s.min);
                write (o);
            }
            const float old = raw->load();
            write (v);
            const float got = raw->load();
            INFO ("parameter " << s.id << ", v " << exact (v) << ", old " << exact (old) << ", got " << exact (got));
            REQUIRE (std::bit_cast<std::uint32_t> (got) == std::bit_cast<std::uint32_t> (soak::Chain::hostValueAfterWrite (i, v, old)));
            // The value the write stores when the keep-old rule does not apply
            // (an old value that is NaN is never approximatelyEqual to it).
            const float roundTrip = soak::Chain::hostValueAfterWrite (i, v, std::numeric_limits<float>::quiet_NaN());
            // The same value from a finite old value far from every range, so
            // the counter below cannot rest on the non-finite branch alone.
            REQUIRE (std::bit_cast<std::uint32_t> (roundTrip)
                     == std::bit_cast<std::uint32_t> (soak::Chain::hostValueAfterWrite (i, v, std::numeric_limits<float>::max())));
            keptOld += got == old && old != roundTrip ? 1 : 0; // the APVTS kept a different old value
            moved += got != v ? 1 : 0;
        }
    }
    // The approximatelyEqual branch ran: 925 times with seed 21, out of 1032
    // writes whose stored value is not v (with this seed no kept old value
    // equals v, so the count cannot exceed them; an inverted counter does).
    CHECK (keptOld >= 400);
    CHECK (keptOld <= moved);
    CHECK (moved >= 20); // values that do not survive the round trip exactly
}

TEST_CASE ("Soak rig follows the processor through CC 120 / 121 / 123 with the sustain pedal down (#250)", "[plugin][soak]")
{
    // #250: the rig left the pedal down at All Sound Off, where the processor
    // lifts it (#200); with the pedal down at CC 120 the two drifted apart at
    // the next released note, the sequencer's included. The random stream above
    // only reaches this with some seeds, so the case is spelled out here, for
    // each channel-mode message, with the sequencer off and playing.
    JuceSession session;
    const int code = GENERATE (120, 121, 123);
    const bool seqOn = GENERATE (false, true);
    INFO ("CC " << code << (seqOn ? ", sequencer playing" : ", sequencer off"));
    NocturneProcessor p;
    soak::Chain c;
    for (const auto& [id, v] : { std::pair { pid::osc1Level, 110.0f }, std::pair { pid::lpfCutoff, 140.0f },
                                 std::pair { pid::aenvS, 127.0f }, std::pair { pid::aenvAmount, 127.0f },
                                 std::pair { pid::masterVolume, 0.8f } })
        setBoth (p, c, *state::indexOf (id), v);
    if (seqOn)
    {
        dsp::SeqPattern seq;
        seq.length = 4;
        for (int s = 0; s < seq.length; ++s)
            seq.steps[(size_t) s].addNote (48 + 3 * s, 100);
        p.setSequence (seq);
        c.loadSequence (seq);
        setBoth (p, c, *state::indexOf (pid::seqOn), 1.0f);
    }
    constexpr double rate = 48000.0;
    constexpr int n = 256;
    p.setPlayConfigDetails (0, 2, rate, n);
    p.prepareToPlay (rate, n);
    c.prepare (rate, n, false);
    TestHead head; // playing at 97 BPM
    p.setPlayHead (&head);

    using E = soak::Event;
    const auto modeKind = code == 120 ? E::allSoundOff : code == 121 ? E::resetControllers : E::allNotesOff;
    struct Step
    {
        int block;
        E event;
    };
    const Step script[] = {
        { 0, { 10, E::sustainOn, 0, 0.0f } }, { 0, { 20, E::noteOn, 60, 100.0f / 127.0f } },
        { 2, { 5, E::noteOff, 60, 0.0f } },   { 4, { 100, modeKind, 0, 0.0f, 1 } },
        { 5, { 0, E::noteOn, 64, 100.0f / 127.0f } }, { 7, { 30, E::noteOff, 64, 0.0f } },
    };
    NoTap tap;
    juce::AudioBuffer<float> buf (2, n);
    int lowestAfterRelease = -2;
    for (int b = 0; b < 60; ++b)
    {
        juce::MidiBuffer midi;
        std::vector<soak::Event> ev;
        for (const auto& s : script)
            if (s.block == b)
            {
                const auto& e = s.event;
                ev.push_back (e);
                const auto v7 = (juce::uint8) std::lround (e.value * 127.0f);
                midi.addEvent (e.kind == E::sustainOn  ? juce::MidiMessage::controllerEvent (1, 64, 127)
                               : e.kind == E::noteOn   ? juce::MidiMessage::noteOn (1, e.note, v7)
                               : e.kind == E::noteOff  ? juce::MidiMessage::noteOff (1, e.note)
                                                       : juce::MidiMessage::controllerEvent (1, code, 0),
                               e.pos);
            }
        buf.clear();
        p.processBlock (buf, midi);
        {
            const bench::ScopedFlushToZero ftz;
            c.process (n, ev.data(), (int) ev.size(), head.seen (true), tap);
        }
        head.advance (n, rate);
        INFO ("block " << b);
        REQUIRE (std::memcmp (buf.getReadPointer (0), c.outLeft(), sizeof (float) * n) == 0);
        REQUIRE (std::memcmp (buf.getReadPointer (1), c.outRight(), sizeof (float) * n) == 0);
        if (b == 7)
            lowestAfterRelease = p.getEngine().lowestHeldNote();
    }
    // The case is the one that matters: the pedal is up after CC 120 / 121, so
    // the released key ends; after CC 123 it is still down and holds the key.
    // Only with the sequencer off: the sequencer's notes (48-57) are held in the
    // engine too and lie below the played keys, so at block 7 lowestHeldNote
    // would follow the pattern's step, not whether the pedal held key 64. With
    // the sequencer playing, the bit-for-bit comparison above still runs.
    if (! seqOn)
        CHECK (lowestAfterRelease == (code == 123 ? 64 : -1));
}

TEST_CASE ("Soak rig equivalence holds over a seed sweep (#250)", "[.][soak-sweep]")
{
    // Hidden from the default run (about 15 s); ctest runs it under the stress
    // label (stress.soak_equivalence_sweep). Every seed in each of the three
    // section setups (in turn), plain and with the two variants that found
    // #250: LFO sync held off (only the random stream shifts) and Clock Value
    // at 32nd notes in the forced sequencer window. Every run also has a
    // second forced window after the re-prepare (#256; the arpeggiator in the
    // LFO-sync-off variant, the sequencer in the others), so each half has an
    // audible-block floor of its own. The per-path floors are measured for the
    // committed seeds only, so here only the outputs, the live and host values,
    // the sequences and the liveness floors are checked.
    JuceSession session;
    struct Setup
    {
        double rate;
        int block, channels;
        double rate2;
        int block2;
        bool holdDelay;
    };
    constexpr Setup setups[] = { { 48000.0, 128, 2, 44100.0, 512, true },
                                 { 96000.0, 333, 2, 192000.0, 64, true },
                                 { 44100.0, 64, 1, 176400.0, 200, false } };
    using W = Variant::Window;
    constexpr Variant variants[] = { { false, -1.0f, false, W::sequencer }, { true, -1.0f, false, W::arpeggiator },
                                     { false, 9.0f, false, W::sequencer } };
    constexpr Variant clock16th { false, 6.0f, false, W::sequencer };
    constexpr std::uint64_t kSeeds = 24;
    int runs = 0, clockFallbacks = 0;
    for (std::uint64_t seed = 1; seed <= kSeeds; ++seed)
    {
        const auto& s = setups[seed % std::size (setups)];
        auto run = [&] (const Variant& variant, RunStats& stats) {
            return firstMismatch (s.rate, s.block, s.channels, seed, s.rate2, s.block2, s.holdDelay, variant, &stats);
        };
        RunStats plain;
        int plainResult = 0;
        for (std::size_t v = 0; v < std::size (variants); ++v)
        {
            INFO ("seed " << seed << ", setup " << seed % std::size (setups) << ", variant " << v);
            RunStats stats;
            int result = run (variants[v], stats);
            // Each variant plays something other than the plain run, or it adds
            // nothing (#253). Compared only when both runs matched throughout:
            // a mismatch leaves a partial hash.
            const bool compare = v > 0 && plainResult == -1 && result == -1;
            if (compare && variants[v].clockPin >= 0.0f && stats.outputHash == plain.outputHash)
            {
                // The seed already plays 32nd notes in the window (seed 10
                // before #260; none since): 16th notes instead, so the pin
                // changes the run.
                ++clockFallbacks;
                UNSCOPED_INFO ("seed " << seed << ": Clock Value variant at 16th notes");
                result = run (clock16th, stats);
            }
            CHECK (result == -1);
            if (v == 0)
            {
                plain = stats;
                plainResult = result;
            }
            else if (compare && result == -1)
                CHECK (stats.outputHash != plain.outputHash);
            ++runs;
        }
    }
    CHECK (runs == 72);
    // Most seeds keep 32nd notes, where #250 showed up (none falls back
    // since #260 shifted the stream; seed 10 did before). An upper bound only.
    CHECK (clockFallbacks <= 3);
}

TEST_CASE ("Soak rig follows the processor through CC 7, CC 74 and NRPN 167 (#193)", "[plugin][soak]")
{
    // The performance controllers reach the engine outside the parameter
    // path, so the rig mirrors them by hand; BPM (NRPN 167) is the bpm
    // parameter since #202, which the rig mirrors as the clock's internal tempo.
    // A random stream of notes, CC 7 / 74 (any channel) and BPM NRPNs, with a
    // play head that comes and goes and often reports no tempo (the BPM
    // parameter is the tempo then), the arpeggiator on so the tempo is heard. Kept
    // apart from the main soak stream above, so its seeds and floors stay as
    // measured.
    JuceSession session;
    const std::uint64_t seed = GENERATE (31u, 32u, 33u);
    const int channels = seed == 33u ? 1 : 2;
    INFO ("seed " << seed);
    NocturneProcessor p;
    soak::Chain c;
    for (const auto& [id, v] : { std::pair { pid::osc1Level, 110.0f }, std::pair { pid::lpfCutoff, 40.0f },
                                 std::pair { pid::aenvS, 127.0f }, std::pair { pid::aenvAmount, 127.0f },
                                 std::pair { pid::masterVolume, 0.8f }, std::pair { pid::arpOn, 1.0f },
                                 std::pair { pid::clockValue, 7.0f } })
        setBoth (p, c, *state::indexOf (id), v);
    constexpr double rate = 48000.0;
    constexpr int maxBlock = 256;
    p.setPlayConfigDetails (0, channels, rate, maxBlock);
    p.prepareToPlay (rate, maxBlock);
    c.prepare (rate, maxBlock, channels == 1);
    soak::Rng rng (seed);
    TestHead head;
    bool attached = true;
    p.setPlayHead (&head);
    NoTap tap;
    juce::AudioBuffer<float> buf (channels, maxBlock);
    int volumes = 0, brights = 0, bpms = 0, receivedTempoBlocks = 0;
    double energy = 0.0, lastBpm = dsp::HostClock::kDefaultBpm; // the bpm parameter's default
    using E = soak::Event;
    for (int b = 0; b < 600; ++b)
    {
        if (rng.chance (0.08))
        {
            head.randomise (rng);
            head.t.hasTempo = rng.chance (0.4); // often none: the received BPM rules
        }
        if (rng.chance (0.04))
        {
            attached = ! attached;
            p.setPlayHead (attached ? &head : nullptr);
        }
        const auto transport = head.seen (attached);
        const int n = rng.chance (0.5) ? maxBlock : rng.intIn (1, maxBlock);
        juce::MidiBuffer midi;
        std::vector<E> ev;
        std::vector<int> pos;
        for (int k = rng.intIn (0, 4); k > 0; --k)
            pos.push_back (rng.intIn (0, n - 1));
        std::sort (pos.begin(), pos.end());
        for (int at : pos)
        {
            const int ch = rng.chance (0.5) ? 1 : rng.intIn (2, 16);
            auto cc = [&] (int number, int value) {
                midi.addEvent (juce::MidiMessage::controllerEvent (ch, number, value), at);
                ev.push_back ({ at, E::controller, number, (float) value, ch });
            };
            const int note = rng.intIn (40, 80), v7 = rng.intIn (0, 127);
            switch (rng.intIn (0, 5))
            {
                case 0:
                {
                    const auto m = juce::MidiMessage::noteOn (1, note, (juce::uint8) std::max (1, v7));
                    midi.addEvent (m, at);
                    ev.push_back ({ at, E::noteOn, note, m.getFloatVelocity() });
                    break;
                }
                case 1:
                    midi.addEvent (juce::MidiMessage::noteOff (1, note), at);
                    ev.push_back ({ at, E::noteOff, note, 0.0f });
                    break;
                case 2:
                    cc (7, rng.chance (0.8) ? rng.intIn (60, 127) : v7); // mostly audible
                    ++volumes;
                    break;
                case 3:
                    cc (74, v7);
                    ++brights;
                    break;
                default:
                {
                    // BPM, in and beyond the printed 30-250
                    const int v = rng.chance (0.1) ? rng.intIn (0, 16383) : rng.intIn (20, 260);
                    cc (99, midi::kBpmNrpn >> 7);
                    cc (98, midi::kBpmNrpn & 127);
                    cc (6, v >> 7);
                    cc (38, v & 127);
                    ++bpms;
                    break;
                }
            }
        }
        buf.setSize (channels, n, false, false, true);
        buf.clear();
        p.processBlock (buf, midi);
        {
            const bench::ScopedFlushToZero ftz;
            c.process (n, ev.data(), (int) ev.size(), transport, tap);
        }
        head.advance (n, rate);
        // The block began with the BPM received before it: the tempo when the host reports none.
        REQUIRE (c.clockBpm() == p.getClock().getBpm());
        if (! transport.hasTempo)
        {
            ++receivedTempoBlocks;
            REQUIRE (p.getClock().getBpm() == lastBpm);
        }
        for (std::size_t i = 3; i < ev.size(); ++i) // the newest BPM this block (99, 98, 6, 38), clamped to 30-250
            if (ev[i].note == 38 && ev[i - 3].note == 99)
                lastBpm = std::clamp ((int) ev[i - 1].value * 128 + (int) ev[i].value, 30, 250);
        REQUIRE (p.getLiveValue (pid::bpm) == (float) lastBpm);
        INFO ("block " << b);
        for (int ch = 0; ch < channels; ++ch)
        {
            const float* want = buf.getReadPointer (ch);
            const float* got = ch == 0 ? c.outLeft() : c.outRight();
            REQUIRE (std::memcmp (want, got, sizeof (float) * (size_t) n) == 0);
            for (int i = 0; i < n; ++i)
                energy += (double) want[i] * want[i];
        }
        REQUIRE (c.getEngine().getMidiVolume() == p.getEngine().getMidiVolume());
        REQUIRE (c.getEngine().getBrightness() == p.getEngine().getBrightness());
    }
    p.setPlayHead (nullptr);
    INFO ("CC 7 " << volumes << ", CC 74 " << brights << ", BPM " << bpms << ", blocks at a received tempo " << receivedTempoBlocks);
    CHECK (energy > 1.0);
    CHECK (volumes >= 50);
    CHECK (brights >= 50);
    CHECK (bpms >= 100);
    CHECK (receivedTempoBlocks >= 50);
}

TEST_CASE ("Soak rig follows the processor through MIDI Start / Continue / Stop and NRPN 1088 / 170 / 171 (#205)", "[plugin][soak]")
{
    // The realtime messages press Play outside the CC / NRPN path, so the rig
    // mirrors them by hand (midi::applyRealtime). A random stream of notes,
    // Start / Continue / Stop, NRPN 1088 (Play), 170 / 171 (ignored) and 168,
    // with a play head that comes, goes, stops and locates, so Start meets
    // both a free-running and a host-following clock, with Play on and off.
    // Kept apart from the main soak stream, so its seeds and floors stay as
    // measured. It checks the rig's wiring only: a bug in the code both sides
    // share (midi::applyRealtime, Sequencer::restart) would match on both, so
    // the [seq][midi-transport] unit and [plugin][seq][midi] tests cover those.
    JuceSession session;
    const std::uint64_t seed = GENERATE (41u, 42u, 43u);
    const int channels = seed == 43u ? 1 : 2;
    INFO ("seed " << seed);
    NocturneProcessor p;
    soak::Chain c;
    for (const auto& [id, v] : { std::pair { pid::osc1Level, 110.0f }, std::pair { pid::lpfCutoff, 60.0f },
                                 std::pair { pid::aenvS, 127.0f }, std::pair { pid::aenvAmount, 127.0f },
                                 std::pair { pid::masterVolume, 0.8f }, std::pair { pid::clockValue, 7.0f } })
        setBoth (p, c, *state::indexOf (id), v);
    constexpr double rate = 48000.0;
    constexpr int maxBlock = 256;
    p.setPlayConfigDetails (0, channels, rate, maxBlock);
    p.prepareToPlay (rate, maxBlock);
    c.prepare (rate, maxBlock, channels == 1);
    dsp::SeqPattern seq;
    seq.length = 7;
    for (int s = 0; s < seq.length; ++s)
        if (s != 3)
            seq.steps[(size_t) s].addNote (50 + 3 * s, 90);
    p.setSequence (seq);
    c.loadSequence (seq);
    soak::Rng rng (seed);
    TestHead head;
    bool attached = true;
    p.setPlayHead (&head);
    NoTap tap;
    juce::AudioBuffer<float> buf (channels, maxBlock);
    int starts = 0, continues = 0, stops = 0, playNrpns = 0, modeNrpns = 0, restarts = 0, followingStarts = 0;
    double energy = 0.0;
    using E = soak::Event;
    const auto seqOn = *state::indexOf (pid::seqOn);
    for (int b = 0; b < 800; ++b)
    {
        if (rng.chance (0.05))
            head.randomise (rng);
        if (rng.chance (0.03))
        {
            attached = ! attached;
            p.setPlayHead (attached ? &head : nullptr);
        }
        const auto transport = head.seen (attached);
        const bool following = transport.playing && transport.hasPosition;
        const int n = rng.chance (0.5) ? maxBlock : rng.intIn (1, maxBlock);
        juce::MidiBuffer midi;
        std::vector<E> ev;
        std::vector<int> pos;
        for (int k = rng.intIn (0, 3); k > 0; --k)
            pos.push_back (rng.intIn (0, n - 1));
        std::sort (pos.begin(), pos.end());
        bool playOn = c.liveValue (seqOn) >= 0.5f; // before this block's messages
        for (int at : pos)
        {
            const int ch = rng.chance (0.5) ? 1 : rng.intIn (2, 16);
            auto nrpn = [&] (int number, int value) {
                for (auto [cc, v] : { std::pair { 99, number >> 7 }, { 98, number & 127 }, { 6, value >> 7 }, { 38, value & 127 } })
                {
                    midi.addEvent (juce::MidiMessage::controllerEvent (ch, cc, v), at);
                    ev.push_back ({ at, E::controller, cc, (float) v, ch });
                }
            };
            const int note = rng.intIn (40, 80);
            switch (rng.intIn (0, 7))
            {
                case 0:
                {
                    const auto m = juce::MidiMessage::noteOn (1, note, (juce::uint8) rng.intIn (1, 127));
                    midi.addEvent (m, at);
                    ev.push_back ({ at, E::noteOn, note, m.getFloatVelocity() });
                    break;
                }
                case 1:
                    midi.addEvent (juce::MidiMessage::noteOff (1, note), at);
                    ev.push_back ({ at, E::noteOff, note, 0.0f });
                    break;
                case 2:
                    midi.addEvent (juce::MidiMessage::midiStart(), at);
                    ev.push_back ({ at, E::midiStart, 0, 0.0f });
                    ++starts;
                    restarts += playOn && ! following ? 1 : 0;
                    followingStarts += following ? 1 : 0;
                    playOn = true;
                    break;
                case 3:
                    midi.addEvent (juce::MidiMessage::midiContinue(), at);
                    ev.push_back ({ at, E::midiContinue, 0, 0.0f });
                    ++continues;
                    playOn = true;
                    break;
                case 4:
                    midi.addEvent (juce::MidiMessage::midiStop(), at);
                    ev.push_back ({ at, E::midiStop, 0, 0.0f });
                    ++stops;
                    playOn = false;
                    break;
                case 5:
                {
                    const int v = rng.chance (0.2) ? rng.intIn (0, 16383) : rng.intIn (0, 1);
                    nrpn (rng.chance (0.7) ? 1088 : 168, v);
                    ++playNrpns;
                    playOn = v >= 1;
                    break;
                }
                default:
                    nrpn (rng.chance (0.5) ? 170 : 171, rng.chance (0.2) ? rng.intIn (0, 16383) : rng.intIn (0, 1));
                    ++modeNrpns;
                    break;
            }
        }
        buf.setSize (channels, n, false, false, true);
        buf.clear();
        p.processBlock (buf, midi);
        {
            const bench::ScopedFlushToZero ftz;
            c.process (n, ev.data(), (int) ev.size(), transport, tap);
        }
        head.advance (n, rate);
        INFO ("block " << b);
        for (int ch = 0; ch < channels; ++ch)
        {
            const float* want = buf.getReadPointer (ch);
            const float* got = ch == 0 ? c.outLeft() : c.outRight();
            REQUIRE (std::memcmp (want, got, sizeof (float) * (size_t) n) == 0);
            for (int i = 0; i < n; ++i)
                energy += (double) want[i] * want[i];
        }
        REQUIRE (c.liveValue (seqOn) == p.getLiveValue (pid::seqOn));
        REQUIRE (p.getLiveValue (pid::seqOn) == (playOn ? 1.0f : 0.0f));
        if (rng.chance (0.25))
        {
            REQUIRE (p.applyMidiParameterChanges() == c.deliverMidi());
            REQUIRE (c.values[seqOn] == p.getState().getRawParameterValue (pid::seqOn)->load());
        }
    }
    p.setPlayHead (nullptr);
    INFO ("Start " << starts << " (restarts " << restarts << ", following " << followingStarts << "), Continue " << continues
                   << ", Stop " << stops << ", Play NRPNs " << playNrpns << ", mode NRPNs " << modeNrpns);
    // Seeds 41 / 42 / 43 give at least: Start 140 (restarts 56, following
    // the host 43), Continue 108, Stop 131, Play NRPNs 148, mode NRPNs 282.
    // The floors keep a margin and still catch a path that stopped running.
    CHECK (energy > 1.0);
    CHECK (starts >= 60);
    CHECK (restarts >= 10);
    CHECK (followingStarts >= 10);
    CHECK (continues >= 60);
    CHECK (stops >= 60);
    CHECK (playNrpns >= 60);
    CHECK (modeNrpns >= 100);
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        REQUIRE (c.liveValue (i) == p.getLiveValue (state::kParams[i].id));
}
