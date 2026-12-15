// Integration tests: the global MIDI settings, MIDI Channel and Param Rcv
// (#193 item 3; OM p.13-14). MIDI goes through processBlock; the settings live
// in the session state (MIDI element) and the editor's background menu, not in
// the parameters or presets (midi/MidiSettings.h).
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <utility>
#include <vector>

#include "gui/NocturneEditor.h"
#include "plugin/PluginProcessor.h"
#include "state/ParameterSchema.h"

using namespace nocturne;
using nocturne::gui::NocturneEditor;
using Mode = midi::ParamReceiver::Mode;

namespace
{
constexpr double kSr = 48000.0;
constexpr int kBlock = 256;

struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

void prepare (NocturneProcessor& p)
{
    p.setPlayConfigDetails (0, 2, kSr, kBlock);
    p.prepareToPlay (kSr, kBlock);
}

/** One block carrying `events`, one per sample from sample 0. */
void block (NocturneProcessor& p, const std::vector<juce::MidiMessage>& events = {})
{
    juce::AudioBuffer<float> buf (2, kBlock);
    buf.clear();
    juce::MidiBuffer midi;
    int pos = 0;
    for (const auto& m : events)
        midi.addEvent (m, pos++);
    p.processBlock (buf, midi);
}

juce::MidiMessage on (int ch, int note) { return juce::MidiMessage::noteOn (ch, note, (juce::uint8) 100); }
juce::MidiMessage cc (int ch, int n, int v) { return juce::MidiMessage::controllerEvent (ch, n, v); }

std::vector<juce::MidiMessage> nrpn (int ch, int number, int v)
{
    return { cc (ch, 99, number >> 7), cc (ch, 98, number & 127), cc (ch, 6, v >> 7), cc (ch, 38, v & 127) };
}

int gateOn (const NocturneProcessor& p)
{
    int c = 0;
    for (int v = 0; v < dsp::SynthEngine::kNumVoices; ++v)
        c += p.getEngine().getVoice (v).isGateOn() ? 1 : 0;
    return c;
}

void setParam (NocturneProcessor& p, const char* id, float v)
{
    auto* prm = p.getState().getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

void setChannel (NocturneProcessor& p, int ch)
{
    auto s = p.getMidiSettings();
    s.channel = ch;
    p.setMidiSettings (s);
}

void setRcv (NocturneProcessor& p, Mode m)
{
    auto s = p.getMidiSettings();
    s.paramRcv = m;
    p.setMidiSettings (s);
}
} // namespace

TEST_CASE ("Plug-in MIDI settings: the defaults are All channels and CC + NRPN", "[plugin][midi][settings]")
{
    JuceSession session;
    NocturneProcessor p;
    CHECK (p.getMidiSettings() == midi::MidiSettings {});
    CHECK (p.getMidiSettings().channel == midi::MidiSettings::kAllChannels);
    CHECK (p.getMidiSettings().paramRcv == Mode::all);
    prepare (p);
    block (p, { on (9, 60), cc (16, 102, 0) });
    CHECK (gateOn (p) == 1);
    CHECK (p.getLiveValue (pid::lpfCutoff) == 0.0f);
    block (p, nrpn (3, 46, 200)); // LPF resonance
    CHECK (p.getLiveValue (pid::lpfRes) == 200.0f);
}

TEST_CASE ("Plug-in MIDI settings: a set channel takes only its own messages", "[plugin][midi][settings]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    setChannel (p, 5);
    block (p);
    const float cutoff = p.getLiveValue (pid::lpfCutoff), res = p.getLiveValue (pid::lpfRes);

    // Notes, parameter CCs, NRPNs and learned CCs on another channel: nothing.
    p.getMidiLearn().assign (20, (int) *state::indexOf (pid::noiseLevel));
    const float noise = p.getLiveValue (pid::noiseLevel);
    std::vector<juce::MidiMessage> other { on (1, 60), on (16, 64), cc (4, 102, 0), cc (6, 20, 127) };
    for (const auto& m : nrpn (6, 46, 7))
        other.push_back (m);
    block (p, other);
    CHECK (gateOn (p) == 0);
    CHECK (p.getLiveValue (pid::lpfCutoff) == cutoff);
    CHECK (p.getLiveValue (pid::lpfRes) == res);
    CHECK (p.getLiveValue (pid::noiseLevel) == noise);

    // The same on channel 5: all of it.
    std::vector<juce::MidiMessage> own { on (5, 60), cc (5, 102, 0), cc (5, 20, 127) };
    for (const auto& m : nrpn (5, 46, 7))
        own.push_back (m);
    block (p, own);
    CHECK (gateOn (p) == 1);
    CHECK (p.getLiveValue (pid::lpfCutoff) == 0.0f);
    CHECK (p.getLiveValue (pid::lpfRes) == 7.0f);
    CHECK (p.getLiveValue (pid::noiseLevel) == 127.0f);

    // Back to All: every channel again.
    setChannel (p, midi::MidiSettings::kAllChannels);
    block (p, { cc (11, 102, 127) });
    CHECK (p.getLiveValue (pid::lpfCutoff) == 164.0f);
}

TEST_CASE ("Plug-in MIDI settings: Param Rcv picks CCs, NRPNs, both or neither; learned CCs stay", "[plugin][midi][settings]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    p.getMidiLearn().assign (20, (int) *state::indexOf (pid::noiseLevel));
    struct Case
    {
        Mode mode;
        bool ccs, nrpns;
    };
    for (const auto& c : { Case { Mode::off, false, false }, Case { Mode::cc, true, false },
                           Case { Mode::nrpn, false, true }, Case { Mode::all, true, true } })
    {
        INFO ("mode " << (int) c.mode);
        setRcv (p, c.mode);
        block (p);
        const float cutoff = p.getLiveValue (pid::lpfCutoff), res = p.getLiveValue (pid::lpfRes);
        const int newCutoffCc = cutoff == 0.0f ? 127 : 0;
        const int newRes = res == 11.0f ? 12 : 11;
        auto events = nrpn (1, 46, newRes);
        events.push_back (cc (1, 102, newCutoffCc));
        events.push_back (cc (1, 20, c.ccs ? 0 : 127)); // learned: always taken
        block (p, events);
        CHECK ((p.getLiveValue (pid::lpfCutoff) != cutoff) == c.ccs);
        CHECK ((p.getLiveValue (pid::lpfRes) == (float) newRes) == c.nrpns);
        CHECK (p.getLiveValue (pid::noiseLevel) == (c.ccs ? 0.0f : 127.0f));
        // The wheels and the pedal are no parameter changes: Param Rcv leaves them.
        block (p, { on (1, 60), cc (1, 64, 127) });
        CHECK (gateOn (p) >= 1);
        block (p, { cc (1, 120, 0), cc (1, 64, 0) });
    }
}

TEST_CASE ("Plug-in MIDI settings: a channel change ends the notes and resets the controllers", "[plugin][midi][settings]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    // A note held by the pedal, with All.
    block (p, { on (1, 60), cc (1, 64, 127) });
    block (p, { juce::MidiMessage::noteOff (1, 60) });
    REQUIRE (gateOn (p) == 1); // held by the pedal

    // A Param Rcv change alone ends nothing.
    setRcv (p, Mode::nrpn);
    block (p);
    CHECK (gateOn (p) == 1);
    // Then an NRPN selection, a held key, bend and pressure on channel 1.
    block (p, { cc (1, 99, 0), cc (1, 98, 46), on (1, 64), juce::MidiMessage::pitchWheel (1, 16383),
                juce::MidiMessage::channelPressureChange (1, 127) });
    REQUIRE (gateOn (p) == 2);
    REQUIRE (p.getEngine().getParams().pitchBendSemis > 1.9f);
    REQUIRE (p.getEngine().getPressure() == 1.0f);

    setChannel (p, 2);
    block (p);
    CHECK (gateOn (p) == 0); // the held key and channel 1's pedal-up could never arrive now
    CHECK (p.getEngine().getParams().pitchBendSemis == 0.0f);
    CHECK (p.getEngine().getPressure() == 0.0f);
    // The pedal is up: a note on channel 2 ends at its note-off.
    block (p, { on (2, 62) });
    CHECK (gateOn (p) == 1);
    block (p, { juce::MidiMessage::noteOff (2, 62) });
    CHECK (gateOn (p) == 0);
    // Channel 1's NRPN selection is gone too (back on All, a lone data entry does nothing).
    setChannel (p, midi::MidiSettings::kAllChannels);
    block (p);
    const float res = p.getLiveValue (pid::lpfRes);
    block (p, { cc (1, 6, 0), cc (1, 38, res == 9.0f ? 10 : 9) });
    CHECK (p.getLiveValue (pid::lpfRes) == res);
}

TEST_CASE ("Plug-in MIDI settings: a channel change ends a latched arpeggio", "[plugin][midi][settings][arp]")
{
    JuceSession session;
    NocturneProcessor p;
    setParam (p, pid::arpOn, 1.0f);
    setParam (p, pid::hold, 1.0f);
    prepare (p);
    block (p, { on (1, 60), on (1, 64) });
    block (p, { juce::MidiMessage::noteOff (1, 60), juce::MidiMessage::noteOff (1, 64) });
    int played = 0;
    for (int i = 0; i < 400; ++i) // about 2 s: the latched arpeggio keeps playing
    {
        block (p);
        played += gateOn (p) > 0 ? 1 : 0;
    }
    REQUIRE (played > 0);
    setChannel (p, 3);
    int after = 0;
    for (int i = 0; i < 400; ++i)
    {
        block (p);
        after += gateOn (p) > 0 ? 1 : 0;
    }
    CHECK (after == 0); // the latched keys went with the channel (Hold is still on)
    CHECK (p.getLiveValue (pid::hold) == 1.0f);
}

TEST_CASE ("Plug-in MIDI settings: wheels, pressure and channel-mode messages on another channel are ignored", "[plugin][midi][settings]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    setChannel (p, 5);
    block (p);
    block (p, { juce::MidiMessage::pitchWheel (1, 16383), juce::MidiMessage::channelPressureChange (2, 127), cc (3, 1, 127) });
    CHECK (p.getEngine().getParams().pitchBendSemis == 0.0f);
    CHECK (p.getEngine().getPressure() == 0.0f);
    CHECK (p.getEngine().getModWheel() == 0.0f);
    block (p, { juce::MidiMessage::pitchWheel (5, 16383), juce::MidiMessage::channelPressureChange (5, 127), cc (5, 1, 127) });
    CHECK (p.getEngine().getParams().pitchBendSemis > 1.9f);
    CHECK (p.getEngine().getPressure() == 1.0f);
    CHECK (p.getEngine().getModWheel() == 1.0f);
    // All Notes Off / All Sound Off on another channel: the channel-5 note plays on.
    block (p, { on (5, 60) });
    block (p, { cc (1, 123, 0), cc (9, 120, 0) });
    CHECK (gateOn (p) == 1);
    block (p, { cc (5, 123, 0) });
    CHECK (gateOn (p) == 0);
}

TEST_CASE ("Plug-in MIDI settings: Start / Stop and the MPE Configuration Message pass a set channel", "[plugin][midi][settings]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    setChannel (p, 5);
    block (p);
    block (p, { juce::MidiMessage::midiStart() });
    CHECK (p.getLiveValue (pid::seqOn) == 1.0f);
    block (p, { juce::MidiMessage::midiStop() });
    CHECK (p.getLiveValue (pid::seqOn) == 0.0f);
    const int want = p.getMpeZoneMembers() == 3 ? 4 : 3;
    block (p, { cc (1, 101, 0), cc (1, 100, 6), cc (1, 6, want) });
    CHECK (p.getMpeZoneMembers() == want);
}

TEST_CASE ("Plug-in MIDI settings: switching MPE off with a set channel leaves no pedal or bend stuck", "[plugin][midi][settings][mpe]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    midi::MpeConfig c;
    c.on = true;
    p.setMpeConfig (c);
    setChannel (p, 5);
    block (p);
    // On the master channel (1): pedal down, bend up.
    block (p, { cc (1, 64, 127), juce::MidiMessage::pitchWheel (1, 16383) });
    REQUIRE (p.getEngine().getParams().pitchBendSemis > 1.9f);
    c.on = false;
    p.setMpeConfig (c);
    block (p);
    CHECK (p.getEngine().getParams().pitchBendSemis == 0.0f);
    // Channel 1's pedal-up and bend reset can never arrive now (channel 5 only).
    block (p, { cc (1, 64, 0), juce::MidiMessage::pitchWheel (1, 8192) });
    block (p, { on (5, 62) });
    REQUIRE (gateOn (p) == 1);
    block (p, { juce::MidiMessage::noteOff (5, 62) });
    CHECK (gateOn (p) == 0); // the pedal came up with the switch
    CHECK (p.getEngine().getParams().pitchBendSemis == 0.0f);
}

TEST_CASE ("Plug-in MIDI settings: switching MPE on leaves no pedal or bend stuck from a member channel", "[plugin][midi][settings][mpe]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    // MPE off, All: pedal down and bend up on channel 3, a member channel once MPE is on.
    block (p, { cc (3, 64, 127), juce::MidiMessage::pitchWheel (3, 16383) });
    REQUIRE (p.getEngine().getParams().pitchBendSemis > 1.9f);
    midi::MpeConfig c;
    c.on = true;
    p.setMpeConfig (c);
    block (p);
    CHECK (p.getEngine().getParams().pitchBendSemis == 0.0f);
    // Under MPE a member channel's pedal is ignored: its pedal-up cannot lift it.
    block (p, { cc (3, 64, 0) });
    block (p, { on (1, 62) }); // the master channel
    REQUIRE (gateOn (p) == 1);
    block (p, { juce::MidiMessage::noteOff (1, 62) });
    CHECK (gateOn (p) == 0);
}

TEST_CASE ("Plug-in MIDI settings: a Param Rcv change clears the NRPN selection", "[plugin][midi][settings]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    block (p, nrpn (1, 46, 20));
    REQUIRE (p.getLiveValue (pid::lpfRes) == 20.0f);
    setRcv (p, Mode::nrpn);
    block (p);
    block (p, { cc (1, 6, 0), cc (1, 38, 21) }); // the old selection is gone
    CHECK (p.getLiveValue (pid::lpfRes) == 20.0f);
    block (p, nrpn (1, 46, 22));
    CHECK (p.getLiveValue (pid::lpfRes) == 22.0f);
}

TEST_CASE ("Plug-in MIDI settings: a set channel plays exactly as All fed that channel's messages only", "[plugin][midi][settings]")
{
    JuceSession session;
    for (int seed : { 1, 2, 3, 4 })
    {
        INFO ("seed " << seed);
        NocturneProcessor a, b;
        prepare (a);
        prepare (b);
        a.getMidiLearn().assign (20, (int) *state::indexOf (pid::noiseLevel));
        b.getMidiLearn().assign (20, (int) *state::indexOf (pid::noiseLevel));
        setChannel (a, 5);
        juce::Random rng (seed);
        bool same = true;
        int kept = 0, dropped = 0;
        for (int blk = 0; blk < 300 && same; ++blk)
        {
            juce::MidiBuffer ma, mb;
            const int n = rng.nextInt (6);
            for (int e = 0; e < n; ++e)
            {
                const int ch = rng.nextBool() ? 5 : 1 + rng.nextInt (8);
                const int pos = rng.nextInt (kBlock);
                std::vector<juce::MidiMessage> ev;
                switch (rng.nextInt (11))
                {
                    case 0: ev.push_back (juce::MidiMessage::noteOn (ch, 48 + rng.nextInt (24), (juce::uint8) (1 + rng.nextInt (127)))); break;
                    case 1: ev.push_back (juce::MidiMessage::noteOff (ch, 48 + rng.nextInt (24))); break;
                    case 2: ev.push_back (juce::MidiMessage::pitchWheel (ch, rng.nextInt (16384))); break;
                    case 3: ev.push_back (juce::MidiMessage::channelPressureChange (ch, rng.nextInt (128))); break;
                    case 4: ev.push_back (cc (ch, 64, rng.nextBool() ? 127 : 0)); break;
                    case 5: ev.push_back (cc (ch, rng.nextBool() ? 102 : 103, rng.nextInt (128))); break;
                    case 6:
                        for (auto& m : nrpn (ch, 46, rng.nextInt (128)))
                            ev.push_back (m);
                        break;
                    case 7: ev.push_back (cc (ch, rng.nextBool() ? 96 : 97, 0)); break;
                    case 8: ev.push_back (cc (ch, rng.nextBool() ? 7 : 74, rng.nextInt (128))); break;
                    case 9: ev.push_back (cc (ch, 20, rng.nextInt (128))); break; // learned
                    default: ev.push_back (cc (ch, rng.nextBool() ? 121 : 123, 0)); break;
                }
                for (auto& m : ev)
                {
                    ma.addEvent (m, pos);
                    if (ch == 5)
                        mb.addEvent (m, pos);
                }
                (ch == 5 ? kept : dropped) += 1;
            }
            juce::AudioBuffer<float> ba (2, kBlock), bb (2, kBlock);
            ba.clear();
            bb.clear();
            a.processBlock (ba, ma);
            b.processBlock (bb, mb);
            for (int c2 = 0; c2 < 2; ++c2)
                for (int i = 0; i < kBlock; ++i)
                    same = same && ba.getSample (c2, i) == bb.getSample (c2, i);
        }
        CHECK (same);
        CHECK (kept > 100);
        CHECK (dropped > 50);
    }
}

TEST_CASE ("Plug-in MIDI settings: with MPE on the zone decides, not the channel", "[plugin][midi][settings][mpe]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    midi::MpeConfig c;
    c.on = true;
    p.setMpeConfig (c);
    block (p);
    block (p, { on (3, 60) }); // a member channel
    REQUIRE (gateOn (p) == 1);
    setChannel (p, 5);
    block (p);
    CHECK (gateOn (p) == 1); // nothing ends: the setting does not apply
    block (p, { on (1, 64), on (4, 67) }); // master and another member channel still play
    CHECK (gateOn (p) == 3);
    // MPE off: now channel 5 alone (the MPE switch ended the notes).
    c.on = false;
    p.setMpeConfig (c);
    block (p);
    REQUIRE (gateOn (p) == 0);
    block (p, { on (1, 60), on (3, 62) });
    CHECK (gateOn (p) == 0);
    block (p, { on (5, 60) });
    CHECK (gateOn (p) == 1);
}

TEST_CASE ("Plug-in MIDI settings: saved with the session, not presets; old and malformed states load the defaults", "[plugin][midi][settings][state]")
{
    JuceSession session;
    midi::MidiSettings s;
    s.channel = 12;
    s.paramRcv = Mode::nrpn;

    NocturneProcessor a;
    a.setMidiSettings (s);
    juce::MemoryBlock mb;
    a.getStateInformation (mb);
    NocturneProcessor b;
    b.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (b.getMidiSettings() == s);

    auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
    REQUIRE (xml != nullptr);
    auto* el = xml->getChildByName ("MIDI");
    REQUIRE (el != nullptr);
    CHECK (el->getStringAttribute ("channel") == "12");
    CHECK (el->getStringAttribute ("param_rcv") == "nrpn");
    // No parameter carries them.
    for (const auto& prm : state::kParams)
        CHECK_FALSE (juce::String (prm.id).containsIgnoreCase ("midi"));

    auto load = [&b] (const juce::XmlElement& x) {
        juce::MemoryBlock m;
        juce::AudioProcessor::copyXmlToBinary (x, m);
        b.setStateInformation (m.getData(), (int) m.getSize());
        return b.getMidiSettings();
    };
    // "All", and the text case, read back.
    el->setAttribute ("channel", "ALL");
    el->setAttribute ("param_rcv", " CC ");
    CHECK (load (*xml) == midi::MidiSettings { 0, Mode::cc });
    el->setAttribute ("channel", "16");
    el->setAttribute ("param_rcv", "off");
    CHECK (load (*xml) == midi::MidiSettings { 16, Mode::off });
    // Malformed attributes: each falls back to its default.
    for (const char* bad : { "0", "17", "-1", "5x", "", "1.5", "100" })
    {
        INFO (bad);
        el->setAttribute ("channel", bad);
        el->setAttribute ("param_rcv", "nrpn");
        CHECK (load (*xml) == midi::MidiSettings { 0, Mode::nrpn });
    }
    el->setAttribute ("channel", "3");
    el->setAttribute ("param_rcv", "both");
    CHECK (load (*xml) == midi::MidiSettings { 3, Mode::all });
    // A session without the element (older Nocturne): the defaults.
    xml->removeChildElement (el, true);
    b.setMidiSettings (s);
    CHECK (load (*xml) == midi::MidiSettings {});

    // A preset load (the program path) leaves the settings alone.
    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("nocturne-midi-settings-test", "");
    {
        NocturneProcessor d;
        d.getPresetManager().setRoots (root.getChildFile ("factory"), root.getChildFile ("user"));
        REQUIRE (d.getPresetManager().saveAs ("Default MIDI").ok); // saved with the defaults
        d.setMidiSettings (s);
        REQUIRE (d.getPresetManager().loadByName ("Default MIDI").ok);
        CHECK (d.getMidiSettings() == s);
    }
    root.deleteRecursively();
}

TEST_CASE ("Plug-in MIDI settings: the editor's background menu sets and shows them", "[plugin][midi][settings][gui]")
{
    JuceSession session;
    NocturneProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> e (p.createEditor());
    auto* ed = dynamic_cast<NocturneEditor*> (e.get());
    REQUIRE (ed != nullptr);
    auto ticked = [&ed] (int id) {
        const auto menu = ed->createBackgroundMenu();
        int found = 0;
        bool tick = false;
        for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
            if (it.getItem().itemID == id)
            {
                ++found;
                tick = it.getItem().isTicked;
            }
        REQUIRE (found == 1);
        return tick;
    };
    CHECK (ticked (NocturneEditor::firstMidiChannelItem));
    CHECK (ticked (NocturneEditor::firstParamRcvItem + (int) Mode::all));
    ed->handleBackgroundMenu (NocturneEditor::firstMidiChannelItem + 16);
    CHECK (p.getMidiSettings().channel == 16);
    CHECK (ticked (NocturneEditor::firstMidiChannelItem + 16));
    CHECK_FALSE (ticked (NocturneEditor::firstMidiChannelItem));
    ed->handleBackgroundMenu (NocturneEditor::firstMidiChannelItem + 1);
    CHECK (p.getMidiSettings().channel == 1);
    for (auto m : { Mode::off, Mode::cc, Mode::nrpn, Mode::all })
    {
        ed->handleBackgroundMenu (NocturneEditor::firstParamRcvItem + (int) m);
        CHECK (p.getMidiSettings().paramRcv == m);
        CHECK (ticked (NocturneEditor::firstParamRcvItem + (int) m));
    }
    ed->handleBackgroundMenu (NocturneEditor::firstMidiChannelItem);
    CHECK (p.getMidiSettings().channel == midi::MidiSettings::kAllChannels);
    CHECK (p.getMidiSettings().paramRcv == Mode::all);
    e.reset();
}
