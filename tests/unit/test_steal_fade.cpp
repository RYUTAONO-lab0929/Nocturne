// NOC-VOICE-004 (#34): click-free voice stealing (steal fade).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

namespace
{
constexpr double kSr = 48000.0;

SynthParams patch()
{
    SynthParams p;
    p.masterVolume = 1.0f;
    p.osc2.level = 0.0f;
    p.lpfCutoffHz = 800.0f; // a dark patch: a click shows above 6 kHz, the notes do not
    p.ampEnv = { 0.002f, 0.1f, 1.0f, 0.2f };
    return p;
}

// Four cascaded one-pole high-passes at 6 kHz: a click detector.
struct ClickDetector
{
    double a, x[4] {}, y[4] {};
    ClickDetector() : a (0.0)
    {
        const double rc = 1.0 / (2.0 * 3.14159265358979323846 * 6000.0);
        a = rc / (rc + 1.0 / kSr);
    }
    double process (double v)
    {
        for (int s = 0; s < 4; ++s)
        {
            const double out = a * (y[s] + v - x[s]);
            x[s] = v;
            y[s] = out;
            v = out;
        }
        return v;
    }
};

struct StealRun
{
    std::vector<float> l, r;
    double peak = 0.0, before = 0.0, atSteal = 0.0; // click levels in dB re the signal peak
};

// Six held notes; at 0.5 s a seventh steals the oldest (48) at `velocity`.
StealRun stealRun (int newNote, float velocity, int block = 480, const SynthParams& params = patch())
{
    SynthEngine e;
    e.prepare (kSr, 512);
    e.setParams (params);
    for (int n = 0; n < 6; ++n)
        e.noteOn (48 + 2 * n, 1.0f);
    const int total = 48000, stealAt = 24000;
    StealRun run;
    run.l.assign ((size_t) total, 0.0f);
    run.r.assign ((size_t) total, 0.0f);
    auto& r = run.r;
    for (int pos = 0; pos < total;)
    {
        if (pos == stealAt)
            e.noteOn (newNote, velocity);
        const int len = std::min ({ block, total - pos, pos < stealAt ? stealAt - pos : total });
        e.render (run.l.data() + pos, r.data() + pos, len);
        pos += len;
    }
    // Both channels: with Pan Spread on, the stolen voice may sit on either side.
    ClickDetector dl, dr;
    double pre = 0.0, win = 0.0;
    for (int i = 0; i < total; ++i)
    {
        const double h = std::max (std::abs (dl.process (run.l[(size_t) i])), std::abs (dr.process (run.r[(size_t) i])));
        run.peak = std::max ({ run.peak, (double) std::abs (run.l[(size_t) i]), (double) std::abs (run.r[(size_t) i]) });
        if (i > 12000 && i < stealAt - 100)
            pre = std::max (pre, h);
        if (i >= stealAt - 10 && i < stealAt + 600)
            win = std::max (win, h);
    }
    run.before = 20.0 * std::log10 (pre / run.peak + 1e-12);
    run.atSteal = 20.0 * std::log10 (win / run.peak + 1e-12);
    return run;
}
} // namespace

TEST_CASE ("Steal fade: no click above -60 dB when a sounding voice is stolen", "[steal]")
{
    // Without the fade the velocity step (1 -> 0.1, Amp Velocity on) clicked
    // at about -41 dB on this detector; a pitch change alone does not click.
    for (const auto& c : { std::pair<int, float> { 72, 0.1f }, { 72, 1.0f }, { 49, 1.0f }, { 84, 0.5f } })
    {
        CAPTURE (c.first, c.second);
        const auto run = stealRun (c.first, c.second);
        CAPTURE (run.before, run.atSteal);
        REQUIRE (run.before < -75.0); // the detector hears nothing of the notes themselves
        CHECK (run.atSteal < -60.0);
    }
}

TEST_CASE ("Steal fade: the voice takes the new note at once and starts it after the fade", "[steal]")
{
    Voice v;
    v.prepare (kSr, 0x1234u);
    const auto p = patch();
    std::vector<float> y (9600, 0.0f);
    v.start (57, 1.0f, 1);
    v.render (p, y.data(), 9600);
    v.start (64, 0.5f, 2, false, {}, true, true);
    CHECK (v.isStealFading());
    CHECK (v.getNote() == 64); // the engine's note-off finds it
    CHECK (v.isGateOn());
    const int fade = (int) std::lround (Voice::kStealFadeSeconds * kSr);
    std::fill (y.begin(), y.end(), 0.0f);
    v.render (p, y.data(), fade - 1);
    CHECK (v.isStealFading());
    v.render (p, y.data(), 1);
    CHECK_FALSE (v.isStealFading());
    // The new note starts from zero: amp level 0 at the start, then the attack.
    CHECK (v.getAmpLevel() < 0.05f);
    v.render (p, y.data(), 480);
    CHECK (v.getAmpLevel() > 0.9f);
}

TEST_CASE ("Steal fade: only a different note on a sounding voice fades", "[steal]")
{
    Voice v;
    v.prepare (kSr, 0x1234u);
    const auto p = patch();
    std::vector<float> y (4800, 0.0f);
    v.start (57, 1.0f, 1, false, {}, true, true); // idle voice: starts at once
    CHECK_FALSE (v.isStealFading());
    v.render (p, y.data(), 4800);
    v.start (57, 0.5f, 2, false, {}, true, true); // same note: plain retrigger
    CHECK_FALSE (v.isStealFading());
    v.start (60, 0.5f, 3); // not a steal (unison, key modes): plain retrigger
    CHECK_FALSE (v.isStealFading());
    v.start (64, 0.5f, 4, false, {}, false, true); // legato move: no fade
    CHECK_FALSE (v.isStealFading());
}

TEST_CASE ("Steal fade: a note-off during the fade still ends the new note", "[steal]")
{
    SynthEngine e;
    e.prepare (kSr, 512);
    e.setParams (patch());
    std::vector<float> l (480), r (480);
    for (int n = 0; n < 6; ++n)
        e.noteOn (48 + 2 * n, 1.0f);
    e.render (l.data(), r.data(), 480);
    e.noteOn (80, 1.0f);
    e.noteOff (80); // within the fade
    int stolen = -1;
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
        if (e.getVoice (v).getNote() == 80)
            stolen = v;
    REQUIRE (stolen >= 0);
    CHECK_FALSE (e.getVoice (stolen).isGateOn());
    for (int k = 0; k < 40; ++k) // 0.4 s: fade, a short note, its 0.2 s release
        e.render (l.data(), r.data(), 480);
    CHECK_FALSE (e.getVoice (stolen).isActive());
    CHECK (e.activeVoiceCount() == 5);
}

TEST_CASE ("Steal fade: the result does not depend on the block size", "[steal]")
{
    const auto ref = stealRun (72, 0.1f, 480);
    for (const int block : { 1, 37, 144, 512 })
    {
        CAPTURE (block);
        const auto run = stealRun (72, 0.1f, block);
        double diff = 0.0;
        for (size_t i = 0; i < ref.l.size(); ++i)
            diff = std::max (diff, (double) std::abs (run.l[i] - ref.l[i]));
        CHECK (diff < 1.0e-6);
    }
}

TEST_CASE ("Steal fade: edge cases", "[steal]")
{
    const auto p = patch();
    std::vector<float> y (48000, 0.0f);
    SECTION ("the old note ends during the fade: the new note still starts")
    {
        Voice v;
        v.prepare (kSr, 0x1234u);
        auto shortRel = p;
        shortRel.ampEnv.release = 0.001f;
        v.start (57, 1.0f, 1);
        v.render (shortRel, y.data(), 4800);
        v.release();
        // Steal near the very end of the release: the amp envelope ends within the fade.
        while (v.getAmpLevel() > 2.0e-4f)
            v.render (shortRel, y.data(), 1);
        v.start (64, 1.0f, 2, false, {}, true, true); // releasing: still active, fades
        REQUIRE (v.isStealFading());
        for (int k = 0; k < 480; ++k) // small blocks: the voice goes idle before the fade ends
            v.render (shortRel, y.data(), 10);
        CHECK_FALSE (v.isStealFading());
        CHECK (v.isGateOn());
        CHECK (v.getNote() == 64);
        CHECK (v.getAmpLevel() > 0.9f);
    }
    SECTION ("the pending note pressed again keeps fading; reset clears the fade")
    {
        Voice v;
        v.prepare (kSr, 0x1234u);
        v.start (57, 1.0f, 1);
        v.render (p, y.data(), 4800);
        const int fade = (int) std::lround (Voice::kStealFadeSeconds * kSr);
        v.start (64, 1.0f, 2, false, {}, true, true);
        v.render (p, y.data(), fade - 10);
        v.start (64, 0.7f, 3, false, {}, true, true);
        CHECK (v.isStealFading());
        CHECK (v.getNote() == 64);
        v.render (p, y.data(), 10); // the fade ends when it was due: not restarted
        CHECK_FALSE (v.isStealFading());
        v.start (60, 1.0f, 4, false, {}, true, true);
        v.reset();
        CHECK_FALSE (v.isStealFading());
        CHECK_FALSE (v.isGateOn());
    }
    SECTION ("glide starts from the pitch that was heard")
    {
        Voice v;
        v.prepare (kSr, 0x1234u);
        SynthParams::Glide g;
        g.on = true;
        g.seconds = 0.5f;
        v.start (57, 1.0f, 1);
        auto pg = p;
        pg.glide = g;
        v.render (pg, y.data(), 4800);
        v.start (69, 1.0f, 2, true, g, true, true);
        v.render (pg, y.data(), 200); // past the fade
        REQUIRE_FALSE (v.isStealFading());
        CHECK (v.getGlideOffset() < -11.0); // from 57 towards 69 (a little of it done)
        CHECK (v.getGlideOffset() > -12.0);
    }
}

TEST_CASE ("Steal fade: the old note only gets quieter during the fade", "[steal]")
{
    // A twin voice keeps the old note. Over the fade (and the filter delay
    // after it) the stolen voice's output is the twin's times a gain that
    // falls from 1 to 0: same pitch, no new note yet.
    const auto p = patch();
    Voice v, twin;
    v.prepare (kSr, 0x1234u);
    twin.prepare (kSr, 0x1234u);
    std::vector<float> y (9600, 0.0f), t (9600, 0.0f);
    v.start (45, 1.0f, 1);
    twin.start (45, 1.0f, 1);
    v.render (p, y.data(), 9600);
    twin.render (p, t.data(), 9600);
    std::fill (y.begin(), y.end(), 0.0f);
    std::fill (t.begin(), t.end(), 0.0f);
    v.start (52, 1.0f, 2, false, {}, true, true);
    v.render (p, y.data(), 9600);
    twin.render (p, t.data(), 9600);
    const int fade = (int) std::lround (Voice::kStealFadeSeconds * kSr);
    double peakT = 0.0;
    for (float s : t)
        peakT = std::max (peakT, (double) std::abs (s));
    double prev = 1.0 + 1e-3;
    int checked = 0;
    for (int i = 0; i < fade; ++i) // the first `fade` output samples: old audio x falling gain
        if (std::abs (t[(size_t) i]) > 0.2 * peakT)
        {
            const double g = (double) y[(size_t) i] / t[(size_t) i];
            CHECK (g >= -1e-3);
            CHECK (g <= prev + 1e-3);
            prev = g;
            ++checked;
        }
    CHECK (checked > 20);
}

TEST_CASE ("Steal fade: the chunked render paths (LFO, Pan Spread) are click-free and block-size independent", "[steal]")
{
    auto lfoPatch = patch();
    lfoPatch.lfo.initialAmount = 0.2f; // LFO on: the voices render in 64-sample chunks
    lfoPatch.lfo.rateHz = 3.0f;
    lfoPatch.lfo.toFreq1 = true;
    auto panPatch = patch();
    panPatch.panSpread = 1.0f; // stereo: each voice into its own chunk
    for (const auto* p : { &lfoPatch, &panPatch })
    {
        const auto ref = stealRun (72, 0.1f, 480, *p);
        CAPTURE (ref.before, ref.atSteal);
        REQUIRE (ref.before < -75.0);
        CHECK (ref.atSteal < -60.0);
        for (const int block : { 1, 37, 512 })
        {
            CAPTURE (block);
            const auto run = stealRun (72, 0.1f, block, *p);
            double diff = 0.0;
            for (size_t i = 0; i < ref.l.size(); ++i)
                diff = std::max ({ diff, (double) std::abs (run.l[i] - ref.l[i]), (double) std::abs (run.r[i] - ref.r[i]) });
            CHECK (diff < 1.0e-6);
        }
    }
}

TEST_CASE ("Steal fade: a voice whose old note ends during the fade stays taken", "[steal]")
{
    // Five keys held, a sixth releasing near its end. Note 72 steals the
    // releasing voice; its old note runs out during the fade; note 74 then
    // arrives before the fade ends. The fading voice must not look free:
    // 74 takes another voice (the oldest held), and 72 still sounds.
    for (const bool pan : { false, true })
    {
        CAPTURE (pan);
        auto p = patch();
        p.ampEnv.release = 0.002f;
        p.panSpread = pan ? 1.0f : 0.0f;
        SynthEngine e;
        e.prepare (kSr, 512);
        e.setParams (p);
        std::vector<float> l (480), r (480);
        for (int n = 0; n < 6; ++n)
            e.noteOn (48 + 2 * n, 1.0f);
        e.render (l.data(), r.data(), 480);
        e.noteOff (58); // the sixth note releases
        int rel = -1;
        for (int v = 0; v < SynthEngine::kNumVoices; ++v)
            if (e.getVoice (v).getNote() == 58)
                rel = v;
        REQUIRE (rel >= 0);
        while (e.getVoice (rel).getAmpLevel() > 2.0e-4f)
            e.render (l.data(), r.data(), 1);
        e.noteOn (72, 1.0f); // steals the releasing voice
        REQUIRE (e.getVoice (rel).isStealFading());
        // Render in 16-sample blocks until the old note has run out (amp
        // envelope and filter tail); the fade (144 samples) is still running.
        while (e.getVoice (rel).isStealFading() && e.getVoice (rel).sounding())
            e.render (l.data(), r.data(), 16);
        REQUIRE (e.getVoice (rel).isStealFading());
        e.noteOn (74, 1.0f);
        int with72 = 0, with74 = 0;
        for (int v = 0; v < SynthEngine::kNumVoices; ++v)
        {
            with72 += e.getVoice (v).isGateOn() && e.getVoice (v).getNote() == 72 ? 1 : 0;
            with74 += e.getVoice (v).isGateOn() && e.getVoice (v).getNote() == 74 ? 1 : 0;
        }
        CHECK (with72 == 1);
        CHECK (with74 == 1);
        CHECK (e.activeVoiceCount() == 6);
        e.render (l.data(), r.data(), 480);
        CHECK (e.getVoice (rel).getNote() == 72);
        CHECK (e.getVoice (rel).getAmpLevel() > 0.5f); // 72 really started
    }
}

TEST_CASE ("Steal fade: a start during the fade does not cut the fade short", "[steal]")
{
    // A plain start (unison, key modes) arriving within the fade replaces the
    // pending note; the old note still fades to silence before anything starts.
    const auto p = patch();
    Voice v, twin;
    v.prepare (kSr, 0x1234u);
    twin.prepare (kSr, 0x1234u);
    std::vector<float> y (9600, 0.0f), t (9600, 0.0f);
    v.start (45, 1.0f, 1);
    twin.start (45, 1.0f, 1);
    v.render (p, y.data(), 9600);
    twin.render (p, t.data(), 9600);
    std::fill (y.begin(), y.end(), 0.0f);
    std::fill (t.begin(), t.end(), 0.0f);
    v.start (52, 1.0f, 2, false, {}, true, true);
    v.render (p, y.data(), 48);
    twin.render (p, t.data(), 48);
    v.start (55, 1.0f, 3); // plain start mid-fade
    CHECK (v.isStealFading());
    CHECK (v.getNote() == 55);
    const int fade = (int) std::lround (Voice::kStealFadeSeconds * kSr);
    v.render (p, y.data() + 48, 9600 - 48);
    twin.render (p, t.data() + 48, 9600 - 48);
    double peakT = 0.0;
    for (float s : t)
        peakT = std::max (peakT, (double) std::abs (s));
    double prev = 1.0 + 1e-3;
    for (int i = 0; i < fade; ++i) // still the old note times a falling gain
        if (std::abs (t[(size_t) i]) > 0.2 * peakT)
        {
            const double g = (double) y[(size_t) i] / t[(size_t) i];
            CHECK (g <= prev + 1e-3);
            prev = g;
        }
    CHECK_FALSE (v.isStealFading());
    CHECK (v.getNote() == 55);
}
