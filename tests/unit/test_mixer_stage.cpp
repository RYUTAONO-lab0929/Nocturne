// SPDX-License-Identifier: AGPL-3.0-only
// NOC-DSP-MIX-001 part 2 (#19): the mixer's summing stage (docs/architecture/MIXER_MODEL.md).
#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include "../../tools/analysis/MixerThd.h"

using namespace nocturne;
using dsp::mixer::shape;

TEST_CASE ("Mixer stage: exactly linear below the knees", "[mixer]")
{
    for (double x = -dsp::mixer::kNegKnee; x <= dsp::mixer::kPosKnee; x += 0.001)
        REQUIRE (shape (x) == x);
    CHECK (shape (dsp::mixer::kPosKnee + 0.05) < dsp::mixer::kPosKnee + 0.05);
    CHECK (shape (-dsp::mixer::kNegKnee - 0.05) > -dsp::mixer::kNegKnee - 0.05);
}

TEST_CASE ("Mixer stage: smooth, monotonic, bounded by its rails", "[mixer]")
{
    double prev = shape (-50.0);
    double prevSlope = (prev - shape (-50.001)) / 0.001;
    for (double x = -50.0 + 0.001; x <= 50.0; x += 0.001)
    {
        const double y = shape (x);
        REQUIRE (y > prev); // strictly monotonic
        const double slope = (y - prev) / 0.001;
        REQUIRE (std::abs (slope - prevSlope) < 0.01); // no kink anywhere (incl. the knees)
        prev = y;
        prevSlope = slope;
    }
    CHECK (shape (50.0) < dsp::mixer::kPosCeiling);
    CHECK (shape (50.0) > 0.999 * dsp::mixer::kPosCeiling);
    CHECK (shape (-50.0) > -dsp::mixer::kNegCeiling);
    CHECK (shape (-50.0) < -0.999 * dsp::mixer::kNegCeiling);
    CHECK (dsp::mixer::kNegCeiling < dsp::mixer::kPosCeiling); // unequal rails: even harmonics when driven
}

TEST_CASE ("Mixer stage: THD vs level (clean at one source, overdriven with several)", "[mixer]")
{
    const double sr = 48000.0;
    const int k = 67;
    const auto clean = analysis::measureStage (sr, 0.5, k); // one source at full level
    CAPTURE (clean.thdDb);
    CHECK (clean.thdDb < -120.0);
    CHECK (std::abs (clean.gainDb) < 0.05);

    double prev = -200.0;
    for (const double a : { 0.7, 0.8, 1.0, 1.5, 2.0 })
    {
        const auto r = analysis::measureStage (sr, a, k);
        CAPTURE (a, r.thdDb, r.evenDb, r.oddDb);
        CHECK (r.thdDb > prev + 1.0); // rises with level
        CHECK (r.evenDb > -60.0);     // asymmetric: even harmonics present
        prev = r.thdDb;
    }
    // Pins the knee placement (docs table: 0.7 -> -53.0 dB, 1.0 -> -29.4 dB).
    const auto justAbove = analysis::measureStage (sr, 0.7, k);
    CAPTURE (justAbove.thdDb, justAbove.evenDb);
    CHECK (justAbove.thdDb > -56.0);
    CHECK (justAbove.thdDb < -50.0);
    CHECK (justAbove.evenDb > -59.5); // -57.5: set by the gap between the two knees
    CHECK (justAbove.evenDb < -55.5);
    const auto two = analysis::measureStage (sr, 1.0, k); // two sources at full level, in phase
    CAPTURE (two.thdDb);
    CHECK (two.thdDb > -40.0); // audibly driven (> 1 %)
    CHECK (two.thdDb < -15.0); // but not a square wave
}

TEST_CASE ("Mixer stage: runs in the LPF's oversampled path, so its harmonics do not fold back", "[mixer]")
{
    const double sr = 48000.0;
    const int k = 1539; // ~4.5 kHz: harmonics 6 and up lie above 24 kHz
    const auto inside = analysis::measureStage (sr, 1.5, k, true);
    const auto before = analysis::measureStage (sr, 1.5, k, false);
    CAPTURE (inside.aliasDb, before.aliasDb);
    CHECK (inside.aliasDb < before.aliasDb - 15.0);
    CHECK (inside.aliasDb < -60.0);
}

TEST_CASE ("Mixer stage: also applied on the LPF's 1x path (176.4 kHz and up)", "[mixer]")
{
    const int L = 16384, k = 17; // ~199 Hz at 192 kHz
    const auto r = analysis::measureStage (192000.0, 1.0, k, true, 20000.0, L);
    CAPTURE (r.thdDb);
    CHECK (r.thdDb > -40.0); // same drive as at 48 kHz (-29.4 dB)
    CHECK (r.thdDb < -20.0);
}
