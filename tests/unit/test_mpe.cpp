// NOC-MIDI-002 (#58): MPE in the engine (per-note bend, Y axis / CC 74,
// per-note pressure, channel matching) and the MPE zone / settings
// (Prophet-6 OS 1.6.7 addendum p.2-4).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <limits>
#include <vector>

#include "dsp/voices/SynthEngine.h"
#include "midi/Mpe.h"

using namespace nocturne::dsp;
using nocturne::midi::MpeConfig;
using nocturne::midi::MpeZone;

namespace
{
constexpr double kSr = 48000.0;
using Mpe = SynthEngine::MpeSettings;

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
double hz (double note) { return 440.0 * std::exp2 ((note - 69.0) / 12.0); }

double rms (const std::vector<float>& x)
{
    double s = 0.0;
    for (float v : x)
        s += (double) v * v;
    return std::sqrt (s / (double) x.size());
}

// Osc 1 saw only, open LPF, instant amp envelope; Pan Spread full, so the
// first voice started is alone on the left and the second alone on the right
// (balance law: the far side is scaled by 1 - spread = 0).
SynthParams baseParams()
{
    SynthParams p;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.05f };
    p.masterVolume = 1.0f;
    p.osc1.shape = 0.5f; // saw
    p.osc2.level = 0.0f;
    p.panSpread = 1.0f;
    return p;
}

struct Stereo
{
    std::vector<float> l, r;
};

Stereo run (SynthEngine& e, int n)
{
    Stereo s { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
    for (int pos = 0; pos < n; pos += 256)
        e.render (s.l.data() + pos, s.r.data() + pos, std::min (256, n - pos));
    return s;
}

void prepare (SynthEngine& e, const SynthParams& p, Mpe m = Mpe { true })
{
    e.prepare (kSr, 512);
    e.setParams (p);
    e.setMpe (m);
}

std::vector<float> tail (const std::vector<float>& x, int skip) { return std::vector<float> (x.begin() + skip, x.end()); }

int gateOnVoices (const SynthEngine& e)
{
    int c = 0;
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
        c += e.getVoice (v).isGateOn() ? 1 : 0;
    return c;
}
} // namespace

TEST_CASE ("MPE: two notes on different member channels bend independently (rendered pitch)", "[mpe]")
{
    // The acceptance test of #58. Per-note range 48 (ADD p.3 default): a wheel
    // of +0.25 is +12 semitones, -0.25 is -12.
    SynthEngine e;
    prepare (e, baseParams());
    e.noteOn (57, 1.0f, 2); // 220 Hz, left
    e.noteOn (64, 1.0f, 3); // E4, right
    auto s = run (e, 4800);
    CHECK (std::abs (cents (estimateFrequency (tail (s.l, 480)), hz (57))) < 3.0);
    CHECK (std::abs (cents (estimateFrequency (tail (s.r, 480)), hz (64))) < 3.0);

    e.setNoteBend (2, 0.25f); // channel 2 only: +12
    s = run (e, 4800);
    CHECK (std::abs (cents (estimateFrequency (tail (s.l, 480)), hz (69))) < 3.0);
    CHECK (std::abs (cents (estimateFrequency (tail (s.r, 480)), hz (64))) < 3.0); // untouched

    e.setNoteBend (3, -0.25f); // channel 3 only: -12
    s = run (e, 4800);
    CHECK (std::abs (cents (estimateFrequency (tail (s.l, 480)), hz (69))) < 3.0);
    CHECK (std::abs (cents (estimateFrequency (tail (s.r, 480)), hz (52))) < 3.0);
}

TEST_CASE ("MPE: per-note bend range scales the member bend; the global bend adds to every voice", "[mpe]")
{
    SECTION ("per-note range 24: half a wheel is +12")
    {
        SynthEngine e;
        prepare (e, baseParams(), Mpe { true, 24.0f });
        e.noteOn (57, 1.0f, 2);
        e.setNoteBend (2, 0.5f);
        const auto s = run (e, 4800);
        CHECK (std::abs (cents (estimateFrequency (tail (s.l, 480)), hz (69))) < 3.0);
        CHECK (e.expressionFor (2).bendSemis == Catch::Approx (12.0));
    }
    SECTION ("default range 48 (ADD p.3)")
    {
        CHECK (Mpe {}.noteBendRange == 48.0f);
        CHECK (MpeConfig {}.noteBendRange == 48);
        CHECK (MpeConfig {}.masterBendRange == 2);
        SynthEngine e;
        prepare (e, baseParams());
        e.setNoteBend (5, 1.0f);
        CHECK (e.expressionFor (5).bendSemis == Catch::Approx (48.0));
    }
    SECTION ("the master (global) bend moves every voice, on top of the per-note bend")
    {
        SynthEngine e;
        auto p = baseParams();
        prepare (e, p);
        e.noteOn (57, 1.0f, 2);
        e.noteOn (64, 1.0f, 3);
        e.setNoteBend (2, 0.25f); // +12 on channel 2
        p.pitchBendSemis = 2.0f;  // the master channel's wheel (the plug-in scales it by the master range)
        e.setParams (p);
        const auto s = run (e, 4800);
        CHECK (std::abs (cents (estimateFrequency (tail (s.l, 480)), hz (57 + 12 + 2))) < 3.0);
        CHECK (std::abs (cents (estimateFrequency (tail (s.r, 480)), hz (64 + 2))) < 3.0);
    }
}

TEST_CASE ("MPE: CC 74 and per-note pressure change only their own voice", "[mpe]")
{
    auto p = baseParams();
    p.lpfCutoffHz = 300.0f; // a dark patch, so opening the LPF shows
    auto reference = [&] (const std::function<void (SynthEngine&)>& touch, const SynthParams& params) {
        SynthEngine e;
        prepare (e, params);
        e.noteOn (45, 1.0f, 2); // left
        e.noteOn (52, 1.0f, 3); // right
        touch (e);
        return run (e, 9600);
    };
    SECTION ("Y axis to the LPF (uni): channel 2 opens its own filter")
    {
        const auto plain = reference ([] (SynthEngine&) {}, p);
        const auto moved = reference ([] (SynthEngine& e) { e.setNoteTimbre (2, 127.0f); }, p);
        CHECK (rms (tail (moved.l, 2400)) > 1.5 * rms (tail (plain.l, 2400)));
        CHECK (moved.r == plain.r); // the other voice is bit-identical
    }
    SECTION ("Y axis to pulse width 1: channel 3's waveform only")
    {
        auto q = p;
        q.lpfCutoffHz = 20000.0f;
        q.osc1.shape = 1.0f; // pulse
        q.osc1.pulseWidth = 0.5f;
        Mpe m { true, 48.0f, Mpe::YDest::pw1 };
        auto render = [&] (bool touch) {
            SynthEngine e;
            prepare (e, q, m);
            e.noteOn (45, 1.0f, 2);
            e.noteOn (52, 1.0f, 3);
            if (touch)
                e.setNoteTimbre (3, 100.0f);
            return run (e, 4800);
        };
        const auto plain = render (false), moved = render (true);
        CHECK (moved.l == plain.l);
        // Duty cycle as the share of samples above zero: 0.5 for the square,
        // about 0.5 +- 0.35 (100 x 0.9 / 255) for the moved pulse.
        auto duty = [] (const std::vector<float>& x) {
            int up = 0;
            for (size_t i = 2400; i < x.size(); ++i)
                up += x[i] > 0.0f ? 1 : 0;
            return (double) up / (double) (x.size() - 2400);
        };
        CHECK (std::abs (duty (plain.r) - 0.5) < 0.1);
        CHECK (std::abs (duty (moved.r) - 0.5) > 0.25);
    }
    SECTION ("per-note pressure through the aftertouch amount and LPF destination")
    {
        auto q = p;
        q.aftertouch.amount = 1.0f;
        q.aftertouch.toLpf = true;
        const auto plain = reference ([] (SynthEngine&) {}, q);
        const auto pressed = reference ([] (SynthEngine& e) { e.setNotePressure (3, 1.0f); }, q);
        CHECK (rms (tail (pressed.r, 2400)) > 1.5 * rms (tail (plain.r, 2400)));
        CHECK (pressed.l == plain.l);
    }
}

TEST_CASE ("MPE: the Y axis units follow the uni / bi modes (ADD p.4)", "[mpe]")
{
    CHECK (SynthEngine::yAxisUnits (-1.0f, false) == 0.0f); // no CC 74 yet
    CHECK (SynthEngine::yAxisUnits (-1.0f, true) == 0.0f);
    CHECK (SynthEngine::yAxisUnits (0.0f, false) == 0.0f);
    CHECK (SynthEngine::yAxisUnits (127.0f, false) == 127.0f);
    CHECK (SynthEngine::yAxisUnits (64.0f, true) == 0.0f);
    CHECK (SynthEngine::yAxisUnits (127.0f, true) == 63.0f);
    CHECK (SynthEngine::yAxisUnits (0.0f, true) == -63.0f);
    CHECK (SynthEngine::yAxisUnits (1.0f, true) == -63.0f);

    SynthEngine e;
    prepare (e, baseParams(), Mpe { true, 48.0f, Mpe::YDest::lpf, true });
    e.setNoteTimbre (4, 76.0f);
    CHECK (e.expressionFor (4).cutoffOctaves == Catch::Approx (1.0)); // +12 units = +12 semitones
    CHECK (e.expressionFor (4).pw1 == 0.0f);
    e.setMpe (Mpe { true, 48.0f, Mpe::YDest::pwAll, true });
    CHECK (e.expressionFor (4).pw1 == Catch::Approx (12.0 * 0.9 / 255.0));
    CHECK (e.expressionFor (4).pw2 == Catch::Approx (12.0 * 0.9 / 255.0));
    CHECK (e.expressionFor (4).cutoffOctaves == 0.0f);
    e.setMpe (Mpe { true, 48.0f, Mpe::YDest::pw2, true });
    CHECK (e.expressionFor (4).pw1 == 0.0f);
    CHECK (e.expressionFor (4).pw2 > 0.0f);
    e.resetChannel (4);
    CHECK (e.expressionFor (4).pw2 == 0.0f);
}

TEST_CASE ("MPE: note-offs match the channel; one note on two channels takes two voices", "[mpe]")
{
    SynthEngine e;
    prepare (e, baseParams());
    e.noteOn (60, 1.0f, 2);
    e.noteOn (60, 1.0f, 3);
    run (e, 256);
    CHECK (gateOnVoices (e) == 2);
    CHECK (e.activeVoiceCount() == 2);

    e.noteOff (60, 4); // wrong channel: nothing ends
    e.noteOff (60, 0);
    CHECK (gateOnVoices (e) == 2);

    e.noteOff (60, 2);
    CHECK (gateOnVoices (e) == 1);
    int left = -1;
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
        if (e.getVoice (v).isGateOn())
            left = e.getVoice (v).getChannel();
    CHECK (left == 3);
    e.noteOff (60, 3);
    CHECK (gateOnVoices (e) == 0);

    SECTION ("the same note again on its own channel retriggers its own voice")
    {
        e.noteOn (62, 1.0f, 5);
        e.noteOn (62, 1.0f, 5);
        CHECK (gateOnVoices (e) == 1);
    }
}

TEST_CASE ("MPE off: channels and per-note messages change nothing (regression)", "[mpe]")
{
    auto play = [] (bool withChannels) {
        SynthEngine e;
        auto p = baseParams();
        p.aftertouch.amount = 1.0f;
        p.aftertouch.toLpf = true;
        e.prepare (kSr, 512);
        e.setParams (p); // MPE never switched on
        e.noteOn (60, 1.0f, withChannels ? 2 : 0);
        e.noteOn (60, 0.5f, withChannels ? 3 : 0); // one note: retriggers the same voice, as before
        e.noteOn (67, 1.0f, withChannels ? 4 : 0);
        if (withChannels)
        {
            e.setNoteBend (2, 0.7f);
            e.setNoteTimbre (2, 127.0f);
            e.setNotePressure (4, 1.0f);
        }
        auto s = run (e, 2400);
        e.noteOff (60, withChannels ? 9 : 0); // any channel releases, as before
        CHECK (gateOnVoices (e) == 1);
        const auto t = run (e, 2400);
        s.l.insert (s.l.end(), t.l.begin(), t.l.end());
        s.r.insert (s.r.end(), t.r.begin(), t.r.end());
        return s;
    };
    const auto plain = play (false), tagged = play (true);
    CHECK (plain.l == tagged.l);
    CHECK (plain.r == tagged.r);
}

TEST_CASE ("MPE: switching it on or off releases the notes and clears the channels", "[mpe]")
{
    SynthEngine e;
    prepare (e, baseParams());
    e.noteOn (60, 1.0f, 2);
    e.setNoteBend (2, 0.5f);
    CHECK (gateOnVoices (e) == 1);
    e.setMpe (Mpe { false });
    CHECK (gateOnVoices (e) == 0);
    e.setMpe (Mpe { true });
    CHECK (e.expressionFor (2).bendSemis == 0.0);
    // A range change alone keeps the notes.
    e.noteOn (60, 1.0f, 2);
    e.setMpe (Mpe { true, 12.0f });
    CHECK (gateOnVoices (e) == 1);
}

TEST_CASE ("MPE: unison plays the expression of the channel of the key it sounds", "[mpe]")
{
    SynthEngine e;
    auto p = baseParams();
    p.panSpread = 0.0f;
    p.unison.on = true;
    p.unison.voices = 1; // one voice, so the zero-crossing count reads its pitch
    p.unison.keyMode = 4; // last note priority, legato
    prepare (e, p);
    e.noteOn (57, 1.0f, 2);
    e.setNoteBend (2, 0.25f); // +12
    e.setNoteBend (3, -0.25f);
    auto s = run (e, 4800);
    CHECK (std::abs (cents (estimateFrequency (tail (s.l, 480)), hz (69))) < 5.0);
    e.noteOn (57, 1.0f, 3); // the same note on another channel: the stack moves to channel 3
    s = run (e, 4800);
    CHECK (std::abs (cents (estimateFrequency (tail (s.l, 1440)), hz (45))) < 5.0);
    e.noteOff (57, 3); // back to the key still held on channel 2
    s = run (e, 4800);
    CHECK (std::abs (cents (estimateFrequency (tail (s.l, 1440)), hz (69))) < 5.0);
    e.noteOff (57, 2);
    CHECK (gateOnVoices (e) == 0);
}

TEST_CASE ("MPE: glide slides each voice to its note; the per-note bend stays on top", "[mpe]")
{
    SynthEngine e;
    auto p = baseParams();
    p.glide.on = true;
    p.glide.mode = 2; // fixed time
    p.glide.seconds = 0.05f;
    prepare (e, p);
    e.noteOn (57, 1.0f, 2);
    run (e, 4800);
    e.noteOff (57, 2);
    run (e, 48000); // the voice goes idle; it is the first free one again
    e.setNoteBend (6, 0.25f);
    e.noteOn (69, 1.0f, 6); // the same (released) voice glides from 57
    run (e, 256);
    bool gliding = false;
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
        gliding = gliding || (e.getVoice (v).isGateOn() && e.getVoice (v).getGlideOffset() < 0.0);
    CHECK (gliding);
    auto s = run (e, 9600);
    for (size_t i = 0; i < s.l.size(); ++i)
        s.l[i] += s.r[i]; // the note may sit on either side
    CHECK (std::abs (cents (estimateFrequency (tail (s.l, 4800)), hz (81))) < 5.0);
}

TEST_CASE ("MPE: malformed values and channels never produce NaN or a stuck voice", "[mpe][fuzz]")
{
    SynthEngine e;
    auto p = baseParams();
    p.aftertouch.amount = -1.0f;
    p.aftertouch.toFreq1 = p.aftertouch.toAmp = p.aftertouch.toHpf = true;
    prepare (e, p, Mpe { true, 96.0f, Mpe::YDest::pwAll, true });
    Random rnd (1234u);
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    const float odd[] = { nan, inf, -inf, -1.0e9f, 1.0e9f, -0.0f };
    std::vector<float> l (128), r (128);
    for (int step = 0; step < 4000; ++step)
    {
        const int ch = (int) (rnd.nextU32() % 24) - 3; // includes -3..-1 and 17..20
        const int note = (int) (rnd.nextU32() % 140) - 6;
        const float v = (rnd.nextU32() % 5 == 0) ? odd[rnd.nextU32() % 6] : 2.0f * rnd.nextBipolar();
        switch (rnd.nextU32() % 7)
        {
            case 0: e.noteOn (note, v, ch); break;
            case 1: e.noteOff (note, ch); break;
            case 2: e.setNoteBend (ch, v); break;
            case 3: e.setNoteTimbre (ch, 200.0f * v); break;
            case 4: e.setNotePressure (ch, v); break;
            case 5: e.resetChannel (ch); break;
            default: e.render (l.data(), r.data(), 1 + (int) (rnd.nextU32() % 128)); break;
        }
        for (float x : l)
            REQUIRE (std::isfinite (x));
    }
    for (int ch = -2; ch < 20; ++ch)
        for (int n = -6; n < 134; ++n)
            e.noteOff (n, ch);
    run (e, 48000);
    CHECK (gateOnVoices (e) == 0);
    CHECK (e.activeVoiceCount() == 0);
}

TEST_CASE ("MPE zone: note channels 2-16 by default; RPN 6 on channel 1 sets the member channels", "[mpe][zone]")
{
    // The hardware's zone is 2-7 (ADD p.2, DOCUMENTED); Nocturne takes 2-16
    // by default so 15-channel senders lose no notes (INFERRED adaptation).
    MpeZone z;
    CHECK (MpeZone::kHardwareMembers == 6);
    CHECK (z.members() == 15);
    CHECK (z.isMaster (1));
    CHECK (! z.isMember (1));
    for (int ch = 2; ch <= 16; ++ch)
        CHECK (z.isMember (ch));
    CHECK (! z.isMember (17));
    CHECK (! z.isMember (0));

    auto mcm = [&z] (int ch, int n) {
        bool changed = z.controller (ch, 101, 0);
        changed = z.controller (ch, 100, 6) || changed;
        return z.controller (ch, 6, n) || changed;
    };
    CHECK (mcm (1, 6)); // the hardware's 2-7
    CHECK (z.isMember (7));
    CHECK (! z.isMember (8));
    CHECK (mcm (1, 15));
    CHECK (z.members() == 15);
    CHECK (z.isMember (16));
    CHECK (! mcm (1, 15)); // no change
    CHECK (! mcm (1, 0));  // zone off: ignored
    CHECK (z.members() == 15);
    CHECK (! mcm (16, 3)); // upper zone: ignored
    CHECK (z.members() == 15);
    CHECK (mcm (1, 3));
    CHECK (z.isMember (4));
    CHECK (! z.isMember (5));

    // Data entry for another RPN, or after an NRPN select, is not an MCM.
    z.controller (1, 101, 0);
    z.controller (1, 100, 0); // RPN 0, pitch bend sensitivity
    CHECK (! z.controller (1, 6, 9));
    z.controller (1, 101, 0);
    z.controller (1, 100, 6);
    z.controller (1, 99, 3); // NRPN select: deselects the RPN
    CHECK (! z.controller (1, 6, 9));
    CHECK (z.members() == 3);
    z.reset();
    CHECK (z.members() == 15);
}

TEST_CASE ("MPE settings: packed into one word, sanitised", "[mpe]")
{
    MpeConfig c;
    CHECK (MpeConfig::unpack (c.pack()) == c);
    c.on = true;
    c.masterBendRange = 96;
    c.noteBendRange = 1;
    c.yDest = MpeConfig::yPwAll;
    c.yBipolar = true;
    CHECK (MpeConfig::unpack (c.pack()) == c);
    MpeConfig bad;
    bad.masterBendRange = 0;
    bad.noteBendRange = 500;
    bad.yDest = 9;
    const auto s = bad.sanitized();
    CHECK (s.masterBendRange == 1);
    CHECK (s.noteBendRange == 96);
    CHECK (s.yDest == MpeConfig::yLpf);
    nocturne::midi::MpeSettingsStore store;
    CHECK (store.load() == MpeConfig {});
    store.store (c);
    CHECK (store.load() == c);
}

TEST_CASE ("MPE: a stolen voice's fading note keeps its own channel's expression", "[mpe]")
{
    SynthEngine e;
    prepare (e, baseParams());
    for (int ch = 2; ch <= 7; ++ch)
        e.noteOn (50 + ch, 1.0f, ch);
    run (e, 2400);
    e.setNoteBend (8, 0.25f); // the new note's channel, bent +12 before its note
    e.noteOn (70, 1.0f, 8);   // all six voices busy: one is stolen
    int stolen = -1;
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
        if (e.getVoice (v).isStealFading())
            stolen = v;
    REQUIRE (stolen >= 0);
    const auto& voice = e.getVoice (stolen);
    CHECK (voice.getChannel() == 8);
    const int old = voice.getExpressionChannel();
    CHECK (old >= 2);
    CHECK (old <= 7); // the fading old note, not channel 8's +12
    CHECK (e.expressionFor (old).bendSemis == 0.0f);
    run (e, 4800); // the fade ends
    CHECK (! voice.isStealFading());
    CHECK (voice.getExpressionChannel() == 8);
}

TEST_CASE ("MPE: bend and CC 74 are sticky per channel; All Notes Off clears pressure, All Sound Off clears all", "[mpe]")
{
    // INFERRED, after the MPE spec and JUCE's MPE classes: the last bend and
    // CC 74 of a channel apply to its next note; no key is held after All
    // Notes Off, so no pressure either (#173); All Sound Off is a full reset.
    auto p = baseParams();
    p.aftertouch.amount = 1.0f;
    p.aftertouch.toLpf = true;
    SynthEngine e;
    prepare (e, p, Mpe { true, 48.0f, Mpe::YDest::lpf, false });
    auto touch = [&e] {
        e.setNoteBend (3, 0.25f);
        e.setNoteTimbre (3, 100.0f);
        e.setNotePressure (3, 1.0f);
    };
    touch();
    e.noteOn (57, 1.0f, 3);
    run (e, 2400);
    CHECK (e.expressionFor (3).pressure > 0.0f);

    e.allNotesOff();
    CHECK (e.expressionFor (3).bendSemis == Catch::Approx (12.0));
    CHECK (e.expressionFor (3).cutoffOctaves > 0.0f);
    CHECK (e.expressionFor (3).pressure == 0.0f);
    run (e, 48000); // the release ends
    e.noteOn (57, 1.0f, 3); // the next note on channel 3 starts bent: A4
    const auto s = run (e, 4800);
    std::vector<float> sum (s.l.size());
    for (size_t i = 0; i < sum.size(); ++i)
        sum[i] = s.l[i] + s.r[i]; // whichever voice took it
    CHECK (std::abs (cents (estimateFrequency (tail (sum, 480)), hz (69))) < 3.0);

    touch();
    e.allSoundOff();
    CHECK (e.expressionFor (3).bendSemis == 0.0f);
    CHECK (e.expressionFor (3).cutoffOctaves == 0.0f);
    CHECK (e.expressionFor (3).pressure == 0.0f);
}

TEST_CASE ("MPE: per-note pressure goes through the aftertouch curve", "[mpe]")
{
    auto p = baseParams();
    p.aftertouch.amount = 1.0f;
    p.aftertouch.toLpf = true;
    for (int curve : { 0, 7 })
    {
        p.aftertouch.curve = curve;
        SynthEngine e;
        prepare (e, p);
        e.setNotePressure (3, 0.5f);
        const float expected = responseCurve (0.5f, curve);
        CHECK (expected != Catch::Approx (0.5f));
        CHECK (e.expressionFor (3).pressure == Catch::Approx (expected));
    }
}
