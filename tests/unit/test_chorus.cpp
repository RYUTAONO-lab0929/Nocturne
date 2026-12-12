// Tests for the chorus (NOC-FX-CHO).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "dsp/effects/Effects.h"

using namespace nocturne::dsp::fx;

namespace
{
constexpr double kSr = 48000.0;
constexpr double kSlope = 1.0e-4;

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

/** Feeds a slow ramp (x = kSlope * n) through the effect; on a ramp a linear-
    interpolated delay line returns exactly x - kSlope * delay, so the delay in
    samples can be read back from the output: d = n - y / kSlope. The right
    channel gets the inverted ramp, so a channel reading the other's line shows. */
struct Delays
{
    std::vector<double> left, right;
};
Delays measureDelays (Processor& fx, const SlotParams& p, int n)
{
    fx.prepare (kSr, 256);
    std::vector<float> l ((size_t) n), r ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        l[(size_t) i] = static_cast<float> (kSlope * i);
        r[(size_t) i] = -l[(size_t) i];
    }
    for (int s = 0; s < n; s += 256)
        fx.process (l.data() + s, r.data() + s, std::min (256, n - s), p, {});
    Delays d;
    for (int i = 0; i < n; ++i)
    {
        d.left.push_back (i - l[(size_t) i] / kSlope);
        d.right.push_back (i + r[(size_t) i] / kSlope);
    }
    return d;
}

std::pair<double, double> range (const std::vector<double>& v, size_t from)
{
    const auto [lo, hi] = std::minmax_element (v.begin() + (long) from, v.end());
    return { *lo, *hi };
}

/** Rising crossings of the centre delay (one per LFO cycle). */
std::vector<int> crossings (const std::vector<double>& d, double centre, size_t from)
{
    std::vector<int> c;
    for (size_t i = from + 1; i < d.size(); ++i)
        if (d[i - 1] < centre && d[i] >= centre)
            c.push_back ((int) i);
    return c;
}

/** Share of a steady sine's energy that is NOT a sine at the input frequency
    (0 for any fixed delay; large when the delay is modulated). */
double residual (Processor& fx, const SlotParams& p, double freq)
{
    fx.prepare (kSr, 512);
    const int n = 96000;
    std::vector<float> l ((size_t) n), r ((size_t) n);
    for (int i = 0; i < n; ++i)
        l[(size_t) i] = r[(size_t) i] = static_cast<float> (0.25 * std::sin (2.0 * 3.141592653589793 * freq * i / kSr));
    for (int s = 0; s < n; s += 512)
        fx.process (l.data() + s, r.data() + s, std::min (512, n - s), p, {});
    // least-squares fit of a sin + b cos over the last second
    double ss = 0, sc = 0, cc = 0, ys = 0, yc = 0, yy = 0;
    for (int i = 48000; i < n; ++i)
    {
        const double w = 2.0 * 3.141592653589793 * freq * i / kSr, s = std::sin (w), c = std::cos (w), y = l[(size_t) i];
        ss += s * s; sc += s * c; cc += c * c; ys += y * s; yc += y * c; yy += y * y;
    }
    const double det = ss * cc - sc * sc;
    const double a = (ys * cc - yc * sc) / det, b = (yc * ss - ys * sc) / det;
    const double fit = a * ys + b * yc;
    return (yy - fit) / yy;
}
} // namespace

TEST_CASE ("Chorus: rate 0.1 .. 10 Hz exponential, swing 0 .. 5 ms linear", "[fx][cho]")
{
    CHECK (Chorus::rateHz (0.0f) == Catch::Approx (0.1));
    CHECK (Chorus::rateHz (1.0f) == Catch::Approx (10.0));
    CHECK (Chorus::rateHz (0.5f) == Catch::Approx (1.0));
    CHECK (Chorus::swingSeconds (0.0f) == 0.0);
    CHECK (Chorus::swingSeconds (1.0f) == Catch::Approx (0.005));
    CHECK (Chorus::swingSeconds (0.5f) == Catch::Approx (0.0025));
    CHECK (Chorus::rateHz (NAN) == Catch::Approx (0.1));
    CHECK (Chorus::swingSeconds (INFINITY) == 0.0);
    CHECK (Chorus::triangle (0.0) == -1.0);
    CHECK (Chorus::triangle (0.5) == 1.0);
    CHECK (Chorus::triangle (0.25) == 0.0);
}

TEST_CASE ("Chorus delay swings around 7 ms by the depth, at the set rate", "[fx][cho]")
{
    Chorus c;
    const double rate = Chorus::rateHz (0.5f); // 1 Hz
    const auto d = measureDelays (c, params (Type::chorus, 0.5f, 1.0f), 3 * 48000);
    const double centre = 0.007 * kSr, swing = 0.005 * kSr;
    const auto [lo, hi] = range (d.left, 1000);
    CHECK (lo == Catch::Approx (centre - swing).margin (0.5));
    CHECK (hi == Catch::Approx (centre + swing).margin (0.5));
    const auto x = crossings (d.left, centre, 1000);
    REQUIRE (x.size() >= 2);
    CHECK (x[1] - x[0] == Catch::Approx (kSr / rate).margin (2.0)); // one cycle = 1 s

    // half depth: half the swing
    Chorus h;
    const auto dh = measureDelays (h, params (Type::chorus, 0.5f, 0.5f), 2 * 48000);
    const auto [lo2, hi2] = range (dh.left, 1000);
    CHECK (hi2 - lo2 == Catch::Approx (swing).margin (0.5));
}

TEST_CASE ("Chorus: the right channel runs a quarter cycle behind the left", "[fx][cho]")
{
    Chorus c;
    const auto d = measureDelays (c, params (Type::chorus, 0.5f, 1.0f), 3 * 48000);
    const double centre = 0.007 * kSr;
    const auto xl = crossings (d.left, centre, 1000), xr = crossings (d.right, centre, 1000);
    REQUIRE (! xl.empty());
    REQUIRE (! xr.empty());
    // right phase = left + 0.75 cycle = a quarter cycle behind: each of its
    // rising crossings comes 0.25 cycle (here 0.25 s at 1 Hz) after the left's (mod 1)
    double lag = std::fmod ((double) (xr[0] - xl[0]) / kSr + 10.0, 1.0);
    CHECK (lag == Catch::Approx (0.25).margin (0.002));
}

TEST_CASE ("Chorus at zero depth is a plain 7 ms delay, no repeats", "[fx][cho]")
{
    Chorus c;
    c.prepare (kSr, 512);
    std::vector<float> l (2000, 0.0f), r (2000, 0.0f);
    l[0] = r[0] = 1.0f;
    c.process (l.data(), r.data(), 2000, params (Type::chorus, 0.7f, 0.0f), {});
    CHECK (l[336] == Catch::Approx (1.0).margin (1e-6)); // 7 ms at 48 kHz
    double rest = 0.0;
    for (size_t i = 0; i < l.size(); ++i)
        if (i != 336)
            rest += std::abs (l[i]);
    CHECK (rest < 1e-6); // no feedback: a single echo
}

TEST_CASE ("Distinct from the delays: a steady tone is pitch-modulated, not just delayed", "[fx][cho][ddl][bbd]")
{
    Chorus cho;
    DigitalDelay ddl;
    BbdDelay bbd;
    const double rc = residual (cho, params (Type::chorus, 0.6f, 1.0f), 1000.0);
    const double rd = residual (ddl, params (Type::ddl, 0.3f, 0.0f), 1000.0);
    const double rb = residual (bbd, params (Type::bbd, 0.3f, 0.0f), 1000.0);
    CHECK (rd < 1e-4); // fixed delay: still a pure 1 kHz sine
    CHECK (rb < 1e-3); // fixed delay + filters (+ tiny tanh harmonics): still a sine
    CHECK (rc > 0.1);  // chorus: energy spread into sidebands
    Chorus still;
    CHECK (residual (still, params (Type::chorus, 0.6f, 0.0f), 1000.0) < 1e-4); // no depth, no modulation
}

TEST_CASE ("Chorus ignores Clock Sync; extremes stay finite and within the input's peak", "[fx][cho]")
{
    for (bool sync : { false, true })
    {
        Chorus c;
        const auto d = measureDelays (c, params (Type::chorus, 0.5f, 1.0f, sync), 48000);
        Chorus ref;
        const auto e = measureDelays (ref, params (Type::chorus, 0.5f, 1.0f, false), 48000);
        CHECK (d.left == e.left);
    }
    for (float p1 : { 0.0f, 1.0f })
        for (float p2 : { 0.0f, 1.0f })
        {
            Chorus c;
            c.prepare (kSr, 256);
            unsigned seed = 11;
            bool ok = true;
            std::vector<float> l (256), r (256);
            for (int b = 0; b < 400; ++b)
            {
                for (int i = 0; i < 256; ++i)
                {
                    seed = seed * 1664525u + 1013904223u;
                    l[(size_t) i] = r[(size_t) i] = (seed >> 31) ? 1.0f : -1.0f;
                }
                c.process (l.data(), r.data(), 256, params (Type::chorus, p1, p2), {});
                for (size_t i = 0; i < 256; ++i)
                    ok = ok && std::isfinite (l[i]) && std::abs (l[i]) <= 1.0f && std::abs (r[i]) <= 1.0f;
            }
            CHECK (ok);
        }
    Chorus c;
    c.prepare (kSr, 64);
    std::vector<float> l (64, 0.5f), r (64, 0.5f);
    c.process (l.data(), r.data(), 64, params (Type::chorus, NAN, -INFINITY), {});
    for (float x : l)
        CHECK (std::isfinite (x));
}

TEST_CASE ("Chorus: depth changes are smoothed; reset restarts the LFO and clears the line", "[fx][cho]")
{
    // Depth 0 -> 1 in one step: the swing grows over ~20 ms instead of jumping.
    Chorus c;
    c.prepare (kSr, 256);
    std::vector<float> l (256), r (256);
    int n = 0;
    auto ramp = [&] (float p2) {
        for (int i = 0; i < 256; ++i, ++n)
            l[(size_t) i] = r[(size_t) i] = static_cast<float> (kSlope * n);
        c.process (l.data(), r.data(), 256, params (Type::chorus, 1.0f, p2), {});
    };
    for (int b = 0; b < 10; ++b)
        ramp (0.0f);
    double prevD = (n - 1) - l.back() / kSlope;
    ramp (1.0f);
    double maxStep = 0.0;
    for (int i = 0; i < 256; ++i)
    {
        const double d = (n - 256 + i) - l[(size_t) i] / kSlope;
        maxStep = std::max (maxStep, std::abs (d - prevD));
        prevD = d;
    }
    CHECK (maxStep < 1.0); // a jump to full depth would move the delay by up to 240 samples at once

    c.reset();
    CHECK (c.lfoPhase() == 0.0);
    std::fill (l.begin(), l.end(), 0.0f);
    std::fill (r.begin(), r.end(), 0.0f);
    c.process (l.data(), r.data(), 256, params (Type::chorus, 1.0f, 1.0f), {});
    bool silent = true;
    for (size_t i = 0; i < l.size(); ++i)
        silent = silent && l[i] == 0.0f && r[i] == 0.0f; // both lines cleared
    CHECK (silent);
}

TEST_CASE ("Chorus starts at the set depth after prepare/reset (no fade-in)", "[fx][cho]")
{
    // Slowest rate: the LFO barely moves from -1 in the first 15 ms, so the
    // delay must already sit near centre - full swing.
    Chorus c;
    const auto d = measureDelays (c, params (Type::chorus, 0.0f, 1.0f), 1000);
    const double expected = 0.007 * kSr + 0.005 * kSr * Chorus::triangle (720.0 * 0.1 / kSr); // ~97.4 samples
    CHECK (d.left[720] == Catch::Approx (expected).margin (0.5));
}

TEST_CASE ("Chorus: each channel's delay is exact (right reads its own line, a quarter cycle later)", "[fx][cho]")
{
    Chorus c;
    const auto d = measureDelays (c, params (Type::chorus, 0.0f, 1.0f), 1000);
    const double ph = 720.0 * 0.1 / kSr; // slowest rate
    CHECK (d.left[720] == Catch::Approx (0.007 * kSr + 0.005 * kSr * Chorus::triangle (ph)).margin (0.05));
    CHECK (d.right[720] == Catch::Approx (0.007 * kSr + 0.005 * kSr * Chorus::triangle (ph + 0.75)).margin (0.05));
}

TEST_CASE ("Chorus: depth glides with a ~20 ms time constant; reset starts at the new depth", "[fx][cho]")
{
    Chorus c;
    c.prepare (kSr, 256);
    std::vector<float> l (1), r (1);
    int n = 0;
    auto step = [&] (float p2) {
        l[0] = static_cast<float> (kSlope * n);
        r[0] = -l[0];
        c.process (l.data(), r.data(), 1, params (Type::chorus, 0.0f, p2), {});
        return n++ - l[0] / kSlope;
    };
    for (int i = 0; i < 1000; ++i)
        step (0.0f); // depth 0 (line filled)
    double d = 0.0;
    for (int i = 0; i < 960; ++i) // then full depth for 20 ms
        d = step (1.0f);
    const double grown = 1.0 - std::exp (-960.0 / (0.020 * kSr)); // ~63 %
    const double ph = (n - 1) * 0.1 / kSr;
    CHECK (d == Catch::Approx (0.007 * kSr + 0.005 * kSr * grown * Chorus::triangle (ph)).margin (1.0));

    // After a reset, the next depth applies at once (no glide from the old one).
    c.reset();
    n = 0;
    for (int i = 0; i <= 720; ++i)
        d = step (0.5f);
    CHECK (d == Catch::Approx (0.007 * kSr + 0.0025 * kSr * Chorus::triangle (720.0 * 0.1 / kSr)).margin (0.05));
}
