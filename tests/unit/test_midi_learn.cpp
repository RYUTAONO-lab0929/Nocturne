// Unit tests: MIDI learn table (NOC-GUI-007, #56). JUCE-free, so they run in
// the dsp-only preset too. The plug-in path (processBlock, state, editor) is
// in tests/integration/test_gui_learn_undo_scale.cpp.
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <thread>

#include "midi/MidiLearn.h"

using namespace nocturne;
using midi::MidiLearn;
using midi::ParamChange;

namespace
{
int idx (const char* id)
{
    const auto i = state::indexOf (id);
    REQUIRE (i.has_value());
    return static_cast<int> (*i);
}
} // namespace

TEST_CASE ("MIDI learn: the next learnable CC is assigned to the armed parameter", "[midi][learn]")
{
    MidiLearn learn;
    const int cutoff = idx (pid::lpfCutoff);
    CHECK (learn.learnTarget() == -1);
    ParamChange out;
    CHECK_FALSE (learn.controller (20, 64, out)); // nothing learned, nothing armed

    REQUIRE (learn.startLearn (cutoff));
    CHECK (learn.learnTarget() == cutoff);
    // Reserved CCs are skipped: learning waits for the next one.
    for (int cc : { 0, 1, 6, 32, 38, 64, 96, 97, 98, 99, 100, 101, 120, 121, 123, 127 })
    {
        INFO ("cc " << cc);
        CHECK_FALSE (learn.controller (cc, 10, out));
        CHECK (learn.learnTarget() == cutoff);
        CHECK (learn.paramFor (cc) == -1);
    }
    const auto before = learn.getMappingRevision();
    REQUIRE (learn.controller (20, 127, out)); // learned, and played at once
    CHECK (out.index == cutoff);
    CHECK (out.value == state::kParams[(size_t) cutoff].max);
    CHECK (learn.learnTarget() == -1);
    CHECK (learn.paramFor (20) == cutoff);
    CHECK (learn.ccFor (cutoff) == 20);
    CHECK (learn.getMappingRevision() != before);

    // The learned CC drives the parameter, scaled like a fixed CC.
    REQUIRE (learn.controller (20, 0, out));
    CHECK (out.value == state::kParams[(size_t) cutoff].min);
    REQUIRE (learn.controller (20, 64, out));
    CHECK (out.value == midi::ParamReceiver::ccToValue (cutoff, 64));
    // Other CCs are not affected.
    CHECK_FALSE (learn.controller (21, 64, out));
}

TEST_CASE ("MIDI learn: one CC per parameter, forget, cancel and clear", "[midi][learn]")
{
    MidiLearn learn;
    const int cutoff = idx (pid::lpfCutoff), res = idx (pid::lpfRes);
    REQUIRE (learn.assign (20, cutoff));
    REQUIRE (learn.assign (21, res));

    // Learning cutoff again moves it to the new CC: the old one is free.
    REQUIRE (learn.startLearn (cutoff));
    ParamChange out;
    REQUIRE (learn.controller (30, 1, out));
    CHECK (learn.paramFor (30) == cutoff);
    CHECK (learn.paramFor (20) == -1);
    CHECK (learn.ccFor (cutoff) == 30);

    // Learning a CC that another parameter has takes it over.
    REQUIRE (learn.startLearn (cutoff));
    REQUIRE (learn.controller (21, 1, out));
    CHECK (learn.paramFor (21) == cutoff);
    CHECK (learn.ccFor (res) == -1);
    CHECK (learn.paramFor (30) == -1);

    // Forget removes the mapping; the CC then does nothing (no fixed row for 21).
    CHECK (learn.forget (cutoff));
    CHECK (learn.ccFor (cutoff) == -1);
    CHECK_FALSE (learn.controller (21, 64, out));
    CHECK_FALSE (learn.forget (cutoff)); // nothing left

    // Cancel disarms without assigning.
    REQUIRE (learn.startLearn (res));
    learn.cancelLearn();
    CHECK (learn.learnTarget() == -1);
    CHECK_FALSE (learn.controller (22, 64, out));
    CHECK (learn.paramFor (22) == -1);

    // A claim disarms: the second learnable CC after one learn assigns nothing new.
    REQUIRE (learn.startLearn (res));
    REQUIRE (learn.controller (24, 64, out));
    CHECK_FALSE (learn.controller (25, 64, out));
    CHECK (learn.paramFor (25) == -1);
    CHECK (learn.ccFor (res) == 24);

    REQUIRE (learn.assign (22, res));
    REQUIRE (learn.startLearn (cutoff));
    const auto rev = learn.getMappingRevision();
    learn.clear();
    CHECK (learn.getMappingRevision() != rev);
    CHECK (learn.paramFor (22) == -1);
    CHECK (learn.learnTarget() == -1);
}

TEST_CASE ("MIDI learn: only automatable parameters and unreserved CCs", "[midi][learn]")
{
    MidiLearn learn;
    CHECK_FALSE (learn.startLearn (idx (pid::chordLearn))); // an action, not automatable
    CHECK_FALSE (learn.startLearn (-1));
    CHECK_FALSE (learn.startLearn ((int) state::kParamCount));
    CHECK_FALSE (learn.assign (64, idx (pid::lpfCutoff)));
    CHECK_FALSE (learn.assign (128, idx (pid::lpfCutoff)));
    CHECK_FALSE (learn.assign (20, idx (pid::chordLearn)));
    for (int cc = 0; cc < 128; ++cc)
    {
        const bool reserved = cc == 0 || cc == 32 || cc == 1 || cc == 6 || cc == 38 || cc == 64 || (cc >= 96 && cc <= 101) || cc >= 120;
        INFO ("cc " << cc);
        CHECK (MidiLearn::learnableCc (cc) == ! reserved);
    }
}

TEST_CASE ("MIDI learn: the audio thread learns while the message thread arms and forgets", "[midi][learn]")
{
    // A smoke test for data races, meant for the sanitizers (asan preset; TSan
    // would be the real check): one thread plays CCs, the other arms, forgets
    // and cancels. It cannot prove the claim is atomic: replacing the
    // compare-exchange in controller() by a load and a store passes it too,
    // because a lost race is rare and its outcome (one extra mapping) still
    // satisfies the invariant checked below. Single-threaded, the claim's
    // contract (cancel wins over a later CC, a claim disarms) is tested above.
    MidiLearn learn;
    const int cutoff = idx (pid::lpfCutoff);
    std::atomic<bool> stop { false };
    std::thread audio ([&] {
        ParamChange out;
        int cc = 0;
        while (! stop.load())
        {
            learn.controller (cc, 64, out);
            cc = (cc + 1) % 128;
        }
    });
    for (int i = 0; i < 2000; ++i)
    {
        learn.startLearn (cutoff);
        if (i % 3 == 0)
            learn.forget (cutoff);
        if (i % 5 == 0)
            learn.cancelLearn();
    }
    stop.store (true);
    audio.join();
    // Invariant: at most one CC for the parameter.
    int count = 0;
    for (int cc = 0; cc < 128; ++cc)
        count += learn.paramFor (cc) == cutoff ? 1 : 0;
    CHECK (count <= 1);
}
