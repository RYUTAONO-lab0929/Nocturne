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
        CHECK (down > 1.2 * none);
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

namespace
{
// Two identical engines (Amp destination, osc 1 square) run 0.5 s; then `change`
// is applied to the second only. Returns the per-sample gain of the second
// relative to the first over the next 0.2 s (samples where the first is below
// 30 % of its peak are skipped, marked NaN: near the edges the filtering makes
// the ratio meaningless). The signals are otherwise identical, so the
// ratio is the VCA gain change itself, independent of waveform phase.
std::vector<double> gainAfter (const std::function<void (SynthParams&)>& setup, float pressure,
                               const std::function<void (SynthEngine&, SynthParams&)>& change, float wheel = 0.0f)
{
    SynthEngine a, b;
    SynthParams p;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.05f };
    p.masterVolume = 1.0f;
    p.osc1.shape = 1.0f; // pulse at 50 %: near-constant magnitude, so few samples are skipped
    p.osc2.level = 0.0f;
    p.aftertouch.toAmp = true;
    setup (p);
    for (auto* e : { &a, &b })
    {
        e->prepare (kSr, 512);
        e->setParams (p);
        e->setPressure (pressure);
        e->setModWheel (wheel);
        e->noteOn (57, 1.0f);
    }
    std::vector<float> la (480), ra (480), lb (480), rb (480);
    for (int k = 0; k < 50; ++k)
    {
        a.render (la.data(), ra.data(), 480);
        b.render (lb.data(), rb.data(), 480);
    }
    float peak = 0.0f;
    for (float v : la)
        peak = std::max (peak, std::abs (v));
    change (b, p);
    std::vector<double> g;
    for (int k = 0; k < 20; ++k)
    {
        a.render (la.data(), ra.data(), 480);
        b.render (lb.data(), rb.data(), 480);
        for (int i = 0; i < 480; ++i)
            g.push_back (std::abs (la[(size_t) i]) > 0.3f * peak ? (double) lb[(size_t) i] / la[(size_t) i]
                                                          : std::numeric_limits<double>::quiet_NaN());
    }
    return g;
}

// Largest change of the gain per sample between consecutive valid samples.
double largestStep (const std::vector<double>& g)
{
    double prev = std::numeric_limits<double>::quiet_NaN(), worst = 0.0;
    int gap = 0;
    for (double v : g)
        if (++gap; ! std::isnan (v))
        {
            if (! std::isnan (prev))
                worst = std::max (worst, std::abs (v - prev) / gap);
            prev = v;
            gap = 0;
        }
    return worst;
}

double meanTail (const std::vector<double>& g)
{
    double s = 0.0;
    int n = 0;
    for (size_t i = g.size() - 2400; i < g.size(); ++i)
        if (! std::isnan (g[i])) { s += g[i]; ++n; }
    return s / n;
}
} // namespace

TEST_CASE ("Aftertouch changes glide: pressure up, pressure released, amount moved under held pressure", "[aftertouch]")
{
    // A 5 ms one-pole moves at most ~2 % of the change per sample; a step moves
    // all of it at once. Every case below changes the gain by 0.5 or more.
    SECTION ("pressure 0 -> 1: gain 1 -> 2 (Env Amount 0.25 + 0.25)")
    {
        const auto g = gainAfter ([] (SynthParams& p) { p.ampEnvAmount = 0.25f; p.aftertouch.amount = 0.25f; }, 0.0f,
                                  [] (SynthEngine& e, SynthParams&) { e.setPressure (1.0f); });
        INFO ("largest step=" << largestStep (g) << " final=" << meanTail (g));
        CHECK (largestStep (g) < 0.05);
        CHECK (meanTail (g) == Catch::Approx (2.0).epsilon (0.002));
    }
    SECTION ("pressure 1 -> 0: gain 2 -> 1, no step at the hand-off to the off path")
    {
        const auto g = gainAfter ([] (SynthParams& p) { p.ampEnvAmount = 0.25f; p.aftertouch.amount = 0.25f; }, 1.0f,
                                  [] (SynthEngine& e, SynthParams&) { e.setPressure (0.0f); });
        INFO ("largest step=" << largestStep (g) << " final=" << meanTail (g));
        CHECK (largestStep (g) < 0.05);
        CHECK (meanTail (g) == Catch::Approx (0.5).epsilon (0.002)); // relative to the engine still pressed
    }
    SECTION ("amount 0.5 -> 0 with pressure held: gain 1 -> 0.5 (Env Amount 0.5)")
    {
        const auto g = gainAfter ([] (SynthParams& p) { p.ampEnvAmount = 0.5f; p.aftertouch.amount = 0.5f; }, 1.0f,
                                  [] (SynthEngine& e, SynthParams& p) { p.aftertouch.amount = 0.0f; e.setParams (p); });
        INFO ("largest step=" << largestStep (g) << " final=" << meanTail (g));
        CHECK (largestStep (g) < 0.05);
        CHECK (meanTail (g) == Catch::Approx (0.5).epsilon (0.002));
    }
}

TEST_CASE ("Released pressure returns to the no-aftertouch level", "[aftertouch]")
{
    // Pressure on (Amp and LPF), then off: once the effect has glided out, the
    // level matches an engine that never saw pressure.
    SynthParams p;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.05f };
    p.masterVolume = 1.0f;
    p.osc1.shape = 0.0f;
    p.osc2.level = 0.0f;
    p.ampEnvAmount = 0.5f;
    p.aftertouch.amount = 0.5f;
    p.aftertouch.toAmp = true;
    p.aftertouch.toLpf = true;
    SynthEngine a, b;
    for (auto* e : { &a, &b })
    {
        e->prepare (kSr, 512);
        e->setParams (p);
        e->noteOn (57, 1.0f);
    }
    std::vector<float> la (480), ra (480), lb (480), rb (480);
    b.setPressure (1.0f);
    for (int k = 0; k < 20; ++k) { a.render (la.data(), ra.data(), 480); b.render (lb.data(), rb.data(), 480); }
    REQUIRE (lb != la); // the pressure really changed the sound
    b.setPressure (0.0f);
    for (int k = 0; k < 20; ++k) { a.render (la.data(), ra.data(), 480); b.render (lb.data(), rb.data(), 480); }
    // The filter state differs after the cutoff moved, so compare levels.
    double ea = 0.0, eb = 0.0;
    for (int i = 0; i < 480; ++i) { ea += (double) la[(size_t) i] * la[(size_t) i]; eb += (double) lb[(size_t) i] * lb[(size_t) i]; }
    CHECK (std::sqrt (eb / ea) == Catch::Approx (1.0).epsilon (0.001));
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

namespace
{
// Amp destination at Env Amount 0.5, amount 0.5: full pressure doubles the level.
SynthParams resetPatch()
{
    SynthParams p;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.05f };
    p.masterVolume = 1.0f;
    p.osc1.shape = 0.0f;
    p.osc2.level = 0.0f;
    p.ampEnvAmount = 0.5f;
    p.aftertouch.amount = 0.5f;
    p.aftertouch.toAmp = true;
    p.aftertouch.toLfoAmt = true; // pressure also adds LFO depth on the amp
    p.lfo.toAmp = true;
    return p;
}

std::vector<float> run (SynthEngine& e, int n)
{
    std::vector<float> l ((size_t) n), r ((size_t) n);
    for (int pos = 0; pos < n; pos += 256)
        e.render (l.data() + pos, r.data() + pos, std::min (256, n - pos));
    return l;
}
} // namespace

TEST_CASE ("prepare() clears a held pressure; the mod wheel stays (#173)", "[aftertouch]")
{
    // Both engines play with the same mod wheel; only the second has pressure.
    // The host stops with the key still pressed, then prepares again.
    const auto p = resetPatch();
    SynthEngine a, b;
    for (auto* e : { &a, &b })
    {
        e->prepare (kSr, 512);
        e->setParams (p);
        e->setModWheel (0.25f);
        e->noteOn (57, 1.0f);
    }
    b.setPressure (1.0f);
    const auto la = run (a, 4800), lb = run (b, 4800);
    REQUIRE (lb != la); // the pressure really changed the sound
    for (auto* e : { &a, &b })
    {
        e->prepare (kSr, 512);
        e->setParams (p);
    }
    CHECK (b.getPressure() == 0.0f);
    CHECK (b.getModWheel() == 0.25f);
    for (auto* e : { &a, &b })
        e->noteOn (57, 1.0f);
    // A fresh session: from the first sample, exactly as an engine that never saw pressure.
    CHECK (run (b, 9600) == run (a, 9600));
}

TEST_CASE ("All Sound Off clears a held pressure: the next note starts without it (#173)", "[aftertouch]")
{
    // Both engines play, then All Sound Off; only the second had pressure (and
    // the same mod wheel, which All Sound Off keeps). The effects snap with the
    // voices silenced, so the next note is bit-identical from its first sample.
    const auto p = resetPatch();
    SynthEngine a, b;
    for (auto* e : { &a, &b })
    {
        e->prepare (kSr, 512);
        e->setParams (p);
        e->setModWheel (0.25f);
        e->noteOn (57, 1.0f);
    }
    b.setPressure (1.0f);
    const auto la = run (a, 4800), lb = run (b, 4800);
    REQUIRE (lb != la); // the pressure really changed the sound
    for (auto* e : { &a, &b })
    {
        e->allSoundOff();
        e->setParams (p);
    }
    CHECK (b.getPressure() == 0.0f);
    CHECK (b.getModWheel() == 0.25f);
    for (auto* e : { &a, &b })
        e->noteOn (57, 1.0f);
    CHECK (run (b, 9600) == run (a, 9600));
}

TEST_CASE ("Reset All Controllers zeroes pressure and mod wheel, gliding under a held note (#173)", "[aftertouch]")
{
    // Same change as "pressure 1 -> 0" above, now from resetControllers():
    // gain 2 -> 1 relative to the engine still pressed, with no step.
    const auto g = gainAfter ([] (SynthParams& p) { p.ampEnvAmount = 0.25f; p.aftertouch.amount = 0.25f; }, 1.0f,
                              [] (SynthEngine& e, SynthParams&) { e.resetControllers(); });
    INFO ("largest step=" << largestStep (g) << " final=" << meanTail (g));
    CHECK (largestStep (g) < 0.05);
    CHECK (meanTail (g) == Catch::Approx (0.5).epsilon (0.002));

    // Mod wheel with LFO -> Amp (square at 1.25 Hz, Initial Amount 0): the
    // wheel's LFO depth glides out too. The window (0.5-0.7 s) lies in the
    // square's low half, where depth 0.5 halves the gain; relative to an
    // engine whose wheel stays there, the gain moves 1 -> 2 with no step.
    const auto w = gainAfter ([] (SynthParams& p) {
        p.aftertouch.amount = 0.0f; p.lfo.toAmp = true; p.lfo.shape = 3; p.lfo.rateHz = 1.25f;
    }, 0.0f, [] (SynthEngine& e, SynthParams&) { e.resetControllers(); }, 0.5f);
    INFO ("wheel: largest step=" << largestStep (w) << " final=" << meanTail (w));
    CHECK (largestStep (w) < 0.05);
    CHECK (meanTail (w) == Catch::Approx (2.0).epsilon (0.002));

    SynthEngine e;
    e.prepare (kSr, 512);
    e.setParams (resetPatch());
    e.setModWheel (1.0f);
    e.setPressure (1.0f);
    e.resetControllers();
    CHECK (e.getModWheel() == 0.0f);
    CHECK (e.getPressure() == 0.0f);
}

TEST_CASE ("A re-prepared engine renders exactly as a fresh one (#173)", "[aftertouch]")
{
    // Same parameters, no pressure: whatever the first session left behind
    // (here a different Master Volume and a played note), prepare() starts over.
    auto p = resetPatch();
    p.masterVolume = 0.9f; // not the SynthParams default, so a volume fade-in would show
    SynthEngine fresh, again;
    auto first = p;
    first.masterVolume = 0.3f;
    again.prepare (kSr, 512);
    again.setParams (first);
    again.noteOn (60, 1.0f);
    run (again, 4800);
    for (auto* e : { &fresh, &again })
    {
        e->prepare (kSr, 512);
        e->setParams (p);
        e->noteOn (57, 1.0f);
    }
    CHECK (run (again, 9600) == run (fresh, 9600));
}
