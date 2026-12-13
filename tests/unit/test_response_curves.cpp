// NOC-MOD-EXP-001 part 2 (#29): global velocity curves (OM p.16) and
// aftertouch curves (ADD p.5). Shapes INFERRED (U-VEL-1, U-AT-1): power
// curves x^g, g = 2^((k - 3) / 2), curve index 3 linear.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <limits>
#include <vector>

#include "dsp/modulation/ResponseCurve.h"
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

SynthParams base()
{
    SynthParams p;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.05f };
    p.masterVolume = 1.0f;
    p.osc1.shape = 0.0f;
    p.osc2.level = 0.0f;
    return p;
}

std::vector<float> run (SynthEngine& e, int n)
{
    std::vector<float> l ((size_t) n), r ((size_t) n);
    for (int pos = 0; pos < n; pos += 256)
        e.render (l.data() + pos, r.data() + pos, std::min (256, n - pos));
    return l;
}

// Note 57 (220 Hz), aftertouch amount +1 to Freq 1 (one octave at full
// pressure), the given pressure and curve; pitch after the 5 ms glide.
double atPitch (float pressure, int curve)
{
    SynthEngine e;
    e.prepare (kSr, 512);
    auto p = base();
    p.aftertouch.amount = 1.0f;
    p.aftertouch.toFreq1 = true;
    p.aftertouch.curve = curve;
    e.setParams (p);
    e.setPressure (pressure);
    e.noteOn (57, 1.0f);
    auto y = run (e, 21600);
    return estimateFrequency (std::vector<float> (y.begin() + 4800, y.end()));
}

// Note 57 at `velocity` with Amp Velocity on and the given curve.
std::vector<float> velRender (float velocity, int curve)
{
    SynthEngine e;
    e.prepare (kSr, 512);
    auto p = base();
    p.ampVelocity = true;
    p.lpfVelocity = true;
    p.velocityCurve = curve;
    e.setParams (p);
    e.noteOn (57, velocity);
    return run (e, 9600);
}
} // namespace

TEST_CASE ("Response curves: 0 and 1 fixed, linear is the identity, rising, ordered by hardness", "[curves]")
{
    for (int k = 0; k < kNumResponseCurves; ++k)
    {
        CAPTURE (k);
        CHECK (responseCurve (0.0f, k) == 0.0f);
        CHECK (responseCurve (1.0f, k) == 1.0f);
        CHECK (responseCurveExponent (k) == Catch::Approx (std::exp2 (0.5 * (k - 3))).epsilon (1e-6));
        float prev = 0.0f;
        for (int i = 1; i < 128; ++i)
        {
            const float y = responseCurve ((float) i / 127.0f, k);
            CHECK (y > prev); // strictly rising: every MIDI value stays distinct
            prev = y;
        }
    }
    for (int i = 0; i <= 127; ++i)
        CHECK (responseCurve ((float) i / 127.0f, kLinearResponseCurve) == (float) i / 127.0f); // bit for bit
    // Harder curves sit lower everywhere inside (0, 1).
    for (int k = 1; k < kNumResponseCurves; ++k)
        CHECK (responseCurve (0.5f, k) < responseCurve (0.5f, k - 1));
    CHECK (responseCurve (0.5f, 0) == Catch::Approx (std::pow (0.5, std::exp2 (-1.5))).epsilon (1e-6));
    CHECK (responseCurve (0.5f, 7) == Catch::Approx (0.0625).epsilon (1e-6));
    // Out of range in, clamped out.
    CHECK (responseCurve (2.0f, 7) == 1.0f);
    CHECK (responseCurve (-0.5f, 0) == 0.0f);
    CHECK (responseCurve (std::numeric_limits<float>::quiet_NaN(), 0) == 0.0f);
    CHECK (responseCurve (0.5f, 99) == responseCurve (0.5f, 7));
    CHECK (responseCurve (0.5f, -4) == responseCurve (0.5f, 0));
    CHECK (responseCurve (1e-30f, 7) > 0.0f); // positive in, positive out (no silent note-on)
}

TEST_CASE ("Aftertouch curve shapes the pressure before amount x pressure", "[curves][aftertouch]")
{
    REQUIRE (std::abs (cents (atPitch (0.5f, 3), 220.0 * std::sqrt (2.0))) < 1.0); // linear: half an octave
    CHECK (std::abs (cents (atPitch (0.5f, 7), 220.0 * std::exp2 (0.0625))) < 1.0); // hardest: 0.5^4
    CHECK (std::abs (cents (atPitch (0.5f, 1), 220.0 * std::exp2 (std::sqrt (0.5)))) < 1.0); // 0.5^0.5
    CHECK (std::abs (cents (atPitch (1.0f, 0), 440.0)) < 1.0); // full pressure: full amount on every curve
    CHECK (std::abs (cents (atPitch (1.0f, 7), 440.0)) < 1.0);
}

TEST_CASE ("Aftertouch curve changed under held pressure re-shapes it", "[curves][aftertouch]")
{
    SynthEngine e;
    e.prepare (kSr, 512);
    auto p = base();
    p.aftertouch.amount = 1.0f;
    p.aftertouch.toFreq1 = true;
    e.setParams (p);
    e.setPressure (0.5f);
    e.noteOn (57, 1.0f);
    auto a = run (e, 9600);
    CHECK (std::abs (cents (estimateFrequency (std::vector<float> (a.begin() + 2400, a.end())), 220.0 * std::sqrt (2.0))) < 1.0);
    p.aftertouch.curve = 7; // no new pressure message
    e.setParams (p);
    auto b = run (e, 14400);
    CHECK (std::abs (cents (estimateFrequency (std::vector<float> (b.begin() + 2400, b.end())), 220.0 * std::exp2 (0.0625))) < 1.0);
}

TEST_CASE ("Velocity curve: the engine plays the curved velocity, bit for bit", "[curves][velocity]")
{
    for (int k : { 0, 2, 5, 7 })
        for (float v : { 0.2f, 0.5f, 0.8f })
        {
            CAPTURE (k, v);
            const auto curved = velRender (v, k);
            const auto ref = velRender (responseCurve (v, k), kLinearResponseCurve);
            const auto linear = velRender (v, kLinearResponseCurve);
            bool same = true, differs = false;
            for (size_t i = 0; i < curved.size(); ++i)
            {
                same = same && curved[i] == ref[i];
                differs = differs || curved[i] != linear[i];
            }
            CHECK (same);
            CHECK (differs);
        }
    // Full velocity is the same on every curve.
    const auto full = velRender (1.0f, 3);
    CHECK (velRender (1.0f, 0) == full);
    CHECK (velRender (1.0f, 7) == full);
}

TEST_CASE ("Curve hardware values map to the engine (default linear)", "[curves][mapping]")
{
    hw::HardwareValues h;
    CHECK (hw::toSynthParams (h).velocityCurve == 3);
    CHECK (hw::toSynthParams (h).aftertouch.curve == 3);
    h.velCurve = 7.0f;
    h.atCurve = 0.0f;
    CHECK (hw::toSynthParams (h).velocityCurve == 7);
    CHECK (hw::toSynthParams (h).aftertouch.curve == 0);
    h.velCurve = 1.6f;
    h.atCurve = 12.0f;
    CHECK (hw::toSynthParams (h).velocityCurve == 2);
    CHECK (hw::toSynthParams (h).aftertouch.curve == 7);
    h.velCurve = std::numeric_limits<float>::quiet_NaN();
    h.atCurve = -3.0f;
    CHECK (hw::toSynthParams (h).velocityCurve == 3);
    CHECK (hw::toSynthParams (h).aftertouch.curve == 0);
}
