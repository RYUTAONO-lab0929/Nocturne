// Tests for the digital delay (NOC-FX-DDL).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "dsp/effects/DigitalDelay.h"

using namespace nocturne::dsp::fx;

namespace
{
constexpr double kSr = 48000.0;

SlotParams params (float p1, float p2, bool sync = false)
{
    SlotParams p;
    p.type = Type::ddl;
    p.mix = 1.0f;
    p.param1 = p1;
    p.param2 = p2;
    p.sync = sync;
    return p;
}

/** Impulse response of a freshly reset delay, n samples (left channel). */
std::vector<float> impulse (const SlotParams& p, int n, Clock c = {})
{
    DigitalDelay d;
    d.prepare (kSr, 512);
    std::vector<float> l ((size_t) n, 0.0f), r ((size_t) n, 0.0f);
    l[0] = r[0] = 1.0f;
    for (int s = 0; s < n; s += 512)
        d.process (l.data() + s, r.data() + s, std::min (512, n - s), p, c);
    return l;
}

/** p1 whose free time is exactly `samples` long at kSr. */
float p1ForSamples (double samples)
{
    return static_cast<float> (std::log (samples / kSr / DigitalDelay::kMinSeconds)
                               / std::log (DigitalDelay::kMaxSeconds / DigitalDelay::kMinSeconds));
}
} // namespace

TEST_CASE ("DDL: time curve 5 ms .. 1 s, exponential and monotonic; feedback 0 .. 0.95", "[fx][ddl]")
{
    CHECK (DigitalDelay::freeSeconds (0.0f) == Catch::Approx (0.005));
    CHECK (DigitalDelay::freeSeconds (1.0f) == Catch::Approx (1.0));
    CHECK (DigitalDelay::freeSeconds (0.5f) == Catch::Approx (std::sqrt (0.005)));
    double prev = 0.0;
    for (int v = 0; v <= 255; ++v)
    {
        const double t = DigitalDelay::freeSeconds (v / 255.0f);
        CHECK (t > prev);
        prev = t;
    }
    CHECK (DigitalDelay::freeSeconds (NAN) == Catch::Approx (0.005));
    CHECK (DigitalDelay::feedback (0.0f) == 0.0f);
    CHECK (DigitalDelay::feedback (1.0f) == 0.95f);
    CHECK (DigitalDelay::feedback (0.5f) == Catch::Approx (0.475));
    CHECK (DigitalDelay::feedback (7.0f) == 0.95f);
}

TEST_CASE ("DDL impulse response: clean echoes at T, 2T, 3T scaled by feedback (full bandwidth)", "[fx][ddl]")
{
    const int T = 4800; // 100 ms
    const auto ir = impulse (params (p1ForSamples (T), 0.5f), 3 * T + 10);
    // The float knob value puts T a fraction of a sample off, so each echo may
    // share its energy with one neighbour (linear interpolation): sum T-1..T+1.
    auto echo = [&] (int at) { return ir[(size_t) at - 1] + ir[(size_t) at] + ir[(size_t) at + 1]; };
    CHECK (ir[0] == 0.0f); // fully wet: no direct sound
    CHECK (ir[(size_t) T] == Catch::Approx (1.0).margin (0.01));
    CHECK (echo (T) == Catch::Approx (1.0).margin (1e-4));
    CHECK (echo (2 * T) == Catch::Approx (0.475).margin (1e-4));
    CHECK (echo (3 * T) == Catch::Approx (0.475 * 0.475).margin (1e-4));
    // Full bandwidth: nothing smeared beyond the neighbouring sample.
    double off = 0.0;
    for (size_t i = 0; i < ir.size(); ++i)
    {
        const auto k = static_cast<int> (i);
        const bool nearEcho = std::abs (k - T) <= 1 || std::abs (k - 2 * T) <= 1 || std::abs (k - 3 * T) <= 1;
        if (! nearEcho)
            off += std::abs (ir[i]);
    }
    CHECK (off < 1e-4);
}

TEST_CASE ("DDL: no feedback gives exactly one echo; both channels delayed alike", "[fx][ddl]")
{
    DigitalDelay d;
    d.prepare (kSr, 1024);
    std::vector<float> l (3000, 0.0f), r (3000, 0.0f);
    l[0] = 1.0f;
    r[5] = -0.5f;
    const auto p = params (p1ForSamples (1000), 0.0f);
    d.process (l.data(), r.data(), 3000, p, {});
    CHECK (l[1000] == Catch::Approx (1.0).margin (1e-3));
    CHECK (r[1005] == Catch::Approx (-0.5).margin (1e-3));
    CHECK (std::abs (l[2000]) < 1e-6f);
    CHECK (std::abs (r[1000]) < 1e-6f); // channels independent
}

TEST_CASE ("DDL sync: note length from the clock, at most 1 s (OM p.31)", "[fx][ddl][sync]")
{
    // Param 1 in the quarter-note range (index 5 of 11) at 120 BPM -> 0.5 s.
    const float quarter = (5.5f) / kDelaySyncCount;
    REQUIRE (delaySyncIndex (quarter) == 5);
    Clock c;
    c.bpm = 120.0;
    auto ir = impulse (params (quarter, 0.0f, true), 30000, c);
    CHECK (ir[24000] == Catch::Approx (1.0).margin (1e-3));
    // The tempo is really read: quarter at 100 BPM = 0.6 s.
    c.bpm = 100.0;
    ir = impulse (params (quarter, 0.0f, true), 30000, c);
    CHECK (ir[28800] == Catch::Approx (1.0).margin (1e-3));
    // Whole note (4 beats) at 60 BPM = 4 s -> halved twice -> 1 s.
    c.bpm = 60.0;
    ir = impulse (params (0.0f, 0.0f, true), 50000, c);
    CHECK (ir[48000] == Catch::Approx (1.0).margin (1e-3));
    // Sync off: the same knob gives the free time instead.
    const auto free = DigitalDelay::timeSeconds (params (quarter, 0.0f, false), c);
    CHECK (free == Catch::Approx (DigitalDelay::freeSeconds (quarter)));
}

TEST_CASE ("DDL at the extremes stays finite and bounded", "[fx][ddl]")
{
    for (float p1 : { 0.0f, 1.0f })
        for (bool sync : { false, true })
        {
            DigitalDelay d;
            d.prepare (kSr, 256);
            unsigned seed = 7;
            float peak = 0.0f;
            bool finite = true;
            std::vector<float> l (256), r (256);
            for (int b = 0; b < 2000; ++b) // ~10 s of full-scale noise at max feedback
            {
                for (int i = 0; i < 256; ++i)
                {
                    seed = seed * 1664525u + 1013904223u;
                    l[(size_t) i] = r[(size_t) i] = (seed >> 31) ? 1.0f : -1.0f;
                }
                Clock c;
                c.bpm = 250.0;
                d.process (l.data(), r.data(), 256, params (p1, 1.0f, sync), c);
                for (float x : l)
                {
                    finite = finite && std::isfinite (x);
                    peak = std::max (peak, std::abs (x));
                }
            }
            INFO ("p1 " << p1 << " sync " << sync);
            CHECK (finite);
            CHECK (peak <= 20.0f + 1e-3f); // 1 / (1 - 0.95)
        }
    DigitalDelay d; // bad values
    d.prepare (kSr, 64);
    std::vector<float> l (64, 0.5f), r (64, 0.5f);
    Clock c;
    c.bpm = NAN;
    d.process (l.data(), r.data(), 64, params (NAN, INFINITY, true), c);
    for (float x : l)
        CHECK (std::isfinite (x));
}

TEST_CASE ("DDL: time changes glide (no clicks); reset clears the repeats", "[fx][ddl]")
{
    DigitalDelay d;
    d.prepare (kSr, 512);
    std::vector<float> l (512), r (512);
    double phase = 0.0;
    float prev = 0.0f, maxStep = 0.0f;
    for (int b = 0; b < 200; ++b)
    {
        for (int i = 0; i < 512; ++i)
        {
            l[(size_t) i] = r[(size_t) i] = static_cast<float> (0.5 * std::sin (phase));
            phase += 2.0 * M_PI * 220.0 / kSr;
        }
        const float p1 = b < 100 ? 0.2f : 0.8f; // big jump in time at block 100
        d.process (l.data(), r.data(), 512, params (p1, 0.3f), {});
        if (b > 20)
            for (float x : l)
            {
                maxStep = std::max (maxStep, std::abs (x - prev));
                prev = x;
            }
        else
            prev = l.back();
    }
    CHECK (maxStep < 0.1f); // a 220 Hz sine steps at most ~0.015/sample; a hard jump would be ~1
    CHECK (d.currentDelaySamples() == Catch::Approx (DigitalDelay::freeSeconds (0.8f) * kSr).epsilon (0.001));

    d.reset();
    std::fill (l.begin(), l.end(), 0.0f);
    std::fill (r.begin(), r.end(), 0.0f);
    float rest = 0.0f;
    for (int b = 0; b < 100; ++b)
    {
        d.process (l.data(), r.data(), 512, params (0.8f, 0.3f), {});
        for (float x : l)
            rest = std::max (rest, std::abs (x));
    }
    CHECK (rest == 0.0f);
}

TEST_CASE ("Shipped effects: the factory makes the digital delay only (others pass through)", "[fx][ddl]")
{
    CHECK (dynamic_cast<DigitalDelay*> (makeEffect (Type::ddl).get()) != nullptr);
    for (int t = 0; t < kTypeCount; ++t)
        if (static_cast<Type> (t) != Type::ddl)
            CHECK (makeEffect (static_cast<Type> (t)) == nullptr);
}

TEST_CASE ("DDL: feedback stays in its own channel", "[fx][ddl]")
{
    DigitalDelay d;
    d.prepare (kSr, 1024);
    std::vector<float> l (5000, 0.0f), r (5000, 0.0f);
    l[0] = 1.0f; // left only
    d.process (l.data(), r.data(), 5000, params (p1ForSamples (1000), 1.0f), {});
    float rightPeak = 0.0f;
    for (float x : r)
        rightPeak = std::max (rightPeak, std::abs (x));
    CHECK (rightPeak == 0.0f);
    CHECK (std::abs (l[2000] + l[1999] + l[2001]) > 0.9f); // second echo still on the left
}

TEST_CASE ("DDL: repeats end in exact silence, no denormals left in the lines", "[fx][ddl]")
{
    DigitalDelay d;
    d.prepare (kSr, 512);
    std::vector<float> l (512, 0.0f), r (512, 0.0f);
    l[0] = r[0] = 1.0f;
    const auto p = params (0.0f, 1.0f); // shortest time, maximum feedback: most repeats per second
    bool subnormal = false;
    for (int b = 0; b < 1000; ++b) // ~10.7 s
    {
        d.process (l.data(), r.data(), 512, p, {});
        for (size_t i = 0; i < l.size(); ++i)
            subnormal = subnormal || std::fpclassify (l[i]) == FP_SUBNORMAL || std::fpclassify (r[i]) == FP_SUBNORMAL;
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
    }
    d.process (l.data(), r.data(), 512, p, {});
    CHECK_FALSE (subnormal);
    bool silent = true;
    for (size_t i = 0; i < l.size(); ++i)
        silent = silent && l[i] == 0.0f && r[i] == 0.0f;
    CHECK (silent);
}
