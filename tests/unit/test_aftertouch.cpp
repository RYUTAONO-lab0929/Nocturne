// NOC-MOD-EXP-001 (#29): aftertouch (channel pressure) amount and destinations,
// pressure on the LFO depth, and the pitch wheel range mapping (OM p.59-61).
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

double rms (const std::vector<float>& x)
{
    double s = 0.0;
    for (float v : x)
        s += (double) v * v;
    return std::sqrt (s / (double) x.size());
}

std::vector<float> slice (const std::vector<float>& x, double t0, double t1)
{
    return std::vector<float> (x.begin() + (long) (t0 * kSr), x.begin() + (long) (t1 * kSr));
}

// Note 57 (220 Hz) from silence, osc 1 saw only, open LPF. `pressure` is set
// before the note; `setup` adjusts the parameters.
std::vector<float> render (const std::function<void (SynthParams&)>& setup, float pressure, int n = 24000)
{
    SynthEngine e;
    e.prepare (kSr, 512);
    SynthParams p;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.05f };
    p.masterVolume = 1.0f;
    p.osc1.shape = 0.0f;
    p.osc2.level = 0.0f;
    p.lfo.shape = 3; // square at 1 Hz: high for the first half of each cycle, then 0
    p.lfo.rateHz = 1.0f;
    setup (p);
    e.setParams (p);
    e.setPressure (pressure);
    e.noteOn (57, 1.0f);
    std::vector<float> l ((size_t) n), r ((size_t) n);
    for (int pos = 0; pos < n; pos += 256)
        e.render (l.data() + pos, r.data() + pos, std::min (256, n - pos));
    return l;
}

// After the 5 ms pressure glide: a steady window.
std::vector<float> steady (const std::vector<float>& y) { return slice (y, 0.1, 0.45); }
} // namespace

TEST_CASE ("Aftertouch off is bit-exact: no destination, centre amount, or no pressure", "[aftertouch]")
{
    const auto ref = render ([] (SynthParams&) {}, 0.0f);
    // Amount up, no destination selected, full pressure.
    CHECK (render ([] (SynthParams& p) { p.aftertouch.amount = 1.0f; }, 1.0f) == ref);
    // Every destination on, centre amount (127 = 0), full pressure.
    CHECK (render ([] (SynthParams& p) {
               auto& a = p.aftertouch;
               a.toFreq1 = a.toFreq2 = a.toLpf = a.toHpf = a.toAmp = a.toLfoAmt = true;
           }, 1.0f) == ref);
    // Every destination on, full amount, no pressure.
    CHECK (render ([] (SynthParams& p) {
               auto& a = p.aftertouch;
               a.amount = 1.0f;
               a.toFreq1 = a.toFreq2 = a.toLpf = a.toHpf = a.toAmp = a.toLfoAmt = true;
           }, 0.0f) == ref);
    // Non-finite pressure is treated as none.
    CHECK (render ([] (SynthParams& p) { p.aftertouch.amount = 1.0f; p.aftertouch.toFreq1 = true; },
                   std::numeric_limits<float>::quiet_NaN()) == ref);
}

TEST_CASE ("Aftertouch to Freq 1 / Freq 2: amount x pressure, +-1 octave at full scale", "[aftertouch]")
{
    // Osc 1 only sounds: Freq 1 moves it, Freq 2 does not.
    const double f0 = estimateFrequency (steady (render ([] (SynthParams&) {}, 0.0f)));
    REQUIRE (std::abs (cents (f0, 220.0)) < 1.0);
    auto pitch = [] (float amount, float pressure, bool toFreq2) {
        return estimateFrequency (steady (render ([=] (SynthParams& p) {
            p.aftertouch.amount = amount;
            (toFreq2 ? p.aftertouch.toFreq2 : p.aftertouch.toFreq1) = true;
        }, pressure)));
    };
    CHECK (std::abs (cents (pitch (1.0f, 1.0f, false), 440.0)) < 1.0);  // +1 octave
    CHECK (std::abs (cents (pitch (-1.0f, 1.0f, false), 110.0)) < 1.0); // negative amount: down
    CHECK (std::abs (cents (pitch (1.0f, 0.5f, false), 220.0 * std::sqrt (2.0))) < 1.0); // linear in pressure
    CHECK (std::abs (cents (pitch (0.25f, 1.0f, false), 220.0 * std::pow (2.0, 0.25))) < 1.0); // linear in amount
    CHECK (std::abs (cents (pitch (1.0f, 1.0f, true), 220.0)) < 0.1); // Freq 2 leaves osc 1 alone

    // Osc 2 only sounds: Freq 2 moves it.
    const double f2 = estimateFrequency (steady (render ([] (SynthParams& p) {
        p.osc1.level = 0.0f; p.osc2.level = 1.0f; p.osc2.shape = 0.0f;
        p.aftertouch.amount = 1.0f; p.aftertouch.toFreq2 = true;
    }, 1.0f)));
    CHECK (std::abs (cents (f2, 440.0)) < 1.0);
}

TEST_CASE ("Aftertouch to the filters and the amp", "[aftertouch]")
{
    SECTION ("LPF: +4 octaves at full scale (same as a static cutoff 1 octave up at amount 0.25)")
    {
        auto noise = [] (float amount, float cutoff) {
            return [=] (SynthParams& p) {
                p.osc1.level = 0.0f; p.noiseLevel = 1.0f; p.lpfCutoffHz = cutoff;
                p.aftertouch.amount = amount; p.aftertouch.toLpf = true;
            };
        };
        const double moved = rms (steady (render (noise (0.25f, 1000.0f), 1.0f)));
        const double at2k = rms (steady (render (noise (0.0f, 2000.0f), 1.0f)));
        const double at1k = rms (steady (render (noise (0.0f, 1000.0f), 1.0f)));
        INFO ("moved/2k=" << moved / at2k << " 2k/1k=" << at2k / at1k);
        CHECK (moved / at2k == Catch::Approx (1.0).epsilon (0.02));
        CHECK (at2k / at1k > 1.2); // the comparison can tell the two cutoffs apart
    }
    SECTION ("HPF: rises with positive amount, falls with negative")
    {
        auto hp = [] (float amount) {
            return rms (steady (render ([=] (SynthParams& p) {
                p.hpfCutoffHz = 220.0f; p.aftertouch.amount = amount; p.aftertouch.toHpf = true;
            }, 1.0f)));
        };
        const double up = hp (0.25f), none = hp (0.0f), down = hp (-0.25f);
        INFO ("up=" << up << " none=" << none << " down=" << down);
        CHECK (up < 0.85 * none);
        CHECK (down > none);
    }
    SECTION ("Amp: amount x pressure adds to Amp Env Amount, clamped to 0..1")
    {
        // Relative to Env Amount 1 with no aftertouch.
        const double ref = rms (steady (render ([] (SynthParams&) {}, 0.0f)));
        auto amp = [&] (float envAmount, float amount, float pressure) {
            return rms (steady (render ([=] (SynthParams& p) {
                p.ampEnvAmount = envAmount; p.aftertouch.amount = amount; p.aftertouch.toAmp = true;
            }, pressure))) / ref;
        };
        CHECK (amp (0.5f, 0.0f, 1.0f) == Catch::Approx (0.5).epsilon (0.005)); // the reference scale
        CHECK (amp (0.5f, 0.25f, 1.0f) == Catch::Approx (0.75).epsilon (0.005));
        CHECK (amp (0.5f, 0.5f, 0.5f) == Catch::Approx (0.75).epsilon (0.005));
        CHECK (amp (0.5f, 1.0f, 1.0f) == Catch::Approx (1.0).epsilon (0.005)); // clamped at the top
        // At full Env Amount positive pressure has no effect (OM p.61).
        CHECK (amp (1.0f, 1.0f, 1.0f) == Catch::Approx (1.0).epsilon (1.0e-6));
        CHECK (amp (1.0f, -0.5f, 1.0f) == Catch::Approx (0.5).epsilon (0.005));
        CHECK (amp (1.0f, -1.0f, 1.0f) < 1.0e-4);
    }
}

TEST_CASE ("Aftertouch to LFO Amt adds depth; a negative amount adds depth of the inverted wave", "[aftertouch][lfo]")
{
    // Square LFO on Freq 1: 0.05-0.45 s high, 0.55-0.95 s low.
    auto pitches = [] (float initial, float amount, float pressure) {
        const auto y = render ([=] (SynthParams& p) {
            p.lfo.initialAmount = initial; p.lfo.toFreq1 = true;
            p.aftertouch.amount = amount; p.aftertouch.toLfoAmt = true;
        }, pressure, 48000);
        return std::pair { estimateFrequency (slice (y, 0.1, 0.45)), estimateFrequency (slice (y, 0.6, 0.95)) };
    };
    {
        const auto [hi, lo] = pitches (0.0f, 1.0f, 0.5f); // pressure alone: depth 0.5
        CHECK (std::abs (cents (hi, 220.0 * std::sqrt (2.0))) < 1.0);
        CHECK (std::abs (cents (lo, 220.0)) < 1.0);
    }
    {
        const auto [hi, lo] = pitches (0.25f, 1.0f, 0.5f); // adds to Initial Amount: 0.75
        CHECK (std::abs (cents (hi, 220.0 * std::pow (2.0, 0.75))) < 1.0);
    }
    {
        const auto [hi, lo] = pitches (0.0f, -0.5f, 1.0f); // inverted wave, depth 0.5: high half goes down
        CHECK (std::abs (cents (hi, 220.0 / std::sqrt (2.0))) < 1.0);
        CHECK (std::abs (cents (lo, 220.0)) < 1.0);
    }
    {
        const auto [hi, lo] = pitches (0.5f, -0.5f, 1.0f); // cancels Initial Amount exactly
        CHECK (std::abs (cents (hi, 220.0)) < 0.5);
    }
    // Inverted depth on the amp: gain 1 + d x uni, so the high half is quieter.
    const auto ref = render ([] (SynthParams&) {}, 0.0f, 48000);
    const auto y = render ([] (SynthParams& p) {
        p.lfo.toAmp = true; p.aftertouch.amount = -0.5f; p.aftertouch.toLfoAmt = true;
    }, 1.0f, 48000);
    CHECK (rms (slice (y, 0.1, 0.45)) / rms (slice (ref, 0.1, 0.45)) == Catch::Approx (0.5).epsilon (0.01));
    CHECK (rms (slice (y, 0.6, 0.95)) / rms (slice (ref, 0.6, 0.95)) == Catch::Approx (1.0).epsilon (0.01));
}

TEST_CASE ("Pressure changes glide over a few milliseconds", "[aftertouch]")
{
    // Amp destination: Env Amount 0.25 + 0.25 x pressure, so the gain doubles
    // when pressure jumps 0 -> 1.
    SynthEngine e;
    e.prepare (kSr, 512);
    SynthParams p;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.05f };
    p.masterVolume = 1.0f;
    p.osc1.shape = 0.0f;
    p.osc2.level = 0.0f;
    p.ampEnvAmount = 0.25f;
    p.aftertouch.amount = 0.25f;
    p.aftertouch.toAmp = true;
    e.setParams (p);
    e.noteOn (57, 1.0f);
    // 0.5 s first: the level is still settling over the first ~0.1 s.
    std::vector<float> l (24000), r (24000);
    for (int pos = 0; pos < 24000; pos += 480)
        e.render (l.data() + pos, r.data() + pos, 480);
    const double before = rms (std::vector<float> (l.end() - 2400, l.end()));
    e.setPressure (1.0f);
    std::vector<float> a (96), b (96), c (4800), d (4800);
    e.render (a.data(), b.data(), 96); // first 2 ms
    e.render (c.data(), d.data(), 4800);
    const double peakEarly = [&] { double m = 0; for (float v : a) m = std::max (m, (double) std::abs (v)); return m; }();
    const double peakBefore = [&] { double m = 0; for (float v : l) m = std::max (m, (double) std::abs (v)); return m; }();
    const double after = rms (std::vector<float> (c.end() - 2400, c.end()));
    INFO ("early peak / peak before=" << peakEarly / peakBefore << " after/before=" << after / before);
    CHECK (peakEarly < 1.7 * peakBefore); // no step to 2x in the first 2 ms
    CHECK (after / before == Catch::Approx (2.0).epsilon (0.005));
}

TEST_CASE ("Hardware mapping: aftertouch amount, destinations and pitch wheel range", "[aftertouch][mapping]")
{
    hw::HardwareValues h;
    CHECK (hw::toSynthParams (h).aftertouch.amount == 0.0f); // default centre
    CHECK_FALSE (hw::toSynthParams (h).aftertouch.anyVoiceDest());
    CHECK_FALSE (hw::toSynthParams (h).aftertouch.toLfoAmt);
    h.atAmount = 0.0f;
    CHECK (hw::toSynthParams (h).aftertouch.amount == -1.0f);
    h.atAmount = 254.0f;
    CHECK (hw::toSynthParams (h).aftertouch.amount == 1.0f);
    h.atAmount = 190.5f;
    CHECK (hw::toSynthParams (h).aftertouch.amount == Catch::Approx (0.5));
    h.atAmount = std::numeric_limits<float>::quiet_NaN();
    CHECK (hw::toSynthParams (h).aftertouch.amount == 0.0f);

    h.atFreq1 = true; h.atLpf = true; h.atLfoAmt = true;
    const auto at = hw::toSynthParams (h).aftertouch;
    CHECK (at.toFreq1);
    CHECK_FALSE (at.toFreq2);
    CHECK (at.toLpf);
    CHECK_FALSE (at.toHpf);
    CHECK_FALSE (at.toAmp);
    CHECK (at.toLfoAmt);

    CHECK (hw::pitchBendRange (2.0f) == 2.0f);
    CHECK (hw::pitchBendRange (12.0f) == 12.0f);
    CHECK (hw::pitchBendRange (0.0f) == 0.0f);
    CHECK (hw::pitchBendRange (7.4f) == 7.0f);
    CHECK (hw::pitchBendRange (20.0f) == 12.0f);
    CHECK (hw::pitchBendRange (-3.0f) == 0.0f);
    CHECK (hw::pitchBendRange (std::numeric_limits<float>::quiet_NaN()) == 2.0f);
}
