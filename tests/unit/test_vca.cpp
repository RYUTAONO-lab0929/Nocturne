// NOC-DSP-VCA-001: Amp Env Amount, Amp Velocity, LPF Velocity (OM p.23, p.28).
// Curves (linear amount, 0.3 + 0.7 x velocity on the VCA, velocity x env amount
// on the LPF) are INFERRED; see docs/architecture/VCA.md.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

#include "dsp/params/HardwareMapping.h"
#include "dsp/voices/Voice.h"

using namespace nocturne::dsp;

namespace
{
std::vector<float> renderVoice (const std::function<void (SynthParams&)>& patch, float velocity, int n = 24000)
{
    Voice voice;
    voice.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc1.level = 1.0f;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    patch (p);
    voice.start (57, velocity, 1);
    std::vector<float> y ((size_t) n, 0.0f);
    voice.render (p, y.data(), n);
    return y;
}

double peak (const std::vector<float>& y, size_t from = 4800)
{
    double m = 0.0;
    for (size_t i = from; i < y.size(); ++i)
        m = std::max (m, (double) std::abs (y[i]));
    return m;
}

double maxDiff (const std::vector<float>& a, const std::vector<float>& b)
{
    double m = 0.0;
    for (size_t i = 0; i < a.size(); ++i)
        m = std::max (m, (double) std::abs (a[i] - b[i]));
    return m;
}
} // namespace

TEST_CASE ("VCA: Amp Env Amount scales the amp envelope's depth linearly", "[vca]")
{
    const double full = peak (renderVoice ([] (SynthParams&) {}, 1.0f));
    const double half = peak (renderVoice ([] (SynthParams& p) { p.ampEnvAmount = 0.5f; }, 1.0f));
    const double none = peak (renderVoice ([] (SynthParams& p) { p.ampEnvAmount = 0.0f; }, 1.0f));
    CAPTURE (full, half, none);
    REQUIRE (full > 0.1);
    CHECK (half / full == Catch::Approx (0.5).margin (0.01));
    CHECK (none == 0.0); // no envelope depth: the VCA stays closed
}

TEST_CASE ("VCA: Amp Velocity on scales the gain by velocity, off ignores it", "[vca]")
{
    auto ratio = [] (bool on) {
        auto patch = [on] (SynthParams& p) { p.ampVelocity = on; };
        return peak (renderVoice (patch, 0.25f)) / peak (renderVoice (patch, 1.0f));
    };
    const double on = ratio (true), off = ratio (false);
    CAPTURE (on, off);
    CHECK (on == Catch::Approx (0.3 + 0.7 * 0.25).margin (0.01)); // INFERRED curve, unchanged from the baseline
    CHECK (off == Catch::Approx (1.0).margin (0.01));
}

TEST_CASE ("VCA: LPF Velocity scales only the LPF env amount", "[vca][lpf]")
{
    // A closed LPF opened by the filter envelope: with LPF Velocity on, a note
    // at velocity v sounds like a velocity-1 note with the env amount times v.
    auto patch = [] (float envAmount, bool lpfVel) {
        return [=] (SynthParams& p) {
            p.osc1.shape = 0.5f;
            p.lpfCutoffHz = 200.0f;
            p.lpfEnvAmount = envAmount;
            p.filterEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
            p.ampVelocity = false; // isolate the filter
            p.lpfVelocity = lpfVel;
        };
    };
    const auto soft = renderVoice (patch (0.8f, true), 0.25f, 9600);
    const auto scaled = renderVoice (patch (0.8f * 0.25f, false), 1.0f, 9600);
    const auto hard = renderVoice (patch (0.8f, true), 1.0f, 9600);
    const auto offSoft = renderVoice (patch (0.8f, false), 0.25f, 9600);
    const auto offHard = renderVoice (patch (0.8f, false), 1.0f, 9600);
    const double dScaled = maxDiff (soft, scaled), dHard = maxDiff (soft, hard), dOff = maxDiff (offSoft, offHard);
    CAPTURE (dScaled, dHard, dOff);
    CHECK (dScaled < 1e-4);    // same as scaling the env amount
    CHECK (dHard > 0.05);      // and audibly different from a hard note
    CHECK (dOff == 0.0);       // off: velocity does not touch the filter (amp velocity is off too)
    CHECK (peak (soft) < peak (hard)); // softer note, darker sound
}

TEST_CASE ("VCA: a new note's velocity applies at once; a later switch change glides", "[vca]")
{
    // Retrigger the same voice at a different velocity: the very first block of
    // the new note must use the new velocity (no 5 ms glide from the old one).
    Voice voice;
    voice.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc1.level = 1.0f;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    std::vector<float> y (4800, 0.0f);
    voice.start (57, 1.0f, 1);
    voice.render (p, y.data(), 4800);
    voice.start (57, 0.0f, 2); // steal at the lowest velocity: gain 0.3
    std::fill (y.begin(), y.end(), 0.0f);
    voice.render (p, y.data(), 4800);
    // The first NewtonLowpass::latencySamples() samples are still the previous
    // note's audio and gain (continuous, delayed with the filter); from there
    // on, well inside a 5 ms (240-sample) glide, the gain must already be new.
    const auto settledPart = std::vector<float> (y.begin() + 60, y.begin() + 300); // > one 220 Hz period
    const double early = peak (settledPart, 0), lateRef = peak (y, 2400);
    CAPTURE (early, lateRef);
    CHECK (early < lateRef * 1.05); // no overshoot from the old velocity's gain

    // Switching Amp Velocity off mid-note moves the gain 0.3 -> 1 over the
    // smoothing time, not in one sample. A twin voice that keeps the switch on
    // gives the same waveform at gain 0.3, so y / twin is the gain ratio.
    Voice twin;
    twin.prepare (48000.0, 0x1234u);
    std::vector<float> t (4800, 0.0f);
    twin.start (57, 1.0f, 1);
    twin.render (p, t.data(), 4800);
    twin.start (57, 0.0f, 2);
    twin.render (p, t.data(), 4800);
    SynthParams off = p;
    off.ampVelocity = false;
    std::fill (y.begin(), y.end(), 0.0f);
    std::fill (t.begin(), t.end(), 0.0f);
    voice.render (off, y.data(), 4800);
    twin.render (p, t.data(), 4800);
    auto meanRatio = [&] (int from, int to) {
        double sum = 0.0;
        int count = 0;
        for (int k = from; k < to; ++k)
            if (std::abs (t[(size_t) k]) > 0.02f)
            {
                sum += y[(size_t) k] / t[(size_t) k];
                ++count;
            }
        REQUIRE (count > 0);
        return sum / count;
    };
    // The gain is delayed with the LPF audio: the change reaches the output at
    // sample latencySamples(). 0.25 ms later a 5 ms glide is ~1.5x, a step 3.3x.
    const int d = NewtonLowpass::latencySamples();
    const double before = meanRatio (0, d - 2), justAfter = meanRatio (d, d + 12), settledRatio = meanRatio (2400, 4800);
    CAPTURE (before, justAfter, settledRatio);
    CHECK (before == Catch::Approx (1.0).margin (1e-3));
    CHECK (justAfter > 1.05);  // it has started to move
    CHECK (justAfter < 2.2);   // but not in one step
    CHECK (settledRatio == Catch::Approx (1.0 / 0.3).margin (0.01));
}

TEST_CASE ("VCA: hardware defaults map to full depth, velocity on the VCA, off on the LPF", "[vca][mapping]")
{
    const hw::HardwareValues h;
    const SynthParams p = hw::toSynthParams (h);
    CHECK (p.ampEnvAmount == 1.0f);
    CHECK (p.ampVelocity);
    CHECK (! p.lpfVelocity);
    hw::HardwareValues g;
    g.ampEnvAmount = 63.5f;
    g.ampVelocity = false;
    g.lpfVelocity = true;
    const SynthParams q = hw::toSynthParams (g);
    CHECK (q.ampEnvAmount == Catch::Approx (0.5f));
    CHECK (! q.ampVelocity);
    CHECK (q.lpfVelocity);
}

namespace
{
/** Ratio y / twin averaged over samples [from, to) where the twin is not near zero. */
double meanRatioOf (const std::vector<float>& y, const std::vector<float>& t, int from, int to)
{
    double sum = 0.0;
    int count = 0;
    for (int k = from; k < to; ++k)
        if (std::abs (t[(size_t) k]) > 0.02f)
        {
            sum += y[(size_t) k] / t[(size_t) k];
            ++count;
        }
    REQUIRE (count > 0);
    return sum / count;
}

SynthParams lpfVelocityPatch()
{
    SynthParams a;
    a.osc1.level = 1.0f;
    a.osc1.shape = 0.5f;
    a.lpfCutoffHz = 200.0f;
    a.lpfEnvAmount = 0.8f;
    a.lpfVelocity = true;
    a.ampVelocity = false; // isolate the filter
    a.filterEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    a.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    return a;
}
} // namespace

TEST_CASE ("VCA: a stolen note's LPF velocity applies at once", "[vca][lpf]")
{
    // Two voices end on the same stolen note at velocity 0.25 (LPF Velocity
    // on). One came from a velocity-1 note, the twin from a velocity-0.25 note
    // (same level: Amp Velocity off). With the snap, the env-amount factor is
    // 0.25 for both from the steal on and they converge as soon as the old
    // filter state has died away; a 5 ms glide from 1 would keep the first
    // voice clearly brighter for the first few ms.
    const SynthParams a = lpfVelocityPatch();
    Voice v, twin;
    v.prepare (48000.0, 0x1234u);
    twin.prepare (48000.0, 0x1234u);
    std::vector<float> y (4800, 0.0f), t (4800, 0.0f);
    v.start (57, 1.0f, 1);
    twin.start (57, 0.25f, 1);
    v.render (a, y.data(), 4800);
    twin.render (a, t.data(), 4800);
    REQUIRE (maxDiff (y, t) > 0.05); // different sounds before the steal
    std::fill (y.begin(), y.end(), 0.0f);
    std::fill (t.begin(), t.end(), 0.0f);
    v.start (57, 0.25f, 2);
    twin.start (57, 0.25f, 2);
    v.render (a, y.data(), 4800);
    twin.render (a, t.data(), 4800);
    // 1-3 ms after the steal (the filter controls reach the output after the
    // ~24-sample core delay). Measured: 0.17 max with the snap (old filter
    // state still dying away), 0.75 without it (cutoff still gliding down
    // from the velocity-1 factor).
    double diff = 0.0;
    for (int k = 48; k < 144; ++k)
        diff = std::max (diff, (double) std::abs (y[(size_t) k] - t[(size_t) k]));
    CAPTURE (diff);
    CHECK (diff < 0.3);
}

TEST_CASE ("VCA: an Amp Env Amount change mid-note glides", "[vca]")
{
    SynthParams p;
    p.osc1.level = 1.0f;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    Voice v, twin;
    v.prepare (48000.0, 0x1234u);
    twin.prepare (48000.0, 0x1234u);
    std::vector<float> y (4800, 0.0f), t (4800, 0.0f);
    v.start (57, 1.0f, 1);
    twin.start (57, 1.0f, 1);
    v.render (p, y.data(), 4800);
    twin.render (p, t.data(), 4800);
    SynthParams low = p;
    low.ampEnvAmount = 0.3f;
    std::fill (y.begin(), y.end(), 0.0f);
    std::fill (t.begin(), t.end(), 0.0f);
    v.render (low, y.data(), 4800);
    twin.render (p, t.data(), 4800);
    // The change reaches the output after the 47-sample gain delay; 0.25 ms
    // later a 5 ms glide is still at about 0.86 of the old gain, a step is exactly 0.3.
    const int d = NewtonLowpass::latencySamples();
    const double before = meanRatioOf (y, t, 0, d - 2), justAfter = meanRatioOf (y, t, d, d + 12),
                 settledRatio = meanRatioOf (y, t, 2400, 4800);
    CAPTURE (before, justAfter, settledRatio);
    CHECK (before == Catch::Approx (1.0).margin (1e-3));
    CHECK (justAfter < 0.95); // it has started to move
    CHECK (justAfter > 0.45); // but not in one step
    CHECK (settledRatio == Catch::Approx (0.3).margin (0.005));
}

// NOC-DSP-VCA-001 part 3 (OM p.23): the HPF's own env amount, key tracking
// and velocity, built like the LPF's (range and curves INFERRED, the same as the LPF's).
namespace
{
std::function<void (SynthParams&)> hpfPatch (float hpfHz, float envAmount, bool vel, float key = 0.0f)
{
    return [=] (SynthParams& p) {
        p.osc1.shape = 0.5f;
        p.lpfCutoffHz = 20000.0f;
        p.hpfCutoffHz = hpfHz;
        p.hpfEnvAmount = envAmount;
        p.hpfVelocity = vel;
        p.hpfKeyTrack = key;
        p.filterEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
        p.ampVelocity = false; // isolate the filter
    };
}

double rmsOf (const std::vector<float>& y, size_t from = 4800)
{
    double s = 0.0;
    for (size_t i = from; i < y.size(); ++i)
        s += (double) y[i] * y[i];
    return std::sqrt (s / (double) (y.size() - from));
}

std::vector<float> renderNote (const std::function<void (SynthParams&)>& patch, int note, float velocity, int n = 9600)
{
    Voice voice;
    voice.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc1.level = 1.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    patch (p);
    voice.start (note, velocity, 1);
    std::vector<float> y ((size_t) n, 0.0f);
    voice.render (p, y.data(), n);
    return y;
}
} // namespace

TEST_CASE ("HPF: Env Amount moves the HPF cutoff with the filter envelope, both ways", "[vca][hpf]")
{
    // A 220 Hz saw. Sustain 1, so after the attack the envelope holds at 1.
    const double open = rmsOf (renderVoice (hpfPatch (20.0f, 0.0f, false), 1.0f, 9600));
    const double up = rmsOf (renderVoice (hpfPatch (20.0f, 0.6f, false), 1.0f, 9600));       // cutoff up by 0.6 x range
    const double closed = rmsOf (renderVoice (hpfPatch (3000.0f, 0.0f, false), 1.0f, 9600)); // high cutoff, no env
    const double down = rmsOf (renderVoice (hpfPatch (3000.0f, -0.6f, false), 1.0f, 9600));  // the env pulls it down
    CAPTURE (open, up, closed, down);
    CHECK (up < 0.6 * open);       // positive amount: thinner (0.52 x)
    CHECK (down > 2.0 * closed);   // negative amount: the HPF opens
    // Zero amount is exactly the old behaviour (no HPF env).
    CHECK (maxDiff (renderVoice (hpfPatch (500.0f, 0.0f, true), 0.3f, 9600), renderVoice ([] (SynthParams& p) {
               p.osc1.shape = 0.5f;
               p.lpfCutoffHz = 20000.0f;
               p.hpfCutoffHz = 500.0f;
               p.filterEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
               p.ampVelocity = false;
           }, 0.3f, 9600)) == 0.0);
}

TEST_CASE ("HPF: Velocity scales only the HPF env amount", "[vca][hpf]")
{
    const auto soft = renderVoice (hpfPatch (60.0f, 0.6f, true), 0.25f, 9600);
    const auto scaled = renderVoice (hpfPatch (60.0f, 0.6f * 0.25f, false), 1.0f, 9600);
    const auto hard = renderVoice (hpfPatch (60.0f, 0.6f, true), 1.0f, 9600);
    const auto offSoft = renderVoice (hpfPatch (60.0f, 0.6f, false), 0.25f, 9600);
    const auto offHard = renderVoice (hpfPatch (60.0f, 0.6f, false), 1.0f, 9600);
    const double dScaled = maxDiff (soft, scaled), dHard = maxDiff (soft, hard), dOff = maxDiff (offSoft, offHard);
    CAPTURE (dScaled, dHard, dOff);
    CHECK (dScaled < 1e-4);  // same as scaling the env amount
    CHECK (dHard > 0.05);    // audibly different from a hard note
    CHECK (dOff == 0.0);     // off: velocity does not touch the HPF
    CHECK (rmsOf (soft) > rmsOf (hard)); // softer note, less of the low end cut
    // Independent of LPF Velocity: the HPF switch does not move the LPF.
    const auto lpfOnly = renderVoice ([] (SynthParams& p) {
        hpfPatch (60.0f, 0.0f, true) (p);
        p.lpfCutoffHz = 300.0f;
        p.lpfEnvAmount = 0.6f;
    }, 0.25f, 9600);
    const auto lpfOnlyHard = renderVoice ([] (SynthParams& p) {
        hpfPatch (60.0f, 0.0f, true) (p);
        p.lpfCutoffHz = 300.0f;
        p.lpfEnvAmount = 0.6f;
    }, 1.0f, 9600);
    CHECK (maxDiff (lpfOnly, lpfOnlyHard) == 0.0);
}

TEST_CASE ("HPF: Key Amount tracks the played note (Half: 1/2 oct per oct, Full: 1 oct per oct)", "[vca][hpf]")
{
    // An octave up with Full tracking equals the same note with the cutoff
    // an octave higher and no tracking; Half, half an octave.
    for (const float key : { 0.5f, 1.0f })
    {
        const auto tracked = renderNote (hpfPatch (400.0f, 0.0f, false, key), 72, 1.0f);
        const auto moved = renderNote (hpfPatch (400.0f * std::exp2 (key), 0.0f, false, 0.0f), 72, 1.0f);
        const auto untracked = renderNote (hpfPatch (400.0f, 0.0f, false, 0.0f), 72, 1.0f);
        const double same = maxDiff (tracked, moved), diff = maxDiff (tracked, untracked);
        CAPTURE (key, same, diff);
        CHECK (same < 1e-4);
        CHECK (diff > 0.02);
    }
    // Middle C (60) is the pivot: no shift there.
    CHECK (maxDiff (renderNote (hpfPatch (400.0f, 0.0f, false, 1.0f), 60, 1.0f),
                    renderNote (hpfPatch (400.0f, 0.0f, false, 0.0f), 60, 1.0f)) < 1e-6);
}

TEST_CASE ("HPF: a stolen note's HPF velocity applies at once", "[vca][hpf]")
{
    // As for the LPF: a voice stolen at a new velocity takes the new
    // env-amount factor at once, not over the 5 ms glide.
    SynthParams a;
    hpfPatch (60.0f, 0.6f, true) (a);
    a.osc1.level = 1.0f;
    a.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    Voice v, twin;
    v.prepare (48000.0, 0x1234u);
    twin.prepare (48000.0, 0x1234u);
    std::vector<float> y (4800, 0.0f), t (4800, 0.0f);
    v.start (57, 1.0f, 1);
    twin.start (57, 0.25f, 1);
    v.render (a, y.data(), 4800);
    twin.render (a, t.data(), 4800);
    REQUIRE (maxDiff (y, t) > 0.05);
    std::fill (y.begin(), y.end(), 0.0f);
    std::fill (t.begin(), t.end(), 0.0f);
    v.start (57, 0.25f, 2);
    twin.start (57, 0.25f, 2);
    v.render (a, y.data(), 4800);
    twin.render (a, t.data(), 4800);
    double late = 0.0;
    for (int k = 2400; k < 4800; ++k)
        late = std::max (late, (double) std::abs (y[(size_t) k] - t[(size_t) k]));
    double early = 0.0;
    for (int k = 48; k < 240; ++k)
        early = std::max (early, (double) std::abs (y[(size_t) k] - t[(size_t) k]));
    CAPTURE (early, late);
    CHECK (late < 1e-3);
    CHECK (early < 0.3);
}

TEST_CASE ("HPF: hardware defaults keep the old sound; panel values map like the LPF's", "[vca][hpf][mapping]")
{
    const hw::HardwareValues h;
    const SynthParams p = hw::toSynthParams (h);
    CHECK (p.hpfEnvAmount == 0.0f); // centre
    CHECK (p.hpfKeyTrack == 0.0f);
    CHECK (! p.hpfVelocity);
    hw::HardwareValues g;
    g.hpfEnvAmount = 254.0f;
    g.hpfKeyAmount = 1.0f;
    g.hpfVelocity = true;
    g.lpfEnvAmount = 254.0f;
    g.lpfKeyAmount = 2.0f; // different from the HPF's: each filter reads its own
    const SynthParams q = hw::toSynthParams (g);
    CHECK (q.hpfEnvAmount == q.lpfEnvAmount); // same panel value, same mapping
    CHECK (q.hpfEnvAmount == Catch::Approx (1.0f));
    CHECK (q.hpfKeyTrack == Catch::Approx (0.5f)); // Half
    CHECK (q.lpfKeyTrack == Catch::Approx (1.0f)); // Full
    CHECK (q.hpfVelocity);
    g.hpfEnvAmount = 0.0f;
    CHECK (hw::toSynthParams (g).hpfEnvAmount == Catch::Approx (-1.0f));
}

TEST_CASE ("HPF: Env Amount follows the filter envelope as it decays", "[vca][hpf]")
{
    // Filter envelope decays to 0 within ~20 ms (sustain 0), the amp envelope
    // holds. With the HPF env the start is thinner; once the filter envelope
    // has died away the two renders are the same. (A static offset, or the
    // amp envelope in its place, would keep them apart.)
    auto patch = [] (float amount) {
        return [=] (SynthParams& p) {
            hpfPatch (20.0f, amount, false) (p);
            p.filterEnv = { 0.0005f, 0.02f, 0.0f, 0.1f };
        };
    };
    const auto withEnv = renderNote (patch (0.6f), 57, 1.0f, 12000);
    const auto without = renderNote (patch (0.0f), 57, 1.0f, 12000);
    double early = 0.0, late = 0.0;
    for (size_t k = 60; k < 300; ++k)
        early = std::max (early, (double) std::abs (withEnv[k] - without[k]));
    for (size_t k = 8000; k < withEnv.size(); ++k)
        late = std::max (late, (double) std::abs (withEnv[k] - without[k]));
    CAPTURE (early, late);
    CHECK (early > 0.05);
    CHECK (late < 1e-3);
}

TEST_CASE ("HPF: an Env Amount change mid-note glides", "[vca][hpf]")
{
    // 0 -> 0.6 between two blocks, sustain 1: the cutoff should move over the
    // 5 ms smoother, not jump. Against twins held at 0 and at 0.6 from the
    // start, the changed voice is still near the 0 twin just after the
    // control delay, and reaches the 0.6 twin later.
    auto patch = [] (float amount) {
        SynthParams p;
        hpfPatch (20.0f, amount, false) (p);
        p.osc1.level = 1.0f;
        p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
        return p;
    };
    Voice changed, at0, at6;
    for (Voice* v : { &changed, &at0, &at6 })
    {
        v->prepare (48000.0, 0x1234u);
        v->start (57, 1.0f, 1);
    }
    std::vector<float> a (4800, 0.0f), b (4800, 0.0f), c (4800, 0.0f);
    changed.render (patch (0.0f), a.data(), 4800);
    at0.render (patch (0.0f), b.data(), 4800);
    at6.render (patch (0.6f), c.data(), 4800);
    std::fill (a.begin(), a.end(), 0.0f);
    std::fill (b.begin(), b.end(), 0.0f);
    std::fill (c.begin(), c.end(), 0.0f);
    changed.render (patch (0.6f), a.data(), 4800);
    at0.render (patch (0.0f), b.data(), 4800);
    at6.render (patch (0.6f), c.data(), 4800);
    double nearOld = 0.0, farFromNew = 0.0, settled = 0.0;
    for (size_t k = 48; k < 72; ++k) // the first 0.5 ms after the 47-sample control delay
    {
        nearOld = std::max (nearOld, (double) std::abs (a[k] - b[k]));
        farFromNew = std::max (farFromNew, (double) std::abs (a[k] - c[k]));
    }
    for (size_t k = 2400; k < 4800; ++k)
        settled = std::max (settled, (double) std::abs (a[k] - c[k]));
    CAPTURE (nearOld, farFromNew, settled);
    CHECK (nearOld < 0.3 * farFromNew); // simulated 0.023 vs 0.39; a step reads 0.32 vs 0.32
    CHECK (settled < 1e-3);
}
