// Integration tests: MPE in the plug-in (NOC-MIDI-002, #58; Prophet-6 OS
// 1.6.7 addendum p.2-4). MIDI goes through processBlock: member channels 2-16 by default
// play per-note, the master channel 1 is global, the settings live in the
// session state and the editor's background menu.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <utility>
#include <vector>

#include "gui/NocturneEditor.h"
#include "plugin/PluginProcessor.h"
#include "state/ParameterSchema.h"

using namespace nocturne;
using nocturne::gui::NocturneEditor;

namespace
{
constexpr double kSr = 48000.0;
constexpr int kBlock = 256;

struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

void setParam (NocturneProcessor& p, const char* id, float v)
{
    auto* prm = p.getState().getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

/** Hard-panned voices (Pan Spread full, set before prepareToPlay so the
    width starts there, without a glide): the first note started is alone on
    the left, the second alone on the right. Effects and distortion off. */
void setUp (NocturneProcessor& p, bool mpeOn, midi::MpeConfig c = {})
{
    setParam (p, pid::panSpread, 127.0f);
    setParam (p, pid::fxOn, 0.0f);
    setParam (p, pid::aenvA, 0.0f);
    setParam (p, pid::aenvS, 127.0f);
    p.setPlayConfigDetails (0, 2, kSr, kBlock);
    p.prepareToPlay (kSr, kBlock);
    c.on = mpeOn;
    p.setMpeConfig (c);
}

struct Stereo
{
    std::vector<float> l, r;
};

using Events = std::vector<std::pair<int, juce::MidiMessage>>; // sample offset from the call's start

Stereo render (NocturneProcessor& p, int total, const Events& events = {})
{
    Stereo out;
    for (int start = 0; start < total; start += kBlock)
    {
        const int n = std::min (kBlock, total - start);
        juce::AudioBuffer<float> buf (2, n);
        buf.clear();
        juce::MidiBuffer midi;
        for (const auto& [at, m] : events)
            if (at >= start && at < start + n)
                midi.addEvent (m, at - start);
        p.processBlock (buf, midi);
        out.l.insert (out.l.end(), buf.getReadPointer (0), buf.getReadPointer (0) + n);
        out.r.insert (out.r.end(), buf.getReadPointer (1), buf.getReadPointer (1) + n);
    }
    return out;
}

double estimateFrequency (const std::vector<float>& x, std::size_t from)
{
    double first = -1.0, last = -1.0;
    int count = 0;
    for (std::size_t i = from + 1; i < x.size(); ++i)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f)
        {
            const double t = (double) (i - 1) + x[i - 1] / (double) (x[i - 1] - x[i]);
            if (first < 0.0)
                first = t;
            else
                ++count;
            last = t;
        }
    return count > 0 ? kSr * count / (last - first) : 0.0;
}

double centsFrom (double measured, double note) { return 1200.0 * std::log2 (measured / (440.0 * std::exp2 ((note - 69.0) / 12.0))); }

double rms (const std::vector<float>& x, std::size_t from)
{
    double s = 0.0;
    for (std::size_t i = from; i < x.size(); ++i)
        s += (double) x[i] * x[i];
    return std::sqrt (s / (double) (x.size() - from));
}

juce::MidiMessage on (int ch, int note) { return juce::MidiMessage::noteOn (ch, note, (juce::uint8) 100); }
juce::MidiMessage off (int ch, int note) { return juce::MidiMessage::noteOff (ch, note); }
juce::MidiMessage wheel (int ch, int value) { return juce::MidiMessage::pitchWheel (ch, value); }
juce::MidiMessage cc (int ch, int n, int v) { return juce::MidiMessage::controllerEvent (ch, n, v); }

int gateOn (const NocturneProcessor& p)
{
    int c = 0;
    for (int v = 0; v < dsp::SynthEngine::kNumVoices; ++v)
        c += p.getEngine().getVoice (v).isGateOn() ? 1 : 0;
    return c;
}

constexpr std::size_t kSettle = 1200; // past the 47-sample latency and the attack
} // namespace

TEST_CASE ("Plug-in MPE: notes on member channels 2 and 3 bend independently", "[plugin][mpe]")
{
    JuceSession session;
    NocturneProcessor p;
    setUp (p, true);
    render (p, kBlock, { { 0, on (2, 57) }, { 10, on (3, 64) } });
    auto s = render (p, 4800);
    CHECK (std::abs (centsFrom (estimateFrequency (s.l, kSettle), 57)) < 3.0);
    CHECK (std::abs (centsFrom (estimateFrequency (s.r, kSettle), 64)) < 3.0);

    // A quarter of the wheel on channel 2 = +12 at the default per-note range 48 (ADD p.3).
    s = render (p, 4800, { { 0, wheel (2, 8192 + 2048) } });
    CHECK (std::abs (centsFrom (estimateFrequency (s.l, kSettle), 69)) < 3.0);
    CHECK (std::abs (centsFrom (estimateFrequency (s.r, kSettle), 64)) < 3.0);

    s = render (p, 4800, { { 0, wheel (3, 8192 - 2048) } });
    CHECK (std::abs (centsFrom (estimateFrequency (s.l, kSettle), 69)) < 3.0);
    CHECK (std::abs (centsFrom (estimateFrequency (s.r, kSettle), 52)) < 3.0);
}

TEST_CASE ("Plug-in MPE: the master and per-note bend ranges apply", "[plugin][mpe]")
{
    JuceSession session;
    NocturneProcessor p;
    midi::MpeConfig c;
    c.masterBendRange = 12;
    c.noteBendRange = 24;
    setUp (p, true, c);
    setParam (p, pid::pbendRange, 2.0f); // the program's range: replaced while MPE is on (ADD p.3)
    render (p, kBlock, { { 0, on (2, 57) }, { 10, on (3, 64) } });

    // Per-note: a quarter wheel x 24 = +6.
    auto s = render (p, 4800, { { 0, wheel (2, 8192 + 2048) } });
    CHECK (std::abs (centsFrom (estimateFrequency (s.l, kSettle), 63)) < 3.0);

    // Master channel: half the wheel x 12 = +6 on both voices, on top of the per-note bend.
    s = render (p, 4800, { { 0, wheel (1, 8192 + 4096) } });
    CHECK (std::abs (centsFrom (estimateFrequency (s.l, kSettle), 69)) < 3.0);
    CHECK (std::abs (centsFrom (estimateFrequency (s.r, kSettle), 70)) < 3.0);

    // A wheel on a channel outside the zone does nothing.
    s = render (p, 4800, { { 0, wheel (9, 0) } });
    CHECK (std::abs (centsFrom (estimateFrequency (s.r, kSettle), 70)) < 3.0);

    // With MPE off the program's range (2) is back and every channel is the wheel.
    p.setMpeConfig (midi::MpeConfig {});
    render (p, 96000); // the released notes die away
    render (p, kBlock, { { 0, on (5, 57) }, { 0, wheel (1, 8192) } });
    s = render (p, 4800, { { 0, wheel (6, 8192 + 4096) } }); // +1 on the one voice sounding
    CHECK (std::abs (centsFrom (estimateFrequency (s.l, kSettle) + estimateFrequency (s.r, kSettle), 58)) < 3.0);
}

TEST_CASE ("Plug-in MPE: CC 74 and pressure on a member channel reach only its voice", "[plugin][mpe]")
{
    JuceSession session;
    auto play = [] (const Events& touch, bool pressure) {
        NocturneProcessor p;
        setUp (p, true);
        setParam (p, pid::lpfCutoff, 60.0f); // dark
        if (pressure)
        {
            setParam (p, pid::atAmount, 254.0f); // +1
            setParam (p, pid::atLpf, 1.0f);
        }
        render (p, kBlock, { { 0, on (2, 45) }, { 10, on (3, 52) } });
        return render (p, 9600, touch);
    };
    const auto plain = play ({}, false);
    const auto y = play ({ { 0, cc (2, 74, 127) } }, false); // uni: +127 semitones of cutoff (ADD p.4)
    CHECK (rms (y.l, 2400) > 1.5 * rms (plain.l, 2400));
    CHECK (y.r == plain.r);

    const auto plainAt = play ({}, true);
    const auto pressed = play ({ { 0, juce::MidiMessage::channelPressureChange (3, 127) } }, true);
    CHECK (rms (pressed.r, 2400) > 1.5 * rms (plainAt.r, 2400));
    CHECK (pressed.l == plainAt.l);

    // Channel pressure on the master channel is the global aftertouch: both voices.
    const auto master = play ({ { 0, juce::MidiMessage::channelPressureChange (1, 127) } }, true);
    CHECK (rms (master.l, 2400) > 1.5 * rms (plainAt.l, 2400));
    CHECK (rms (master.r, 2400) > 1.5 * rms (plainAt.r, 2400));
}

TEST_CASE ("Plug-in MPE: note-offs match the channel; notes outside the zone are ignored", "[plugin][mpe]")
{
    JuceSession session;
    NocturneProcessor p;
    setUp (p, true);
    CHECK (p.getMpeZoneMembers() == 15); // channels 2-16 by default (INFERRED adaptation; hardware 2-7)
    render (p, kBlock, { { 0, on (2, 60) }, { 1, on (3, 60) } });
    CHECK (gateOn (p) == 2); // one note, two channels, two voices
    render (p, kBlock, { { 0, off (4, 60) }, { 1, off (1, 60) } });
    CHECK (gateOn (p) == 2); // wrong channels: nothing ends
    render (p, kBlock, { { 0, off (2, 60) } });
    CHECK (gateOn (p) == 1);
    render (p, kBlock, { { 0, off (3, 60) } });
    CHECK (gateOn (p) == 0);

    render (p, kBlock, { { 0, on (8, 62) }, { 1, on (16, 63) } });
    CHECK (gateOn (p) == 2); // channels 8-16 are note channels too
    render (p, kBlock, { { 0, off (8, 62) }, { 1, off (16, 63) } });
    CHECK (gateOn (p) == 0);
    render (p, kBlock, { { 0, on (1, 64) } });
    CHECK (gateOn (p) == 1); // the master channel plays, untagged
    render (p, kBlock, { { 0, off (1, 64) } });
    CHECK (gateOn (p) == 0);

    // MPE Configuration Message on channel 1: 9 member channels (2-10).
    render (p, kBlock, { { 0, cc (1, 101, 0) }, { 1, cc (1, 100, 6) }, { 2, cc (1, 6, 9) } });
    CHECK (p.getMpeZoneMembers() == 9);
    render (p, kBlock, { { 0, on (10, 62) } });
    CHECK (gateOn (p) == 1);
    render (p, kBlock, { { 0, on (11, 63) }, { 1, on (16, 64) } });
    CHECK (gateOn (p) == 1); // outside 2-10 now
    render (p, kBlock, { { 0, off (10, 62) } });
    CHECK (gateOn (p) == 0);

    // A zone change ends the notes held (a channel that left the zone could
    // never release its note).
    render (p, kBlock, { { 0, on (5, 62) } });
    CHECK (gateOn (p) == 1);
    render (p, kBlock, { { 0, cc (1, 101, 0) }, { 1, cc (1, 100, 6) }, { 2, cc (1, 6, 3) } });
    CHECK (p.getMpeZoneMembers() == 3);
    CHECK (gateOn (p) == 0);

    // Switching MPE off and on keeps the zone; a message sent while MPE is off counts.
    p.setMpeConfig (midi::MpeConfig {});
    render (p, kBlock, { { 0, cc (1, 101, 0) }, { 1, cc (1, 100, 6) }, { 2, cc (1, 6, 12) } });
    CHECK (p.getMpeZoneMembers() == 12);
    midi::MpeConfig c;
    c.on = true;
    p.setMpeConfig (c);
    render (p, kBlock);
    CHECK (p.getMpeZoneMembers() == 12);
}

TEST_CASE ("Plug-in MPE: channels above 7 bend per note (default zone, and after a Configuration Message)", "[plugin][mpe]")
{
    JuceSession session;
    NocturneProcessor p;
    setUp (p, true);
    render (p, kBlock, { { 0, on (16, 57) }, { 10, on (10, 64) } });
    auto s = render (p, 4800, { { 0, wheel (16, 8192 + 2048) } }); // +12 on channel 16 only
    CHECK (std::abs (centsFrom (estimateFrequency (s.l, kSettle), 69)) < 3.0);
    CHECK (std::abs (centsFrom (estimateFrequency (s.r, kSettle), 64)) < 3.0);
    render (p, kBlock, { { 0, off (16, 57) }, { 0, off (10, 64) } });
    render (p, 96000); // releases die away

    render (p, kBlock, { { 0, cc (1, 101, 0) }, { 1, cc (1, 100, 6) }, { 2, cc (1, 6, 9) } });
    render (p, kBlock, { { 0, on (10, 57) }, { 10, on (3, 64) } });
    s = render (p, 4800, { { 0, wheel (10, 8192 - 2048) } }); // -12 on channel 10 only
    const bool leftIs10 = std::abs (centsFrom (estimateFrequency (s.l, kSettle), 45)) < 3.0;
    const bool rightIs10 = std::abs (centsFrom (estimateFrequency (s.r, kSettle), 45)) < 3.0;
    CHECK (leftIs10 != rightIs10);
    CHECK (std::abs (centsFrom (estimateFrequency (leftIs10 ? s.r : s.l, kSettle), 64)) < 3.0);
}

TEST_CASE ("Plug-in MPE: the sustain pedal on channel 1 holds member notes; other member CCs stay local", "[plugin][mpe]")
{
    JuceSession session;
    NocturneProcessor p;
    setUp (p, true);
    render (p, kBlock, { { 0, on (3, 60) }, { 1, cc (1, 64, 127) }, { 2, off (3, 60) } });
    CHECK (gateOn (p) == 1); // held by the pedal
    render (p, kBlock, { { 0, cc (1, 64, 0) } });
    CHECK (gateOn (p) == 0);

    // A pedal on a member channel is ignored (zone-wide messages belong on channel 1).
    render (p, kBlock, { { 0, on (3, 60) }, { 1, cc (3, 64, 127) }, { 2, off (3, 60) } });
    CHECK (gateOn (p) == 0);

    // The mod wheel on a member channel does not move the global mod wheel.
    render (p, kBlock, { { 0, cc (3, 1, 127) } });
    CHECK (p.getEngine().getModWheel() == 0.0f);
    render (p, kBlock, { { 0, cc (1, 1, 127) } });
    CHECK (p.getEngine().getModWheel() == 1.0f);
    // Nor does a parameter CC (CC 74 aside, which is the per-note Y axis).
    const float res = p.getLiveValue (pid::lpfRes);
    render (p, kBlock, { { 0, cc (3, 103, 127) } }); // CC 103 = LPF resonance (src/midi/MidiParamMap.h)
    CHECK (p.getLiveValue (pid::lpfRes) == res);
}

// Within this build: with MPE off, MIDI spread over channels 2-7 sounds
// exactly as the same MIDI on channel 1, i.e. channel-agnostic as before MPE
// existed. (That the engine is byte-identical to the pre-MPE engine was checked
// in review against main; the unit test "MPE off: channels and per-note
// messages change nothing (regression)" pins the engine side.)
TEST_CASE ("Plug-in MPE off: MIDI on channels 2-7 sounds exactly as on channel 1", "[plugin][mpe]")
{
    JuceSession session;
    auto play = [] (bool spread) {
        NocturneProcessor p;
        setUp (p, false);
        auto ch = [spread] (int c) { return spread ? c : 1; };
        return render (p, 9600,
                       { { 0, on (ch (2), 57) },
                         { 50, on (ch (3), 64) },
                         { 300, on (ch (4), 57) }, // the same note again: retriggers, as before
                         { 900, wheel (ch (3), 8192 + 3000) },
                         { 1500, cc (ch (2), 74, 127) },
                         { 2000, juce::MidiMessage::channelPressureChange (ch (5), 90) },
                         { 3000, off (ch (6), 57) }, // any channel ends it, as before
                         { 5000, off (ch (7), 64) } });
    };
    const auto one = play (false), many = play (true);
    CHECK (one.l == many.l);
    CHECK (one.r == many.r);
}

TEST_CASE ("Plug-in MPE: the settings round-trip through the session state, not presets", "[plugin][mpe][state]")
{
    JuceSession session;
    midi::MpeConfig c;
    c.on = true;
    c.masterBendRange = 7;
    c.noteBendRange = 96;
    c.yDest = midi::MpeConfig::yPw2;
    c.yBipolar = true;

    NocturneProcessor a;
    a.setMpeConfig (c);
    juce::MemoryBlock mb;
    a.getStateInformation (mb);
    NocturneProcessor b;
    b.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (b.getMpeConfig() == c);

    // A session without the MPE element (older Nocturne) restores the defaults: off.
    auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
    REQUIRE (xml != nullptr);
    auto* mpe = xml->getChildByName ("MPE");
    REQUIRE (mpe != nullptr);
    CHECK (mpe->getStringAttribute ("y_axis") == "pw2");
    CHECK (mpe->getIntAttribute ("master_bend_range") == 7);

    // Malformed attributes: each one falls back to its default; ranges clamp.
    mpe->setAttribute ("master_bend_range", "x12");
    mpe->setAttribute ("note_bend_range", "200");
    mpe->setAttribute ("y_axis", "volume");
    mpe->setAttribute ("y_mode", "");
    juce::MemoryBlock bad;
    juce::AudioProcessor::copyXmlToBinary (*xml, bad);
    b.setStateInformation (bad.getData(), (int) bad.getSize());
    const auto r = b.getMpeConfig();
    CHECK (r.on);
    CHECK (r.masterBendRange == 2);
    CHECK (r.noteBendRange == 96);
    CHECK (r.yDest == midi::MpeConfig::yLpf);
    CHECK_FALSE (r.yBipolar);

    xml->removeChildElement (mpe, true);
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary (*xml, old);
    b.setStateInformation (old.getData(), (int) old.getSize());
    CHECK (b.getMpeConfig() == midi::MpeConfig {});

    // A preset load (the program path) leaves the MPE setting alone.
    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("nocturne-mpe-test", "");
    {
        NocturneProcessor d;
        d.getPresetManager().setRoots (root.getChildFile ("factory"), root.getChildFile ("user"));
        REQUIRE (d.getPresetManager().saveAs ("MPE Off Preset").ok); // saved with MPE off
        d.setMpeConfig (c);
        REQUIRE (d.getPresetManager().loadByName ("MPE Off Preset").ok);
        CHECK (d.getMpeConfig() == c);
    }
    root.deleteRecursively();
}

TEST_CASE ("Plug-in MPE: the editor's background menu switches MPE and sets its ranges", "[plugin][mpe][gui]")
{
    JuceSession session;
    NocturneProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> e (p.createEditor());
    auto* ed = dynamic_cast<NocturneEditor*> (e.get());
    REQUIRE (ed != nullptr);
    CHECK_FALSE (p.getMpeConfig().on);
    ed->handleBackgroundMenu (NocturneEditor::mpeOnItem);
    CHECK (p.getMpeConfig().on);
    ed->handleBackgroundMenu (NocturneEditor::firstMpeMasterRangeItem + 12);
    ed->handleBackgroundMenu (NocturneEditor::firstMpeNoteRangeItem + 24);
    ed->handleBackgroundMenu ((int) NocturneEditor::firstMpeYDestItem + (int) midi::MpeConfig::yPwAll);
    ed->handleBackgroundMenu (NocturneEditor::mpeYBiItem);
    const auto c = p.getMpeConfig();
    CHECK (c.masterBendRange == 12);
    CHECK (c.noteBendRange == 24);
    CHECK (c.yDest == midi::MpeConfig::yPwAll);
    CHECK (c.yBipolar);
    // The menu shows the state (MPE submenu present, the on item ticked).
    auto onItem = [&ed] {
        const auto menu = ed->createBackgroundMenu();
        std::pair<bool, juce::String> r { false, {} };
        for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
            if (it.getItem().itemID == NocturneEditor::mpeOnItem)
                r = { it.getItem().isTicked, it.getItem().text };
        return r;
    };
    CHECK (onItem().first);
    // The label shows the zone in use: 2-16 by default, then what an MPE
    // Configuration Message set.
    CHECK (onItem().second.endsWith ("note channels 2-16)"));
    p.setPlayConfigDetails (0, 2, kSr, kBlock);
    p.prepareToPlay (kSr, kBlock);
    render (p, kBlock, { { 0, cc (1, 101, 0) }, { 1, cc (1, 100, 6) }, { 2, cc (1, 6, 6) } });
    CHECK (onItem().second.endsWith ("note channels 2-7)"));
    ed->handleBackgroundMenu (NocturneEditor::mpeOnItem);
    CHECK_FALSE (p.getMpeConfig().on);
    e.reset();
}

static midi::MpeConfig withMpeConfig()
{
    midi::MpeConfig c;
    c.on = true;
    return c;
}

TEST_CASE ("Plug-in MPE: a session loaded into a running instance starts from the default zone (#222)", "[plugin][mpe][state]")
{
    JuceSession session;
    juce::MemoryBlock withMpe, withoutMpe;
    {
        NocturneProcessor a;
        midi::MpeConfig c;
        c.on = true;
        a.setMpeConfig (c);
        a.getStateInformation (withMpe);
        NocturneProcessor b;
        b.getStateInformation (withoutMpe);
    }
    // MPE on: a sender narrowed the zone to 2-4 and holds a note on channel 3.
    NocturneProcessor p;
    setUp (p, true);
    render (p, kBlock, { { 0, cc (1, 101, 0) }, { 1, cc (1, 100, 6) }, { 2, cc (1, 6, 3) } });
    REQUIRE (p.getMpeZoneMembers() == 3);
    render (p, kBlock, { { 0, on (3, 60) } });
    REQUIRE (gateOn (p) == 1);
    p.setStateInformation (withMpe.getData(), (int) withMpe.getSize());
    render (p, kBlock);
    CHECK (p.getMpeZoneMembers() == 15); // 2-16 again, as in a new instance
    CHECK (gateOn (p) == 0);             // the zone changed while on: its notes end
    render (p, kBlock, { { 0, on (12, 62) } });
    CHECK (gateOn (p) == 1); // channel 12 plays again
    render (p, kBlock, { { 0, off (12, 62) } });

    // MPE off: a message sent meanwhile is forgotten by the load too.
    p.setMpeConfig (midi::MpeConfig {});
    render (p, kBlock, { { 0, cc (1, 101, 0) }, { 1, cc (1, 100, 6) }, { 2, cc (1, 6, 5) } });
    REQUIRE (p.getMpeZoneMembers() == 5);
    p.setStateInformation (withoutMpe.getData(), (int) withoutMpe.getSize());
    render (p, kBlock);
    CHECK (p.getMpeZoneMembers() == 15);

    // The reset happens once per load, not at every block: a zone announced
    // after the load stays, and its notes keep sounding.
    p.setMpeConfig (withMpeConfig());
    p.setStateInformation (withMpe.getData(), (int) withMpe.getSize());
    render (p, kBlock);
    render (p, kBlock, { { 0, cc (1, 101, 0) }, { 1, cc (1, 100, 6) }, { 2, cc (1, 6, 4) } });
    render (p, kBlock, { { 0, on (3, 60) } });
    render (p, kBlock);
    render (p, kBlock);
    CHECK (p.getMpeZoneMembers() == 4);
    CHECK (gateOn (p) == 1);
    render (p, kBlock, { { 0, off (3, 60) } });
    p.setMpeConfig (midi::MpeConfig {});
    render (p, kBlock);

    // A load that leaves the zone as it is ends no note: MPE off ...
    render (p, kBlock, { { 0, on (1, 60) } });
    REQUIRE (gateOn (p) == 1);
    p.setStateInformation (withoutMpe.getData(), (int) withoutMpe.getSize());
    render (p, kBlock);
    CHECK (gateOn (p) == 1);
    render (p, kBlock, { { 0, off (1, 60) } });
    // ... and MPE on with the default zone.
    p.setStateInformation (withMpe.getData(), (int) withMpe.getSize());
    render (p, kBlock);
    REQUIRE (p.getMpeConfig().on);
    render (p, kBlock, { { 0, on (2, 62) } });
    REQUIRE (gateOn (p) == 1);
    p.setStateInformation (withMpe.getData(), (int) withMpe.getSize());
    render (p, kBlock);
    CHECK (p.getMpeZoneMembers() == 15);
    CHECK (gateOn (p) == 1);
    render (p, kBlock, { { 0, off (2, 62) } });
    p.setMpeConfig (midi::MpeConfig {});
    render (p, kBlock);

    // A half-sent RPN selection does not survive the load either: a lone CC 6
    // afterwards changes nothing.
    render (p, kBlock, { { 0, cc (1, 101, 0) }, { 1, cc (1, 100, 6) } });
    p.setStateInformation (withoutMpe.getData(), (int) withoutMpe.getSize());
    render (p, kBlock, { { 0, cc (1, 6, 4) } });
    CHECK (p.getMpeZoneMembers() == 15);
}

TEST_CASE ("Plug-in MPE: a zone change resets every channel's bend and CC 74, unlike All Notes Off (#226)", "[plugin][mpe]")
{
    JuceSession session;
    NocturneProcessor p;
    setUp (p, true);
    auto setExpression = [&p] {
        render (p, kBlock, { { 0, wheel (3, 12288) }, { 1, cc (3, 74, 100) } });
        const auto e = p.getEngine().expressionFor (3);
        REQUIRE (e.bendSemis != 0.0);
        REQUIRE (e.cutoffOctaves != 0.0f);
    };
    // All Notes Off keeps bend and CC 74 (sticky, as the MPE spec has it).
    setExpression();
    render (p, kBlock, { { 0, juce::MidiMessage::allNotesOff (1) } });
    CHECK (p.getEngine().expressionFor (3).bendSemis != 0.0);
    CHECK (p.getEngine().expressionFor (3).cutoffOctaves != 0.0f);
    // A zone change that keeps channel 3 in the zone (2-16 to 2-6) resets them.
    render (p, kBlock, { { 0, cc (1, 101, 0) }, { 1, cc (1, 100, 6) }, { 2, cc (1, 6, 5) } });
    REQUIRE (p.getMpeZoneMembers() == 5);
    CHECK (p.getEngine().expressionFor (3).bendSemis == 0.0);
    CHECK (p.getEngine().expressionFor (3).cutoffOctaves == 0.0f);
    // A new note on channel 3 plays unbent.
    const auto out = render (p, 9600, { { 0, on (3, 69) } });
    CHECK (std::abs (centsFrom (estimateFrequency (out.l, kSettle), 69.0)) < 5.0);
    render (p, kBlock, { { 0, off (3, 69) } });
}

TEST_CASE ("Plug-in editor: Shift+F10 is ignored over the preset browser and opens at the focus or the centre (#222)", "[plugin][mpe][gui]")
{
    JuceSession session;
    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("nocturne-f10-test", "");
    {
        NocturneProcessor p;
        p.getPresetManager().setRoots (root.getChildFile ("factory"), root.getChildFile ("user"));
        std::unique_ptr<juce::AudioProcessorEditor> e (p.createEditor());
        auto* ed = dynamic_cast<NocturneEditor*> (e.get());
        REQUIRE (ed != nullptr);
        std::vector<juce::Rectangle<int>> shown;
        ed->onKeyboardMenu = [&shown] (juce::Rectangle<int> area) { shown.push_back (area); };
        const juce::KeyPress shiftF10 (juce::KeyPress::F10Key, juce::ModifierKeys::shiftModifier, 0);
        auto& panel = ed->getPanel();
        const auto centre = panel.getScreenBounds().getCentre();

        CHECK (ed->keyPressed (shiftF10));
        REQUIRE (shown.size() == 1);
        // No control has the focus here: a point at the panel's centre, not the whole panel.
        CHECK (shown[0].getCentre() == centre);
        CHECK (shown[0].getWidth() <= 1);

        panel.openPresetBrowser();
        REQUIRE (panel.getPresetBrowser() != nullptr);
        CHECK (ed->isPresetBrowserOpen());
        CHECK (ed->keyPressed (shiftF10)); // consumed, so the host does not act on it
        CHECK (shown.size() == 1);         // but no menu over the browser
        panel.getPresetBrowser()->close();
        CHECK_FALSE (ed->isPresetBrowserOpen());
        CHECK (ed->keyPressed (shiftF10));
        CHECK (shown.size() == 2);

        // With a control focused the menu opens at that control.
        auto* knob = panel.findControl (pid::lpfCutoff);
        REQUIRE (knob != nullptr);
        CHECK (ed->keyboardMenuArea (knob) == knob->getScreenBounds());
        CHECK (ed->keyboardMenuArea (knob) != panel.getScreenBounds());
        CHECK (ed->keyboardMenuArea (ed).getCentre() == centre); // the editor itself: the centre
        CHECK (ed->keyboardMenuArea (nullptr).getCentre() == centre);
        juce::Component outside; // focused but not on the panel, and off-centre
        outside.setBounds (3, 5, 20, 10);
        REQUIRE (outside.getScreenBounds().getCentre() != centre);
        CHECK (ed->keyboardMenuArea (&outside).getCentre() == centre);
        CHECK (ed->keyboardMenuArea (&outside).getWidth() <= 1);
        e.reset();
    }
    root.deleteRecursively();
}

TEST_CASE ("Plug-in MPE: malformed and random MIDI never crashes or produces NaN", "[plugin][mpe][fuzz]")
{
    JuceSession session;
    NocturneProcessor p;
    setUp (p, true);
    juce::Random rnd (58);
    for (int blockIndex = 0; blockIndex < 400; ++blockIndex)
    {
        Events ev;
        for (int k = 0; k < 12; ++k)
        {
            const int ch = 1 + rnd.nextInt (16);
            const int at = rnd.nextInt (kBlock);
            switch (rnd.nextInt (8))
            {
                case 0: ev.push_back ({ at, on (ch, rnd.nextInt (128)) }); break;
                case 1: ev.push_back ({ at, off (ch, rnd.nextInt (128)) }); break;
                case 2: ev.push_back ({ at, wheel (ch, rnd.nextInt (16384)) }); break;
                case 3: ev.push_back ({ at, cc (ch, rnd.nextInt (128), rnd.nextInt (128)) }); break;
                case 4: ev.push_back ({ at, juce::MidiMessage::channelPressureChange (ch, rnd.nextInt (128)) }); break;
                case 5: ev.push_back ({ at, juce::MidiMessage::aftertouchChange (ch, rnd.nextInt (128), rnd.nextInt (128)) }); break;
                case 6: ev.push_back ({ at, cc (ch, rnd.nextBool() ? 6 : 101 - rnd.nextInt (3), rnd.nextInt (128)) }); break;
                default:
                {
                    // Raw bytes: truncated or odd messages.
                    const juce::uint8 bytes[3] = { (juce::uint8) (0x80 + rnd.nextInt (0x70)), (juce::uint8) rnd.nextInt (256),
                                                   (juce::uint8) rnd.nextInt (256) };
                    ev.push_back ({ at, juce::MidiMessage (bytes, 1 + rnd.nextInt (3)) });
                }
            }
        }
        if (blockIndex % 97 == 0)
        {
            midi::MpeConfig c;
            c.on = rnd.nextBool();
            c.noteBendRange = 1 + rnd.nextInt (96);
            c.yDest = rnd.nextInt (4);
            p.setMpeConfig (c);
        }
        const auto s = render (p, kBlock, ev);
        for (std::size_t i = 0; i < s.l.size(); ++i)
        {
            REQUIRE (std::isfinite (s.l[i]));
            REQUIRE (std::isfinite (s.r[i]));
        }
    }
    // All Notes Off on every channel leaves no key held.
    Events offs;
    for (int ch = 1; ch <= 16; ++ch)
        offs.push_back ({ 0, juce::MidiMessage::allNotesOff (ch) });
    render (p, kBlock, offs);
    CHECK (gateOn (p) == 0);
}
