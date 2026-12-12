// NOC-DSP-HPF-002 (#23): the series order of the HPF and the LPF.
// The hardware order is UNVERIFIED (U-FLT-5); Nocturne defaults to hypothesis
// H1, HPF -> LPF (docs/specs/SIGNAL_FLOW.md), and keeps LPF -> HPF as an
// internal switch so the two can be compared once hardware is measured.
#include "dsp/voices/Voice.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <vector>

using namespace nocturne::dsp;
using Order = Voice::FilterOrder;

namespace
{
std::vector<float> render (Order order, const std::function<void (SynthParams&)>& patch, double sr = 48000.0,
                           int n = 24000, int quality = 1, bool orderAfterPrepare = false)
{
    Voice voice;
    if (! orderAfterPrepare)
        voice.setFilterOrder (order);
    voice.prepare (sr, 0x1234u);
    if (orderAfterPrepare)
        voice.setFilterOrder (order);
    voice.setQuality (quality);
    SynthParams p;
    p.oscQuality = (float) quality;
    p.osc1.level = 1.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    p.ampVelocity = false;
    patch (p);
    voice.start (45, 1.0f, 1); // A2, 110 Hz
    std::vector<float> y ((size_t) n, 0.0f);
    voice.render (p, y.data(), n);
    return y;
}

double rms (const std::vector<float>& y, size_t from)
{
    double s = 0.0;
    for (size_t i = from; i < y.size(); ++i)
        s += (double) y[i] * y[i];
    return std::sqrt (s / (double) (y.size() - from));
}

double maxDiff (const std::vector<float>& a, const std::vector<float>& b, size_t from = 0)
{
    double m = 0.0;
    for (size_t i = from; i < a.size(); ++i)
        m = std::max (m, (double) std::abs (a[i] - b[i]));
    return m;
}

// Both filters audible, no resonance, a level well below the summing stage's
// knee: a linear, time-invariant chain, where the order cannot matter.
void bandPass (SynthParams& p)
{
    p.osc1.level = 0.4f;
    p.lpfCutoffHz = 2000.0f;
    p.hpfCutoffHz = 400.0f;
}

// A self-oscillating LPF at 300 Hz under an HPF at 3 kHz.
void ringingLpfUnderHpf (SynthParams& p)
{
    p.osc1.level = 0.4f;
    p.lpfCutoffHz = 300.0f;
    p.lpfResonance = 1.0f;
    p.hpfCutoffHz = 3000.0f;
}
} // namespace

TEST_CASE ("Filter order: the default is hypothesis H1, HPF -> LPF", "[filter-order]")
{
    CHECK (Voice::kDefaultFilterOrder == Order::hpfThenLpf);
    CHECK (Voice {}.getFilterOrder() == Order::hpfThenLpf);
    // The default voice renders exactly as one set to H1 explicitly.
    Voice plain;
    plain.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc1.level = 1.0f;
    ringingLpfUnderHpf (p);
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    plain.start (45, 1.0f, 1);
    std::vector<float> y (12000, 0.0f);
    plain.render (p, y.data(), 12000);
    const auto h1 = render (Order::hpfThenLpf, ringingLpfUnderHpf, 48000.0, 12000, 0); // Eco, the default quality
    // (render() turns Amp Velocity off; at velocity 1 its gain is 1 either way.)
    CHECK (maxDiff (y, h1) == 0.0);
}

TEST_CASE ("Filter order: in the linear range both orders give the same band-pass", "[filter-order]")
{
    // Two LTI filters commute; the orders differ only by the HPF's rate (the
    // LPF core's 2x before it, the base rate after it) and float rounding.
    struct Case { double sr; int quality; };
    for (const Case c : { Case { 48000.0, 1 }, Case { 44100.0, 0 }, Case { 96000.0, 2 }, Case { 192000.0, 1 } })
    {
        const int n = (int) (c.sr / 2.0);
        const auto h1 = render (Order::hpfThenLpf, bandPass, c.sr, n, c.quality);
        const auto lh = render (Order::lpfThenHpf, bandPass, c.sr, n, c.quality);
        const size_t from = (size_t) (c.sr / 10.0);
        const double level = rms (h1, from), d = maxDiff (h1, lh, from);
        CAPTURE (c.sr, c.quality, level, d);
        CHECK (level > 0.02);
        CHECK (d < 0.02 * level * 3.0); // within 2 % of full scale of this signal (peak ~ 3 x RMS)
        CHECK (std::abs (rms (lh, from) / level - 1.0) < 0.01);
    }
}

TEST_CASE ("Filter order: H1 keeps a self-oscillating LPF; LPF -> HPF removes it", "[filter-order]")
{
    // The audible difference the hypothesis rests on (SIGNAL_FLOW.md H1): with
    // the LPF last, its ringing passes no matter where the HPF is; with the HPF
    // last, a 3 kHz HPF takes a 300 Hz ring down by ~40 dB (12 dB/oct, 3.3 oct).
    for (const double sr : { 48000.0, 192000.0 })
    {
        const int n = (int) sr;
        const auto h1 = render (Order::hpfThenLpf, ringingLpfUnderHpf, sr, n);
        const auto lh = render (Order::lpfThenHpf, ringingLpfUnderHpf, sr, n);
        const size_t from = (size_t) (sr / 4.0);
        const double kept = rms (h1, from), removed = rms (lh, from);
        CAPTURE (sr, kept, removed);
        CHECK (kept > 0.1);
        CHECK (removed < 0.05 * kept);
    }
}

TEST_CASE ("Filter order: switching after prepare() equals choosing before it", "[filter-order]")
{
    for (const auto order : { Order::hpfThenLpf, Order::lpfThenHpf })
    {
        const auto before = render (order, bandPass, 48000.0, 9600, 1, false);
        const auto after = render (order, bandPass, 48000.0, 9600, 1, true);
        CHECK (maxDiff (before, after) == 0.0);
    }
    // And switching back and forth leaves no trace of the other order.
    Voice v, w;
    v.prepare (48000.0, 0x1234u);
    w.prepare (48000.0, 0x1234u);
    v.setFilterOrder (Order::lpfThenHpf);
    v.setFilterOrder (Order::hpfThenLpf);
    SynthParams p;
    bandPass (p);
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    std::vector<float> a (4800, 0.0f), b (4800, 0.0f);
    v.start (45, 1.0f, 1);
    w.start (45, 1.0f, 1);
    v.render (p, a.data(), 4800);
    w.render (p, b.data(), 4800);
    CHECK (maxDiff (a, b) == 0.0);
}

TEST_CASE ("Filter order: both orders stay finite and bounded at the extremes", "[filter-order]")
{
    for (const auto order : { Order::hpfThenLpf, Order::lpfThenHpf })
        for (const double sr : { 44100.0, 48000.0, 96000.0, 176400.0, 192000.0 })
            for (const int quality : { 0, 1, 2 })
            {
                const auto y = render (order, [] (SynthParams& p) {
                    p.osc1.level = 1.0f;
                    p.osc2.level = 1.0f;
                    p.noiseLevel = 1.0f;
                    p.lpfCutoffHz = 20000.0f;
                    p.lpfResonance = 1.0f;
                    p.hpfCutoffHz = 20000.0f; // above 0.45 fs at 44.1 kHz: clamped at the base rate
                    p.hpfResonance = 1.0f;
                }, sr, (int) (sr / 10.0), quality);
                double peak = 0.0;
                bool finite = true;
                for (const float v : y)
                {
                    finite = finite && std::isfinite (v);
                    peak = std::max (peak, (double) std::abs (v));
                }
                CAPTURE ((int) order, sr, quality, peak);
                CHECK (finite);
                CHECK (peak < 4.0);
            }
}

TEST_CASE ("Filter order: a change during a note waits for the voice to be idle", "[filter-order]")
{
    // Switching resets the HPF and the control delays; done mid-note it would
    // silence the voice for 47 samples. So, like the quality, it is deferred.
    SynthParams p;
    bandPass (p);
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.02f };
    Voice v, twin;
    for (Voice* x : { &v, &twin })
    {
        x->prepare (48000.0, 0x1234u);
        x->start (45, 1.0f, 1);
    }
    std::vector<float> a (2400, 0.0f), b (2400, 0.0f);
    v.render (p, a.data(), 1200);
    twin.render (p, b.data(), 1200);
    v.setFilterOrder (Order::lpfThenHpf);  // mid-note: deferred
    twin.setFilterOrder (Order::hpfThenLpf); // the order it has: nothing to do
    CHECK (v.getFilterOrder() == Order::hpfThenLpf);
    v.render (p, a.data() + 1200, 1200);
    twin.render (p, b.data() + 1200, 1200);
    CHECK (maxDiff (a, b) == 0.0); // no gap, no change
    // Release; once idle the request applies. The twin switches only then:
    // the next notes must match exactly.
    v.release();
    twin.release();
    std::vector<float> tail (9600, 0.0f), tail2 (9600, 0.0f);
    v.render (p, tail.data(), 9600);
    twin.render (p, tail2.data(), 9600);
    REQUIRE (! v.isActive());
    REQUIRE (! twin.isActive());
    v.render (p, tail.data(), 1); // an idle render applies the request
    twin.render (p, tail2.data(), 1);
    CHECK (v.getFilterOrder() == Order::lpfThenHpf);
    twin.setFilterOrder (Order::lpfThenHpf);
    std::vector<float> c (4800, 0.0f), d (4800, 0.0f);
    v.start (45, 1.0f, 2);
    twin.start (45, 1.0f, 2);
    v.render (p, c.data(), 4800);
    twin.render (p, d.data(), 4800);
    CHECK (maxDiff (c, d) == 0.0);
}

TEST_CASE ("Filter order: a deferred change applies at the next note from idle", "[filter-order]")
{
    // The voice goes idle inside a render and the next note starts at once,
    // with no idle render in between: start() must apply the request.
    SynthParams p;
    bandPass (p);
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.02f };
    Voice v;
    v.prepare (48000.0, 0x1234u);
    v.start (45, 1.0f, 1);
    std::vector<float> y (9600, 0.0f);
    v.render (p, y.data(), 1200);
    v.setFilterOrder (Order::lpfThenHpf);
    v.release();
    v.render (p, y.data(), 9600); // ends idle
    REQUIRE (! v.isActive());
    CHECK (v.getFilterOrder() == Order::hpfThenLpf); // not applied yet
    v.start (45, 1.0f, 2);
    CHECK (v.getFilterOrder() == Order::lpfThenHpf);
}
