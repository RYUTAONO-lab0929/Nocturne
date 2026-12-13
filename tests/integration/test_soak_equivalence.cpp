// Integration test: the stress soak's JUCE-free copy of the audio path
// (soak::Chain, tools/stress/SoakRig.h) must produce exactly the output of
// NocturneProcessor for the same parameters and MIDI (NOC-QA-003, #64). If the
// processor's processBlock, handleMidi or parameter reading changes, this fails
// until the rig is brought back in step, so the soak keeps testing the real path.
//
// Parameter CCs and NRPNs (NOC-MIDI-001) are part of the stream. Nothing here
// runs a message loop, so the processor's message timer never fires and its
// received values stay pending (live, not yet in the APVTS); the rig likewise
// never calls deliverMidi(). Both then skip host writes to those parameters at
// the block start, the same rule on both sides.
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <vector>

#include "../../tools/stress/SoakRig.h"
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

/** One random MIDI event, as a JUCE message and as the rig's event. */
void randomEvent (soak::Rng& rng, int pos, juce::MidiBuffer& midi, std::vector<soak::Event>& ev)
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
            // stray data byte; channel 1 or 2 (each keeps its own NRPN selection).
            const int ch = rng.chance (0.8) ? 1 : 2;
            auto cc = [&] (int number, int value) {
                midi.addEvent (juce::MidiMessage::controllerEvent (ch, number, value), pos);
                ev.push_back ({ pos, E::controller, number, (float) value, ch });
            };
            const double u = rng.uniform();
            if (u < 0.35)
                cc (midi::kCcMap[(size_t) rng.intIn (0, (int) std::size (midi::kCcMap) - 1)].cc, v7);
            else if (u < 0.8)
            {
                const auto& m = midi::kNrpnMap[(size_t) rng.intIn (0, (int) std::size (midi::kNrpnMap) - 1)];
                const int v = rng.chance (0.2) ? rng.intIn (0, 16383) : rng.intIn (0, 300);
                cc (99, m.number >> 7);
                cc (98, m.number & 127);
                cc (6, v >> 7);
                cc (38, v & 127);
            }
            else if (u < 0.95)
                cc (rng.chance (0.5) ? 96 : 97, 0);
            else
                cc (38, v7);
            break;
        }
        default:
        {
            const int k = rng.intIn (0, 2);
            midi.addEvent (k == 0 ? juce::MidiMessage::allSoundOff (1)
                           : k == 1 ? juce::MidiMessage::controllerEvent (1, 121, 0) : juce::MidiMessage::allNotesOff (1), pos);
            ev.push_back ({ pos, k == 0 ? E::allSoundOff : k == 1 ? E::resetControllers : E::allNotesOff, 0, 0.0f, 1 });
            break;
        }
    }
}

bool keepAudible (std::size_t i)
{
    for (const char* id : { pid::osc1Level, pid::lpfCutoff, pid::aenvS, pid::aenvAmount, pid::masterVolume })
        if (i == *state::indexOf (id))
            return true;
    return false;
}

struct NoTap : soak::StageTap
{
    void stage (int, float*, float*, int) noexcept override {}
};

/** Returns the index of the first block whose output differs, or -1. */
int firstMismatch (double rate, int maxBlock, int channels, uint64_t seed)
{
    NocturneProcessor p;
    soak::Chain c;
    soak::Rng rng (seed);
    const auto learn = *state::indexOf (pid::chordLearn);
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        if (i != learn)
            setBoth (p, c, i, randomValue (rng, i));
    // Keep the patch audible (random values often close the filter or the VCA), so
    // equality is checked on real signal; every other parameter stays random.
    setBoth (p, c, *state::indexOf (pid::osc1Level), 110.0f);
    setBoth (p, c, *state::indexOf (pid::lpfCutoff), 140.0f);
    setBoth (p, c, *state::indexOf (pid::aenvS), 127.0f);
    setBoth (p, c, *state::indexOf (pid::aenvAmount), 127.0f);
    setBoth (p, c, *state::indexOf (pid::masterVolume), 0.8f);
    p.setPlayConfigDetails (0, channels, rate, maxBlock);
    p.prepareToPlay (rate, maxBlock);
    c.prepare (rate, maxBlock, channels == 1);

    NoTap tap;
    juce::AudioBuffer<float> buf (channels, maxBlock);
    double energy = 0.0;
    for (int b = 0; b < 400; ++b)
    {
        const int n = rng.chance (0.5) ? maxBlock : rng.intIn (1, maxBlock); // odd sizes included
        for (int k = rng.intIn (0, 3); k > 0; --k)
        {
            const auto i = (std::size_t) rng.intIn (0, (int) state::kParamCount - 1);
            if (state::kParams[i].automatable && ! keepAudible (i))
                setBoth (p, c, i, randomValue (rng, i));
        }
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
            p.setSequence (seq);
            c.loadSequence (seq);
        }
        juce::MidiBuffer midi;
        std::vector<soak::Event> ev;
        std::vector<int> pos;
        for (int k = rng.intIn (0, 4); k > 0; --k)
            pos.push_back (rng.intIn (0, n - 1));
        std::sort (pos.begin(), pos.end());
        for (int at : pos)
            randomEvent (rng, at, midi, ev);

        buf.setSize (channels, n, false, false, true);
        buf.clear();
        p.processBlock (buf, midi);
        {
            const bench::ScopedFlushToZero ftz; // as juce::ScopedNoDenormals in processBlock
            c.process (n, ev.data(), (int) ev.size(), dsp::HostClock::Transport {}, tap);
        }
        for (int ch = 0; ch < channels; ++ch)
        {
            const float* want = buf.getReadPointer (ch);
            const float* got = ch == 0 ? c.outLeft() : c.outRight();
            if (std::memcmp (want, got, sizeof (float) * (size_t) n) != 0)
                return b;
            for (int i = 0; i < n; ++i)
                energy += (double) want[i] * want[i];
        }
    }
    REQUIRE (energy > 1.0); // something was played, so equality means something
    // The CC / NRPN path ran: some parameters play a received value the host
    // side (APVTS / rig values) does not have yet.
    int received = 0;
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        received += p.getLiveValue (state::kParams[i].id) != p.getState().getRawParameterValue (state::kParams[i].id)->load() ? 1 : 0;
    REQUIRE (received >= 5);
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        REQUIRE (c.liveValue (i) == p.getLiveValue (state::kParams[i].id));
    REQUIRE (c.sequence() == p.getSequence()); // recordings and loads agree too
    return -1;
}
} // namespace

TEST_CASE ("Soak rig output is bit-identical to NocturneProcessor", "[plugin][soak]")
{
    JuceSession session;
    SECTION ("48 kHz, max block 128, stereo") { CHECK (firstMismatch (48000.0, 128, 2, 11) == -1); }
    SECTION ("96 kHz, max block 333, stereo") { CHECK (firstMismatch (96000.0, 333, 2, 12) == -1); }
    SECTION ("44.1 kHz, max block 64, mono bus") { CHECK (firstMismatch (44100.0, 64, 1, 13) == -1); }
}
