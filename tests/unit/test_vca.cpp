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
