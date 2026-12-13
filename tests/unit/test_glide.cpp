// NOC-VOICE-003 (#33): glide modes FR / FRA / FT / FTA (OM p.49-50).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <limits>
#include <vector>

#include "dsp/params/HardwareMapping.h"
#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

namespace
{
constexpr double kSr = 48000.0;
enum Mode { FR = 0, FRA = 1, FT = 2, FTA = 3 };

SynthParams base()
{
    SynthParams p;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.02f };
    p.masterVolume = 1.0f;
    p.osc1.shape = 0.0f;
    p.osc2.level = 0.0f;
    return p;
}

SynthParams withGlide (int mode, float seconds)
{
    auto p = base();
    p.glide.on = true;
    p.glide.mode = mode;
    p.glide.seconds = seconds;
    return p;
}

void run (SynthEngine& e, double seconds)
{
    std::vector<float> l (480), r (480);
    for (int n = (int) std::lround (seconds * kSr); n > 0; n -= 480)
        e.render (l.data(), r.data(), std::min (480, n));
}

std::vector<float> capture (SynthEngine& e, double seconds)
{
    const int n = (int) std::lround (seconds * kSr);
    std::vector<float> l ((size_t) n), r ((size_t) n);
    for (int pos = 0; pos < n; pos += 480)
        e.render (l.data() + pos, r.data() + pos, std::min (480, n - pos));
    return l;
}

// Voice 0 plays `from`, finishes, then is reused for `to` (the first free voice).
SynthEngine& afterNote (SynthEngine& e, const SynthParams& p, int from, int to)
{
    e.prepare (kSr, 512);
    e.setParams (p);
    e.noteOn (from, 1.0f);
    run (e, 0.05);
    e.noteOff (from);
    run (e, 0.2); // release ends: voice 0 is free again
    REQUIRE (e.activeVoiceCount() == 0);
    e.noteOn (to, 1.0f);
    return e;
}

double estimateFrequency (const std::vector<float>& x)
{
    double first = -1.0, last = -1.0;
    int count = 0;
    for (size_t i = 1; i < x.size(); ++i)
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

double cents (double measured, double expected) { return 1200.0 * std::log2 (measured / expected); }
double hz (double note) { return 440.0 * std::pow (2.0, (note - 69.0) / 12.0); }
} // namespace

TEST_CASE ("Glide off, or at rate 0, is bit-exact", "[glide]")
{
    auto play = [] (const SynthParams& p) {
        SynthEngine e;
        e.prepare (kSr, 512);
        e.setParams (p);
        std::vector<float> out;
        for (int note : { 57, 69, 45, 64 })
        {
            e.noteOn (note, 1.0f);
            auto y = capture (e, 0.05);
            out.insert (out.end(), y.begin(), y.end());
        }
        return out;
    };
    // The default path, and paths with Slop, each oscillator quality and the
    // LFO on Freq 1 (the glide sits next to each of them in the voice).
    std::vector<std::function<void (SynthParams&)>> variants {
        [] (SynthParams&) {},
        [] (SynthParams& p) { p.slop = 0.5f; },
        [] (SynthParams& p) { p.oscQuality = 0; },
        [] (SynthParams& p) { p.oscQuality = 2; },
        [] (SynthParams& p) { p.lfo.initialAmount = 0.5f; p.lfo.toFreq1 = true; p.osc2Keyboard = false; p.osc2.level = 0.5f; },
    };
    for (size_t k = 0; k < variants.size(); ++k)
    {
        CAPTURE (k);
        auto ref = base();
        variants[k] (ref);
        auto off = withGlide (FR, 1.0f);
        variants[k] (off);
        off.glide.on = false;
        auto zero = withGlide (FT, 0.0f); // on, rate 0: instant
        variants[k] (zero);
        const auto y = play (ref);
        CHECK (play (off) == y);
        CHECK (play (zero) == y);
    }
}

TEST_CASE ("Fixed Rate: time grows with the interval; Fixed Time: the same for any interval", "[glide]")
{
    // 0.1 s: per octave for FR, per glide for FT. Glide is linear in pitch.
    for (const int mode : { FR, FT })
        for (const int from : { 57, 45 }) // 1 and 2 octaves below 69
        {
            CAPTURE (mode, from);
            SynthEngine e;
            afterNote (e, withGlide (mode, 0.1f), from, 69);
            const double span = 69.0 - from;
            const double total = mode == FR ? 0.1 * span / 12.0 : 0.1;
            CHECK (e.getVoice (0).getGlideOffset() == Catch::Approx (-span)); // starts at the old pitch
            run (e, total / 2);
            CHECK (e.getVoice (0).getGlideOffset() == Catch::Approx (-span / 2).margin (0.01)); // halfway in semitones
            run (e, total / 2 - 0.002);
            CHECK (e.getVoice (0).getGlideOffset() < 0.0); // not there early
            run (e, 0.004);
            CHECK (e.getVoice (0).getGlideOffset() == 0.0); // there on time, and stays exactly on the note
        }
    // Downward glides mirror the upward ones.
    SynthEngine e;
    afterNote (e, withGlide (FR, 0.1f), 81, 69);
    CHECK (e.getVoice (0).getGlideOffset() == Catch::Approx (12.0));
    run (e, 0.05);
    CHECK (e.getVoice (0).getGlideOffset() == Catch::Approx (6.0).margin (0.01));
    run (e, 0.052);
    CHECK (e.getVoice (0).getGlideOffset() == 0.0); // lands exactly on the note, no overshoot
    run (e, 0.05);
    CHECK (e.getVoice (0).getGlideOffset() == 0.0);
}

TEST_CASE ("Glide moves the oscillators' pitch, and Osc 2 only when it follows the keyboard", "[glide]")
{
    SynthEngine e;
    afterNote (e, withGlide (FR, 0.5f), 57, 69); // 0.5 s for the octave
    run (e, 0.245);
    const auto mid = capture (e, 0.01); // centred on 0.25 s: half an octave up from 57
    CHECK (std::abs (cents (estimateFrequency (mid), hz (63.0))) < 10.0);
    run (e, 0.3);
    CHECK (std::abs (cents (estimateFrequency (capture (e, 0.05)), hz (69.0))) < 1.0);

    // Osc 2 alone with Keyboard off: no glide (its pitch does not follow the note).
    auto p = withGlide (FR, 0.5f);
    p.osc1.level = 0.0f;
    p.osc2.level = 1.0f;
    p.osc2.shape = 0.0f;
    p.osc2Keyboard = false;
    SynthEngine k;
    afterNote (k, p, 57, 69);
    const double steady = estimateFrequency (capture (k, 0.05));
    CHECK (std::abs (cents (steady, hz (60.0))) < 1.0); // Keyboard off sits at C4
    // Osc 2 with Keyboard on glides like Osc 1.
    p.osc2Keyboard = true;
    SynthEngine on;
    afterNote (on, p, 57, 69);
    run (on, 0.245);
    CHECK (std::abs (cents (estimateFrequency (capture (on, 0.01)), hz (63.0))) < 10.0);
}

TEST_CASE ("Auto modes glide only when a key is already held", "[glide]")
{
    // Voices 0 and 1 first play 57 and 45 and finish. Then 60 is played with no
    // key held (voice 0), and 72 while 60 is held (voice 1, from 45).
    auto run2 = [] (int mode, double& firstOffset, double& secondOffset) {
        SynthEngine e;
        e.prepare (kSr, 512);
        e.setParams (withGlide (mode, 1.0f));
        e.noteOn (57, 1.0f);
        e.noteOn (45, 1.0f);
        run (e, 0.05);
        e.noteOff (57);
        e.noteOff (45);
        run (e, 0.2);
        REQUIRE (e.activeVoiceCount() == 0);
        e.noteOn (60, 1.0f);
        firstOffset = e.getVoice (0).getGlideOffset();
        run (e, 0.01);
        e.noteOn (72, 1.0f);
        secondOffset = e.getVoice (1).getGlideOffset();
    };
    for (const int mode : { FR, FRA, FT, FTA })
    {
        CAPTURE (mode);
        double a = 0.0, b = 0.0;
        run2 (mode, a, b);
        const bool autoMode = mode == FRA || mode == FTA;
        CHECK (a == (autoMode ? 0.0 : -3.0)); // 57 -> 60, nothing held
        CHECK (b == -27.0);                    // 45 -> 72, 60 held: every mode glides
    }
}

TEST_CASE ("A retrigger mid-glide starts from the pitch the voice is at", "[glide]")
{
    for (const int mode : { FR, FT })
    {
        CAPTURE (mode);
        SynthEngine e;
        afterNote (e, withGlide (mode, 1.0f), 57, 69);
        run (e, 0.5);
        const double before = e.getVoice (0).getGlideOffset();
        // 0.5 s into a 1 s glide over one octave: halfway in both modes.
        REQUIRE (before == Catch::Approx (-6.0).margin (0.01));
        e.noteOn (69, 1.0f); // same note: the same voice
        CHECK (e.getVoice (0).getGlideOffset() == Catch::Approx (before).margin (1e-9)); // no jump
        run (e, 0.25);
        // FR keeps its rate (1 s per octave: 3 semitones in 0.25 s); FT restarts
        // a full 1 s glide over the remaining 6 semitones (1.5 in 0.25 s).
        CHECK (e.getVoice (0).getGlideOffset() == Catch::Approx (mode == FR ? -3.0 : -4.5).margin (0.01));
    }
}

TEST_CASE ("A voice with no earlier note, or after All Sound Off, does not glide", "[glide]")
{
    SynthEngine e;
    e.prepare (kSr, 512);
    e.setParams (withGlide (FR, 1.0f));
    e.noteOn (60, 1.0f);
    CHECK (e.getVoice (0).getGlideOffset() == 0.0);
    run (e, 0.05);
    e.allSoundOff();
    e.noteOn (72, 1.0f);
    CHECK (e.getVoice (0).getGlideOffset() == 0.0);
}

TEST_CASE ("Hardware mapping: glide on, rate and mode", "[glide][mapping]")
{
    hw::HardwareValues h;
    CHECK_FALSE (hw::toSynthParams (h).glide.on); // default off
    CHECK (hw::glideSeconds (0.0f) == 0.0f);
    CHECK (hw::glideSeconds (1.0f) == Catch::Approx (0.001 * std::pow (5000.0, 1.0 / 127.0)));
    CHECK (hw::glideSeconds (127.0f) == Catch::Approx (5.0));
    CHECK (hw::glideSeconds (63.5f) == Catch::Approx (std::sqrt (0.001 * 5.0)));
    CHECK (hw::glideSeconds (200.0f) == Catch::Approx (5.0));
    CHECK (hw::glideSeconds (-1.0f) == 0.0f);
    CHECK (hw::glideSeconds (std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    for (float v = 1.0f; v < 127.0f; v += 1.0f)
        CHECK (hw::glideSeconds (v + 1.0f) > hw::glideSeconds (v));
    h.glideOn = true;
    h.glideRate = 127.0f;
    for (int m = 0; m <= 3; ++m)
    {
        h.glideMode = (float) m;
        const auto g = hw::toSynthParams (h).glide;
        CHECK (g.on);
        CHECK (g.mode == m);
        CHECK (g.seconds == Catch::Approx (5.0));
        CHECK (g.fixedTime() == (m >= 2));
        CHECK (g.legatoOnly() == (m == 1 || m == 3));
    }
    h.glideMode = 7.0f;
    CHECK (hw::toSynthParams (h).glide.mode == 3);
    h.glideMode = std::numeric_limits<float>::quiet_NaN();
    CHECK (hw::toSynthParams (h).glide.mode == 0);
}

TEST_CASE ("A note kept by the sustain pedal counts as held for the auto modes", "[glide]")
{
    // Voices 0 and 1 play 57 and 45 and finish. Then 60 is played and released
    // with the pedal down: no key is pressed, but its gate stays on.
    for (const bool pedal : { false, true })
    {
        CAPTURE (pedal);
        SynthEngine e;
        e.prepare (kSr, 512);
        e.setParams (withGlide (FRA, 1.0f));
        e.noteOn (57, 1.0f);
        e.noteOn (45, 1.0f);
        run (e, 0.05);
        e.noteOff (57);
        e.noteOff (45);
        run (e, 0.2);
        e.setSustain (pedal);
        e.noteOn (60, 1.0f);
        run (e, 0.01);
        e.noteOff (60);
        run (e, 0.01);
        e.noteOn (72, 1.0f); // voice 1 (from 45): glides only if 60 still counts as held
        CHECK (e.getVoice (1).getGlideOffset() == (pedal ? -27.0 : 0.0));
    }
}

TEST_CASE ("Turning glide off, or the rate to 0, ends a glide in progress", "[glide]")
{
    for (const bool viaRate : { false, true })
    {
        CAPTURE (viaRate);
        auto p = withGlide (FR, 1.0f);
        SynthEngine e;
        afterNote (e, p, 57, 69);
        run (e, 0.25);
        REQUIRE (e.getVoice (0).getGlideOffset() < -8.0); // still gliding
        if (viaRate)
            p.glide.seconds = 0.0f;
        else
            p.glide.on = false;
        e.setParams (p);
        run (e, 0.01);
        CHECK (e.getVoice (0).getGlideOffset() == 0.0);
        CHECK (std::abs (cents (estimateFrequency (capture (e, 0.05)), hz (69.0))) < 1.0);
    }
    // A rate change mid-glide keeps the glide's own rate (read at note-on).
    auto p = withGlide (FR, 1.0f);
    SynthEngine e;
    afterNote (e, p, 57, 69);
    run (e, 0.25);
    p.glide.seconds = 0.1f;
    e.setParams (p);
    run (e, 0.25);
    CHECK (e.getVoice (0).getGlideOffset() == Catch::Approx (-6.0).margin (0.01));
}

TEST_CASE ("All Sound Off clears the glide state", "[glide]")
{
    SynthEngine e;
    afterNote (e, withGlide (FR, 1.0f), 57, 69);
    run (e, 0.1);
    REQUIRE (e.getVoice (0).getGlideOffset() < 0.0);
    e.allSoundOff();
    CHECK (e.getVoice (0).getGlideOffset() == 0.0);
}
