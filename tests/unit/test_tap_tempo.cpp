// Tests for tap tempo (#202 item 2, #205 item 6). Every tap time is injected:
// no wall clock.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

#include "dsp/sequencing/TapTempo.h"

using nocturne::dsp::TapTempo;

namespace
{
/** Taps at `start`, `start + gap`, ... (`count` taps); returns the last tap's result. */
double tapRun (TapTempo& t, double start, double gap, int count)
{
    double r = 0.0;
    for (int i = 0; i < count; ++i)
        r = t.tap (start + gap * i);
    return r;
}
} // namespace

TEST_CASE ("Tap tempo: four taps are needed, the fourth sets 60000 / the mean interval", "[taptempo]")
{
    static_assert (TapTempo::kTapsNeeded == 4); // OM p.39: at least 4 taps (DOCUMENTED)
    TapTempo t;
    CHECK (t.tap (1000.0) == 0.0);
    CHECK (t.tapsInSeries() == 1);
    CHECK (t.tap (1500.0) == 0.0);
    CHECK (t.tap (2000.0) == 0.0);
    CHECK (t.tapsInSeries() == 3);
    CHECK (t.tap (2500.0) == 120.0);
    CHECK (t.tapsInSeries() == 4);
    // Uneven taps: the mean of the 3 intervals (400 + 500 + 600) / 3 = 500 ms.
    TapTempo u;
    u.tap (0.0);
    u.tap (400.0);
    u.tap (900.0);
    CHECK (u.tap (1500.0) == 120.0);
}

TEST_CASE ("Tap tempo: later taps use only the last four (a rolling mean)", "[taptempo]")
{
    TapTempo t;
    CHECK (tapRun (t, 0.0, 500.0, 4) == 120.0);
    // Then 3 intervals of 400 ms: each tap moves the mean further, until only 400s are left.
    CHECK (t.tap (1900.0) == std::round (60000.0 * 3 / (500 + 500 + 400))); // 129
    CHECK (t.tap (2300.0) == std::round (60000.0 * 3 / (500 + 400 + 400))); // 138
    CHECK (t.tap (2700.0) == 150.0);
    CHECK (t.tap (3100.0) == 150.0);
    CHECK (t.tapsInSeries() == 4);
}

TEST_CASE ("Tap tempo: rounded to a whole BPM and clamped to 30-250", "[taptempo]")
{
    TapTempo t;
    // 60000 / 487 = 123.2 -> 123; 60000 / 485 = 123.7 -> 124.
    CHECK (tapRun (t, 0.0, 487.0, 4) == 123.0);
    t.reset();
    CHECK (tapRun (t, 0.0, 485.0, 4) == 124.0);
    // Faster than 250 BPM (240 ms) clamps to 250; exactly 240 ms is 250.
    t.reset();
    CHECK (tapRun (t, 0.0, 100.0, 4) == 250.0);
    t.reset();
    CHECK (tapRun (t, 0.0, 240.0, 4) == 250.0);
    t.reset();
    CHECK (tapRun (t, 0.0, 241.0, 4) == 249.0);
    // The slowest series that still counts: 2000 ms gaps = 30 BPM.
    t.reset();
    CHECK (tapRun (t, 0.0, 2000.0, 4) == 30.0);
    t.reset();
    CHECK (tapRun (t, 0.0, 1999.0, 4) == 30.0); // 30.015 -> 30
}

TEST_CASE ("Tap tempo: a pause longer than one beat at 30 BPM starts a new series", "[taptempo]")
{
    static_assert (TapTempo::kTimeoutMs == 2000.0);
    TapTempo t;
    CHECK (tapRun (t, 0.0, 500.0, 4) == 120.0);
    // 2000.001 ms after the last tap: a first tap again, and 3 more are needed.
    CHECK (t.tap (1500.0 + 2000.001) == 0.0);
    CHECK (t.tapsInSeries() == 1);
    CHECK (t.tap (3500.001 + 300.0) == 0.0);
    CHECK (t.tap (3500.001 + 600.0) == 0.0);
    CHECK (t.tap (3500.001 + 900.0) == 200.0); // only the new series' intervals
    // A pause in the middle of a series: the taps before it are forgotten.
    TapTempo u;
    u.tap (0.0);
    u.tap (500.0);
    u.tap (1000.0);
    CHECK (u.tap (3500.0) == 0.0); // 2500 ms
    CHECK (u.tapsInSeries() == 1);
    CHECK (tapRun (u, 3800.0, 300.0, 3) == 200.0);
}

TEST_CASE ("Tap tempo: a time that does not move forward, or is not finite, starts over", "[taptempo]")
{
    TapTempo t;
    t.tap (1000.0);
    t.tap (1500.0);
    t.tap (2000.0);
    CHECK (t.tap (2000.0) == 0.0); // same time: a new series from here
    CHECK (t.tapsInSeries() == 1);
    CHECK (t.tap (1000.0) == 0.0); // backwards
    CHECK (t.tapsInSeries() == 1);
    CHECK (tapRun (t, 1250.0, 250.0, 3) == 240.0);
    CHECK (t.tap (std::numeric_limits<double>::quiet_NaN()) == 0.0);
    CHECK (t.tapsInSeries() == 0);
    CHECK (t.tap (std::numeric_limits<double>::infinity()) == 0.0);
    CHECK (t.tapsInSeries() == 0);
    // After reset() the first tap starts a series even at time 0 or below.
    CHECK (tapRun (t, -3000.0, 1000.0, 4) == 60.0);
}

TEST_CASE ("Tap tempo: block-free and clock-free, the same taps give the same tempo at any offset", "[taptempo]")
{
    for (double offset : { 0.0, 1.0e3, 8.64e7, 3.0e9 }) // up to a month of milliseconds
    {
        TapTempo t;
        CHECK (tapRun (t, offset, 375.0, 4) == 160.0);
    }
}
