// Tests for the host-following musical clock (NOC-CLOCK-001).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <random>
#include <utility>
#include <vector>

#include "dsp/sequencing/HostClock.h"

using nocturne::dsp::HostClock;

namespace
{
// A host timeline: what a host reports at the block starting at absolute sample n.
using Timeline = std::function<HostClock::Transport (std::int64_t n)>;

Timeline steadyHost (double sr, double bpm, double ppq0)
{
    return [=] (std::int64_t n) {
        HostClock::Transport t;
        t.hasTempo = t.hasPosition = t.playing = true;
        t.bpm = bpm;
        t.ppq = ppq0 + static_cast<double> (n) * bpm / (60.0 * sr); // how hosts compute PPQ
        return t;
    };
}

using Steps = std::vector<std::pair<std::int64_t, std::int64_t>>; // (absolute sample, step index)

Steps run (double sr, const Timeline& host, std::int64_t total, double stepPpq, const std::vector<int>& blockSizes)
{
    HostClock clock;
    clock.prepare (sr);
    Steps out;
    std::int64_t n = 0;
    std::size_t b = 0;
    while (n < total)
    {
        const int len = (int) std::min<std::int64_t> (blockSizes[b++ % blockSizes.size()], total - n);
        clock.beginBlock (host (n), len);
        clock.forEachStep (stepPpq, [&] (int offset, std::int64_t k) {
            REQUIRE (offset >= 0);
            REQUIRE (offset < len);
            out.emplace_back (n + offset, k);
        });
        n += len;
    }
    return out;
}

std::vector<std::vector<int>> blockPatterns()
{
    std::vector<std::vector<int>> p;
    for (int s : { 32, 64, 128, 256, 512, 1024, 2048, 37, 1 })
        p.push_back ({ s });
    std::mt19937 rng (7);
    std::vector<int> random;
    for (int i = 0; i < 4000; ++i)
        random.push_back (1 + (int) (rng() % 2048)); // hosts may vary block size every call
    p.push_back (random);
    return p;
}

/** Independent reference: first sample n with ppq0 + n * rate >= k * step. */
Steps reference (double sr, double bpm, double ppq0, std::int64_t total, double step)
{
    Steps out;
    const long double rate = (long double) bpm / (60.0L * sr);
    for (auto k = (std::int64_t) std::ceil ((ppq0 - 1.0) / step); ; ++k)
    {
        const long double exact = ((long double) k * step - ppq0) / rate;
        auto n = (std::int64_t) std::ceil (exact - 1e-6L);
        if (n < 0)
            continue;
        if (n >= total)
            break;
        out.emplace_back (n, k);
    }
    return out;
}
} // namespace

TEST_CASE ("Step boundaries are identical for every block size and match the reference", "[clock]")
{
    struct Case { double sr, bpm, ppq0, step; };
    const Case cases[] = {
        { 48000, 120, 0, 1.0 },          // exact: a quarter every 24000 samples
        { 44100, 133, 0, 1.0 / 6.0 },    // sixteenth triplets, non-integer spacing
        { 96000, 87.5, 1234.567, 0.75 }, // dotted eighths from an arbitrary position
        { 48000, 250, -2.0, 0.25 },      // pre-roll (negative PPQ), fastest tempo
        { 44100, 30, 0.1, 4.0 },         // slowest tempo, whole notes
        { 48000, 141.7, 0, 1.0 / 32.0 }, // 128th notes: several per small block
    };
    for (const auto& c : cases)
    {
        INFO ("sr " << c.sr << " bpm " << c.bpm << " ppq0 " << c.ppq0 << " step " << c.step);
        // At least 20 s and at least 6 steps (30 BPM whole notes are 8 s apart).
        const double seconds = std::max (20.0, 6.0 * c.step * 60.0 / c.bpm);
        const std::int64_t total = (std::int64_t) (c.sr * seconds);
        const auto ref = reference (c.sr, c.bpm, c.ppq0, total, c.step);
        REQUIRE (ref.size() > 3);
        for (const auto& pattern : blockPatterns())
        {
            INFO ("block pattern starting " << pattern[0] << " (" << pattern.size() << " sizes)");
            CHECK (run (c.sr, steadyHost (c.sr, c.bpm, c.ppq0), total, c.step, pattern) == ref);
        }
    }
}

TEST_CASE ("Exact boundaries land on the expected samples", "[clock]")
{
    const auto s = run (48000, steadyHost (48000, 120, 0), 48000 * 2, 1.0, { 512 });
    CHECK (s == Steps { { 0, 0 }, { 24000, 1 }, { 48000, 2 }, { 72000, 3 } });
    // Boundary between samples (step 1 at sample 23999.5): fires at 24000, exactly once,
    // including when a block starts at 24000 (it lies half a sample before that block).
    // Step 0 lies half a sample before the first block and, by the same rule, fires at sample 0.
    for (int size : { 24000, 12000, 1, 37 })
        CHECK (run (48000, steadyHost (48000, 120, 0.5 / 24000.0), 48000, 1.0, { size }) == Steps { { 0, 0 }, { 24000, 1 } });
}

TEST_CASE ("Tempo changes and loop jumps: no step lost or duplicated", "[clock]")
{
    const double sr = 48000;
    const std::int64_t change = 2048 * 30; // block boundary for every fixed pattern
    // Tempo 120 -> 150 at `change`, PPQ continuous.
    Timeline tempo = [=] (std::int64_t n) {
        HostClock::Transport t;
        t.hasTempo = t.hasPosition = t.playing = true;
        const double r1 = 120.0 / (60 * sr), r2 = 150.0 / (60 * sr);
        t.bpm = n < change ? 120.0 : 150.0;
        t.ppq = n < change ? n * r1 : change * r1 + (n - change) * r2;
        return t;
    };
    const auto base = run (sr, tempo, sr * 10, 0.5, { 2048 });
    for (std::size_t i = 1; i < base.size(); ++i)
        CHECK (base[i].second == base[i - 1].second + 1); // consecutive, none lost or repeated
    for (int size : { 32, 64, 128, 256, 512, 1024 })
        CHECK (run (sr, tempo, sr * 10, 0.5, { size }) == base);
    CHECK (base.back().first > change);

    // Loop: at `change` the host jumps back to PPQ 4 (bar 2) and plays on.
    Timeline loop = [=] (std::int64_t n) {
        auto t = steadyHost (sr, 120, 0) (n);
        if (n >= change)
            t.ppq = 4.0 + (n - change) * 120.0 / (60 * sr);
        return t;
    };
    const auto looped = run (sr, loop, change + 48000, 1.0, { 2048 });
    int fourAtJump = 0;
    for (const auto& [at, k] : looped)
        if (k == 4 && at == change)
            ++fourAtJump;
    CHECK (fourAtJump == 1); // the loop start fires immediately, once
    for (int size : { 32, 256, 1024 })
        CHECK (run (sr, loop, change + 48000, 1.0, { size }) == looped);
}

TEST_CASE ("Stopped host: internal clock free-runs from the last position, then re-follows", "[clock]")
{
    HostClock c;
    c.prepare (48000);
    HostClock::Transport t;
    t.hasTempo = t.hasPosition = t.playing = true;
    t.bpm = 120;
    t.ppq = 10.0;
    c.beginBlock (t, 480);
    CHECK (c.isFollowingHost());
    CHECK (c.ppqAt (480) == Catch::Approx (10.02));

    t.playing = false; // host stopped: its PPQ is ignored, the clock keeps going
    t.ppq = 0.0;
    c.beginBlock (t, 480);
    CHECK_FALSE (c.isFollowingHost());
    CHECK (c.ppqAt (0) == Catch::Approx (10.02));
    c.beginBlock (t, 480);
    CHECK (c.ppqAt (0) == Catch::Approx (10.04));

    t.playing = true; // host starts again: jump to its position
    t.ppq = 64.0;
    c.beginBlock (t, 480);
    CHECK (c.ppqAt (0) == 64.0);

    // No transport info at all: default tempo, free-running.
    HostClock d;
    d.prepare (48000);
    d.beginBlock ({}, 24000);
    CHECK (d.getBpm() == HostClock::kDefaultBpm);
    CHECK (d.ppqAt (24000) == Catch::Approx (1.0));
}

TEST_CASE ("Tempo is clamped to the hardware range and bad values are ignored", "[clock]")
{
    HostClock c;
    c.prepare (48000);
    HostClock::Transport t;
    t.hasTempo = true;
    t.bpm = 300;
    c.beginBlock (t, 64);
    CHECK (c.getBpm() == 250.0);
    t.bpm = 10;
    c.beginBlock (t, 64);
    CHECK (c.getBpm() == 30.0);
    t.bpm = 90;
    c.beginBlock (t, 64);
    t.bpm = NAN;
    c.beginBlock (t, 64);
    CHECK (c.getBpm() == 90.0);
    t.bpm = 0;
    c.beginBlock (t, 64);
    CHECK (c.getBpm() == 90.0);
    // Non-finite host position: free-run instead of following.
    t.hasPosition = t.playing = true;
    t.ppq = INFINITY;
    c.beginBlock (t, 64);
    CHECK_FALSE (c.isFollowingHost());
    CHECK (std::isfinite (c.ppqAt (63)));
    int calls = 0;
    c.forEachStep (0.0, [&] (int, std::int64_t) { ++calls; });
    c.forEachStep (-1.0, [&] (int, std::int64_t) { ++calls; });
    CHECK (calls == 0);
}

TEST_CASE ("Phase follows PPQ for synced modulation", "[clock]")
{
    HostClock c;
    c.prepare (48000);
    HostClock::Transport t;
    t.hasTempo = t.hasPosition = t.playing = true;
    t.bpm = 120;
    t.ppq = 3.25;
    c.beginBlock (t, 48000);
    CHECK (c.phaseAt (0, 1.0) == Catch::Approx (0.25));
    CHECK (c.phaseAt (0, 4.0) == Catch::Approx (3.25 / 4.0));
    CHECK (c.phaseAt (12000, 1.0) == Catch::Approx (0.75)); // 12000 samples = half a beat
    t.ppq = -0.25;
    c.beginBlock (t, 64);
    CHECK (c.phaseAt (0, 1.0) == Catch::Approx (0.75)); // pre-roll wraps into 0..1
}
