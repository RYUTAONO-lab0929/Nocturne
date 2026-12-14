// Integration tests: the arpeggiator inside the real NocturneProcessor (NOC-SEQ-001, #48).
// Keys reach the engine through the arpeggiator; its notes start and end at
// sample-accurate ticks of the host clock; parameters, CC / NRPN receive and
// session state include it; nothing is left sounding.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <set>
#include <vector>

#include "plugin/PluginProcessor.h"
#include "state/StateFormat.h"

using namespace nocturne;

namespace
{
struct FakeHead final : juce::AudioPlayHead
{
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setBpm (bpm);
        p.setPpqPosition (ppq);
        p.setIsPlaying (playing);
        return p;
    }
    bool playing = true;
    double bpm = 120.0, ppq = 0.0;
};

struct Host
{
    juce::ScopedJuceInitialiser_GUI init;
    NocturneProcessor p;
    FakeHead head;
    double sr;
    std::int64_t samples = 0;
    double ppqOffset = 0.0; // added to the host position (seeks)

    explicit Host (double sampleRate = 48000.0, int maxBlock = 2048) : sr (sampleRate)
    {
        p.setPlayConfigDetails (0, 2, sr, maxBlock);
        p.prepareToPlay (sr, maxBlock);
        p.setPlayHead (&head);
    }

    void set (const char* id, float v)
    {
        auto* prm = p.getState().getParameter (id);
        REQUIRE (prm != nullptr);
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    }

    /** One block of n samples; `midi` at offsets inside it. Returns the left channel. */
    std::vector<float> block (int n, juce::MidiBuffer midi = {})
    {
        head.ppq = ppqOffset + (double) samples * head.bpm / (60.0 * sr);
        juce::AudioBuffer<float> buf (2, n);
        buf.clear();
        p.processBlock (buf, midi);
        samples += n;
        return std::vector<float> (buf.getReadPointer (0), buf.getReadPointer (0) + n);
    }

    std::set<int> gatedNotes() const
    {
        std::set<int> s;
        for (int v = 0; v < dsp::SynthEngine::kNumVoices; ++v)
            if (p.getEngine().getVoice (v).isGateOn())
                s.insert (p.getEngine().getVoice (v).getNote());
        return s;
    }
    bool anyGate() const { return ! gatedNotes().empty(); }
};

juce::MidiBuffer notes (std::initializer_list<int> ns, bool on = true, int at = 0)
{
    juce::MidiBuffer m;
    for (int n : ns)
        m.addEvent (on ? juce::MidiMessage::noteOn (1, n, (juce::uint8) 100) : juce::MidiMessage::noteOff (1, n), at);
    return m;
}

juce::MidiBuffer ccs (std::initializer_list<std::pair<int, int>> list)
{
    juce::MidiBuffer m;
    int pos = 0;
    for (auto [c, v] : list)
        m.addEvent (juce::MidiMessage::controllerEvent (1, c, v), pos++);
    return m;
}

juce::MidiBuffer nrpn (int number, int v)
{
    return ccs ({ { 99, number >> 7 }, { 98, number & 127 }, { 6, v >> 7 }, { 38, v & 127 } });
}
} // namespace

TEST_CASE ("Plug-in arpeggiator plays the pattern through the engine at the sample, any block size", "[plugin][arp]")
{
    // Up+Down, 2 octaves, 16th at 120 BPM / 48 kHz (6000 samples, gate 3000).
    const std::vector<int> pattern { 60, 64, 67, 72, 76, 79, 76, 72, 67, 64 };
    const int total = 6000 * 12;
    for (int bs : { 1, 37, 512 })
    {
        INFO ("block " << bs);
        Host h;
        h.set (pid::arpOn, 1.0f);
        h.set (pid::arpMode, 2.0f);
        h.set (pid::arpOctaves, 1.0f);
        h.set (pid::clockValue, 6.0f);
        // The same notes played straight in, at the samples the arpeggio should use.
        Host direct;
        std::vector<float> arpAudio, directAudio;
        bool ok = true;
        for (int start = 0; start < total; start += bs)
        {
            const int n = std::min (bs, total - start);
            auto a = h.block (n, start == 0 ? notes ({ 67, 60, 64 }) : juce::MidiBuffer {});
            arpAudio.insert (arpAudio.end(), a.begin(), a.end());
            juce::MidiBuffer m;
            for (int i = start; i < start + n; ++i)
            {
                const int note = pattern[(size_t) (i / 6000) % pattern.size()];
                if (i % 6000 == 0)
                    m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), i - start);
                else if (i % 6000 == 3000)
                    m.addEvent (juce::MidiMessage::noteOff (1, note), i - start);
            }
            auto d = direct.block (n, m);
            directAudio.insert (directAudio.end(), d.begin(), d.end());
            // After the block, the state at its last sample.
            const int last = start + n - 1;
            const bool inGate = last % 6000 < 3000;
            const std::set<int> want = inGate ? std::set<int> { pattern[(size_t) (last / 6000) % pattern.size()] } : std::set<int> {};
            if (ok && h.gatedNotes() != want)
            {
                ok = false;
                INFO ("at sample " << last);
                CHECK (h.gatedNotes() == want);
            }
        }
        CHECK (ok);
        // Same note path as played notes: the arpeggio sounds exactly like the notes played in.
        CHECK (arpAudio == directAudio);
        float peak = 0.0f;
        for (float x : arpAudio)
            peak = std::max (peak, std::abs (x));
        CHECK (peak > 0.01f);
    }
}

TEST_CASE ("Plug-in arpeggiator: CC 58-62 and NRPN 160-163 set it from MIDI", "[plugin][arp][midi]")
{
    Host h;
    h.block (64, ccs ({ { 58, 127 }, { 59, 127 }, { 60, 64 }, { 62, 0 } })); // on, Assign, 2 octaves, Half
    CHECK (h.p.getLiveValue (pid::arpOn) == 1.0f);
    CHECK (h.p.getLiveValue (pid::arpMode) == 4.0f);
    CHECK (h.p.getLiveValue (pid::arpOctaves) == 1.0f);
    CHECK (h.p.getLiveValue (pid::clockValue) == 0.0f);
    h.block (64, nrpn (161, 1)); // Down
    h.block (64, nrpn (162, 2)); // 3 octaves
    h.block (64, nrpn (163, 9)); // 32nd
    CHECK (h.p.getLiveValue (pid::arpMode) == 1.0f);
    CHECK (h.p.getLiveValue (pid::arpOctaves) == 2.0f);
    CHECK (h.p.getLiveValue (pid::clockValue) == 9.0f);
    CHECK (h.p.getArpeggiator().getSettings().on);
    CHECK (h.p.getArpeggiator().getSettings().mode == dsp::ArpMode::down);
    CHECK (h.p.getArpeggiator().getSettings().octaves == 3);
    h.block (64, nrpn (160, 0)); // off
    CHECK_FALSE (h.p.getArpeggiator().getSettings().on);
    // The host parameter follows on the message timer.
    h.p.getMessageTimer().timerCallback();
    CHECK (h.p.getState().getRawParameterValue (pid::clockValue)->load() == 9.0f);
}

TEST_CASE ("Plug-in arpeggiator: a CC switching it on inside a block takes the held keys at that sample", "[plugin][arp][midi]")
{
    Host h;
    h.head.playing = false; // free-running: the arpeggio starts on the switch
    h.block (300, notes ({ 60, 64 })); // both keys sound as played notes
    CHECK (h.gatedNotes() == std::set<int> { 60, 64 });
    juce::MidiBuffer at;
    at.addEvent (juce::MidiMessage::controllerEvent (1, 58, 127), 1);
    h.block (2, at); // the switch at the block's second sample
    CHECK (h.gatedNotes() == std::set<int> { 60 }); // the arpeggio's first note, at once
}

TEST_CASE ("Plug-in Arp Beat Sync: free-running, a key waits for the clock's beat (#202)", "[plugin][arp][beatsync]")
{
    // 16th notes at 120 BPM, 48 kHz: a step every 6000 samples on the free clock,
    // which starts at 0. The key comes at sample 1000.
    for (bool beatSync : { false, true })
    {
        INFO ("beat sync " << beatSync);
        Host h;
        h.head.playing = false;
        h.set (pid::arpOn, 1.0f);
        h.set (pid::clockValue, 6.0f);
        h.set (pid::arpBeatSync, beatSync ? 1.0f : 0.0f);
        h.block (1000);
        CHECK (h.p.getArpeggiator().getSettings().beatSync == beatSync);
        h.block (64, notes ({ 60 }));
        if (! beatSync)
        {
            CHECK (h.gatedNotes() == std::set<int> { 60 }); // the grid starts on the key
            continue;
        }
        CHECK_FALSE (h.anyGate()); // waits for the beat
        auto run = [&h] (int n) {
            for (; n > 0; n -= 1000)
                h.block (std::min (n, 1000));
        };
        run (6000 - 1064); // samples 1064 to 5999
        CHECK_FALSE (h.anyGate());
        h.block (1); // sample 6000
        CHECK (h.gatedNotes() == std::set<int> { 60 });
        run (2999); // to sample 8999: its gate is half a step, to 9000
        CHECK (h.gatedNotes() == std::set<int> { 60 });
        h.block (1);
        CHECK_FALSE (h.anyGate());
    }
}

TEST_CASE ("Plug-in arpeggiator: stop, All Notes Off, All Sound Off and disable leave nothing sounding", "[plugin][arp]")
{
    Host h;
    h.set (pid::arpOn, 1.0f);
    h.set (pid::hold, 1.0f);
    h.block (512, notes ({ 60, 63, 67 }));
    h.block (512, notes ({ 60, 63, 67 }, false));
    for (int i = 0; i < 40; ++i)
        h.block (512);
    CHECK (h.p.getArpeggiator().keyCount() == 3); // latched
    // Stop: the internal clock carries the latched arpeggio on.
    h.head.playing = false;
    std::set<int> heard;
    for (int i = 0; i < 60; ++i)
    {
        h.block (512);
        for (int n : h.gatedNotes())
            heard.insert (n);
    }
    CHECK (heard == std::set<int> { 60, 63, 67 });
    // All Notes Off forgets the latched keys: nothing sounds any more.
    h.block (64, ccs ({ { 123, 0 } }));
    for (int i = 0; i < 40; ++i)
    {
        h.block (512);
        CHECK_FALSE (h.anyGate());
    }
    CHECK (h.p.getArpeggiator().keyCount() == 0);

    // All Sound Off the same, and silences at once.
    h.block (512, notes ({ 50, 55 }));
    for (int i = 0; i < 30; ++i)
        h.block (512);
    h.block (64, ccs ({ { 120, 0 } }));
    CHECK (h.p.getEngine().activeVoiceCount() == 0);
    for (int i = 0; i < 30; ++i)
        h.block (512);
    CHECK (h.p.getEngine().activeVoiceCount() == 0);

    // Disable inside a gate: the arpeggiated note ends at once; then keys play as usual.
    h.set (pid::hold, 0.0f);
    h.block (512, notes ({ 62 }));
    h.block (512);
    CHECK (h.gatedNotes() == std::set<int> { 62 }); // in the gate of the first note
    h.set (pid::arpOn, 0.0f);
    h.block (512);
    CHECK_FALSE (h.anyGate());
    h.block (512, notes ({ 62 }, false));
    h.block (512, notes ({ 65 }));
    CHECK (h.gatedNotes() == std::set<int> { 65 });
    h.block (512, notes ({ 65 }, false));
    CHECK_FALSE (h.anyGate());
}

TEST_CASE ("Plug-in Hold with the arpeggiator off holds notes like the sustain pedal", "[plugin][arp][hold]")
{
    Host h;
    h.set (pid::hold, 1.0f);
    h.block (256, notes ({ 60, 64 }));
    h.block (256, notes ({ 60, 64 }, false));
    CHECK (h.gatedNotes() == std::set<int> { 60, 64 });
    // CC 121 (pedal up) does not release what Hold holds.
    h.block (256, ccs ({ { 121, 0 } }));
    CHECK (h.gatedNotes() == std::set<int> { 60, 64 });
    h.set (pid::hold, 0.0f);
    h.block (256);
    CHECK_FALSE (h.anyGate());
}

TEST_CASE ("Plug-in sustain pedal: All Notes Off keeps it down; All Sound Off and Reset All Controllers lift it (#200)", "[plugin][arp][pedal]")
{
    // INFERRED (#200): All Notes Off does not override the pedal (MIDI 1.0
    // rule); CC 120 (panic) and CC 121 (RP-015) lift it. Hold is a panel
    // switch: none of them releases it.
    auto pressAndRelease = [] (Host& h, int note) {
        h.block (256, notes ({ note }));
        h.block (256, notes ({ note }, false));
    };
    SECTION ("CC 123: a note played afterwards is held until the pedal comes up")
    {
        Host h;
        h.block (256, ccs ({ { 64, 127 } }));
        pressAndRelease (h, 60);
        CHECK (h.gatedNotes() == std::set<int> { 60 });
        h.block (256, ccs ({ { 123, 0 } }));
        CHECK_FALSE (h.anyGate()); // the notes the pedal held end too
        pressAndRelease (h, 64);
        CHECK (h.gatedNotes() == std::set<int> { 64 }); // the pedal is still down
        h.block (256, ccs ({ { 64, 0 } }));
        CHECK_FALSE (h.anyGate());
    }
    SECTION ("CC 120: the pedal comes up; a note played afterwards ends at its note-off")
    {
        Host h;
        h.block (256, ccs ({ { 64, 127 } }));
        pressAndRelease (h, 60);
        h.block (256, ccs ({ { 120, 0 } }));
        CHECK (h.p.getEngine().activeVoiceCount() == 0);
        pressAndRelease (h, 64);
        CHECK_FALSE (h.anyGate());
        // A new pedal-down works again (the arpeggiator and engine agree).
        h.block (256, ccs ({ { 64, 127 } }));
        pressAndRelease (h, 67);
        CHECK (h.gatedNotes() == std::set<int> { 67 });
        h.block (256, ccs ({ { 64, 0 } }));
        CHECK_FALSE (h.anyGate());
    }
    SECTION ("prepareToPlay (re-activation): the pedal comes up")
    {
        Host h;
        h.block (256, ccs ({ { 64, 127 } }));
        h.p.prepareToPlay (h.sr, 2048);
        pressAndRelease (h, 64);
        CHECK_FALSE (h.anyGate());
    }
    SECTION ("CC 121: the pedal comes up")
    {
        Host h;
        h.block (256, ccs ({ { 64, 127 } }));
        pressAndRelease (h, 60);
        h.block (256, ccs ({ { 121, 0 } }));
        CHECK_FALSE (h.anyGate());
        pressAndRelease (h, 64);
        CHECK_FALSE (h.anyGate());
    }
    SECTION ("CC 120 with Hold on (arpeggiator off): Hold still holds")
    {
        Host h;
        h.set (pid::hold, 1.0f);
        h.block (256, ccs ({ { 64, 127 } }));
        h.block (256, ccs ({ { 120, 0 } }));
        pressAndRelease (h, 62);
        CHECK (h.gatedNotes() == std::set<int> { 62 });
        h.set (pid::hold, 0.0f);
        h.block (256);
        CHECK_FALSE (h.anyGate());
    }
    SECTION ("Arpeggiator on: after CC 123 the pedal still keeps released keys, after CC 120 it does not")
    {
        Host h;
        h.set (pid::arpOn, 1.0f);
        h.block (256, ccs ({ { 64, 127 } }));
        h.block (256, ccs ({ { 123, 0 } }));
        pressAndRelease (h, 60);
        CHECK (h.p.getArpeggiator().keyCount() == 1);
        h.block (256, ccs ({ { 120, 0 } }));
        CHECK (h.p.getArpeggiator().keyCount() == 0);
        pressAndRelease (h, 64);
        CHECK (h.p.getArpeggiator().keyCount() == 0);
    }
}

namespace
{
/** MPE Configuration Message on the master channel: N note channels (2..N+1). */
juce::MidiBuffer mcm (int members) { return ccs ({ { 101, 0 }, { 100, 6 }, { 6, members } }); }

void setMpe (NocturneProcessor& p, bool on)
{
    midi::MpeConfig c;
    c.on = on;
    p.setMpeConfig (c);
}

/** Arpeggiator and Hold on; a chord played and let go stays latched. */
void latchChord (Host& h)
{
    h.set (pid::arpOn, 1.0f);
    h.set (pid::hold, 1.0f);
    h.block (512, notes ({ 60, 63, 67 }));
    h.block (512, notes ({ 60, 63, 67 }, false));
    for (int i = 0; i < 20; ++i)
        h.block (512);
    REQUIRE (h.p.getArpeggiator().keyCount() == 3);
}

/** Notes gated over n blocks of 512 samples (16th at 120 BPM: a step every 6000). */
std::set<int> heardOver (Host& h, int n)
{
    std::set<int> heard;
    for (int i = 0; i < n; ++i)
    {
        h.block (512);
        for (int note : h.gatedNotes())
            heard.insert (note);
    }
    return heard;
}

juce::MemoryBlock sessionWith (bool mpeOn)
{
    NocturneProcessor a;
    setMpe (a, mpeOn);
    for (auto [id, v] : { std::pair { pid::arpOn, 1.0f }, { pid::hold, 1.0f } })
    {
        auto* prm = a.getState().getParameter (id);
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    }
    juce::MemoryBlock mb;
    a.getStateInformation (mb);
    return mb;
}
} // namespace

TEST_CASE ("Plug-in arpeggiator: an MPE zone change forgets the latched keys, as All Notes Off does (#226)", "[plugin][arp][mpe]")
{
    // INFERRED (#226): a zone change while MPE is on ends the notes; the
    // arpeggiator's keys, latched ones too, end with them, so it does not
    // start again at its next step what the engine has just ended.
    Host h;
    setMpe (h.p, true);
    latchChord (h);
    CHECK (heardOver (h, 30) == std::set<int> { 60, 63, 67 });
    // CC 6 after an NRPN selection is not a Configuration Message: nothing ends.
    h.block (64, ccs ({ { 99, 0 }, { 98, 6 }, { 6, 3 } }));
    REQUIRE (h.p.getMpeZoneMembers() == 15);
    CHECK (h.p.getArpeggiator().keyCount() == 3);
    CHECK (heardOver (h, 30) == std::set<int> { 60, 63, 67 });
    h.block (64, mcm (3)); // note channels 2-4 now
    REQUIRE (h.p.getMpeZoneMembers() == 3);
    CHECK (h.p.getArpeggiator().keyCount() == 0);
    CHECK (heardOver (h, 40).empty()); // several steps: nothing starts again
    // Hold is still on (a panel switch): the next keys latch as before.
    h.block (512, notes ({ 62 }));
    h.block (512, notes ({ 62 }, false));
    CHECK (h.p.getArpeggiator().keyCount() == 1);
    CHECK (heardOver (h, 30) == std::set<int> { 62 });
    // An MCM that repeats the zone in use changes nothing: the keys stay.
    h.block (64, mcm (3));
    CHECK (h.p.getArpeggiator().keyCount() == 1);
    CHECK (heardOver (h, 30) == std::set<int> { 62 });

    SECTION ("the pedal stays down, as after CC 123")
    {
        h.set (pid::hold, 0.0f);
        h.block (64, ccs ({ { 64, 127 } }));
        h.block (64, mcm (5));
        h.block (512, notes ({ 65 }));
        h.block (512, notes ({ 65 }, false));
        CHECK (h.p.getArpeggiator().keyCount() == 1); // the pedal keeps the released key
        h.block (64, ccs ({ { 64, 0 } }));
        CHECK (h.p.getArpeggiator().keyCount() == 0);
    }
    SECTION ("MPE off: an MCM is taken but ends nothing")
    {
        setMpe (h.p, false); // the switch itself ends the notes (#58)
        h.block (64);
        h.block (512, notes ({ 64 }));
        h.block (512, notes ({ 64 }, false));
        REQUIRE (h.p.getArpeggiator().keyCount() == 1);
        h.block (64, mcm (6));
        CHECK (h.p.getMpeZoneMembers() == 6);
        CHECK (h.p.getArpeggiator().keyCount() == 1);
        CHECK (heardOver (h, 30) == std::set<int> { 64 });
    }
}

TEST_CASE ("Plug-in arpeggiator: the zone reset of a session load forgets the latched keys only when the zone changes (#226)", "[plugin][arp][mpe][state]")
{
    SECTION ("MPE on, zone changed: the keys end with the zone")
    {
        const auto session = sessionWith (true);
        Host h;
        setMpe (h.p, true);
        h.block (64, mcm (3)); // before any key: ends nothing
        latchChord (h);
        CHECK (heardOver (h, 30) == std::set<int> { 60, 63, 67 });
        h.p.setStateInformation (session.getData(), (int) session.getSize());
        h.block (64);
        REQUIRE (h.p.getMpeZoneMembers() == 15);
        REQUIRE (h.p.getMpeConfig().on);
        CHECK (h.p.getArpeggiator().keyCount() == 0);
        CHECK (heardOver (h, 40).empty());
    }
    SECTION ("MPE on, zone unchanged: the arpeggio goes on")
    {
        const auto session = sessionWith (true);
        Host h;
        setMpe (h.p, true);
        latchChord (h);
        CHECK (heardOver (h, 30) == std::set<int> { 60, 63, 67 });
        h.p.setStateInformation (session.getData(), (int) session.getSize());
        h.block (64);
        CHECK (h.p.getArpeggiator().keyCount() == 3);
        CHECK (heardOver (h, 30) == std::set<int> { 60, 63, 67 });
    }
    SECTION ("MPE off: a load with the arpeggiator running is unaffected, even with the zone reset")
    {
        const auto session = sessionWith (false);
        Host h;
        h.block (64, mcm (3)); // taken while MPE is off
        latchChord (h);
        CHECK (heardOver (h, 30) == std::set<int> { 60, 63, 67 });
        h.p.setStateInformation (session.getData(), (int) session.getSize());
        h.block (64);
        REQUIRE (h.p.getMpeZoneMembers() == 15);
        REQUIRE_FALSE (h.p.getMpeConfig().on);
        CHECK (h.p.getArpeggiator().keyCount() == 3);
        CHECK (heardOver (h, 30) == std::set<int> { 60, 63, 67 });
    }
}

TEST_CASE ("Plug-in arpeggiator state: saved and restored; an older session loads with it off", "[plugin][arp][state]")
{
    {
        Host a;
        a.set (pid::arpOn, 1.0f);
        a.set (pid::arpMode, 3.0f);
        a.set (pid::arpOctaves, 2.0f);
        a.set (pid::clockValue, 9.0f);
        a.set (pid::hold, 1.0f);
        a.set (pid::arpBeatSync, 1.0f);
        juce::MemoryBlock mb;
        a.p.getStateInformation (mb);
        NocturneProcessor b;
        b.setStateInformation (mb.getData(), (int) mb.getSize());
        for (auto [id, v] : { std::pair { pid::arpOn, 1.0f }, { pid::arpMode, 3.0f }, { pid::arpOctaves, 2.0f },
                              { pid::clockValue, 9.0f }, { pid::hold, 1.0f }, { pid::arpBeatSync, 1.0f } })
        {
            INFO (id);
            CHECK (b.getState().getRawParameterValue (id)->load() == v);
        }
    }
    // A session written before the arpeggiator existed (current version, no arp IDs).
    Host h;
    h.set (pid::arpOn, 1.0f); // must be reset by the load
    h.set (pid::hold, 1.0f);
    h.set (pid::arpBeatSync, 1.0f);
    const auto tag = h.p.getState().state.getType().toString();
    juce::MemoryBlock mb;
    const auto xml = juce::parseXML ("<" + tag + " stateVersion=\"2\"><PARAM id=\"lpf_cutoff\" value=\"120\"/></" + tag + ">");
    REQUIRE (xml != nullptr);
    juce::AudioProcessor::copyXmlToBinary (*xml, mb);
    h.p.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (h.p.getState().getRawParameterValue (pid::arpOn)->load() == 0.0f);
    CHECK (h.p.getState().getRawParameterValue (pid::hold)->load() == 0.0f);
    CHECK (h.p.getState().getRawParameterValue (pid::clockValue)->load() == 6.0f);
    CHECK (h.p.getState().getRawParameterValue (pid::arpBeatSync)->load() == 0.0f); // #202: older sessions too
    // It plays as before: a chord sounds as a chord, at once.
    h.block (64, notes ({ 60, 64, 67 }));
    CHECK (h.gatedNotes() == std::set<int> { 60, 64, 67 });
    CHECK_FALSE (h.p.getArpeggiator().getSettings().on);
}

TEST_CASE ("Plug-in arpeggiator fuzz: random MIDI, parameters and transport leave no note stuck", "[plugin][arp][fuzz]")
{
    for (unsigned seed = 1; seed <= 6; ++seed)
    {
        INFO ("seed " << seed);
        std::mt19937 rng (seed);
        auto uni = [&rng] (int lo, int hi) { return std::uniform_int_distribution<int> (lo, hi) (rng); };
        Host h (uni (0, 1) ? 44100.0 : 96000.0);
        h.head.bpm = 60.0 + uni (0, 190);
        std::set<int> down;
        juce::MemoryBlock saved;
        for (int b = 0; b < 600; ++b)
        {
            const int n = uni (1, 2048);
            juce::MidiBuffer m;
            // Event times in order, so the bookkeeping of held keys below
            // follows the order the processor sees them in.
            std::vector<int> times ((size_t) uni (0, 4));
            for (auto& t : times)
                t = uni (0, n - 1);
            std::sort (times.begin(), times.end());
            for (int at : times)
            {
                const int what = uni (0, 99);
                if (what < 4 && ! down.empty())
                {
                    // Note On with velocity 0 = Note Off.
                    auto it = down.begin();
                    std::advance (it, uni (0, (int) down.size() - 1));
                    m.addEvent (juce::MidiMessage::noteOn (1, *it, (juce::uint8) 0), at);
                    down.erase (it);
                }
                else if (what < 35)
                {
                    const int note = uni (0, 3) == 0 ? uni (100, 127) : uni (40, 80); // high: octave copies past 127
                    m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) uni (1, 127)), at);
                    down.insert (note);
                }
                else if (what < 65 && ! down.empty())
                {
                    auto it = down.begin();
                    std::advance (it, uni (0, (int) down.size() - 1));
                    m.addEvent (juce::MidiMessage::noteOff (1, *it), at);
                    down.erase (it);
                }
                else if (what < 72)
                    m.addEvent (juce::MidiMessage::controllerEvent (1, 64, uni (0, 1) * 127), at);
                else if (what < 90)
                    m.addEvent (juce::MidiMessage::controllerEvent (1, uni (58, 62), uni (0, 127)), at);
                else if (what < 94)
                    m.addEvent (juce::MidiMessage::controllerEvent (1, 121, 0), at);
                else if (what < 97)
                {
                    m.addEvent (juce::MidiMessage::controllerEvent (1, 123, 0), at);
                    down.clear();
                }
                else
                {
                    m.addEvent (juce::MidiMessage::controllerEvent (1, 120, 0), at);
                    down.clear();
                }
            }
            if (uni (0, 99) < 3)
                h.set (pid::hold, (float) uni (0, 1));
            if (uni (0, 99) < 4) // unison, voice count / Chord, key mode, chord memory
            {
                h.set (pid::unisonOn, (float) uni (0, 1));
                h.set (pid::unisonMode, (float) uni (0, 6));
                h.set (pid::keyMode, (float) uni (0, 5));
                h.set (pid::chordSize, (float) uni (0, 6));
                h.set (pid::chordNote1, (float) uni (30, 127));
                h.set (pid::chordNote2, (float) uni (30, 127));
            }
            if (b == 100)
                h.p.getStateInformation (saved);
            if (b > 100 && uni (0, 99) < 2) // a state restore while playing
                h.p.setStateInformation (saved.getData(), (int) saved.getSize());
            if (uni (0, 99) < 3)
                h.head.playing = ! h.head.playing;
            if (uni (0, 99) < 2)
                h.ppqOffset = uni (-8, 8); // seek / loop
            h.block (n, m);
        }
        // Wind down: every key up, pedal up, Hold off, then a few seconds.
        juce::MidiBuffer m;
        for (int note : down)
            m.addEvent (juce::MidiMessage::noteOff (1, note), 0);
        m.addEvent (juce::MidiMessage::controllerEvent (1, 64, 0), 0);
        h.set (pid::hold, 0.0f);
        h.block (256, m);
        for (int i = 0; i < (int) (3.0 * h.sr / 1024); ++i)
            h.block (1024);
        CHECK_FALSE (h.anyGate());
        CHECK (h.p.getArpeggiator().soundingNote() == -1);
        CHECK (h.p.getArpeggiator().keyCount() == 0);
    }
}
