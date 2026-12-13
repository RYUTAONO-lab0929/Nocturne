// NOC-VOICE-002 (#32): Unison voice stack (OM p.50-53).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <initializer_list>
#include <limits>
#include <utility>
#include <vector>

#include "dsp/params/HardwareMapping.h"
#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

namespace
{
constexpr double kSr = 48000.0;

SynthParams uni (int voices, bool on = true)
{
    SynthParams p;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.01f };
    p.unison.on = on;
    p.unison.voices = voices;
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
    void run (int blocks = 10)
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
    // All gated voices play `note`.
    bool allOn (int note) const
    {
        for (int v = 0; v < SynthEngine::kNumVoices; ++v)
            if (e.getVoice (v).isGateOn() && e.getVoice (v).getNote() != note)
                return false;
        return true;
    }
};
} // namespace

TEST_CASE ("Unison stacks 1-6 voices on one note", "[unison]")
{
    for (int n = 1; n <= 6; ++n)
    {
        CAPTURE (n);
        Rig r (uni (n));
        r.e.noteOn (60, 1.0f);
        r.run (2);
        CHECK (r.gated() == n);
        CHECK (r.e.activeVoiceCount() == n);
        CHECK (r.allOn (60));
        // A second key moves the whole stack; it does not take more voices.
        r.e.noteOn (64, 1.0f);
        r.run (2);
        CHECK (r.gated() == n);
        CHECK (r.allOn (64));
    }
}

TEST_CASE ("Unison off: the voice count is ignored and polyphony is unchanged", "[unison]")
{
    Rig poly (uni (6, false));
    auto p = uni (2, false);
    Rig other (p);
    for (Rig* r : { &poly, &other })
    {
        r->e.noteOn (60, 1.0f);
        r->e.noteOn (64, 1.0f);
        r->e.noteOn (67, 1.0f);
        r->run (4);
        CHECK (r->gated() == 3);
    }
    CHECK (poly.l == other.l);
    CHECK (poly.r == other.r);
}

TEST_CASE ("Unison last-note priority: release returns to the newest held key", "[unison]")
{
    Rig r (uni (4));
    r.e.noteOn (60, 1.0f);
    r.e.noteOn (64, 1.0f);
    r.e.noteOn (67, 1.0f);
    r.run (2);
    CHECK (r.allOn (67));
    // Releasing a key that is not sounding changes nothing (no retrigger either).
    const auto started = r.e.getVoice (0).getStartTime();
    r.e.noteOff (64);
    r.run (2);
    CHECK (r.allOn (67));
    CHECK (r.e.getVoice (0).getStartTime() == started);
    CHECK (r.gated() == 4);
    // Releasing the sounding key returns to the newest key still held (60).
    r.e.noteOff (67);
    r.run (2);
    CHECK (r.allOn (60));
    CHECK (r.gated() == 4);
    // The last key up releases the stack.
    r.e.noteOff (60);
    r.run (1);
    CHECK (r.gated() == 0);
    r.run (20);
    CHECK (r.e.activeVoiceCount() == 0);
}

TEST_CASE ("Unison retriggers every voice on each new note", "[unison]")
{
    Rig r (uni (3));
    r.e.noteOn (60, 1.0f);
    r.run (2);
    const auto t0 = r.e.getVoice (0).getStartTime();
    r.e.noteOn (62, 1.0f);
    const auto t1 = r.e.getVoice (0).getStartTime();
    CHECK (t1 > t0);
    for (int v = 1; v < 3; ++v)
        CHECK (r.e.getVoice (v).getStartTime() == t1); // the stack starts together
    // Returning to a held key restarts them too (retrigger, INFERRED until #34).
    r.e.noteOff (62);
    CHECK (r.e.getVoice (0).getStartTime() > t1);
}

TEST_CASE ("Unison with the sustain pedal holds the stack until the pedal is up", "[unison]")
{
    Rig r (uni (5));
    r.e.setSustain (true);
    r.e.noteOn (60, 1.0f);
    r.e.noteOff (60);
    r.run (4);
    CHECK (r.gated() == 5);
    r.e.noteOn (65, 1.0f); // a new key while the pedal holds: the stack moves
    r.e.noteOff (65);
    r.run (2);
    CHECK (r.allOn (65));
    CHECK (r.gated() == 5);
    r.e.setSustain (false);
    r.run (1);
    CHECK (r.gated() == 0);
    // A key still down when the pedal comes up keeps sounding: a new note
    // clears what the pedal was holding.
    r.e.setSustain (true);
    r.e.noteOn (60, 1.0f);
    r.e.noteOff (60);
    r.e.noteOn (67, 1.0f); // held
    r.e.setSustain (false);
    r.run (1);
    CHECK (r.gated() == 5);
    CHECK (r.allOn (67));
}

TEST_CASE ("Changing the unison setting releases the notes sounding", "[unison]")
{
    auto p = uni (3);
    Rig r (p);
    r.e.noteOn (60, 1.0f);
    r.run (2);
    REQUIRE (r.gated() == 3);
    p.unison.voices = 5;
    r.e.setParams (p);
    CHECK (r.gated() == 0);
    // The stack was cleared: releasing the old key does not restart anything.
    r.e.noteOff (60);
    r.run (2);
    CHECK (r.gated() == 0);
    // Unison off with notes held: released too.
    r.e.noteOn (62, 1.0f);
    REQUIRE (r.gated() == 5);
    p.unison.on = false;
    r.e.setParams (p);
    CHECK (r.gated() == 0);
    // Same settings again: nothing happens.
    r.e.noteOn (62, 1.0f);
    r.e.setParams (p);
    CHECK (r.gated() == 1);
}

TEST_CASE ("Switching unison on with poly notes held releases them for good", "[unison]")
{
    auto p = uni (2, false);
    Rig r (p);
    r.e.noteOn (60, 1.0f);
    r.e.noteOn (64, 1.0f);
    r.e.noteOn (67, 1.0f);
    r.run (2);
    REQUIRE (r.gated() == 3);
    p.unison.on = true;
    r.e.setParams (p);
    CHECK (r.gated() == 0);
    for (int note : { 60, 64, 67 }) // their key-ups find nothing to release or return to
    {
        r.e.noteOff (note);
        CHECK (r.gated() == 0);
    }
    r.run (20);
    CHECK (r.e.activeVoiceCount() == 0);
}

TEST_CASE ("Unison with Pan Spread: even voices left, odd voices right", "[unison][pan]")
{
    auto energy = [] (int voices, std::initializer_list<int> notes, bool polyFirst, bool idleBetween = false) {
        auto p = uni (voices, false);
        p.panSpread = 1.0f;
        Rig r (p);
        if (polyFirst) // poly history: 60 on v0 (left), 64 on v1 (right); 64 ends
        {
            r.e.noteOn (60, 1.0f);
            r.e.noteOn (64, 1.0f);
            r.run (2);
            r.e.noteOff (64);
            r.run (20);
        }
        p.unison.on = true;
        r.e.setParams (p);
        double el = 0.0, er = 0.0;
        for (int note : notes)
        {
            r.e.noteOn (note, 1.0f);
            for (int k = 0; k < (idleBetween ? 30 : 10); ++k)
            {
                r.e.render (r.l.data(), r.r.data(), 480);
                for (size_t i = 0; i < 480; ++i)
                {
                    el += (double) r.l[i] * r.l[i];
                    er += (double) r.r[i] * r.r[i];
                }
                if (idleBetween && k == 9) // let the voice end before the next note
                    r.e.noteOff (note);
            }
        }
        return std::pair<double, double> { el, er };
    };
    // A 2-voice stack after poly playing: one voice on each side.
    const auto [l2, r2] = energy (2, { 67 }, true);
    CHECK (r2 > 0.3 * l2);
    CHECK (l2 > 0.3 * r2);
    // 1-voice unison stays on the left for every note, even when the voice
    // goes idle between notes (the poly rule would alternate it).
    const auto [l1, r1] = energy (1, { 60, 62, 64 }, false, true);
    CHECK (l1 > 0.0);
    CHECK (r1 == 0.0);
}

TEST_CASE ("Unison glide: the auto modes glide only when a key is held", "[unison][glide]")
{
    auto p = uni (2);
    p.glide.on = true;
    p.glide.mode = 1; // Fixed Rate Auto
    p.glide.seconds = 0.5f;
    Rig r (p);
    r.e.noteOn (60, 1.0f);
    r.run (2);
    r.e.noteOff (60);
    r.run (20);
    r.e.noteOn (72, 1.0f); // nothing held: no glide
    CHECK (r.e.getVoice (0).getGlideOffset() == 0.0f);
    r.e.noteOn (60, 1.0f); // 72 held: glide down from 72
    CHECK (r.e.getVoice (0).getGlideOffset() == Catch::Approx (12.0f));
    CHECK (r.e.getVoice (1).getGlideOffset() == Catch::Approx (12.0f));
    r.run (2);
    r.e.noteOff (60); // back to 72 while it is held: glides up
    CHECK (r.e.getVoice (0).getGlideOffset() < 0.0f);
}

TEST_CASE ("Unison key stack: a full stack drops the oldest key", "[unison]")
{
    Rig r (uni (2));
    for (int k = 0; k < 17; ++k) // 17 keys, stack holds 16: key 40 is dropped
        r.e.noteOn (40 + k, 1.0f);
    for (int k = 16; k >= 2; --k)
    {
        r.e.noteOff (40 + k);
        CHECK (r.allOn (40 + k - 1));
    }
    r.e.noteOff (41); // the last key in the stack: release (40 was dropped)
    CHECK (r.gated() == 0);
    r.e.noteOff (40); // not in the stack: nothing happens
    CHECK (r.gated() == 0);
    // The same key pressed again takes one place, not a new one each time.
    r.e.noteOn (30, 1.0f);
    for (int k = 0; k < 20; ++k)
        r.e.noteOn (31, 1.0f);
    r.e.noteOff (31);
    CHECK (r.allOn (30));
    CHECK (r.gated() == 2);
}

TEST_CASE ("All Notes Off and All Sound Off clear the unison key stack", "[unison]")
{
    Rig r (uni (3));
    r.e.noteOn (60, 1.0f);
    r.e.noteOn (64, 1.0f);
    r.e.allNotesOff();
    CHECK (r.gated() == 0);
    r.e.noteOff (64); // nothing left to return to
    CHECK (r.gated() == 0);
    r.e.noteOn (60, 1.0f);
    r.e.noteOn (64, 1.0f);
    r.e.allSoundOff();
    r.e.noteOff (64);
    CHECK (r.gated() == 0);
}

TEST_CASE ("Hardware mapping: Unison on and mode", "[unison][mapping]")
{
    hw::HardwareValues h;
    auto p = hw::toSynthParams (h);
    CHECK_FALSE (p.unison.on);
    CHECK (p.unison.voices == 6);
    CHECK_FALSE (p.unison.chord);
    h.unisonOn = true;
    for (int m = 0; m < 6; ++m)
    {
        h.unisonMode = (float) m;
        p = hw::toSynthParams (h);
        CHECK (p.unison.on);
        CHECK (p.unison.voices == m + 1);
        CHECK_FALSE (p.unison.chord);
    }
    h.unisonMode = 6.0f; // Chord: with no chord stored (the default) it plays as 6 voices
    p = hw::toSynthParams (h);
    CHECK (p.unison.chord);
    CHECK (p.unison.voices == 6);
    h.unisonMode = 99.0f;
    CHECK (hw::toSynthParams (h).unison.voices == 6);
    h.unisonMode = -3.0f;
    CHECK (hw::toSynthParams (h).unison.voices == 1);
    h.unisonMode = std::numeric_limits<float>::quiet_NaN();
    CHECK (hw::toSynthParams (h).unison.voices == 6);
}
