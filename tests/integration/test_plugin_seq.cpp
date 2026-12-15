// Integration tests: the step sequencer inside the real NocturneProcessor (NOC-SEQ-002, #49).
// Its notes take the engine's own note path at sample-accurate ticks; the
// sequence is recorded from MIDI keys, saved in the session state, loaded
// lock-free while audio runs; the arpeggiator steps aside; nothing is left sounding.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <random>
#include <set>
#include <thread>
#include <vector>

#include "dsp/sequencing/SequenceEdit.h"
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
    float get (const char* id) { return p.getState().getRawParameterValue (id)->load(); }

    std::vector<float> block (int n, juce::MidiBuffer midi = {})
    {
        head.ppq = (double) samples * head.bpm / (60.0 * sr);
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
};

juce::MidiBuffer keys (std::initializer_list<int> ns, bool on = true, int at = 0, int vel = 100)
{
    juce::MidiBuffer m;
    for (int n : ns)
        m.addEvent (on ? juce::MidiMessage::noteOn (1, n, (juce::uint8) vel) : juce::MidiMessage::noteOff (1, n), at);
    return m;
}

juce::MidiBuffer nrpn (int number, int v, int at = 0)
{
    juce::MidiBuffer m;
    int pos = at;
    for (auto [c, val] : { std::pair { 99, number >> 7 }, { 98, number & 127 }, { 6, v >> 7 }, { 38, v & 127 } })
        m.addEvent (juce::MidiMessage::controllerEvent (1, c, val), pos++);
    return m;
}

dsp::SeqStep step (std::initializer_list<std::pair<int, int>> nv)
{
    dsp::SeqStep s;
    for (auto [n, v] : nv)
        REQUIRE (s.addNote (n, v));
    return s;
}

dsp::SeqPattern demo()
{
    dsp::SeqPattern p;
    p.length = 6;
    p.steps[0] = step ({ { 60, 100 }, { 64, 90 }, { 67, 80 } });
    p.steps[1] = dsp::SeqStep::makeTie();
    p.steps[2] = dsp::SeqStep::makeRest();
    p.steps[3] = step ({ { 62, 127 } });
    p.steps[4] = step ({ { 48, 30 }, { 55, 60 }, { 59, 90 }, { 62, 100 }, { 65, 110 }, { 69, 127 } });
    p.steps[5] = dsp::SeqStep::makeTie();
    return p;
}

/** The MIDI a player would send for demo() at 16th, 120 BPM, 48 kHz (step 6000, gate 3000). */
juce::MidiBuffer demoAsMidi (int start, int n)
{
    struct Ev
    {
        int at;
        bool on;
        int note, vel;
    };
    std::vector<Ev> loop {
        { 0, true, 60, 100 },  { 0, true, 64, 90 },  { 0, true, 67, 80 },
        { 9000, false, 60, 0 }, { 9000, false, 64, 0 }, { 9000, false, 67, 0 },
        { 18000, true, 62, 127 }, { 21000, false, 62, 0 },
        { 24000, true, 48, 30 }, { 24000, true, 55, 60 }, { 24000, true, 59, 90 },
        { 24000, true, 62, 100 }, { 24000, true, 65, 110 }, { 24000, true, 69, 127 },
        { 33000, false, 48, 0 }, { 33000, false, 55, 0 }, { 33000, false, 59, 0 },
        { 33000, false, 62, 0 }, { 33000, false, 65, 0 }, { 33000, false, 69, 0 },
    };
    juce::MidiBuffer m;
    for (int i = start; i < start + n; ++i)
        for (const auto& e : loop)
            if (i % 36000 == e.at)
                m.addEvent (e.on ? juce::MidiMessage::noteOn (1, e.note, (juce::uint8) e.vel) : juce::MidiMessage::noteOff (1, e.note),
                            i - start);
    return m;
}
} // namespace

TEST_CASE ("Plug-in sequencer sounds sample for sample like the same notes played as MIDI, any block size", "[plugin][seq]")
{
    const int total = 36000 * 2 + 5000;
    for (int bs : { 1, 37, 512 })
    {
        INFO ("block " << bs);
        Host h, direct;
        h.p.setSequence (demo());
        h.set (pid::seqOn, 1.0f);
        std::vector<float> seqAudio, directAudio;
        for (int start = 0; start < total; start += bs)
        {
            const int n = std::min (bs, total - start);
            auto a = h.block (n);
            seqAudio.insert (seqAudio.end(), a.begin(), a.end());
            auto d = direct.block (n, demoAsMidi (start, n));
            directAudio.insert (directAudio.end(), d.begin(), d.end());
        }
        CHECK (seqAudio == directAudio);
        float peak = 0.0f;
        for (float x : seqAudio)
            peak = std::max (peak, std::abs (x));
        CHECK (peak > 0.01f);
    }
}

TEST_CASE ("Plug-in sequencer: recorded from MIDI keys and the step buttons, then played and saved", "[plugin][seq][record]")
{
    Host h;
    h.head.playing = false;
    h.set (pid::seqRecord, 1.0f);
    h.block (64);
    CHECK (h.p.getSequencer().isRecording());
    h.block (64, keys ({ 60, 64 }, true, 0, 100));     // a chord, heard while recording
    CHECK (h.gatedNotes() == std::set<int> { 60, 64 });
    h.block (64, keys ({ 60, 64 }, false));            // all up: step 1
    h.set (pid::seqRestTie, 1.0f);                     // one press, no key: step 2 rest
    h.block (64);
    h.block (64, keys ({ 67 }, true, 0, 50));          // G held ...
    h.set (pid::seqRestTie, 0.0f);                     // ... another press: G is step 3, a tie step 4
    h.block (64);
    h.block (64, keys ({ 67 }, false));
    h.block (64, keys ({ 72 }, true));                 // C5 entered ...
    h.block (64, keys ({ 72 }, false));
    h.set (pid::seqStepBack, 1.0f);                    // ... and erased
    h.block (64);
    h.set (pid::seqRecord, 0.0f);
    h.block (64);
    dsp::SeqPattern want;
    want.length = 4;
    want.steps[0] = step ({ { 60, 100 }, { 64, 100 } });
    want.steps[2] = step ({ { 67, 50 } });
    want.steps[3] = dsp::SeqStep::makeTie();
    CHECK (h.p.getSequence() == want); // published to the message side

    // Saved with the session; a new instance loads it with Record off.
    h.set (pid::seqOn, 1.0f);
    juce::MemoryBlock mb;
    h.p.getStateInformation (mb);
    const auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
    REQUIRE (xml != nullptr);
    CHECK (xml->getIntAttribute ("stateVersion") == state::kCurrentVersion);
    REQUIRE (xml->getChildByName ("SEQUENCE") != nullptr);
    Host h2;
    h2.p.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (h2.p.getSequence() == want);
    CHECK (h2.get (pid::seqOn) == 1.0f);
    CHECK (h2.get (pid::seqRecord) == 0.0f);
    // It plays: step 1 sounds at once (host stopped, free-running).
    h2.head.playing = false;
    h2.block (64);
    CHECK (h2.gatedNotes() == std::set<int> { 60, 64 });
}

TEST_CASE ("Plug-in sequencer: older sessions load with the sequencer off and empty", "[plugin][seq][state][migration]")
{
    Host h;
    h.p.setSequence (demo());
    h.set (pid::seqOn, 1.0f);
    h.block (64);
    const auto tag = h.p.getState().state.getType().toString();
    for (const char* version : { "1", "2" })
    {
        INFO ("version " << version);
        // A version-2 session written before the sequencer: no SEQUENCE, no seq_* values.
        // Even a stray SEQUENCE element in a version-2 session is ignored.
        const juce::String text = "<" + tag + " stateVersion=\"" + version + "\"><PARAM id=\"lpf_cutoff\" value=\"120\"/>"
                                  "<SEQUENCE data=\"seq_length 1&#10;seq_step 1 note 60:1&#10;\"/></" + tag + ">";
        auto xml = juce::parseXML (text);
        REQUIRE (xml != nullptr);
        juce::MemoryBlock mb;
        juce::AudioProcessor::copyXmlToBinary (*xml, mb);
        h.p.setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (h.p.getSequence() == dsp::SeqPattern {});
        CHECK (h.get (pid::seqOn) == 0.0f);
        h.block (64);
        CHECK (h.gatedNotes().empty());
        CHECK_FALSE (h.p.getSequencer().isPlaying());
        h.p.setSequence (demo());
    }
    SECTION ("a version-3 session with a damaged SEQUENCE loads what it can")
    {
        const juce::String text = "<" + tag + " stateVersion=\"3\"><SEQUENCE data=\"seq_length 2&#10;seq_step 1 note 61:7&#10;"
                                  "seq_step 2 note bad&#10;junk\"/></" + tag + ">";
        auto xml = juce::parseXML (text);
        juce::MemoryBlock mb;
        juce::AudioProcessor::copyXmlToBinary (*xml, mb);
        h.p.setStateInformation (mb.getData(), (int) mb.getSize());
        dsp::SeqPattern want;
        want.length = 2;
        want.steps[0] = step ({ { 61, 7 } });
        CHECK (h.p.getSequence() == want);
    }
}

TEST_CASE ("Plug-in sequencer: NRPN 168 switches Play at the event's sample", "[plugin][seq][midi]")
{
    Host h;
    h.head.playing = false;
    h.p.setSequence (demo());
    h.block (64);
    h.block (100, nrpn (168, 1, 10)); // the data LSB lands at sample 13
    CHECK (h.p.getLiveValue (pid::seqOn) == 1.0f);
    CHECK (h.p.getSequencer().isPlaying());
    CHECK (h.gatedNotes() == std::set<int> { 60, 64, 67 });
    h.block (100, nrpn (168, 0));
    CHECK (h.gatedNotes().empty());
    h.p.getMessageTimer().timerCallback();
    CHECK (h.get (pid::seqOn) == 0.0f);
}

TEST_CASE ("Plug-in sequencer and arpeggiator: while the sequence plays, keys play along unarpeggiated", "[plugin][seq][arp]")
{
    Host h;
    h.head.playing = false;
    dsp::SeqPattern p;
    p.length = 1;
    p.steps[0] = step ({ { 40, 100 } });
    h.p.setSequence (p);
    h.set (pid::arpOn, 1.0f);
    h.set (pid::seqOn, 1.0f);
    h.block (64, keys ({ 70, 74 }));
    CHECK_FALSE (h.p.getArpeggiator().getSettings().on);
    CHECK (h.gatedNotes() == std::set<int> { 40, 70, 74 }); // the step and both keys at once
    h.set (pid::seqOn, 0.0f);                                // Play off: the arpeggiator takes the keys
    h.block (64);
    CHECK (h.p.getArpeggiator().getSettings().on);
    CHECK (h.gatedNotes() == std::set<int> { 70 }); // the arpeggio's first note
    h.block (64, keys ({ 70, 74 }, false));
    h.set (pid::arpOn, 0.0f);
    h.block (64);
    CHECK (h.gatedNotes().empty());
}

TEST_CASE ("Plug-in sequencer: Unison on, a key transposes the playing sequence and does not sound", "[plugin][seq][transpose]")
{
    Host h;
    dsp::SeqPattern p;
    p.length = 1;
    p.steps[0] = step ({ { 60, 100 } });
    h.p.setSequence (p);
    h.set (pid::unisonOn, 1.0f);
    h.set (pid::seqOn, 1.0f);
    h.block (1000, keys ({ 67 }, true, 500)); // +7 from the next step
    h.block (5000);
    CHECK (h.gatedNotes().empty()); // the key itself is not played
    h.block (1000);                 // step 2 at 6000
    CHECK (h.gatedNotes() == std::set<int> { 67 });
    h.block (64, keys ({ 67 }, false));
    CHECK (h.gatedNotes() == std::set<int> { 67 }); // its release is taken, the step's note goes on
}

TEST_CASE ("Plug-in sequencer: sequences loaded from another thread while audio runs arrive whole", "[plugin][seq][thread]")
{
    Host h;
    h.set (pid::seqOn, 1.0f);
    auto make = [] (int k) {
        dsp::SeqPattern p;
        p.length = 1 + k % 64;
        for (int i = 0; i < p.length; ++i)
            p.steps[(size_t) i] = step ({ { 30 + k % 60, 1 + k % 127 }, { 31 + k % 60, 1 + k % 127 } });
        return p;
    };
    // Built here: step() asserts (REQUIRE), which must not run on the loader thread.
    std::vector<dsp::SeqPattern> patterns;
    for (int k = 0; k < 1024; ++k)
        patterns.push_back (make (k));
    std::atomic<bool> stop { false };
    std::atomic<int> loads { 0 };
    std::thread loader ([&] {
        juce::MemoryBlock mb;
        for (int k = 0; ! stop.load(); ++k)
        {
            if (k % 2 == 0)
                h.p.setSequence (patterns[(size_t) k % patterns.size()]);
            else
            {
                // A full session restore, as a host may do off the message thread.
                const auto text = "<" + h.p.getState().state.getType().toString() + " stateVersion=\"3\"><PARAM id=\"seq_on\" value=\"1\"/>"
                                  "<SEQUENCE data=\"" + juce::String (state::writeSequenceLines (patterns[(size_t) k % patterns.size()])).replace ("\n", "&#10;") + "\"/></"
                                  + h.p.getState().state.getType().toString() + ">";
                if (auto xml = juce::parseXML (text))
                {
                    juce::AudioProcessor::copyXmlToBinary (*xml, mb);
                    h.p.setStateInformation (mb.getData(), (int) mb.getSize());
                }
            }
            ++loads;
            (void) h.p.getSequence();
        }
    });
    for (int b = 0; b < 3000 || loads.load() < 200; ++b)
    {
        h.block (64 + b % 200);
        // Whatever plays is one of the loaded sequences: its notes sound in pairs (n, n + 1).
        const auto g = h.gatedNotes();
        for (int n : g)
            REQUIRE ((g.count (n + 1) == 1 || g.count (n - 1) == 1));
        REQUIRE (h.p.getSequencer().soundingNoteCount() <= 2);
    }
    stop = true;
    loader.join();
    // The last sequence loaded is the one saved and the one played.
    const auto last = h.p.getSequence();
    h.block (64);
    CHECK (h.p.getSequencer().pattern() == last);
    h.set (pid::seqOn, 0.0f);
    h.block (64);
    CHECK (h.gatedNotes().empty());
}

TEST_CASE ("Plug-in sequencer: a recording made before a load is superseded by it; one made after counts", "[plugin][seq][thread]")
{
    Host h;
    h.head.playing = false;
    h.set (pid::seqRecord, 1.0f);
    h.block (64);
    h.block (64, keys ({ 50 }));
    h.block (64, keys ({ 50 }, false)); // recorded and published by the audio thread
    dsp::SeqPattern loaded;
    loaded.length = 1;
    loaded.steps[0] = step ({ { 90, 9 } });
    h.p.setSequence (loaded); // before the message side collected the recording
    CHECK (h.p.getSequence() == loaded);
    h.block (64, keys ({ 51 })); // the audio thread takes the load; recording starts over on it
    h.block (64, keys ({ 51 }, false));
    dsp::SeqPattern want;
    want.length = 1;
    want.steps[0] = step ({ { 51, 100 } });
    CHECK (h.p.getSequence() == want); // a recording made after the load counts
}

TEST_CASE ("Plug-in sequencer fuzz: random MIDI, switches, loads and transport leave no note stuck", "[plugin][seq][fuzz]")
{
    for (int seed = 1; seed <= 6; ++seed)
    {
        INFO ("seed " << seed);
        Host h;
        std::mt19937 rng ((unsigned) seed);
        auto uni = [&] (int a, int b) { return std::uniform_int_distribution<int> (a, b) (rng); };
        h.p.setSequence (demo());
        std::set<int> down;
        for (int b = 0; b < 400; ++b)
        {
            if (uni (0, 30) == 0)
                h.head.playing = ! h.head.playing;
            if (uni (0, 40) == 0)
                h.samples = uni (0, 200000); // seek / loop
            if (uni (0, 6) == 0)
            {
                const char* ids[] = { pid::seqOn, pid::seqRecord, pid::seqRestTie, pid::seqStepBack, pid::arpOn, pid::hold, pid::unisonOn };
                const char* id = ids[uni (0, 6)];
                h.set (id, h.get (id) >= 0.5f ? 0.0f : 1.0f);
            }
            if (uni (0, 50) == 0)
            {
                dsp::SeqPattern p;
                p.length = uni (1, 8);
                for (int i = 0; i < p.length; ++i)
                    p.steps[(size_t) i] = uni (0, 2) == 0 ? dsp::SeqStep::makeTie() : step ({ { uni (40, 80), uni (1, 127) } });
                h.p.setSequence (p);
            }
            if (uni (0, 50) == 0)
                h.set (pid::clockValue, (float) uni (0, 9));
            juce::MidiBuffer m;
            const int n = uni (1, 700);
            for (int e = uni (0, 3); e > 0; --e)
            {
                const int at = uni (0, n - 1), note = uni (48, 72), k = uni (0, 9);
                if (k < 4)
                {
                    m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) uni (1, 127)), at);
                    down.insert (note);
                }
                else if (k < 8)
                {
                    m.addEvent (juce::MidiMessage::noteOff (1, note), at);
                    down.erase (note);
                }
                else if (k == 8)
                    m.addEvent (juce::MidiMessage::allNotesOff (1), at);
                else
                    m.addEvent (juce::MidiMessage::controllerEvent (1, 64, uni (0, 1) * 127), at);
            }
            h.block (n, m);
            if (uni (0, 100) == 0)
                h.p.getMessageTimer().timerCallback();
        }
        // Everything off: keys up, pedal up, Play, Record, arp and Hold off.
        juce::MidiBuffer up;
        for (int k : down)
            up.addEvent (juce::MidiMessage::noteOff (1, k), 0);
        up.addEvent (juce::MidiMessage::controllerEvent (1, 64, 0), 0);
        for (const char* id : { pid::seqOn, pid::seqRecord, pid::arpOn, pid::hold })
            h.set (id, 0.0f);
        h.block (64, up);
        // Keys released but no note-off ever came for a few (All Notes Off cleared
        // them): every gate is off now.
        CHECK (h.gatedNotes().empty());
        CHECK (h.p.getSequencer().soundingNoteCount() == 0);
    }
}

TEST_CASE ("Plug-in sequencer: All Notes Off and All Sound Off reach the sequencer", "[plugin][seq][midi]")
{
    for (bool soundOff : { false, true })
    {
        INFO ((soundOff ? "All Sound Off" : "All Notes Off"));
        auto panic = [soundOff] {
            juce::MidiBuffer m;
            m.addEvent (soundOff ? juce::MidiMessage::allSoundOff (1) : juce::MidiMessage::allNotesOff (1), 0);
            return m;
        };
        Host h;
        h.head.playing = false;
        h.p.setSequence (demo());
        h.set (pid::seqOn, 1.0f);
        h.block (64);
        CHECK (h.p.getSequencer().soundingNoteCount() == 3);
        h.block (64, panic()); // its notes end; playback goes on
        CHECK (h.p.getSequencer().soundingNoteCount() == 0);
        CHECK (h.p.getSequencer().isPlaying());
        CHECK (h.gatedNotes().empty());

        // While recording, the keys count as released: the chord is entered.
        h.set (pid::seqOn, 0.0f);
        h.set (pid::seqRecord, 1.0f);
        h.block (64);
        h.block (64, keys ({ 50 }));
        h.block (64, panic());
        h.block (64, keys ({ 52 }));
        h.block (64, keys ({ 52 }, false));
        dsp::SeqPattern want;
        want.length = 2;
        want.steps[0] = step ({ { 50, 100 } });
        want.steps[1] = step ({ { 52, 100 } });
        CHECK (h.p.getSequence() == want);
    }
}

TEST_CASE ("Plug-in sequencer: an MPE zone change ends its notes, as All Notes Off does (#226)", "[plugin][seq][mpe]")
{
    // INFERRED (#226): the engine ends every note at a zone change while MPE
    // is on; the sequencer's notes end with it (playback goes on), so the
    // sequencer and the engine agree on what sounds.
    auto mcm = [] (int members) {
        juce::MidiBuffer m;
        int pos = 0;
        for (auto [c, v] : { std::pair { 101, 0 }, { 100, 6 }, { 6, members } })
            m.addEvent (juce::MidiMessage::controllerEvent (1, c, v), pos++);
        return m;
    };
    auto mpe = [] (bool on) {
        midi::MpeConfig c;
        c.on = on;
        return c;
    };
    Host h;
    h.head.playing = false;
    h.p.setMpeConfig (mpe (true));
    h.p.setSequence (demo());
    h.set (pid::seqOn, 1.0f);
    h.block (64);
    REQUIRE (h.p.getSequencer().soundingNoteCount() == 3);
    h.block (64, mcm (3));
    CHECK (h.p.getSequencer().soundingNoteCount() == 0);
    CHECK (h.p.getSequencer().isPlaying());
    CHECK (h.gatedNotes().empty());
    // Playback goes on: the next step with notes plays (step 3, note 62).
    std::set<int> heard;
    for (int i = 0; i < 40; ++i)
    {
        h.block (512);
        for (int n : h.gatedNotes())
            heard.insert (n);
    }
    CHECK (heard.count (62) == 1);

    // The zone reset of a session load (MPE on, zone changed) does the same.
    juce::MemoryBlock session;
    {
        NocturneProcessor a;
        a.setMpeConfig (mpe (true));
        a.setSequence (demo());
        auto* prm = a.getState().getParameter (pid::seqOn);
        prm->setValueNotifyingHost (prm->convertTo0to1 (1.0f));
        a.getStateInformation (session);
    }
    Host g;
    g.head.playing = false;
    g.p.setMpeConfig (mpe (true));
    g.block (64, mcm (3));
    g.p.setSequence (demo());
    g.set (pid::seqOn, 1.0f);
    g.block (64);
    REQUIRE (g.p.getSequencer().soundingNoteCount() == 3);
    g.p.setStateInformation (session.getData(), (int) session.getSize());
    g.block (64);
    REQUIRE (g.p.getMpeZoneMembers() == 15);
    CHECK (g.p.getSequencer().soundingNoteCount() == 0);
    CHECK (g.p.getSequencer().isPlaying());
    CHECK (g.gatedNotes().empty());
    std::set<int> heardAfterLoad;
    for (int i = 0; i < 40; ++i)
    {
        g.block (512);
        for (int n : g.gatedNotes())
            heardAfterLoad.insert (n);
    }
    CHECK (heardAfterLoad.count (62) == 1); // a later step plays
}

TEST_CASE ("Plug-in sequencer: actions are written as 0 in the session", "[plugin][seq][state]")
{
    Host h;
    for (const char* id : { pid::chordLearn, pid::seqRecord, pid::seqRestTie, pid::seqStepBack })
        h.set (id, 1.0f);
    h.set (pid::seqOn, 1.0f);
    juce::MemoryBlock mb;
    h.p.getStateInformation (mb);
    const auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
    REQUIRE (xml != nullptr);
    auto valueOf = [&] (const char* id) {
        for (auto* e : xml->getChildWithTagNameIterator ("PARAM"))
            if (e->getStringAttribute ("id") == id)
                return e->getDoubleAttribute ("value", -1.0);
        return -1.0;
    };
    for (const char* id : { pid::chordLearn, pid::seqRecord, pid::seqRestTie, pid::seqStepBack })
    {
        INFO (id);
        CHECK (valueOf (id) == 0.0);
        CHECK (h.get (id) == 1.0f); // the live parameter is not touched
    }
    CHECK (valueOf (pid::seqOn) == 1.0); // Play is program data: saved as set
}

TEST_CASE ("Plug-in sequencer: a latched Hold does not sustain the sequence into a wash", "[plugin][seq][arp][hold]")
{
    Host h;
    h.head.playing = false;
    dsp::SeqPattern p;
    p.length = 4;
    for (int i = 0; i < 4; ++i)
        p.steps[(size_t) i] = step ({ { 60 + 2 * i, 100 } });
    h.p.setSequence (p);
    h.set (pid::arpOn, 1.0f);
    h.set (pid::hold, 1.0f);
    h.block (64, keys ({ 48 }));
    h.block (64, keys ({ 48 }, false)); // the arpeggio is latched
    h.set (pid::seqOn, 1.0f);
    std::size_t most = 0;
    for (int b = 0; b < 600; ++b) // two loops of 16ths at 120 BPM
    {
        h.block (100);
        most = std::max (most, h.gatedNotes().size());
        if (b % 60 == 45) // late in a step (gate 3000 of 6000): nothing sounds
            CHECK (h.gatedNotes().empty());
    }
    CHECK (most == 1); // one step's note at a time, never a held pile
}

TEST_CASE ("Plug-in sequencer: a recording marks the project as changed", "[plugin][seq][record]")
{
    struct Listener final : juce::AudioProcessorListener
    {
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override
        {
            if (d.nonParameterStateChanged)
                ++changes;
        }
        int changes = 0;
    } listener;
    Host h;
    h.head.playing = false;
    h.p.addListener (&listener);
    h.set (pid::seqRecord, 1.0f);
    h.block (64);
    h.p.getMessageTimer().timerCallback();
    const int before = listener.changes;
    h.block (64, keys ({ 50 }));
    h.block (64, keys ({ 50 }, false));
    h.p.getMessageTimer().timerCallback();
    CHECK (listener.changes == before + 1);
    h.p.getMessageTimer().timerCallback(); // nothing new
    CHECK (listener.changes == before + 1);
    h.p.removeListener (&listener);
}

namespace
{
/** Counts the host notifications that mark the project as modified. */
struct DirtyListener final : juce::AudioProcessorListener
{
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override
    {
        if (d.nonParameterStateChanged)
            ++changes;
    }
    int changes = 0;
};

void saveState (NocturneProcessor& p)
{
    juce::MemoryBlock mb;
    p.getStateInformation (mb);
    REQUIRE (mb.getSize() > 0);
}
} // namespace

TEST_CASE ("Plug-in sequencer: a collect that changes nothing never marks the project as changed (#205, P5)",
           "[plugin][seq][record][dirty]")
{
    DirtyListener listener;
    Host h;
    h.head.playing = false;
    dsp::SeqPattern p;
    p.length = 1;
    p.steps[0] = step ({ { 50, 100 } });
    h.p.setSequence (p);
    h.p.addListener (&listener);
    h.block (64);
    // Nothing recorded: saves and timer ticks report nothing.
    for (int i = 0; i < 3; ++i)
    {
        saveState (h.p);
        h.p.getMessageTimer().timerCallback();
    }
    CHECK (listener.changes == 0);
    // A take that enters exactly the loaded sequence: published, but unchanged.
    h.set (pid::seqRecord, 1.0f);
    h.block (64);
    h.block (64, keys ({ 50 }));
    h.block (64, keys ({ 50 }, false));
    h.set (pid::seqRecord, 0.0f);
    h.block (64);
    SECTION ("collected by a save first") { saveState (h.p); }
    SECTION ("collected by the timer") {}
    h.p.getMessageTimer().timerCallback();
    h.p.getMessageTimer().timerCallback();
    saveState (h.p);
    h.p.getMessageTimer().timerCallback();
    CHECK (listener.changes == 0);
    CHECK (h.p.getSequence() == p);
    h.p.removeListener (&listener);
}

TEST_CASE ("Plug-in sequencer: a recording a save collected still marks the project as changed (#205)",
           "[plugin][seq][record][dirty]")
{
    DirtyListener listener;
    Host h;
    h.head.playing = false;
    h.p.addListener (&listener);
    h.set (pid::seqRecord, 1.0f);
    h.block (64);
    h.p.getMessageTimer().timerCallback();
    const int before = listener.changes;
    h.block (64, keys ({ 50 }));
    h.block (64, keys ({ 50 }, false));
    // The host asks for the state (a save, an undo point, a compare) before
    // the timer runs: the recording goes into that state ...
    juce::MemoryBlock mb;
    h.p.getStateInformation (mb);
    CHECK (h.p.getSequence().length == 1);
    CHECK (listener.changes == before);
    // ... and the timer still tells the host, once.
    h.p.getMessageTimer().timerCallback();
    CHECK (listener.changes == before + 1);
    saveState (h.p);
    h.p.getMessageTimer().timerCallback();
    CHECK (listener.changes == before + 1);
    h.p.removeListener (&listener);
}

TEST_CASE ("Plug-in sequencer: a load after a save collected a recording reports nothing (#205)",
           "[plugin][seq][record][dirty]")
{
    DirtyListener listener;
    Host h;
    h.head.playing = false;
    h.set (pid::seqRecord, 1.0f);
    h.block (64);
    h.p.getMessageTimer().timerCallback();
    h.block (64, keys ({ 50 }));
    h.block (64, keys ({ 50 }, false));
    juce::MemoryBlock withRecording;
    h.p.getStateInformation (withRecording); // collects the recording, not yet reported
    h.p.addListener (&listener);
    SECTION ("a session restore")
    {
        h.p.setStateInformation (withRecording.getData(), (int) withRecording.getSize());
    }
    SECTION ("a sequence load") { h.p.setSequence (demo()); }
    h.p.getMessageTimer().timerCallback();
    CHECK (listener.changes == 0); // the loaded project is not modified
    h.p.removeListener (&listener);
}

namespace
{
/** Counts every host notification, whatever its details: each
    updateHostDisplay call (audioProcessorChanged) and each parameter change a
    host could take as an edit. DirtyListener counts only the dirty flag;
    this one also catches a call made with other details. */
struct AnyChangeListener final : juce::AudioProcessorListener
{
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { ++params; }
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override
    {
        ++calls;
        if (d.nonParameterStateChanged)
            ++dirty;
    }
    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) override { ++params; }
    void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override { ++params; }
    int calls = 0, dirty = 0, params = 0;
};

juce::MemoryBlock savedBytes (NocturneProcessor& p)
{
    juce::MemoryBlock mb;
    p.getStateInformation (mb);
    REQUIRE (mb.getSize() > 0);
    return mb;
}

/** The sequence a saved state holds, read back by a fresh processor. */
dsp::SeqPattern sequenceIn (const juce::MemoryBlock& mb)
{
    NocturneProcessor q;
    q.setStateInformation (mb.getData(), (int) mb.getSize());
    return q.getSequence();
}
} // namespace

TEST_CASE ("Plug-in sequencer: repeated saves with nothing new write the same bytes and tell the host nothing (#205, P5)",
           "[plugin][seq][record][dirty]")
{
    Host h;
    h.head.playing = false;
    const auto p = demo();
    h.p.setSequence (p);
    h.block (64);
    h.p.getMessageTimer().timerCallback();
    AnyChangeListener listener;
    h.p.addListener (&listener);
    const auto first = savedBytes (h.p);
    SECTION ("nothing recorded")
    {
        for (int i = 0; i < 4; ++i)
        {
            CHECK (savedBytes (h.p) == first);
            if (i % 2 == 1)
                h.p.getMessageTimer().timerCallback();
            h.block (64);
        }
    }
    SECTION ("a take identical to the saved sequence, collected by a save")
    {
        // Arm and disarm Record outside the count: those are parameter changes.
        h.p.removeListener (&listener);
        dsp::SeqPattern one;
        one.length = 1;
        one.steps[0] = step ({ { 60, 100 }, { 64, 100 }, { 67, 100 } });
        h.p.setSequence (one);
        h.set (pid::seqRecord, 1.0f);
        h.block (64);
        h.block (64, keys ({ 60, 64, 67 }));
        h.block (64, keys ({ 60, 64, 67 }, false));
        h.set (pid::seqRecord, 0.0f);
        h.block (64);
        h.p.addListener (&listener);
        const auto loaded = savedBytes (h.p); // collects the unchanged take
        for (int i = 0; i < 3; ++i)
        {
            CHECK (savedBytes (h.p) == loaded);
            h.p.getMessageTimer().timerCallback();
        }
        CHECK (sequenceIn (loaded) == one);
    }
    CHECK (listener.calls == 0); // no updateHostDisplay, with any details
    CHECK (listener.dirty == 0);
    CHECK (listener.params == 0);
    h.p.removeListener (&listener);
}

TEST_CASE ("Plug-in sequencer: a save that collects a recording keeps it and the host is told once, by the timer (#205)",
           "[plugin][seq][record][dirty]")
{
    Host h;
    h.head.playing = false;
    h.set (pid::seqRecord, 1.0f);
    h.block (64);
    h.p.getMessageTimer().timerCallback();
    AnyChangeListener listener;
    h.p.addListener (&listener);
    const auto before = savedBytes (h.p);
    h.block (64, keys ({ 50 }));
    h.block (64, keys ({ 50 }, false));
    // The save takes the recording, without a notification of its own.
    const auto taken = savedBytes (h.p);
    CHECK (taken != before);
    dsp::SeqPattern want;
    want.length = 1;
    want.steps[0] = step ({ { 50, 100 } });
    CHECK (sequenceIn (taken) == want);
    CHECK (savedBytes (h.p) == taken); // a second collect finds nothing new
    CHECK (listener.calls == 0);
    // The next tick reports the change: once, as a non-parameter change.
    h.p.getMessageTimer().timerCallback();
    CHECK (listener.calls == 1);
    CHECK (listener.dirty == 1);
    for (int i = 0; i < 3; ++i)
    {
        CHECK (savedBytes (h.p) == taken);
        h.p.getMessageTimer().timerCallback();
    }
    CHECK (listener.calls == 1);
    CHECK (listener.dirty == 1);
    CHECK (listener.params == 0);
    h.p.removeListener (&listener);
}

namespace
{
/** Several NRPNs in one buffer, in order. */
juce::MidiBuffer nrpns (std::initializer_list<std::pair<int, int>> numberValue)
{
    juce::MidiBuffer m;
    int pos = 0;
    for (auto [number, v] : numberValue)
        for (auto [c, val] : { std::pair { 99, number >> 7 }, { 98, number & 127 }, { 6, v >> 7 }, { 38, v & 127 } })
            m.addEvent (juce::MidiMessage::controllerEvent (1, c, val), pos++);
    return m;
}
} // namespace

TEST_CASE ("Plug-in sequencer: NRPN 169 and 256-1023 write the sequence, which plays, saves and marks the project (#205)",
           "[plugin][seq][nrpn]")
{
    DirtyListener listener;
    Host h;
    h.head.playing = false;
    h.block (64);
    h.p.getMessageTimer().timerCallback();
    h.p.addListener (&listener);
    // Step 1: C + E (note 1 / velocity 1 at 256 / 320, note 2 / velocity 2 at
    // 384 / 448); step 2: G (257 / 321); length 2 (169 = 1).
    h.block (64, nrpns ({ { 256, 60 }, { 257, 67 }, { 320, 100 }, { 321, 90 }, { 384, 64 }, { 448, 80 }, { 169, 1 } }));
    dsp::SeqPattern want;
    want.length = 2;
    want.steps[0] = step ({ { 60, 100 }, { 64, 80 } });
    want.steps[1] = step ({ { 67, 90 } });
    h.p.getMessageTimer().timerCallback();
    CHECK (h.p.getSequence() == want);
    CHECK (listener.changes == 1); // a real change: the host is told, once
    h.p.getMessageTimer().timerCallback();
    CHECK (listener.changes == 1);
    // Not parameters: no host parameter moved (Play is still off).
    CHECK (h.get (pid::seqOn) == 0.0f);
    // Seq Mode, Seq Play Mode, name characters and Seq Play/Stop are not sequence data.
    h.block (64, nrpns ({ { 170, 1 }, { 171, 1 }, { 236, 65 }, { 1088, 1 } }));
    h.p.getMessageTimer().timerCallback();
    CHECK (h.p.getSequence() == want);
    CHECK (listener.changes == 1);
    CHECK (h.get (pid::seqOn) == 1.0f); // 1088 is the Play switch (#205), not sequence data
    // It plays as loaded: step 1 sounds C and E.
    h.set (pid::seqOn, 1.0f);
    h.block (64);
    CHECK (h.gatedNotes() == std::set<int> { 60, 64 });
    // Saved with the session and restored.
    juce::MemoryBlock mb;
    h.p.getStateInformation (mb);
    Host h2;
    h2.p.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (h2.p.getSequence() == want);
    h.p.removeListener (&listener);
}

TEST_CASE ("Plug-in sequencer: an NRPN edit made before a newer load never overwrites it (#205)", "[plugin][seq][nrpn]")
{
    Host h;
    h.head.playing = false;
    h.p.setSequence (demo());
    h.block (64);
    // The edit is made on demo() by the audio thread; a load follows on the
    // message side before the edit is collected: the load wins.
    h.block (64, nrpns ({ { 320, 1 } }));
    dsp::SeqPattern other;
    other.length = 1;
    other.steps[0] = step ({ { 40, 40 } });
    h.p.setSequence (other);
    h.p.getMessageTimer().timerCallback();
    CHECK (h.p.getSequence() == other);
    // Out-of-range values clamp: note 0 -> 12, velocity 300 -> 127, length 200 -> 64.
    h.block (64);
    h.block (64, nrpns ({ { 256, 0 }, { 320, 300 }, { 169, 200 } }));
    h.p.getMessageTimer().timerCallback();
    const auto got = h.p.getSequence();
    CHECK (got.length == 64);
    CHECK (got.steps[0] == step ({ { 12, 127 } }));
}

// ------------------------------------------------- MIDI Start / Stop, 1088, 170 / 171 (#205)

namespace
{
juce::MidiBuffer one (const juce::MidiMessage& m, int at)
{
    juce::MidiBuffer b;
    b.addEvent (m, at);
    return b;
}
} // namespace

TEST_CASE ("Plug-in sequencer: MIDI Start / Stop press Play at the message's sample, also with MPE on (#205)", "[plugin][seq][midi]")
{
    for (bool mpeOn : { false, true })
    {
        INFO ("MPE " << mpeOn);
        Host h;
        h.head.playing = false; // free-running
        midi::MpeConfig c;
        c.on = mpeOn;
        h.p.setMpeConfig (c);
        h.p.setSequence (demo());
        h.block (64);
        h.block (100, one (juce::MidiMessage::midiStart(), 40));
        CHECK (h.p.getLiveValue (pid::seqOn) == 1.0f);
        CHECK (h.gatedNotes() == std::set<int> { 60, 64, 67 }); // step 1 at once
        CHECK (h.get (pid::seqOn) == 0.0f);                    // the host hears it at the timer
        h.p.getMessageTimer().timerCallback();
        CHECK (h.get (pid::seqOn) == 1.0f);
        h.block (100, one (juce::MidiMessage::midiStop(), 10));
        CHECK (h.p.getLiveValue (pid::seqOn) == 0.0f);
        CHECK (! h.p.getSequencer().isPlaying());
        CHECK (h.gatedNotes().empty());
        h.p.getMessageTimer().timerCallback();
        CHECK (h.get (pid::seqOn) == 0.0f);
        h.block (100, one (juce::MidiMessage::midiContinue(), 0));
        CHECK (h.p.getLiveValue (pid::seqOn) == 1.0f);
        CHECK (h.gatedNotes() == std::set<int> { 60, 64, 67 });
        // The arpeggiator is not switched: only Play moved.
        CHECK (h.p.getLiveValue (pid::arpOn) == 0.0f);
    }
}

namespace
{
/** Step 1 of demo() played as MIDI notes at `at` (or ended, on = false). */
juce::MidiBuffer demoStep1 (int at, bool on)
{
    juce::MidiBuffer m;
    for (auto [n, v] : { std::pair { 60, 100 }, { 64, 90 }, { 67, 80 } })
        m.addEvent (on ? juce::MidiMessage::noteOn (1, n, (juce::uint8) v) : juce::MidiMessage::noteOff (1, n), at);
    return m;
}
} // namespace

TEST_CASE ("Plug-in sequencer: Start, Stop and 1088 act at the event's sample, sample for sample (#205)", "[plugin][seq][midi]")
{
    // The sequencer's step 1 sounds exactly like its notes played as MIDI at
    // the same sample (the sequencer plays through the engine's note path),
    // so a twin that plays those notes must match sample for sample: a Start
    // or 1088 one sample early or late would differ.
    for (bool viaNrpn : { false, true })
    {
        INFO ("1088 " << viaNrpn);
        Host a, b;
        for (Host* h : { &a, &b })
        {
            h->head.playing = false;
            h->block (64);
        }
        a.p.setSequence (demo());
        a.block (64); // the sequence reaches the audio thread
        b.block (64);
        // NRPN 1088's data LSB (CC 38) lands at sample 13; Start at 40.
        const int at = viaNrpn ? 13 : 40;
        const auto x = a.block (100, viaNrpn ? nrpn (1088, 1, 10) : one (juce::MidiMessage::midiStart(), at));
        const auto y = b.block (100, demoStep1 (at, true));
        CHECK (x == y);
        // Stop (or 1088 = 0) at sample 17 ends the notes as their note-offs would.
        const auto x2 = a.block (100, viaNrpn ? nrpn (1088, 0, 14) : one (juce::MidiMessage::midiStop(), 17));
        const auto y2 = b.block (100, demoStep1 (17, false));
        CHECK (x2 == y2);
        CHECK (a.p.getLiveValue (pid::seqOn) == 0.0f);
    }
}

TEST_CASE ("Plug-in sequencer: Start while playing restarts free-running, not while the host plays (#205)", "[plugin][seq][midi]")
{
    // Free-running: steps every 6000 samples; after 20000 the sequence is at
    // step 4 (index 3, note 62). A Start at sample 30 of the next block
    // returns to step 1 (the chord) at once.
    {
        Host h;
        h.head.playing = false;
        h.p.setSequence (demo());
        h.set (pid::seqOn, 1.0f);
        for (int i = 0; i < 40; ++i)
            h.block (500);
        REQUIRE (h.p.getSequencer().currentStep() == 3);
        h.block (64, one (juce::MidiMessage::midiStart(), 30));
        CHECK (h.p.getSequencer().currentStep() == 0);
        CHECK (h.gatedNotes() == std::set<int> { 60, 64, 67 });
    }
    // Following the host: a Start (or Continue) changes nothing, sample for sample.
    for (const auto& msg : { juce::MidiMessage::midiStart(), juce::MidiMessage::midiContinue() })
    {
        Host a, b;
        for (Host* h : { &a, &b })
        {
            h->p.setSequence (demo());
            h->set (pid::seqOn, 1.0f);
        }
        bool same = true;
        for (int i = 0; i < 80; ++i)
        {
            const auto x = a.block (500, i == 40 ? one (msg, 30) : juce::MidiBuffer {});
            const auto y = b.block (500);
            same = same && x == y;
        }
        CHECK (same);
        CHECK (a.p.getSequencer().currentStep() == b.p.getSequencer().currentStep());
    }
}

TEST_CASE ("Plug-in sequencer: NRPN 1088 switches Play at the event's sample (#205)", "[plugin][seq][midi]")
{
    Host h;
    h.head.playing = false;
    h.p.setSequence (demo());
    h.block (64);
    h.block (100, nrpn (1088, 1, 10));
    CHECK (h.p.getLiveValue (pid::seqOn) == 1.0f);
    CHECK (h.gatedNotes() == std::set<int> { 60, 64, 67 });
    h.block (100, nrpn (1088, 0));
    CHECK (h.gatedNotes().empty());
    h.p.getMessageTimer().timerCallback();
    CHECK (h.get (pid::seqOn) == 0.0f);
}

TEST_CASE ("Plug-in sequencer: NRPN 170 / 171 (Seq Mode / Play Mode) change nothing, sample for sample (#205, U-SEQ-5)",
           "[plugin][seq][midi]")
{
    Host a, b;
    for (Host* h : { &a, &b })
    {
        h->p.setSequence (demo());
        h->set (pid::seqOn, 1.0f);
    }
    bool same = true;
    for (int i = 0; i < 60; ++i)
    {
        juce::MidiBuffer m;
        if (i % 3 == 0)
            m = nrpns ({ { 170, i % 2 }, { 171, (i / 3) % 2 }, { 170, 16383 }, { 171, 127 } });
        const auto x = a.block (512, m);
        const auto y = b.block (512);
        same = same && x == y;
    }
    CHECK (same);
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        CHECK (a.p.getLiveValue (state::kParams[i].id) == b.p.getLiveValue (state::kParams[i].id));
    CHECK (a.p.getSequence() == b.p.getSequence());
}

// ------------------------------------------------- the panel's step editor (#205)

TEST_CASE ("Plug-in sequencer: a panel edit changes what plays, is saved and marks the project once (#205)",
           "[plugin][seq][edit][dirty]")
{
    DirtyListener listener;
    Host h;
    h.head.playing = false;
    h.p.setSequence (demo());
    h.block (64);
    h.p.getMessageTimer().timerCallback();
    h.p.addListener (&listener);

    // Step 1 (C E G) becomes F#5 alone, step 3 (a rest) a tie: on the message thread.
    CHECK (h.p.editSequence ([] (dsp::SeqPattern& p) {
        dsp::seqedit::setNote (p, 0, 78);
        dsp::seqedit::setTie (p, 2);
    }));
    auto want = demo();
    want.steps[0] = step ({ { 78, 100 } }); // the step's first velocity is kept
    want.steps[2] = dsp::SeqStep::makeTie();
    CHECK (h.p.getSequence() == want);
    CHECK (listener.changes == 0); // told by the timer, not from inside the edit
    h.p.getMessageTimer().timerCallback();
    CHECK (listener.changes == 1);
    h.p.getMessageTimer().timerCallback();
    CHECK (listener.changes == 1); // once
    // An edit that changes nothing tells nothing.
    CHECK_FALSE (h.p.editSequence ([] (dsp::SeqPattern& p) { dsp::seqedit::setNote (p, 0, 78); }));
    h.p.getMessageTimer().timerCallback();
    CHECK (listener.changes == 1);

    // What plays: the audio thread takes the edit at its next block; step 1 sounds F#5.
    h.set (pid::seqOn, 1.0f);
    h.block (64);
    CHECK (h.gatedNotes() == std::set<int> { 78 });
    CHECK (h.p.getSequencer().pattern() == want);

    // Saved with the session, restored whole.
    juce::MemoryBlock mb;
    h.p.getStateInformation (mb);
    Host h2;
    h2.p.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (h2.p.getSequence() == want);
    h.p.removeListener (&listener);
}

TEST_CASE ("Plug-in sequencer: a panel edit is merged into the sequence playing, which goes on (#205 review S1, N2)", "[plugin][seq][edit]")
{
    // An edit is merged, not loaded: made during step 1 to the steps not yet
    // played, it sounds sample for sample as if the edited sequence had been
    // loaded from the start (the chord sounding is not cut, the position
    // goes on). A load at the same moment would cut the chord.
    auto render = [] (int how) {
        Host h;
        h.head.playing = false;
        auto edited = demo();
        dsp::seqedit::setNote (edited, 3, 50);
        dsp::seqedit::toggleNote (edited, 3, 57);
        dsp::seqedit::setLength (edited, 4);
        h.p.setSequence (how == 1 ? edited : demo());
        h.set (pid::seqOn, 1.0f);
        h.block (512);
        if (how == 0)
            REQUIRE (h.p.editSequence ([] (dsp::SeqPattern& p) {
                dsp::seqedit::setNote (p, 3, 50);
                dsp::seqedit::toggleNote (p, 3, 57);
                dsp::seqedit::setLength (p, 4);
            }));
        else if (how == 2)
            h.p.setSequence (edited);
        std::vector<float> out;
        for (int b = 0; b < 40; ++b)
        {
            auto x = h.block (1000);
            out.insert (out.end(), x.begin(), x.end());
        }
        CHECK (h.p.getSequence() == edited);
        return out;
    };
    const auto byEdit = render (0), fromStart = render (1), byLoad = render (2);
    CHECK (byEdit == fromStart);
    CHECK_FALSE (byEdit == byLoad);
    CHECK (std::any_of (byEdit.begin(), byEdit.end(), [] (float v) { return std::abs (v) > 1.0e-3f; }));
}

TEST_CASE ("Plug-in sequencer: panel edits are refused while step entry owns the sequence (#205)", "[plugin][seq][edit][record]")
{
    Host h;
    h.head.playing = false;
    h.p.setSequence (demo());
    h.block (64);
    h.set (pid::seqRecord, 1.0f);
    CHECK_FALSE (h.p.isSequenceEditable());
    CHECK_FALSE (h.p.editSequence ([] (dsp::SeqPattern& p) { dsp::seqedit::setRest (p, 0); }));
    CHECK (h.p.getSequence() == demo());
    // Record with Play on transposes, it does not enter steps: edits are allowed.
    h.set (pid::seqOn, 1.0f);
    CHECK (h.p.isSequenceEditable());
    CHECK (h.p.editSequence ([] (dsp::SeqPattern& p) { dsp::seqedit::setRest (p, 0); }));
    h.set (pid::seqRecord, 0.0f);
    h.set (pid::seqOn, 0.0f);
    CHECK (h.p.isSequenceEditable());
}

TEST_CASE ("Plug-in sequencer: the playing step the panel reads advances with the sequence (#205)", "[plugin][seq][edit]")
{
    Host h; // 48 kHz, 120 BPM, 16th steps: one step every 6000 samples
    h.head.playing = false;
    h.p.setSequence (demo()); // 6 steps
    h.block (64);
    CHECK (h.p.getPlayingStep() == -1); // Play off
    h.set (pid::seqOn, 1.0f);
    std::vector<int> seen;
    for (int b = 0; b < 14; ++b)
    {
        h.block (6000); // free-running: step 1 at the block start, then one per block
        seen.push_back (h.p.getPlayingStep());
    }
    CHECK (seen == std::vector<int> { 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 0, 1 });
    h.set (pid::seqOn, 0.0f);
    h.block (64);
    CHECK (h.p.getPlayingStep() == -1);
}
