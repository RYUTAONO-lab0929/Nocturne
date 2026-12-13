// NOC-VOICE-004 (#34): unison key modes (OM p.52, p.59).
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <vector>

#include "dsp/params/HardwareMapping.h"
#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

namespace
{
constexpr double kSr = 48000.0;
enum Mode { LO = 0, LOr, Hi, Hir, LAS, LAr };

SynthParams keyed (int mode, int voices = 3)
{
    SynthParams p;
    // Fast attack and decay to a low sustain: a retrigger shows as the level
    // jumping back towards the peak, legato as it staying at the sustain.
    p.ampEnv = { 0.001f, 0.05f, 0.3f, 0.01f };
    p.unison.on = true;
    p.unison.voices = voices;
    p.unison.keyMode = mode;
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
    void run (int blocks)
    {
        for (int k = 0; k < blocks; ++k)
            e.render (l.data(), r.data(), 480);
    }
    int note() const { return e.getVoice (0).getNote(); }
    bool allOn (int n) const
    {
        for (int v = 0; v < SynthEngine::kNumVoices; ++v)
            if (e.getVoice (v).isGateOn() && e.getVoice (v).getNote() != n)
                return false;
        return true;
    }
    // Amp level of voice 0 ~10 ms after an event: ~0.3 at sustain, > 0.6 after a retrigger.
    float levelSoon()
    {
        e.render (l.data(), r.data(), 480);
        return e.getVoice (0).getAmpLevel();
    }
};
} // namespace

TEST_CASE ("Key modes: low, high and last note priority", "[keymode]")
{
    for (const int mode : { LO, LOr })
    {
        CAPTURE (mode);
        Rig r (keyed (mode));
        r.e.noteOn (60, 1.0f);
        r.e.noteOn (64, 1.0f); // higher: stays on 60
        CHECK (r.allOn (60));
        r.e.noteOn (55, 1.0f); // lower: moves
        CHECK (r.allOn (55));
        r.e.noteOff (60); // not sounding: nothing
        CHECK (r.allOn (55));
        r.e.noteOff (55); // back to the lowest still held
        CHECK (r.allOn (64));
    }
    for (const int mode : { Hi, Hir })
    {
        CAPTURE (mode);
        Rig r (keyed (mode));
        r.e.noteOn (60, 1.0f);
        r.e.noteOn (55, 1.0f); // lower: stays on 60
        CHECK (r.allOn (60));
        r.e.noteOn (67, 1.0f);
        CHECK (r.allOn (67));
        r.e.noteOff (67);
        CHECK (r.allOn (60));
        r.e.noteOff (60);
        CHECK (r.allOn (55));
    }
    for (const int mode : { LAS, LAr })
    {
        CAPTURE (mode);
        Rig r (keyed (mode));
        r.e.noteOn (60, 1.0f);
        r.e.noteOn (55, 1.0f);
        CHECK (r.allOn (55));
        r.e.noteOn (67, 1.0f);
        CHECK (r.allOn (67));
        r.e.noteOff (67);
        CHECK (r.allOn (55));
    }
}

TEST_CASE ("Key modes: the r modes retrigger the envelopes, the others play legato", "[keymode]")
{
    for (const int mode : { LO, LOr, Hi, Hir, LAS, LAr })
    {
        CAPTURE (mode);
        const bool retrig = mode % 2 != 0;
        Rig r (keyed (mode));
        // A low first note works for LO and LAS; a high second note moves Hi
        // and LAS; a lower one moves LO. Pick the second note per priority.
        const int first = 60, second = mode <= LOr ? 48 : 72;
        r.e.noteOn (first, 1.0f);
        r.run (30); // at the sustain
        REQUIRE (r.e.getVoice (0).getAmpLevel() < 0.35f);
        r.e.noteOn (second, 1.0f);
        CHECK (r.allOn (second));
        const float afterMove = r.levelSoon();
        if (retrig)
            CHECK (afterMove > 0.6f);
        else
            CHECK (afterMove < 0.35f);
        r.run (30);
        r.e.noteOff (second); // back to the first key
        CHECK (r.allOn (first));
        const float afterReturn = r.levelSoon();
        if (retrig)
            CHECK (afterReturn > 0.6f);
        else
            CHECK (afterReturn < 0.35f);
        // Every gated voice stays gated through the moves.
        int gated = 0;
        for (int v = 0; v < SynthEngine::kNumVoices; ++v)
            gated += r.e.getVoice (v).isGateOn() ? 1 : 0;
        CHECK (gated == 3);
    }
}

TEST_CASE ("Key modes: a key that does not change the sounding note retriggers nothing", "[keymode]")
{
    Rig r (keyed (LOr));
    r.e.noteOn (60, 1.0f);
    r.run (30);
    const auto t = r.e.getVoice (0).getStartTime();
    r.e.noteOn (64, 1.0f); // above the low note
    CHECK (r.levelSoon() < 0.35f);
    CHECK (r.e.getVoice (0).getStartTime() == t);
    r.e.noteOff (64);
    CHECK (r.levelSoon() < 0.35f);
}

TEST_CASE ("Key modes: the first key after all are up always starts the envelopes", "[keymode]")
{
    Rig r (keyed (LO));
    r.e.noteOn (60, 1.0f);
    r.run (30);
    r.e.noteOff (60); // the voices are still releasing: a new key starts them again
    r.e.noteOn (62, 1.0f);
    CHECK (r.levelSoon() > 0.6f);
    // With the pedal holding the stack: also a new start.
    r.e.setSustain (true);
    r.run (30);
    r.e.noteOff (62);
    r.run (2);
    r.e.noteOn (65, 1.0f);
    CHECK (r.allOn (65));
    CHECK (r.levelSoon() > 0.6f);
}

TEST_CASE ("Key modes: legato glides in the auto glide modes", "[keymode][glide]")
{
    auto p = keyed (LAS, 2);
    p.glide.on = true;
    p.glide.mode = 1; // Fixed Rate Auto
    p.glide.seconds = 0.5f;
    Rig r (p);
    r.e.noteOn (60, 1.0f);
    CHECK (r.e.getVoice (0).getGlideOffset() == 0.0);
    r.run (10);
    r.e.noteOn (72, 1.0f);
    CHECK (r.e.getVoice (0).getGlideOffset() == -12.0);
    CHECK (r.e.getVoice (1).getGlideOffset() == -12.0);
}

TEST_CASE ("Key modes do not change polyphonic play", "[keymode]")
{
    auto render = [] (int mode) {
        auto p = keyed (mode);
        p.unison.on = false;
        Rig r (p);
        r.e.noteOn (60, 1.0f);
        r.e.noteOn (55, 1.0f);
        r.e.noteOn (67, 1.0f);
        r.run (4);
        r.e.noteOff (55);
        r.run (4);
        return r.l;
    };
    const auto ref = render (LAr);
    for (const int mode : { LO, LOr, Hi, Hir, LAS })
        CHECK (render (mode) == ref);
}

TEST_CASE ("Hardware mapping: Key Mode", "[keymode][mapping]")
{
    hw::HardwareValues h;
    CHECK (hw::toSynthParams (h).unison.keyMode == LAr);
    const int prio[] = { 0, 0, 1, 1, 2, 2 };
    for (int m = 0; m < 6; ++m)
    {
        h.keyMode = (float) m;
        const auto u = hw::toSynthParams (h).unison;
        CHECK (u.keyMode == m);
        CHECK (u.priority() == prio[m]);
        CHECK (u.retrigger() == (m % 2 != 0));
    }
    h.keyMode = 9.0f;
    CHECK (hw::toSynthParams (h).unison.keyMode == 5);
    h.keyMode = -1.0f;
    CHECK (hw::toSynthParams (h).unison.keyMode == 0);
    h.keyMode = std::numeric_limits<float>::quiet_NaN();
    CHECK (hw::toSynthParams (h).unison.keyMode == 5);
}
