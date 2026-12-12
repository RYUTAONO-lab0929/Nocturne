// Tests for the bucket-brigade delay (NOC-FX-BBD) and how it differs from the digital delay.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "dsp/effects/Effects.h"

using namespace nocturne::dsp::fx;

namespace
{
constexpr double kSr = 48000.0;

SlotParams params (Type t, float p1, float p2, bool sync = false)
{
    SlotParams p;
    p.type = t;
    p.mix = 1.0f;
    p.param1 = p1;
    p.param2 = p2;
    p.sync = sync;
    return p;
}

/** Left-channel response of a fresh processor to an impulse of height `h`. */
std::vector<float> impulse (Processor& fx, const SlotParams& p, int n, float h, Clock c = {})
{
    fx.prepare (kSr, 512);
    std::vector<float> l ((size_t) n, 0.0f), r ((size_t) n, 0.0f);
    l[0] = r[0] = h;
    for (int s = 0; s < n; s += 512)
        fx.process (l.data() + s, r.data() + s, std::min (512, n - s), p, c);
    return l;
}

double sum (const std::vector<float>& x, int from, int to)
{
    double s = 0.0;
    for (int i = from; i < to; ++i)
        s += x[(size_t) i];
    return s;
}
/** High-frequency share of a segment: sum of squared differences / energy
    (2 for a single-sample spike, small for a smooth pulse). */
double brightness (const std::vector<float>& x, int from, int to)
{
    double d = 0.0, e = 0.0;
    for (int i = from; i < to; ++i)
    {
        const double prev = i > 0 ? x[(size_t) i - 1] : 0.0;
        d += (x[(size_t) i] - prev) * (x[(size_t) i] - prev);
        e += (double) x[(size_t) i] * x[(size_t) i];
    }
    return e > 0.0 ? d / e : 0.0;
}
double centroid (const std::vector<float>& x, int from, int to)
{
    double m = 0.0, s = 0.0;
    for (int i = from; i < to; ++i)
    {
        m += i * (double) std::abs (x[(size_t) i]);
        s += std::abs (x[(size_t) i]);
    }
    return s > 0.0 ? m / s : 0.0;
}

// Synced quarter note at 100 BPM = 0.6 s = 28800 samples, the same time for both delays.
const float kQuarter = 5.5f / kDelaySyncCount;
Clock at100()
{
    Clock c;
    c.bpm = 100.0;
    return c;
}
} // namespace

TEST_CASE ("BBD: time 10 .. 500 ms, darker for longer delays, feedback up to 0.98", "[fx][bbd]")
{
    CHECK (BbdDelay::freeSeconds (0.0f) == Catch::Approx (0.010));
    CHECK (BbdDelay::freeSeconds (1.0f) == Catch::Approx (0.500));
    double prevT = 0.0, prevF = 1e9;
    for (int v = 0; v <= 255; ++v)
    {
        const double t = BbdDelay::freeSeconds (v / 255.0f);
        CHECK (t > prevT);
        CHECK (BbdDelay::cutoffHz (t) <= prevF);
        prevT = t;
        prevF = BbdDelay::cutoffHz (t);
    }
    CHECK (BbdDelay::cutoffHz (0.020) == Catch::Approx (6000.0));
    CHECK (BbdDelay::cutoffHz (0.005) == 9000.0);
    CHECK (BbdDelay::cutoffHz (1.0) == 1000.0);
    CHECK (BbdDelay::feedback (1.0f) == 0.98f);
    CHECK (BbdDelay::feedback (NAN) == 0.0f);
}

TEST_CASE ("BBD impulse response: smoothed echoes at the delay time, unity gain at DC", "[fx][bbd]")
{
    BbdDelay bbd;
    const int T = 28800;
    const auto ir = impulse (bbd, params (Type::bbd, kQuarter, 0.5f, true), 2 * T + 2000, 0.001f, at100());
    CHECK (std::abs (sum (ir, 0, T - 5)) < 1e-9); // nothing before the delay
    CHECK (sum (ir, T - 5, T + 1500) == Catch::Approx (0.001).epsilon (0.01)); // filters pass DC
    CHECK (centroid (ir, T - 5, T + 1500) > T);
    CHECK (centroid (ir, T - 5, T + 1500) < T + 100);
    // Two filter stages (anti-alias before the line, reconstruction after it):
    // the echo rises smoothly — its peak comes several samples after T, and the
    // first sample is only a small part of it (a single stage would peak at T).
    int peakAt = T - 5;
    for (int i = T - 5; i < T + 1500; ++i)
        if (std::abs (ir[(size_t) i]) > std::abs (ir[(size_t) peakAt]))
            peakAt = i;
    CHECK (peakAt > T + 2);
    CHECK (std::abs (ir[(size_t) T]) < 0.5f * std::abs (ir[(size_t) peakAt])); // two stages: ~0.34
    // second echo: scaled by the feedback (0.49) and darker than the first
    CHECK (sum (ir, 2 * T - 5, 2 * T + 1500) == Catch::Approx (0.001 * 0.49).epsilon (0.02));
    CHECK (brightness (ir, 2 * T - 5, 2 * T + 1500) < brightness (ir, T - 5, T + 1500));
}

TEST_CASE ("Distinct from the digital delay: same time, much darker echo (carried over from #38)", "[fx][bbd][ddl]")
{
    BbdDelay bbd;
    DigitalDelay ddl;
    const int T = 28800;
    const auto a = impulse (bbd, params (Type::bbd, kQuarter, 0.0f, true), T + 2000, 0.001f, at100());
    const auto b = impulse (ddl, params (Type::ddl, kQuarter, 0.0f, true), T + 2000, 0.001f, at100());
    const double bb = brightness (a, T - 5, T + 1500), db = brightness (b, T - 5, T + 1500);
    CHECK (db > 1.9);       // DDL: a single-sample spike (full bandwidth)
    CHECK (bb < 0.2 * db);  // BBD: treble loss
    // peak: DDL keeps the full height, the BBD spreads it out
    float pa = 0.0f, pb = 0.0f;
    for (int i = T - 5; i < T + 1500; ++i)
    {
        pa = std::max (pa, std::abs (a[(size_t) i]));
        pb = std::max (pb, std::abs (b[(size_t) i]));
    }
    CHECK (pb == Catch::Approx (0.001).margin (1e-6));
    CHECK (pa < 0.5f * pb);
}

TEST_CASE ("BBD: a longer delay sounds darker", "[fx][bbd]")
{
    BbdDelay s, l;
    const auto shortIr = impulse (s, params (Type::bbd, 0.1f, 0.0f), 30000, 0.001f);
    const auto longIr = impulse (l, params (Type::bbd, 0.95f, 0.0f), 30000, 0.001f);
    const int ts = (int) std::round (BbdDelay::freeSeconds (0.1f) * kSr);
    const int tl = (int) std::round (BbdDelay::freeSeconds (0.95f) * kSr);
    REQUIRE (tl + 1500 < 30000);
    CHECK (brightness (longIr, tl - 5, tl + 1500) < 0.5 * brightness (shortIr, ts - 5, ts + 1500));
}

TEST_CASE ("BBD at the extremes: saturates below full scale, no NaN or denormals", "[fx][bbd]")
{
    for (float p1 : { 0.0f, 1.0f })
        for (bool sync : { false, true })
        {
            INFO ("p1 " << p1 << " sync " << sync);
            BbdDelay d;
            d.prepare (kSr, 256);
            unsigned seed = 3;
            float peak = 0.0f;
            bool finite = true, subnormal = false;
            std::vector<float> l (256), r (256);
            Clock c;
            c.bpm = 250.0;
            for (int b = 0; b < 4000; ++b) // ~10.7 s loud noise, then ~10.7 s of decaying repeats
            {
                for (int i = 0; i < 256; ++i)
                {
                    seed = seed * 1664525u + 1013904223u;
                    l[(size_t) i] = r[(size_t) i] = b < 2000 ? ((seed >> 31) ? 4.0f : -4.0f) : 0.0f;
                }
                d.process (l.data(), r.data(), 256, params (Type::bbd, p1, 1.0f, sync), c);
                for (size_t i = 0; i < 256; ++i)
                {
                    finite = finite && std::isfinite (l[i]) && std::isfinite (r[i]);
                    peak = std::max ({ peak, std::abs (l[i]), std::abs (r[i]) });
                    subnormal = subnormal || std::fpclassify (l[i]) == FP_SUBNORMAL || std::fpclassify (r[i]) == FP_SUBNORMAL;
                }
            }
            CHECK (finite);
            CHECK (peak <= 1.0f);
            CHECK_FALSE (subnormal);
        }
    BbdDelay d; // bad settings
    d.prepare (kSr, 64);
    std::vector<float> l (64, 0.5f), r (64, 0.5f);
    Clock c;
    c.bpm = INFINITY;
    d.process (l.data(), r.data(), 64, params (Type::bbd, NAN, NAN, true), c);
    for (float x : l)
        CHECK (std::isfinite (x));
}

TEST_CASE ("BBD: repeats end in exact silence (shortest time, maximum feedback)", "[fx][bbd]")
{
    // 0.98 per 10 ms repeat reaches the -300 dB flush after ~17 s.
    BbdDelay d;
    d.prepare (kSr, 512);
    std::vector<float> l (512, 0.0f), r (512, 0.0f);
    l[0] = r[0] = 1.0f;
    bool subnormal = false;
    for (int b = 0; b < 2400; ++b) // ~25.6 s
    {
        d.process (l.data(), r.data(), 512, params (Type::bbd, 0.0f, 1.0f), {});
        for (size_t i = 0; i < l.size(); ++i)
            subnormal = subnormal || std::fpclassify (l[i]) == FP_SUBNORMAL || std::fpclassify (r[i]) == FP_SUBNORMAL;
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
    }
    d.process (l.data(), r.data(), 512, params (Type::bbd, 0.0f, 1.0f), {});
    CHECK_FALSE (subnormal);
    bool silent = true;
    for (size_t i = 0; i < l.size(); ++i)
        silent = silent && l[i] == 0.0f && r[i] == 0.0f;
    CHECK (silent);
}

TEST_CASE ("BBD: channels independent, reset clears every stage", "[fx][bbd]")
{
    BbdDelay d;
    d.prepare (kSr, 1024);
    std::vector<float> l (30000, 0.0f), r (30000, 0.0f);
    l[0] = 0.5f;
    d.process (l.data(), r.data(), 30000, params (Type::bbd, 0.3f, 1.0f), {});
    float rightPeak = 0.0f;
    for (float x : r)
        rightPeak = std::max (rightPeak, std::abs (x));
    CHECK (rightPeak == 0.0f);
    const int T = (int) std::round (BbdDelay::freeSeconds (0.3f) * kSr);
    CHECK (sum (l, 2 * T - 5, 2 * T + 1000) > 0.2); // second echo still on the left

    // Reset in the middle of an echo (filters hold signal), then silence.
    std::fill (l.begin(), l.end(), 0.0f);
    l[0] = 0.5f;
    d.reset();
    d.process (l.data(), r.data(), T + 20, params (Type::bbd, 0.3f, 1.0f), {});
    REQUIRE (std::abs (l[(size_t) T + 19]) > 0.0f);
    d.reset();
    std::fill (l.begin(), l.end(), 0.0f);
    d.process (l.data(), r.data(), 30000, params (Type::bbd, 0.3f, 1.0f), {});
    float rest = 0.0f;
    for (float x : l)
        rest = std::max (rest, std::abs (x));
    CHECK (rest == 0.0f);
}

TEST_CASE ("Shipped effects: the factory makes the delays, chorus, phasers, ring mod, flangers and the hall, room and plate reverbs; the rest pass through", "[fx][bbd][ddl]")
{
    CHECK (dynamic_cast<DigitalDelay*> (makeEffect (Type::ddl).get()) != nullptr);
    CHECK (dynamic_cast<BbdDelay*> (makeEffect (Type::bbd).get()) != nullptr);
    CHECK (dynamic_cast<Chorus*> (makeEffect (Type::chorus).get()) != nullptr);
    CHECK (dynamic_cast<RingModulator*> (makeEffect (Type::ringMod).get()) != nullptr);
    for (auto [t, m] : { std::pair { Type::phaser1, PhaserModel::ph1 }, std::pair { Type::phaser2, PhaserModel::ph2 }, std::pair { Type::phaser3, PhaserModel::ph3 } })
    {
        auto fx = makeEffect (t);
        auto* ph = dynamic_cast<Phaser*> (fx.get());
        REQUIRE (ph != nullptr);
        CHECK (ph->getModel() == m);
    }
    for (auto [t, m] : { std::pair { Type::flanger1, FlangerModel::fl1 }, std::pair { Type::flanger2, FlangerModel::fl2 } })
    {
        auto fx = makeEffect (t);
        auto* fl = dynamic_cast<Flanger*> (fx.get());
        REQUIRE (fl != nullptr);
        CHECK (fl->getModel() == m);
    }
    for (auto [t, m] : { std::pair { Type::hall, ReverbModel::hall }, std::pair { Type::room, ReverbModel::room }, std::pair { Type::plate, ReverbModel::plate } })
    {
        auto fx = makeEffect (t);
        auto* rv = dynamic_cast<FdnReverb*> (fx.get());
        REQUIRE (rv != nullptr);
        CHECK (rv->getModel() == m);
    }
    for (int t = 0; t < kTypeCount; ++t)
    {
        const auto type = static_cast<Type> (t);
        if (type != Type::ddl && type != Type::bbd && type != Type::chorus && type != Type::phaser1 && type != Type::phaser2 && type != Type::phaser3 && type != Type::ringMod && type != Type::flanger1 && type != Type::flanger2 && type != Type::hall && type != Type::room && type != Type::plate)
            CHECK (makeEffect (type) == nullptr);
    }
}

TEST_CASE ("BBD: reset right after input leaves nothing in the input filter", "[fx][bbd]")
{
    BbdDelay d;
    d.prepare (kSr, 512);
    std::vector<float> l (512, 0.5f), r (512, 0.5f);
    d.process (l.data(), r.data(), 100, params (Type::bbd, 0.0f, 0.5f), {}); // input still sounding
    d.reset();
    float rest = 0.0f;
    for (int b = 0; b < 10; ++b)
    {
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        d.process (l.data(), r.data(), 512, params (Type::bbd, 0.0f, 0.5f), {});
        for (size_t i = 0; i < l.size(); ++i)
            rest = std::max ({ rest, std::abs (l[i]), std::abs (r[i]) });
    }
    CHECK (rest == 0.0f);
}

TEST_CASE ("BBD: the saturation sits in the loop, so loud repeats shrink faster than the feedback", "[fx][bbd]")
{
    // Loud DC into a 10 ms delay at maximum feedback, then silence. With tanh
    // in the loop every pass compresses again; with tanh only at the output
    // the line would hold ~1/(1-0.98) = 50x the input and stay pinned at 1.
    BbdDelay d;
    d.prepare (kSr, 480);
    std::vector<float> l (480), r (480);
    const auto p = params (Type::bbd, 0.0f, 1.0f);
    for (int b = 0; b < 100; ++b) // 1 s of DC 2.0
    {
        std::fill (l.begin(), l.end(), 2.0f);
        std::fill (r.begin(), r.end(), 2.0f);
        d.process (l.data(), r.data(), 480, p, {});
    }
    CHECK (l.back() <= 1.0f);
    CHECK (l.back() > 0.9f);
    for (int b = 0; b < 20; ++b) // 20 repeats of silence
    {
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        d.process (l.data(), r.data(), 480, p, {});
    }
    CHECK (l.back() < 0.6f); // measured ~0.22 (0.98^20 alone would leave ~0.67)
    CHECK (l.back() > 0.0f);
}

TEST_CASE ("BBD: after a reset the new time applies at once (no glide from the old one)", "[fx][bbd]")
{
    BbdDelay d;
    d.prepare (kSr, 512);
    std::vector<float> l (512, 0.0f), r (512, 0.0f);
    for (int b = 0; b < 50; ++b)
        d.process (l.data(), r.data(), 512, params (Type::bbd, 0.9f, 0.0f), {});
    d.reset();
    d.process (l.data(), r.data(), 1, params (Type::bbd, 0.1f, 0.0f), {});
    CHECK (d.currentDelaySamples() == Catch::Approx (BbdDelay::freeSeconds (0.1f) * kSr));
}

TEST_CASE ("BBD: a full-scale input is compressed (saturation), a quiet one is not", "[fx][bbd]")
{
    for (float level : { 0.001f, 1.0f })
    {
        BbdDelay d;
        d.prepare (kSr, 480);
        std::vector<float> l (480, level), r (480, level);
        for (int b = 0; b < 20; ++b) // steady input, no feedback
        {
            std::fill (l.begin(), l.end(), level);
            std::fill (r.begin(), r.end(), level);
            d.process (l.data(), r.data(), 480, params (Type::bbd, 0.0f, 0.0f), {});
        }
        const float gain = l.back() / level;
        INFO ("level " << level);
        if (level < 0.01f)
            CHECK (gain == Catch::Approx (1.0).epsilon (0.001));
        else
            CHECK (gain == Catch::Approx (std::tanh (1.0)).epsilon (0.001)); // ~ -2.4 dB
    }
}
