// Integration tests: MPE in the plug-in (NOC-MIDI-002, #58; Prophet-6 OS
// 1.6.7 addendum p.2-4). MIDI goes through processBlock: member channels 2-7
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
    render (p, kBlock, { { 0, on (2, 60) }, { 1, on (3, 60) } });
    CHECK (gateOn (p) == 2); // one note, two channels, two voices
    render (p, kBlock, { { 0, off (4, 60) }, { 1, off (1, 60) } });
    CHECK (gateOn (p) == 2); // wrong channels: nothing ends
    render (p, kBlock, { { 0, off (2, 60) } });
    CHECK (gateOn (p) == 1);
    render (p, kBlock, { { 0, off (3, 60) } });
    CHECK (gateOn (p) == 0);

    render (p, kBlock, { { 0, on (8, 62) }, { 1, on (16, 63) } });
    CHECK (gateOn (p) == 0); // outside channels 2-7
    render (p, kBlock, { { 0, on (1, 64) } });
    CHECK (gateOn (p) == 1); // the master channel plays, untagged
    render (p, kBlock, { { 0, off (1, 64) } });
    CHECK (gateOn (p) == 0);

    // MPE Configuration Message on channel 1: 9 member channels (2-10).
    render (p, kBlock, { { 0, cc (1, 101, 0) }, { 1, cc (1, 100, 6) }, { 2, cc (1, 6, 9) } });
    CHECK (p.getMpeZoneMembers() == 9);
    render (p, kBlock, { { 0, on (10, 62) } });
    CHECK (gateOn (p) == 1);
    render (p, kBlock, { { 0, off (10, 62) } });
    CHECK (gateOn (p) == 0);
    // Switching MPE off and on again returns to channels 2-7.
    p.setMpeConfig (midi::MpeConfig {});
    render (p, kBlock);
    midi::MpeConfig c;
    c.on = true;
    p.setMpeConfig (c);
    render (p, kBlock);
    CHECK (p.getMpeZoneMembers() == 6);
}

TEST_CASE ("Plug-in MPE off: channels change nothing (regression against channel 1)", "[plugin][mpe]")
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
    const auto menu = ed->createBackgroundMenu();
    bool found = false;
    for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
        if (it.getItem().itemID == NocturneEditor::mpeOnItem)
            found = it.getItem().isTicked;
    CHECK (found);
    ed->handleBackgroundMenu (NocturneEditor::mpeOnItem);
    CHECK_FALSE (p.getMpeConfig().on);
    e.reset();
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
