// NOC-DSP-OSC-005 (#18): the Shape morph (docs/architecture/OSC_MORPH.md).
// Shape 0..0.5 is a triangle whose peak slides to the end of the cycle (a saw
// at 0.5); 0.5..1 fades that saw into a pulse in phase with it, high for the
// last Pulse Width of the cycle.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <random>

#include "../../tools/analysis/OscAlias.h"
#include "../../tools/analysis/OscMorph.h"

using namespace nocturne::analysis;
using nocturne::dsp::VcoOscillator;

namespace
{
constexpr double kSr = 48000.0;
constexpr int kPeriod = 400; // 120 Hz at 48 kHz: a whole number of samples per cycle

struct Level { double rms, h1, mean; };

/** RMS, fundamental amplitude and mean of the oscillator over ten whole cycles. */
Level levelAt (double shape, double pw)
{
    VcoOscillator o;
    o.prepare (kSr);
    for (int n = 0; n < 4 * kPeriod; ++n)
        o.process (kSr / kPeriod, (float) shape, (float) pw);
    double s = 0.0, s2 = 0.0, re = 0.0, im = 0.0;
    const int len = 10 * kPeriod;
    for (int n = 0; n < len; ++n)
    {
        const double v = o.process (kSr / kPeriod, (float) shape, (float) pw);
        s += v;
        s2 += v * v;
        re += v * std::cos (kTwoPi * n / kPeriod);
        im += v * std::sin (kTwoPi * n / kPeriod);
    }
    const double mean = s / len;
    return { std::sqrt (s2 / len - mean * mean), 2.0 * std::hypot (re, im) / len, mean };
}
} // namespace

TEST_CASE ("Morph: the level holds across Shape 0..0.5 and the fundamental never collapses", "[osc005][morph]")
{
    // A skewed triangle has the same RMS (1/sqrt 3) wherever its peak is. The
    // old crossfade summed a triangle and a saw that were out of phase and lost
    // about 14 dB and nearly all of the fundamental in the middle.
    for (int i = 0; i <= 10; ++i)
    {
        const auto l = levelAt (i / 20.0, 0.5);
        CAPTURE (i, l.rms, l.h1);
        CHECK (std::abs (l.rms - 0.5773502691896258) < 0.005);
    }
    for (const double pw : { 0.1, 0.5, 0.9 })
    {
        const double sawH1 = levelAt (0.5, pw).h1, pulseH1 = levelAt (1.0, pw).h1;
        double minH1 = 1e9;
        for (int i = 0; i <= 20; ++i)
            minH1 = std::min (minH1, levelAt (i / 20.0, pw).h1);
        CAPTURE (pw, sawH1, pulseH1, minH1);
        CHECK (minH1 >= 0.5 * std::min (sawH1, pulseH1)); // never 6 dB below the smaller end
        if (pw == 0.5)
            CHECK (minH1 > 0.6); // about 0.637 (the saw); the old crossfade reached 0.013
    }
}

TEST_CASE ("Morph: the pulse is high for the last Pulse Width of the cycle", "[osc005][morph]")
{
    // In phase with the saw: the saw's reset and the pulse's rise coincide.
    for (const double pw : { 0.2, 0.3, 0.7 })
    {
        VcoOscillator o;
        o.prepare (kSr);
        std::vector<double> y;
        for (int n = 0; n < 2 * kPeriod + 1; ++n)
            y.push_back (o.process (kSr / kPeriod, 1.0f, (float) pw));
        // Output is one sample late: y[n + 1] is phase n / kPeriod.
        const double mid = 0.5 * (*std::max_element (y.begin(), y.end()) + *std::min_element (y.begin(), y.end()));
        int high = 0;
        for (int n = kPeriod; n < 2 * kPeriod; ++n)
        {
            const bool isHigh = y[(size_t) n + 1] > mid;
            high += isHigh ? 1 : 0;
            const double ph = (double) (n - kPeriod) / kPeriod;
            if (std::abs (ph - (1.0 - pw)) > 0.01 && ph > 0.01)
            {
                CAPTURE (pw, ph);
                CHECK (isHigh == (ph > 1.0 - pw));
            }
        }
        CHECK (std::abs (high - pw * kPeriod) <= 1.0);
    }
}

TEST_CASE ("Morph: static and audio-rate Shape aliasing beat the crossfade", "[osc005][morph][alias]")
{
    using namespace nocturne::analysis::morph;
    for (const double shape : { 0.1, 0.2, 0.3, 0.4 })
    {
        const double skew = staticAliasDb (Method::skew, kSr, 440.0, shape), fade = staticAliasDb (Method::linear, kSr, 440.0, shape);
        CAPTURE (shape, skew, fade);
        CHECK (skew < fade - 15.0); // 25-32 dB simulated
    }
    const double skew = modulatedAliasDb (Method::skew, kSr, 1245.0, 0.25, 0.25), fade = modulatedAliasDb (Method::linear, kSr, 1245.0, 0.25, 0.25);
    CAPTURE (skew, fade);
    CHECK (skew < fade - 15.0); // -61.5 vs -37.9 simulated
}

TEST_CASE ("Morph: a Shape change on the falling side takes effect at the next cycle", "[osc005][morph]")
{
    // The falling side keeps the peak it started with, so its slope cannot be
    // squeezed with the phase already inside it (the cause of the aliasing
    // under Shape modulation). Shape 0.25 puts the peak at 0.75.
    VcoOscillator o;
    o.prepare (kSr);
    std::vector<double> y, ph; // output is one sample late: y[n + 1] is the wave at ph[n]
    for (int n = 0; n < 3 * kPeriod; ++n)
    {
        const float shape = n < kPeriod + 340 ? 0.25f : 0.0f; // change at phase 0.85 of the second cycle
        ph.push_back (o.getPhase());
        y.push_back (o.process (kSr / kPeriod, shape, 0.5f));
    }
    const auto at = [&] (int n) { return y[(size_t) n + 1]; };
    // Phase 0.9 of the second cycle: still the old fall (peak 0.75).
    const int fall = kPeriod + 360;
    CAPTURE (ph[(size_t) fall], at (fall));
    CHECK (std::abs (ph[(size_t) fall] - 0.9) < 1e-9);
    CHECK (std::abs (at (fall) - morph::skewWave (0.9, 0.75)) < 1e-3); // 0.2; the new triangle would read -0.6
    // Third cycle: the new shape, a triangle.
    for (const int k : { 50, 100, 250, 300 })
    {
        const int n = 2 * kPeriod + k;
        CAPTURE (k, at (n));
        CHECK (std::abs (at (n) - morph::triWave (ph[(size_t) n])) < 1e-3);
    }
}

TEST_CASE ("Morph: raising Shape on the falling side does not cut the fall short", "[osc005][morph]")
{
    // The other direction: Shape 0.25 -> 0.45 at phase 0.85 moves the peak
    // from 0.75 to 0.95, past the phase. Unlatched, the phase would cross the
    // new peak backwards and the fall would end early.
    VcoOscillator o;
    o.prepare (kSr);
    std::vector<double> y, ph;
    for (int n = 0; n < 2 * kPeriod; ++n)
    {
        const float shape = n < kPeriod + 340 ? 0.25f : 0.45f;
        ph.push_back (o.getPhase());
        y.push_back (o.process (kSr / kPeriod, shape, 0.5f));
    }
    for (int n = kPeriod + 340; n < 2 * kPeriod - 1; ++n)
    {
        CAPTURE (n, ph[(size_t) n], y[(size_t) n + 1]);
        CHECK (std::abs (y[(size_t) n + 1] - morph::skewWave (ph[(size_t) n], 0.75)) < 1e-3);
    }
}

TEST_CASE ("Morph: random Shape, pitch, width and sync jumps stay bounded", "[osc005][morph]")
{
    // Pitch jumps of up to ~10 octaves (with 0 Hz now and then), Shape near
    // 0.5 (a very short falling side), resets anywhere in [0, 1].
    for (const unsigned seed : { 18u, 11u, 20u, 21u, 29u, 30u })
    {
        std::mt19937 rng (seed);
        std::uniform_real_distribution<double> u (0.0, 1.0);
        VcoOscillator o;
        o.prepare (kSr);
        double peak = 0.0;
        float shape = 0.3f, pw = 0.5f;
        double hz = 200.0;
        for (int n = 0; n < 400000; ++n)
        {
            if (u (rng) < 0.02) shape = (float) u (rng);
            if (u (rng) < 0.02) pw = (float) u (rng);
            if (u (rng) < 0.01) hz = u (rng) < 0.1 ? 0.0 : 20.0 * std::pow (1000.0, u (rng)); // 0, or 20 Hz .. 20 kHz
            double sync = u (rng) < 0.03 ? u (rng) : -1.0;
            if (sync >= 0.0 && sync < 0.05) sync = 1.0; // the end of the range, too
            const double v = o.process (hz, shape, pw, sync);
            REQUIRE (std::isfinite (v));
            peak = std::max (peak, std::abs (v));
        }
        CAPTURE (seed, peak);
        CHECK (peak < 3.0);
    }
}

TEST_CASE ("Morph: a synced pulse corrects the edge it passes just before the reset", "[osc005][morph][alias]")
{
    // osc_alias "sync, 30% pulse": the 2.71 ratio resets the phase at 0.71,
    // right after the pulse's rise at 0.7. Skipping that edge read -18 dB at 1.8 kHz.
    const int m = fundamentalBins (kSr, 1760.0);
    const double db = measure (render (Case::syncPulse, kSr, m, 1), kSr, m).ratioDb;
    CAPTURE (db);
    CHECK (db < -29.0); // -32.3 simulated
}

TEST_CASE ("Morph: a saw whose phase lands exactly on the wrap stays clean", "[osc005][morph]")
{
    // At Shape 0.5 the peak sits a hair before the wrap: two huge, opposite
    // corners that only cancel if both are placed exactly. With dt = 1/4 or
    // 1/8 the phase hits 0 exactly, the wrap falls at the very end of a step.
    for (const int period : { 4, 8, 16 })
    {
        VcoOscillator o;
        o.prepare (kSr);
        double peak = 0.0;
        for (int n = 0; n < 64 * period; ++n)
            peak = std::max (peak, std::abs ((double) o.process (kSr / period, 0.5f, 0.5f)));
        CAPTURE (period, peak);
        CHECK (peak < 1.2);
    }
}

TEST_CASE ("Morph: a fast full Shape sweep stays well below the crossfade", "[osc005][morph][alias]")
{
    // Shape 0..1 swept by a sine at 2 f0: the shape weights change from one
    // sample to the next, so each side of a correction takes the weight of the
    // sample it lands on.
    using namespace nocturne::analysis::morph;
    const int m = fundamentalBins (kSr, 1245.0);
    const double hz = m * kSr / kFftSize, w = kTwoPi * 2.0 * hz / kSr;
    const auto sweep = [=] (int n) { return 0.5 + 0.5 * std::sin (w * n); };
    const double skew = measure (render (Method::skew, kSr, hz, 0.5, kFftSize, sweep), kSr, m).ratioDb;
    const double fade = measure (render (Method::linear, kSr, hz, 0.5, kFftSize, sweep), kSr, m).ratioDb;
    CAPTURE (skew, fade);
    CHECK (skew < -39.0);       // -42.0 simulated
    CHECK (skew < fade - 10.0); // -29.4 for the old crossfade
}

TEST_CASE ("Morph: the end shapes match the plain band-limited triangle and saw", "[osc005][morph]")
{
    // Shape 0 is the PolyBLAMP triangle (to rounding), Shape 0.5 the PolyBLEP
    // saw (its falling side is 1e-9 of a cycle long), at constant pitch.
    const double dt = 1234.5 / kSr;
    for (const float shape : { 0.0f, 0.5f })
    {
        VcoOscillator o;
        o.prepare (kSr);
        o.setPhase (0.3);
        double phase = 0.3, delayed = 0.0, maxDiff = 0.0;
        for (int n = 0; n < 4000; ++n)
        {
            const double expected = delayed;
            delayed = shape == 0.0f ? VcoOscillator::triangleAt (phase, dt)
                                    : 2.0 * phase - 1.0 - VcoOscillator::polyBlep (phase, dt);
            phase += dt;
            if (phase >= 1.0) phase -= 1.0;
            const double got = o.process (1234.5, shape, 0.5f);
            if (n > 0)
                maxDiff = std::max (maxDiff, std::abs (got - expected));
        }
        CAPTURE (shape, maxDiff);
        CHECK (maxDiff < (shape == 0.0f ? 1e-7 : 1e-6)); // float output; the saw differs by about 5e-7
    }
}

TEST_CASE ("Morph: a fast Shape sweep over 0..0.5 places the moving peak's corners right", "[osc005][morph][alias]")
{
    // Shape 0..0.5 swept at 4 f0: the peak moves at dt - (change in a) per
    // sample, and the rising slope at the corner must include that motion.
    using namespace nocturne::analysis::morph;
    const int m = fundamentalBins (kSr, 1245.0);
    const double hz = m * kSr / kFftSize, w = kTwoPi * 4.0 * hz / kSr;
    const auto sweep = [=] (int n) { return 0.25 + 0.25 * std::sin (w * n); };
    const double db = measure (render (Method::skew, kSr, hz, 0.5, kFftSize, sweep), kSr, m).ratioDb;
    CAPTURE (db);
    CHECK (db < -49.0); // -53.6 simulated; without the peak's motion, -43.1
}

TEST_CASE ("Morph: a sync reset on a latched falling side jumps from the wave really drawn", "[osc005][morph]")
{
    // Shape 0.25 -> 0 at phase 0.85 (the fall keeps its peak at 0.75), then a
    // reset at phase ~0.9. Up to the reset this draws the same wave as a run
    // that keeps Shape 0.25 through the reset sample, so the jump must match.
    // (Only the rising side after the reset differs, by about 1e-3; a jump
    // from the unlatched triangle would be about 0.1 off.)
    const int resetAt = kPeriod + 360;
    const auto run = [] (int changeAt, int reset) {
        VcoOscillator o;
        o.prepare (kSr);
        std::vector<double> y;
        for (int n = 0; n < reset + 40; ++n)
            y.push_back (o.process (kSr / kPeriod, n < changeAt ? 0.25f : 0.0f, 0.5f, n == reset ? 0.5 : -1.0));
        return y;
    };
    const auto latched = run (kPeriod + 340, resetAt), reference = run (resetAt + 1, resetAt);
    double maxDiff = 0.0;
    for (size_t n = 0; n <= (size_t) resetAt + 1; ++n) // through the reset's two corrected samples
        maxDiff = std::max (maxDiff, std::abs (latched[n] - reference[n]));
    CAPTURE (maxDiff);
    CHECK (maxDiff < 0.01);
}

TEST_CASE ("Morph: a reset at the very end of the step matches one just before it", "[osc005][morph]")
{
    // syncReset 1.0 is taken as 0.999999 (as getWrapFraction reports), so it
    // must give the limit of a reset just before the end, also on a short
    // falling side, where the slopes are steep.
    struct Case { float shape; double hz; int steps; };
    for (const Case c : { Case { 0.25f, 440.0, 93 }, Case { 0.45f, 4100.0, 11 }, Case { 0.499f, 8000.0, 5 }, Case { 0.499f, 8000.0, 6 } })
    {
        const auto run = [&] (double d) {
            VcoOscillator o;
            o.prepare (kSr);
            for (int n = 0; n < c.steps; ++n)
                o.process (c.hz, c.shape, 0.5f);
            std::vector<double> y;
            y.push_back (o.process (c.hz, c.shape, 0.5f, d));
            for (int n = 0; n < 4; ++n)
                y.push_back (o.process (c.hz, c.shape, 0.5f));
            return y;
        };
        const auto a = run (1.0), b = run (0.9999989);
        double maxDiff = 0.0;
        for (size_t n = 0; n < a.size(); ++n)
            maxDiff = std::max (maxDiff, std::abs (a[n] - b[n]));
        CAPTURE (c.shape, c.hz, c.steps, maxDiff);
        CHECK (maxDiff < 1e-3);
    }
}

TEST_CASE ("Morph: after a pitch jump, the reset happens on the step the phase really took", "[osc005][morph]")
{
    // The phase moved by the previous sample's step; a reset d of the way
    // back from this sample lands (1 - d) of the way along that step.
    VcoOscillator o;
    o.prepare (kSr);
    for (int n = 0; n < 37; ++n)
        o.process (3000.0, 0.3f, 0.5f);
    const double from = o.getPhase();
    o.process (3000.0, 0.3f, 0.5f); // advances by 3000 / kSr
    o.process (300.0, 0.3f, 0.5f, 0.25);
    double expected = from + 0.75 * 3000.0 / kSr;
    expected -= std::floor (expected);
    CAPTURE (from, expected, o.getLastSyncPhaseBefore());
    CHECK (std::abs (o.getLastSyncPhaseBefore() - expected) < 1e-12);
}
