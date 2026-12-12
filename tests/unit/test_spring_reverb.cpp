// NOC-FX-SPRING: impulse-response analysis of the spring reverb.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <complex>
#include <random>
#include <vector>

#include "dsp/effects/Effects.h"

using namespace nocturne::dsp::fx;

namespace
{
constexpr double kPi = 3.141592653589793;

SlotParams params (float p1, float p2, bool sync = false, Type t = Type::spring)
{
    SlotParams s;
    s.type = t;
    s.mix = 1.0f;
    s.param1 = p1;
    s.param2 = p2;
    s.sync = sync;
    return s;
}

struct Ir
{
    std::vector<float> l, r;
};

Ir impulse (Processor& fx, const SlotParams& p, int n, double sr = 48000.0, int block = 512)
{
    fx.prepare (sr, block);
    Ir ir { std::vector<float> ((size_t) n, 0.0f), std::vector<float> ((size_t) n, 0.0f) };
    ir.l[0] = ir.r[0] = 1.0f;
    for (int i = 0; i < n; i += block)
        fx.process (ir.l.data() + i, ir.r.data() + i, std::min (block, n - i), p, {});
    return ir;
}

int firstNonZero (const std::vector<float>& v)
{
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] != 0.0f)
            return (int) i;
    return -1;
}

/** Group delay (samples) of h[from, to) at frequency hz: Re(sum n h e^-jwn / sum h e^-jwn). */
double groupDelay (const std::vector<float>& h, size_t from, size_t to, double hz, double sr)
{
    const double w = 2.0 * kPi * hz / sr;
    std::complex<double> a, b;
    for (size_t n = from; n < to; ++n)
    {
        const auto e = std::polar (1.0, -w * (double) n);
        a += (double) n * (double) h[n] * e;
        b += (double) h[n] * e;
    }
    return (a / b).real();
}

/** Group delay of a one-pole low-pass y += c (x - y) at angular frequency w. */
double onePoleDelay (double c, double w)
{
    const double p = 1.0 - c;
    return (p * std::cos (w) - p * p) / (1.0 - 2.0 * p * std::cos (w) + p * p);
}

/** Low-band RT60 from the Schroeder curve between -5 and -45 dB: wide, because
    the spring decays in steps (one echo every ~35 ms). */
double measureRt60 (const std::vector<float>& h, double sr)
{
    const size_t n = h.size();
    std::vector<double> e (n);
    const double a = 1.0 - std::exp (-2.0 * kPi * 150.0 / sr);
    double lp = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        lp += a * (h[i] - lp);
        e[i] = lp * lp;
    }
    for (size_t i = n - 1; i-- > 0;)
        e[i] += e[i + 1];
    size_t i5 = 0, i25 = 0;
    for (size_t i = 0; i < n; ++i)
    {
        const double db = 10.0 * std::log10 (e[i] / e[0]);
        if (i5 == 0 && db <= -5.0)
            i5 = i;
        if (db <= -45.0)
        {
            i25 = i;
            break;
        }
    }
    REQUIRE (i25 > i5);
    return 1.5 * (double) (i25 - i5) / sr; // 40 dB -> 60 dB
}
} // namespace

TEST_CASE ("Spring: factory, curves and per-stage dispersion", "[fx][spring]")
{
    REQUIRE (dynamic_cast<SpringReverb*> (makeEffect (Type::spring).get()) != nullptr);
    CHECK (SpringReverb::rt60 (0.0f) == Catch::Approx (0.5));
    CHECK (SpringReverb::rt60 (1.0f) == Catch::Approx (4.0));
    CHECK (SpringReverb::rt60 (0.5f) == Catch::Approx (std::sqrt (2.0))); // exponential
    CHECK (SpringReverb::toneHz (0.0f) == Catch::Approx (1000.0));
    CHECK (SpringReverb::toneHz (1.0f) == Catch::Approx (8000.0));
    CHECK (SpringReverb::toneHz (0.5f) == Catch::Approx (1000.0 * std::sqrt (8.0))); // exponential
    CHECK (SpringReverb::toneHz (std::nanf ("")) == Catch::Approx (1000.0));
    // a = -0.6 at 48 kHz: DC delayed (1 + 0.6) / (1 - 0.6) = 4 samples per stage, Nyquist 0.25
    CHECK (SpringReverb::allpassCoeff (48000.0) == Catch::Approx (-0.6).margin (1e-6));
    CHECK (SpringReverb::stageDelay (-0.6, 0.0) == Catch::Approx (4.0));
    CHECK (SpringReverb::stageDelay (-0.6, kPi) == Catch::Approx (0.25));
    // the DC delay stays ~the same in seconds at other rates (bilinear map; measured within 2 %)
    for (const double sr : { 44100.0, 96000.0, 192000.0 })
    {
        const double sec = SpringReverb::stageDelay (SpringReverb::allpassCoeff (sr), 0.0) / sr;
        CAPTURE (sr, sec);
        CHECK (sec == Catch::Approx (4.0 / 48000.0).epsilon (0.03));
    }

    SpringReverb s;
    s.prepare (48000.0, 512);
    CHECK (s.coefficient() == SpringReverb::allpassCoeff (48000.0));
    CHECK (s.springDelaySamples (0) == std::round (33.1 * 48.0));
    CHECK (s.springDelaySamples (1) == std::round (41.7 * 48.0));
}

TEST_CASE ("Spring chirp: low frequencies of each echo arrive later (dispersion)", "[fx][spring]")
{
    double spread48 = 0.0;
    for (const double sr : { 48000.0, 96000.0 })
    {
        SpringReverb s;
        const auto ir = impulse (s, params (0.5f, 1.0f), (int) (0.2 * sr), sr);
        const auto d = (size_t) s.springDelaySamples (0);
        // first echo: from the line delay until just before the second round trip
        const size_t from = d, to = 2 * d;
        const double dampC = 1.0 - std::exp (-2.0 * kPi * SpringReverb::kLoopDampHz / sr);
        const double toneC = 1.0 - std::exp (-2.0 * kPi * 8000.0 / sr);
        for (const double hz : { 250.0, 4000.0 })
        {
            const double w = 2.0 * kPi * hz / sr;
            const double expect = (double) d + SpringReverb::kStages * SpringReverb::stageDelay (s.coefficient(), w) + onePoleDelay (dampC, w) + onePoleDelay (toneC, w);
            const double got = groupDelay (ir.l, from, to, hz, sr);
            CAPTURE (sr, hz, expect, got);
            CHECK (got == Catch::Approx (expect).margin (0.5));
        }
        const double spreadMs = (groupDelay (ir.l, from, to, 250.0, sr) - groupDelay (ir.l, from, to, 4000.0, sr)) / sr * 1000.0;
        CAPTURE (sr, spreadMs);
        CHECK (spreadMs > 1.4); // 250 Hz ~1.7 ms behind 4 kHz on every pass
        CHECK (spreadMs < 2.0);
        if (sr == 48000.0)
            spread48 = spreadMs;
        else
            CHECK (spreadMs == Catch::Approx (spread48).epsilon (0.10)); // about the same in time at 96 kHz (measured +6 %, bilinear warping)
    }
}

TEST_CASE ("Spring is distinct from hall, room and plate: chirped echoes, per-side onset", "[fx][spring]")
{
    SpringReverb s;
    const auto sp = impulse (s, params (0.5f, 0.5f), 9600);
    // the two springs answer at their own times; the FDN reverbs answer both sides together
    CHECK (firstNonZero (sp.l) == (int) std::round (33.1 * 48.0));
    CHECK (firstNonZero (sp.r) == (int) std::round (41.7 * 48.0));
    for (const auto t : { Type::hall, Type::room, Type::plate })
    {
        auto fx = makeEffect (t);
        const auto o = impulse (*fx, params (0.5f, 0.5f, false, t), 9600);
        CAPTURE ((int) t);
        CHECK (firstNonZero (o.l) == firstNonZero (o.r));
        CHECK (firstNonZero (o.l) != firstNonZero (sp.l));
    }
    // dispersion: within one echo the spring's low band lags its treble by > 1.4 ms,
    // and the lag grows with every pass: smearing accumulates in the loop. (The FDN reverbs have no echo to window: overlapping paths give
    // erratic values, measured -100..+194 samples, so they are not compared this way.)
    const double springLag = groupDelay (sp.l, 1589, 3178, 250.0, 48000.0) - groupDelay (sp.l, 1589, 3178, 4000.0, 48000.0);
    CHECK (springLag > 1.4 * 48.0);
    // second echo [2D, 3D): two passes through the loop, the tone filter once
    SpringReverb s2;
    const auto longIr = impulse (s2, params (0.8f, 1.0f), 6000);
    const double dampC = 1.0 - std::exp (-2.0 * kPi * SpringReverb::kLoopDampHz / 48000.0);
    const double toneC = 1.0 - std::exp (-2.0 * kPi * 8000.0 / 48000.0);
    for (const double hz : { 250.0, 4000.0 })
    {
        const double w = 2.0 * kPi * hz / 48000.0;
        const double pass = 1589.0 + SpringReverb::kStages * SpringReverb::stageDelay (s2.coefficient(), w) + onePoleDelay (dampC, w);
        const double got = groupDelay (longIr.l, 3178, 4767, hz, 48000.0);
        CAPTURE (hz, got, 2.0 * pass + onePoleDelay (toneC, w));
        CHECK (got == Catch::Approx (2.0 * pass + onePoleDelay (toneC, w)).margin (1.0));
    }
    const double lag2 = groupDelay (longIr.l, 3178, 4767, 250.0, 48000.0) - groupDelay (longIr.l, 3178, 4767, 4000.0, 48000.0);
    CHECK (lag2 > 2.0 * 1.4 * 48.0); // the smear doubles on the second pass
}

TEST_CASE ("Spring decay: measured low-band RT60 follows Param 1", "[fx][spring]")
{
    for (const float p1 : { 0.0f, 0.5f, 1.0f })
    {
        SpringReverb s;
        const double target = SpringReverb::rt60 (p1);
        const auto ir = impulse (s, params (p1, 0.5f), (int) (target * 48000.0 * 1.2));
        std::vector<float> mono (ir.l.size());
        for (size_t i = 0; i < mono.size(); ++i)
            mono[i] = 0.5f * (ir.l[i] + ir.r[i]);
        const double rt = measureRt60 (mono, 48000.0);
        CAPTURE (p1, target, rt);
        CHECK (rt == Catch::Approx (target).epsilon (0.05)); // measured within 1.3 %
    }
}

TEST_CASE ("Spring tone: Param 2 sets the output low-pass (dark .. bright)", "[fx][spring]")
{
    auto bright = [] (float p2) {
        SpringReverb s;
        const auto ir = impulse (s, params (0.5f, p2), 24000);
        double hi = 0.0, all = 0.0;
        for (size_t i = 1590; i < 24000; ++i)
        {
            const double d = (double) ir.l[i] - ir.l[i - 1];
            hi += d * d;
            all += (double) ir.l[i] * ir.l[i];
        }
        return hi / all;
    };
    const double dark = bright (0.0f), mid = bright (0.5f), brt = bright (1.0f);
    CAPTURE (dark, mid, brt);
    CHECK (mid > 1.5 * dark);
    CHECK (brt > 1.5 * mid);

    SpringReverb s;
    s.prepare (48000.0, 512);
    std::vector<float> l (480, 0.0f), r (480, 0.0f);
    s.process (l.data(), r.data(), 480, params (0.5f, 0.0f), {});
    CHECK (s.currentToneHz() == Catch::Approx (1000.0).epsilon (1e-9)); // primed
}

TEST_CASE ("Spring matches an independent reference model sample by sample", "[fx][spring]")
{
    // Re-derived from the documented structure, per spring: v = line(D) ->
    // 40 first-order all-passes (a = -0.6 at 48 kHz) -> one-pole 5 kHz (damp) ->
    // line <- x + g * damp, g = 10^(-3 (D + 40*4) / (RT fs)); out = 0.5 * one-pole(tone) of damp.
    const double sr = 48000.0;
    const float p1 = 0.3f, p2 = 0.6f;
    SpringReverb s;
    const int n = 12000;
    const auto ir = impulse (s, params (p1, p2), n);
    const double rt = SpringReverb::rt60 (p1), tHz = SpringReverb::toneHz (p2);
    const double dampC = 1.0 - std::exp (-2.0 * kPi * 5000.0 / sr), toneC = 1.0 - std::exp (-2.0 * kPi * tHz / sr);
    double maxErr = 0.0;
    for (int side = 0; side < 2; ++side)
    {
        const int D = (int) std::round ((side == 0 ? 33.1 : 41.7) * 48.0);
        const double g = std::pow (10.0, -3.0 * (D + 160.0) / (rt * sr));
        std::vector<float> line ((size_t) n, 0.0f);
        std::array<double, 40> st {};
        double damp = 0.0, tone = 0.0;
        for (int i = 0; i < n; ++i)
        {
            double v = i - D >= 0 ? (double) line[(size_t) (i - D)] : 0.0;
            const double a = s.coefficient(); // -0.6 (checked above)
            for (auto& z : st)
            {
                const double y = a * v + z;
                z = v - a * y;
                v = y;
            }
            damp += dampC * (v - damp);
            const double x = i == 0 ? 1.0 : 0.0;
            line[(size_t) i] = (float) (x + g * damp);
            tone += toneC * (damp - tone);
            const double ref = 0.5 * tone;
            maxErr = std::max (maxErr, std::abs (ref - (side == 0 ? ir.l : ir.r)[(size_t) i]));
        }
    }
    CAPTURE (maxErr);
    CHECK (maxErr < 1e-5);
}

TEST_CASE ("Spring glide, block-size invariance, sync ignored, reset", "[fx][spring]")
{
    SpringReverb g;
    g.prepare (48000.0, 480);
    std::vector<float> l (480, 0.0f), r (480, 0.0f);
    g.process (l.data(), r.data(), 480, params (0.0f, 0.0f), {});
    CHECK (g.loopGain (0) == Catch::Approx (std::pow (10.0, -3.0 * (1589.0 + 160.0) / (0.5 * 48000.0))).epsilon (1e-7)); // a = -0.6 to 1e-7
    g.process (l.data(), r.data(), 480, params (1.0f, 1.0f), {});
    const double k = 1.0 - std::pow (std::exp (-1.0 / (0.050 * 48000.0)), 480.0);
    const double ln0 = -3.0 * std::log (10.0) / (0.5 * 48000.0), ln1 = -3.0 * std::log (10.0) / (4.0 * 48000.0);
    CHECK (g.loopGain (0) == Catch::Approx (std::exp ((ln0 + k * (ln1 - ln0)) * 1749.0)).epsilon (1e-6));
    const double c0 = 1.0 - std::exp (-2.0 * kPi * 1000.0 / 48000.0), c1 = 1.0 - std::exp (-2.0 * kPi * 8000.0 / 48000.0);
    const double c = c0 + k * (c1 - c0);
    CHECK (g.currentToneHz() == Catch::Approx (-std::log (1.0 - c) * 48000.0 / (2.0 * kPi)).epsilon (1e-6));

    SpringReverb a, b, c2;
    const auto big = impulse (a, params (0.4f, 0.6f), 12000, 48000.0, 4000);
    const auto small = impulse (b, params (0.4f, 0.6f), 12000, 48000.0, 1);
    const auto synced = impulse (c2, params (0.4f, 0.6f, true), 12000, 48000.0, 4000);
    CHECK (big.l == small.l);
    CHECK (big.r == small.r);
    CHECK (big.l == synced.l);

    // reset right after an impulse leaves silence (line, chain, filters)
    std::vector<float> x (2000, 0.0f), y (2000, 0.0f);
    a.reset();
    x[0] = y[0] = 1.0f;
    a.process (x.data(), y.data(), 2000, params (0.4f, 0.6f), {}); // inside the line, nothing out yet
    a.reset();
    for (int b2 = 0; b2 < 3; ++b2)
    {
        std::fill (x.begin(), x.end(), 0.0f);
        std::fill (y.begin(), y.end(), 0.0f);
        a.process (x.data(), y.data(), 2000, params (0.4f, 0.6f), {});
        CHECK (firstNonZero (x) == -1);
        CHECK (firstNonZero (y) == -1);
    }
    // reset in the middle of the first echo too (line, chain, damping and tone all busy)
    SpringReverb m;
    impulse (m, params (0.4f, 0.6f), 1650); // the left spring's first echo is passing through now
    m.reset();
    std::fill (x.begin(), x.end(), 0.0f);
    std::fill (y.begin(), y.end(), 0.0f);
    m.process (x.data(), y.data(), 2000, params (0.4f, 0.6f), {});
    CHECK (firstNonZero (x) == -1);
    CHECK (firstNonZero (y) == -1);
}

TEST_CASE ("Spring extremes: bounded, finite, decays to exact silence", "[fx][spring]")
{
    std::mt19937 rng (11);
    std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    for (const double sr : { 22050.0, 48000.0, 192000.0 })
        for (const float p1 : { 0.0f, 1.0f, std::nanf (""), INFINITY })
            for (const float p2 : { 0.0f, 1.0f, -INFINITY })
            {
                SpringReverb s;
                s.prepare (sr, 512);
                std::vector<float> l (512), r (512);
                float peak = 0.0f;
                bool finite = true;
                for (int b = 0; b < (int) (2.0 * sr / 512); ++b) // 2 s of full-scale noise
                {
                    for (int i = 0; i < 512; ++i)
                    {
                        l[(size_t) i] = u (rng);
                        r[(size_t) i] = u (rng);
                    }
                    s.process (l.data(), r.data(), 512, params (p1, p2), {});
                    for (int i = 0; i < 512; ++i)
                    {
                        finite = finite && std::isfinite (l[(size_t) i]) && std::isfinite (r[(size_t) i]);
                        peak = std::max ({ peak, std::abs (l[(size_t) i]), std::abs (r[(size_t) i]) });
                    }
                }
                CAPTURE (sr, p1, p2, peak);
                CHECK (finite);
                CHECK (peak < 8.0f);
            }

    SpringReverb s;
    s.prepare (48000.0, 4800);
    std::vector<float> l (4800, 0.5f), r (4800, -0.25f);
    s.process (l.data(), r.data(), 4800, params (0.0f, 1.0f), {});
    bool silent = false;
    for (int b = 0; b < 400 && ! silent; ++b)
    {
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        s.process (l.data(), r.data(), 4800, params (0.0f, 1.0f), {});
        silent = firstNonZero (l) == -1 && firstNonZero (r) == -1;
    }
    CHECK (silent);
}

TEST_CASE ("Spring input is mono: a left-only impulse gives half the both-channels response", "[fx][spring]")
{
    SpringReverb a, b;
    const auto both = impulse (a, params (0.5f, 0.5f), 6000);
    b.prepare (48000.0, 512);
    std::vector<float> l (6000, 0.0f), r (6000, 0.0f);
    l[0] = 1.0f;
    for (int i = 0; i < 6000; i += 512)
        b.process (l.data() + i, r.data() + i, std::min (512, 6000 - i), params (0.5f, 0.5f), {});
    double maxErr = 0.0;
    for (size_t i = 0; i < 6000; ++i)
        maxErr = std::max ({ maxErr, std::abs (l[i] - 0.5 * both.l[i]), std::abs (r[i] - 0.5 * both.r[i]) });
    CHECK (maxErr < 1e-7);
    CHECK (firstNonZero (r) == (int) std::round (41.7 * 48.0)); // the right spring hears the left input
}
