// NOC-VOICE-002 part 2 (#32): Unison chord memory (OM p.51-52).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <initializer_list>
#include <limits>
#include <string>
#include <vector>

#include "dsp/params/HardwareMapping.h"
#include "dsp/voices/ChordMemory.h"
#include "dsp/voices/SynthEngine.h"
#include "state/StateFormat.h"

using namespace nocturne::dsp;

namespace
{
constexpr double kSr = 48000.0;
enum Mode { LO = 0, LOr, Hi, Hir, LAS, LAr };

Chord chordOf (std::initializer_list<int> notes)
{
    Chord c;
    for (int n : notes)
        c.notes[(size_t) c.size++] = n;
    return c;
}

SynthParams chordMode (const Chord& c, int keyMode = LAr)
{
    SynthParams p;
    p.ampEnv = { 0.001f, 0.05f, 0.3f, 0.01f };
    p.unison.on = true;
    p.unison.chord = true;
    p.unison.voices = 6;
    p.unison.keyMode = keyMode;
    p.unison.chordMemory = c;
    return p;
}

struct Rig
{
    SynthEngine e;
    std::vector<float> l = std::vector<float> (480), r = std::vector<float> (480);
    explicit Rig (const SynthParams& p)
    {
        e.prepare (kSr, 512);
        e.setParams (p);
    }
    void run (int blocks = 1)
    {
        for (int k = 0; k < blocks; ++k)
            e.render (l.data(), r.data(), 480);
    }
    int gated() const
    {
        int c = 0;
        for (int v = 0; v < SynthEngine::kNumVoices; ++v)
            c += e.getVoice (v).isGateOn() ? 1 : 0;
        return c;
    }
    // Notes of the gated voices, in voice order.
    std::vector<int> notes() const
    {
        std::vector<int> n;
        for (int v = 0; v < SynthEngine::kNumVoices; ++v)
            if (e.getVoice (v).isGateOn())
                n.push_back (e.getVoice (v).getNote());
        return n;
    }
};
} // namespace

TEST_CASE ("Chord mode plays the stored chord moved to the key, one voice per note", "[chord]")
{
    // Captured in the order E, C, G: the lowest note (C 60) lands on the key.
    Rig r (chordMode (chordOf ({ 64, 60, 67 })));
    r.e.noteOn (62, 1.0f);
    r.run();
    CHECK (r.gated() == 3);
    CHECK (r.notes() == std::vector<int> { 66, 62, 69 });
    CHECK (r.e.activeVoiceCount() == 3);
    // A new key moves the whole chord; it does not take more voices.
    r.e.noteOn (50, 1.0f);
    r.run();
    CHECK (r.notes() == std::vector<int> { 54, 50, 57 });
    // Releasing it returns to the key still held (last-note priority).
    r.e.noteOff (50);
    r.run();
    CHECK (r.notes() == std::vector<int> { 66, 62, 69 });
    r.e.noteOff (62);
    r.run();
    CHECK (r.gated() == 0);
}

TEST_CASE ("Chord mode: a six-note chord takes all six voices", "[chord]")
{
    Rig r (chordMode (chordOf ({ 48, 55, 60, 64, 67, 72 })));
    r.e.noteOn (36, 1.0f);
    r.run();
    CHECK (r.notes() == std::vector<int> { 36, 43, 48, 52, 55, 60 });
}

TEST_CASE ("Chord mode sounds like the same chord played polyphonically", "[chord]")
{
    // Same notes, same velocity: the chord voices are ordinary voices, each
    // with the key's velocity (INFERRED, U-UNI-2). Slop is 0, so voices match.
    for (const float vel : { 1.0f, 0.4f })
    {
        CAPTURE (vel);
        Rig chord (chordMode (chordOf ({ 60, 64, 67 })));
        auto polyParams = chordMode (Chord {});
        polyParams.unison.on = false;
        Rig poly (polyParams);
        chord.e.noteOn (57, vel); // A minor: 57, 61, 64
        for (int n : { 57, 61, 64 })
            poly.e.noteOn (n, vel);
        for (int k = 0; k < 6; ++k)
        {
            chord.run();
            poly.run();
            for (size_t i = 0; i < chord.l.size(); ++i)
                REQUIRE (chord.l[i] == Catch::Approx (poly.l[i]).margin (1e-6));
        }
        float peak = 0.0f;
        for (float s : chord.l)
            peak = std::max (peak, std::abs (s));
        CHECK (peak > 0.01f);
    }
}

TEST_CASE ("Chord mode with no chord stored plays as 6 voices on the key", "[chord]")
{
    // The sound of Chord mode before chord memory existed (INFERRED, U-UNI-2).
    Rig r (chordMode (Chord {}));
    r.e.noteOn (60, 1.0f);
    r.run();
    CHECK (r.notes() == std::vector<int> (6, 60));
}

TEST_CASE ("A stored chord is ignored outside Chord mode", "[chord]")
{
    auto p = chordMode (chordOf ({ 60, 64, 67 }));
    p.unison.chord = false;
    p.unison.voices = 2;
    Rig r (p);
    r.e.noteOn (60, 1.0f);
    r.run();
    CHECK (r.notes() == std::vector<int> (2, 60));
    p.unison.on = false; // poly: one voice per key
    Rig poly (p);
    poly.e.noteOn (60, 1.0f);
    poly.run();
    CHECK (poly.notes() == std::vector<int> { 60 });
}

TEST_CASE ("Chord mode follows the key modes", "[chord][keymode]")
{
    const auto c = chordOf ({ 60, 63 });
    SECTION ("Low priority plays the lowest key")
    {
        Rig r (chordMode (c, LO));
        r.e.noteOn (60, 1.0f);
        r.e.noteOn (55, 1.0f);
        r.e.noteOn (70, 1.0f);
        r.run();
        CHECK (r.notes() == std::vector<int> { 55, 58 });
    }
    SECTION ("High priority plays the highest key")
    {
        Rig r (chordMode (c, Hi));
        r.e.noteOn (60, 1.0f);
        r.e.noteOn (70, 1.0f);
        r.e.noteOn (55, 1.0f);
        r.run();
        CHECK (r.notes() == std::vector<int> { 70, 73 });
    }
    SECTION ("r modes retrigger the chord, the others move it legato")
    {
        for (const int mode : { LAS, LAr })
        {
            CAPTURE (mode);
            Rig r (chordMode (c, mode));
            r.e.noteOn (60, 1.0f);
            r.run (30); // at the sustain
            REQUIRE (r.e.getVoice (1).getAmpLevel() < 0.35f);
            const auto t0 = r.e.getVoice (1).getStartTime();
            r.e.noteOn (65, 1.0f);
            CHECK (r.notes() == std::vector<int> { 65, 68 });
            r.e.render (r.l.data(), r.r.data(), 96);
            if (mode == LAr)
                CHECK (r.e.getVoice (1).getAmpLevel() > 0.6f);
            else
                CHECK (r.e.getVoice (1).getAmpLevel() < 0.35f);
            CHECK (r.e.getVoice (0).getStartTime() == r.e.getVoice (1).getStartTime()); // moves together
            CHECK (r.e.getVoice (1).getStartTime() > t0);
        }
    }
}

TEST_CASE ("Chord mode: the sustain pedal holds the chord", "[chord]")
{
    Rig r (chordMode (chordOf ({ 60, 67 })));
    r.e.setSustain (true);
    r.e.noteOn (60, 1.0f);
    r.e.noteOff (60);
    r.run (2);
    CHECK (r.notes() == std::vector<int> { 60, 67 });
    r.e.setSustain (false);
    r.run();
    CHECK (r.gated() == 0);
}

TEST_CASE ("Changing the stored chord releases the chord sounding", "[chord]")
{
    auto p = chordMode (chordOf ({ 60, 64, 67 }));
    Rig r (p);
    r.e.noteOn (60, 1.0f);
    r.run();
    REQUIRE (r.gated() == 3);
    r.e.setParams (p); // same chord: nothing happens
    CHECK (r.gated() == 3);
    p.unison.chordMemory.notes[1] = 63; // minor third
    r.e.setParams (p);
    CHECK (r.gated() == 0);
    r.e.noteOn (60, 1.0f);
    CHECK (r.notes() == std::vector<int> { 60, 63, 67 });
    // Notes past the size are not part of the chord: changing one does nothing.
    p.unison.chordMemory.notes[4] = 12;
    r.e.setParams (p);
    CHECK (r.gated() == 3);
    // Size 0 (back to 6 voices) is a change too.
    p.unison.chordMemory.size = 0;
    r.e.setParams (p);
    CHECK (r.gated() == 0);
}

TEST_CASE ("Chord notes past the MIDI range fold back by octaves", "[chord]")
{
    Rig r (chordMode (chordOf ({ 40, 52, 76 })));
    r.e.noteOn (120, 1.0f);
    r.run();
    CHECK (r.notes() == std::vector<int> { 120, 120, 120 }); // 132 -> 120, 156 -> 120
    Chord c = chordOf ({ 60, 0 });
    CHECK (c.reference() == 0);
    CHECK (c.noteFor (0, 127) == 127); // 187 folds down five octaves
    CHECK (c.noteFor (1, 127) == 127);
    CHECK (c.noteFor (0, 10) == 70);
}

TEST_CASE ("Hardware mapping: chord size and notes", "[chord][mapping]")
{
    hw::HardwareValues h;
    auto p = hw::toSynthParams (h);
    CHECK (p.unison.chordMemory.size == 0); // default: no chord, old sound
    CHECK_FALSE (p.unison.playsChord());
    h.unisonOn = true;
    h.unisonMode = 6.0f;
    h.chordSize = 3.0f;
    h.chordNotes[0] = 64.2f;
    h.chordNotes[1] = 200.0f;
    h.chordNotes[2] = -5.0f;
    h.chordNotes[3] = std::numeric_limits<float>::quiet_NaN();
    p = hw::toSynthParams (h);
    CHECK (p.unison.playsChord());
    CHECK (p.unison.chordMemory.size == 3);
    CHECK (p.unison.chordMemory.notes[0] == 64);
    CHECK (p.unison.chordMemory.notes[1] == 127);
    CHECK (p.unison.chordMemory.notes[2] == 0);
    CHECK (p.unison.chordMemory.notes[3] == 60);
    h.chordSize = 9.0f;
    CHECK (hw::toSynthParams (h).unison.chordMemory.size == 6);
    h.chordSize = std::numeric_limits<float>::quiet_NaN();
    CHECK (hw::toSynthParams (h).unison.chordMemory.size == 0);
    h.chordSize = 2.0f;
    h.unisonMode = 5.0f; // 6 voices, not Chord
    CHECK_FALSE (hw::toSynthParams (h).unison.playsChord());
}

TEST_CASE ("Chord capture keeps the first six different keys pressed while learning", "[chord][capture]")
{
    ChordCapture cap;
    Chord c;
    cap.noteOn (50); // not learning: ignored
    CHECK_FALSE (cap.take (c));
    cap.setLearning (true);
    for (int n : { 64, 60, 64, 67, 71, 74, 77, 79 }) // 64 twice; 79 is the seventh different key
        cap.noteOn (n);
    CHECK_FALSE (cap.take (c)); // nothing published while learning
    cap.setLearning (false);
    REQUIRE (cap.take (c));
    CHECK (c.size == 6);
    CHECK (c.notes == std::array<int, 6> { 64, 60, 67, 71, 74, 77 });
    CHECK_FALSE (cap.take (c)); // taken once
    // A new capture replaces the old one and starts empty.
    cap.setLearning (true);
    cap.noteOn (127);
    cap.noteOn (0);
    cap.setLearning (true); // still on: no restart
    cap.setLearning (false);
    REQUIRE (cap.take (c));
    CHECK (c.size == 2);
    CHECK (c.notes[0] == 127);
    CHECK (c.notes[1] == 0);
    // Learning with no key pressed publishes nothing: the stored chord stays.
    cap.setLearning (true);
    cap.setLearning (false);
    CHECK_FALSE (cap.take (c));
    cap.noteOn (60); // after learning: ignored
    cap.setLearning (true);
    cap.setLearning (false);
    CHECK_FALSE (cap.take (c));
}

TEST_CASE ("Chord memory survives a preset file round trip", "[chord][state]")
{
    using namespace nocturne;
    auto v = state::defaults();
    CHECK (v[*state::indexOf (pid::chordSize)] == 0.0f);
    CHECK (v[*state::indexOf (pid::chordLearn)] == 0.0f);
    v[*state::indexOf (pid::unisonMode)] = 6.0f;
    v[*state::indexOf (pid::chordSize)] = 4.0f;
    const float notes[] = { 64, 60, 67, 71, 12, 127 };
    for (int i = 0; i < 6; ++i)
        v[*state::indexOf (pid::chordNotes[i])] = notes[i];
    const auto r = state::parsePresetText (state::writePresetText (v, "Chord"));
    REQUIRE (r.ok);
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        CHECK (r.values[i] == v[i]);
    const auto p = hw::toSynthParams (state::toHardwareValues (r.values));
    CHECK (p.unison.chordMemory == chordOf ({ 64, 60, 67, 71 }));
    // Out-of-range notes are rejected in a preset file (strict).
    auto text = state::writePresetText (v, "Bad");
    const auto at = text.find ("unison_chord_note2 60");
    REQUIRE (at != std::string::npos);
    text.replace (at, 21, "unison_chord_note2 128");
    CHECK_FALSE (state::parsePresetText (text).ok);
}

TEST_CASE ("Chord capture: a discard (state restore) drops the capture in progress and any not taken", "[chord][capture]")
{
    Chord c;
    SECTION ("discard while learning: learning then ends without a publish")
    {
        ChordCapture cap;
        cap.setLearning (true);
        cap.noteOn (70);
        cap.noteOn (74);
        cap.discard();          // message thread: the state was restored ...
        cap.setLearning (false); // ... and loaded Chord Learn off
        CHECK_FALSE (cap.take (c));
    }
    SECTION ("discard after a publish the message thread has not taken yet")
    {
        ChordCapture cap;
        cap.setLearning (true);
        cap.noteOn (70);
        cap.setLearning (false); // published with the old epoch
        cap.discard();
        CHECK_FALSE (cap.take (c));
    }
    SECTION ("discard while learning continues: keys from before are forgotten")
    {
        ChordCapture cap;
        cap.setLearning (true);
        cap.noteOn (70);
        cap.discard();
        cap.setLearning (true); // next block, still learning
        cap.noteOn (48);
        cap.setLearning (false);
        REQUIRE (cap.take (c));
        CHECK (c.size == 1);
        CHECK (c.notes[0] == 48);
    }
    SECTION ("captures after a discard work as before")
    {
        ChordCapture cap;
        cap.discard();
        cap.setLearning (true);
        cap.noteOn (60);
        cap.noteOn (64);
        cap.setLearning (false);
        REQUIRE (cap.take (c));
        CHECK (c.size == 2);
        CHECK_FALSE (cap.take (c));
    }
}

TEST_CASE ("Chord Learn is never loaded on and always written off", "[chord][state]")
{
    using namespace nocturne;
    const auto learn = *state::indexOf (pid::chordLearn);
    CHECK_FALSE (state::kParams[learn].automatable);
    CHECK_FALSE (state::kParams[*state::indexOf (pid::chordSize)].automatable);
    for (const char* id : pid::chordNotes)
        CHECK_FALSE (state::kParams[*state::indexOf (id)].automatable);
    CHECK (state::kParams[*state::indexOf (pid::unisonMode)].automatable);
    for (const auto s : { state::Strictness::lenient, state::Strictness::strict })
    {
        const auto r = state::fromEntries (state::kCurrentVersion, { { pid::chordLearn, 1.0 }, { pid::chordSize, 2.0 } }, s);
        REQUIRE (r.ok);
        CHECK (r.values[learn] == 0.0f);
        CHECK (r.values[*state::indexOf (pid::chordSize)] == 2.0f); // the chord itself loads
    }
    auto v = state::defaults();
    v[learn] = 1.0f;
    auto text = state::writePresetText (v, "Learning");
    CHECK (text.find ("\nchord_learn 0\n") != std::string::npos);
    const auto at = text.find ("chord_learn 0");
    text.replace (at, 13, "chord_learn 1"); // a hand-edited file
    const auto r = state::parsePresetText (text);
    REQUIRE (r.ok);
    CHECK (r.values[learn] == 0.0f);
}
