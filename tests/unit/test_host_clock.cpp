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
    HostClock::StepTracker tracker;
    tracker.stepPpq = stepPpq;
    Steps out;
    std::int64_t n = 0;
    std::size_t b = 0;
    while (n < total)
    {
        const int len = (int) std::min<std::int64_t> (blockSizes[b++ % blockSizes.size()], total - n);
        clock.beginBlock (host (n), len);
        clock.forEachStep (tracker, [&] (int offset, std::int64_t k) {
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
        { 48000, 120, 0.1, 1.0 / 72000.0 }, // 3 steps per sample (step < 1 sample)
    };
    for (const auto& c : cases)
    {
        INFO ("sr " << c.sr << " bpm " << c.bpm << " ppq0 " << c.ppq0 << " step " << c.step);
        // At least 20 s and at least 6 steps (30 BPM whole notes are 8 s apart).
        const double seconds = c.step < 1e-3 ? 1.0 : std::max (20.0, 6.0 * c.step * 60.0 / c.bpm);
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
    // Exact sequence around the jump (change = sample 61440 = PPQ 2.56): step 2 at
    // 48000, then the loop start 4 at the jump. Nothing else may fire at the jump.
    Steps aroundJump;
    for (const auto& st : looped)
        if (st.first >= 24000 && st.first <= change + 24000)
            aroundJump.push_back (st);
    CHECK (aroundJump == Steps { { 24000, 1 }, { 48000, 2 }, { change, 4 }, { change + 24000, 5 } });

    // Forward seek: from PPQ ~2.5 to 1000. Steps in between are skipped, not flushed.
    Timeline seek = [=] (std::int64_t n) {
        auto t = steadyHost (sr, 120, 0) (n);
        if (n >= change)
            t.ppq = 1000.0 + (n - change) * 120.0 / (60 * sr);
        return t;
    };
    Steps afterSeek;
    for (const auto& st : run (sr, seek, change + 30000, 1.0, { 2048 }))
        if (st.first >= change)
            afterSeek.push_back (st);
    CHECK (afterSeek == Steps { { change, 1000 }, { change + 24000, 1001 } });
    for (int size : { 32, 256, 1024 })
        CHECK (run (sr, loop, change + 48000, 1.0, { size }) == looped);
}

TEST_CASE ("Smooth tempo ramps: every step exactly once, in order", "[clock]")
{
    // Host ramps tempo continuously and reports one tempo per block (its value at the
    // block start); its PPQ is the exact integral, so each block start differs from
    // the clock's own extrapolation. Ramps 30 <-> 250 BPM over 60 s, sixteenths.
    const double sr = 48000, T = 60;
    for (double b0 : { 30.0, 250.0 })
    {
        const double b1 = b0 == 30.0 ? 250.0 : 30.0, a = (b1 - b0) / T;
        Timeline ramp = [=] (std::int64_t n) {
            const double t = n / sr;
            HostClock::Transport x;
            x.hasTempo = x.hasPosition = x.playing = true;
            x.bpm = t < T ? b0 + a * t : b1;
            x.ppq = t < T ? (b0 * t + 0.5 * a * t * t) / 60 : (b0 * T + 0.5 * a * T * T) / 60 + (t - T) * b1 / 60;
            return x;
        };
        const double expectedLast = (b0 * T + 0.5 * a * T * T) / 60 * 16; // sixteenths in 60 s
        for (int size : { 32, 512, 2048, 4096, 8192, 37 })
        {
            INFO ("ramp from " << b0 << " block " << size);
            const auto s = run (sr, ramp, (std::int64_t) (sr * T), 1.0 / 16, { size });
            REQUIRE_FALSE (s.empty());
            CHECK (s.front().second == 0);
            bool consecutive = true, ordered = true;
            for (std::size_t i = 1; i < s.size(); ++i)
            {
                consecutive = consecutive && s[i].second == s[i - 1].second + 1;
                ordered = ordered && s[i].first >= s[i - 1].first;
            }
            CHECK (consecutive); // none lost, none repeated
            CHECK (ordered);
            CHECK (std::abs ((double) s.back().second - expectedLast) <= 1.0);
        }
    }
}

TEST_CASE ("A consumer that skips a block restarts cleanly", "[clock]")
{
    HostClock c;
    c.prepare (48000);
    HostClock::Transport t;
    t.hasTempo = t.hasPosition = t.playing = true;
    t.bpm = 120;
    HostClock::StepTracker tr;
    tr.stepPpq = 1.0;
    std::vector<std::int64_t> ks;
    auto block = [&] (std::int64_t startSample, bool query) {
        t.ppq = startSample / 24000.0;
        c.beginBlock (t, 12000);
        if (query)
            c.forEachStep (tr, [&] (int, std::int64_t k) { ks.push_back (k); });
    };
    block (0, true);         // k 0
    block (12000, true);     // -
    block (24000, false);    // k 1 happens here but the consumer is not listening
    block (36000, true);     // must not replay k 1 late: the tracker missed a block
    block (48000, true);     // k 2
    CHECK (ks == std::vector<std::int64_t> { 0, 2 });
}

TEST_CASE ("Changing step size during playback: no burst, no stall", "[clock]")
{
    // 120 BPM, 48 kHz, blocks of 512. Switch the step at sample 24576 (PPQ 1.024).
    const double sr = 48000;
    const std::int64_t at = 512 * 48;
    for (auto [from, to] : { std::pair { 0.25, 1.0 / 16 }, std::pair { 1.0 / 16, 0.25 }, std::pair { 1.0, 1.0 / 3 } })
    {
        INFO ("step " << from << " -> " << to);
        HostClock c;
        c.prepare (sr);
        HostClock::StepTracker tr;
        Steps got;
        for (std::int64_t n = 0; n < sr * 4; n += 512)
        {
            c.beginBlock (steadyHost (sr, 120, 0) (n), 512);
            tr.stepPpq = n < at ? from : to;
            c.forEachStep (tr, [&] (int off, std::int64_t k) { got.emplace_back (n + off, k); });
        }
        // After the switch: exactly the boundaries of the new step, as if it had always been used.
        Steps after, expected;
        for (const auto& st : got)
            if (st.first >= at)
                after.push_back (st);
        for (const auto& st : reference (sr, 120, 0, (std::int64_t) (sr * 4), to))
            if (st.first >= at)
                expected.push_back (st);
        CHECK (after == expected);
    }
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

    t.playing = false; // stopped again: free-runs on from the host's last position (#202)
    c.beginBlock (t, 480);
    CHECK (c.ppqAt (0) == Catch::Approx (64.02));
    c.beginBlock (t, 480);
    CHECK (c.ppqAt (0) == Catch::Approx (64.04));

    // No transport info at all: default tempo, free-running.
    HostClock d;
    d.prepare (48000);
    d.beginBlock ({}, 24000);
    CHECK (d.getBpm() == HostClock::kDefaultBpm);
    CHECK (d.ppqAt (24000) == Catch::Approx (1.0));
}

TEST_CASE ("Free-running for an hour: no drift, every block size matches its exact long-double grid (#202)", "[clock][free]")
{
    // The host plays one block from PPQ 3.3, then stops: the clock free-runs at
    // 137 BPM for 20 minutes, then at 91.3 BPM (a tempo change while stopped)
    // for 40 minutes, 44.1 kHz, sixteenths (4828.47 samples, non-integer). The
    // reference is long-double arithmetic from the first sample at the new
    // tempo. Before #202 the position accumulated per block: after an hour,
    // 1-sample blocks were half a sample late and boundaries moved by a sample
    // between block sizes.
    const double sr = 44100, b1 = 137.0, b2 = 91.3, ppq0 = 3.3, step = 0.25;
    const auto change = (std::int64_t) (sr * 1200), total = (std::int64_t) (sr * 3600);
    std::vector<std::vector<int>> patterns { { 1 }, { 37 }, { 1021 }, { 2048 } };
    std::mt19937 rng (202);
    std::vector<int> odd;
    for (int i = 0; i < 4001; ++i)
        odd.push_back (1 + 2 * (int) (rng() % 1024)); // odd sizes 1-2047, varying every block
    patterns.push_back (odd);
    for (const auto& pattern : patterns)
    {
        INFO ("block pattern starting " << pattern[0] << " (" << pattern.size() << " sizes)");
        HostClock clock;
        clock.prepare (sr);
        HostClock::StepTracker tracker;
        tracker.stepPpq = step;
        Steps got;
        std::int64_t n = 0, changedAt = -1;
        double worst = 0.0; // block-start position error, samples
        for (std::size_t b = 0; n < total; ++b)
        {
            const int len = (int) std::min<std::int64_t> (pattern[b % pattern.size()], total - n);
            HostClock::Transport t;
            t.hasTempo = true;
            t.bpm = n < change ? b1 : b2;
            t.hasPosition = true;
            t.ppq = n == 0 ? ppq0 : 0.0; // ignored while stopped
            t.playing = n == 0;
            if (n >= change && changedAt < 0)
                changedAt = n; // the first block that reports the new tempo
            clock.beginBlock (t, len);
            const long double exact = changedAt < 0
                                          ? ppq0 + (long double) n * b1 / (60.0L * sr)
                                          : ppq0 + (long double) changedAt * b1 / (60.0L * sr) + (long double) (n - changedAt) * b2 / (60.0L * sr);
            worst = std::max (worst, (double) std::fabs ((long double) clock.ppqAt (0) - exact) * 60.0 * sr / clock.getBpm());
            clock.forEachStep (tracker, [&] (int offset, std::int64_t k) { got.emplace_back (n + offset, k); });
            n += len;
        }
        CHECK (worst < 1e-6);
        // Reference: 137 BPM up to changedAt, then 91.3 BPM from that position.
        const long double r1 = b1 / (60.0L * sr), r2 = b2 / (60.0L * sr);
        const long double ppqC = ppq0 + changedAt * r1;
        Steps ref;
        for (auto k = (std::int64_t) std::ceil ((ppq0 - 1.0) / step);; ++k)
        {
            const long double pos = (long double) k * step;
            const long double exact = pos < ppqC ? (pos - ppq0) / r1 : changedAt + (pos - ppqC) / r2;
            const auto s = (std::int64_t) std::ceil (exact - 1e-6L);
            if (s < 0)
                continue;
            if (s >= total)
                break;
            ref.emplace_back (s, k);
        }
        REQUIRE (ref.size() == 25568); // 20 min x 137 x 4 + 40 min x 91.3 x 4
        CHECK (got == ref);
    }
}

TEST_CASE ("prepare() at a new sample rate forgets the free-running position (#202)", "[clock][free]")
{
    HostClock c;
    c.prepare (48000);
    HostClock::Transport t; // stopped, no position: free-running at 120 BPM
    t.hasTempo = true;
    t.bpm = 120;
    for (int i = 0; i < 10; ++i)
        c.beginBlock (t, 480);
    REQUIRE (c.ppqAt (0) == Catch::Approx (0.18)); // 9 x 480 samples at 48 kHz
    c.prepare (96000);
    c.beginBlock (t, 480);
    CHECK (c.ppqAt (0) == 0.0);
    c.beginBlock (t, 480);
    CHECK (c.ppqAt (0) == Catch::Approx (0.01)); // 480 samples at 96 kHz, 120 BPM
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
    for (double bad : { 0.0, -1.0, (double) NAN, (double) INFINITY, 1e-12 })
    {
        HostClock::StepTracker tr;
        tr.stepPpq = bad;
        c.forEachStep (tr, [&] (int, std::int64_t) { ++calls; });
        CHECK_FALSE (tr.valid);
    }
    CHECK (calls == 0); // tiny steps (< 1/64 sample) would stall the audio thread: refused
    // A position too large to index steps reports nothing instead of overflowing.
    t.ppq = 1e300;
    c.beginBlock (t, 64);
    HostClock::StepTracker big;
    big.stepPpq = 1.0;
    t.ppq = 1e18;
    t.playing = true;
    c.beginBlock (t, 64);
    c.forEachStep (big, [&] (int, std::int64_t) { ++calls; });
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

TEST_CASE ("Internal BPM: the tempo while the host reports none; a host tempo wins (#202 item 2)", "[clock][bpm]")
{
    HostClock c;
    c.prepare (48000);
    CHECK (c.getInternalBpm() == 0.0); // none set: the last known tempo stays, as before #202
    HostClock::Transport none;          // no tempo, no position
    c.beginBlock (none, 480);
    CHECK (c.getBpm() == HostClock::kDefaultBpm);

    c.setInternalBpm (90.0);
    CHECK (c.getBpm() == HostClock::kDefaultBpm); // from the next block
    c.beginBlock (none, 480);
    CHECK (c.getBpm() == 90.0);

    // A host tempo wins, playing or stopped, and the internal one comes back without it.
    HostClock::Transport host;
    host.hasTempo = true;
    host.bpm = 140.0;
    c.beginBlock (host, 480);
    CHECK (c.getBpm() == 140.0);
    host.playing = host.hasPosition = true;
    host.ppq = 8.0;
    c.beginBlock (host, 480);
    CHECK (c.getBpm() == 140.0);
    CHECK (c.isFollowingHost());
    c.beginBlock (none, 480);
    CHECK (c.getBpm() == 90.0);
    // A reported but unusable host tempo counts as none.
    host.bpm = NAN;
    host.playing = false;
    c.beginBlock (host, 480);
    CHECK (c.getBpm() == 90.0);

    // Clamped to 30-250; 0 or a non-finite value keeps the last tempo.
    c.setInternalBpm (300.0);
    c.beginBlock (none, 480);
    CHECK (c.getBpm() == 250.0);
    c.setInternalBpm (5.0);
    c.beginBlock (none, 480);
    CHECK (c.getBpm() == 30.0);
    c.setInternalBpm (0.0);
    c.beginBlock (none, 480);
    CHECK (c.getBpm() == 30.0);
    c.setInternalBpm (INFINITY);
    c.beginBlock (none, 480);
    CHECK (c.getBpm() == 30.0);

    // reset() / prepare() forget the clock state, not the setting.
    c.setInternalBpm (75.0);
    c.prepare (44100);
    CHECK (c.getInternalBpm() == 75.0);
    c.beginBlock (none, 441);
    CHECK (c.getBpm() == 75.0);
}

TEST_CASE ("Internal BPM changes re-anchor the free-running position at the block start (#202 item 2)", "[clock][bpm][free]")
{
    // Free-running at 120, then the internal tempo changes to 97 while
    // stopped: the position continues from where the last block ended, then
    // counts samples at 97, exactly like a host tempo change (#257).
    const double sr = 48000;
    HostClock c;
    c.prepare (sr);
    c.setInternalBpm (120.0);
    HostClock::Transport none;
    std::int64_t n = 0;
    for (int b = 0; b < 50; ++b, n += 333)
        c.beginBlock (none, 333);
    const double at = (double) n * 120.0 / (60.0 * sr); // where the 120 BPM run is heading
    c.setInternalBpm (97.0);
    c.beginBlock (none, 1000);
    CHECK (c.ppqAt (0) == Catch::Approx (at).margin (1e-12));
    CHECK (c.ppqAt (1000) == Catch::Approx (at + 1000.0 * 97.0 / (60.0 * sr)).margin (1e-12));
    // From the anchor, nothing accumulates: after 10 000 odd blocks the position is
    // anchor + samples * rate to within double rounding.
    std::int64_t since = 1000;
    for (int b = 0; b < 10000; ++b)
    {
        const int len = 1 + (b * 7919) % 997;
        c.beginBlock (none, len);
        CHECK (std::fabs (c.ppqAt (0) - (at + (double) since * 97.0 / (60.0 * sr))) < 1e-9);
        since += len;
    }
    // The arpeggiator's sixteenth grid follows the new tempo: a step every 60 / 97 / 4 s.
    HostClock::StepTracker tr;
    tr.stepPpq = 0.25;
    std::vector<std::int64_t> steps;
    std::int64_t pos = 0;
    for (int b = 0; b < 1000; ++b, pos += 256) // 5.3 s: about 34 steps
    {
        c.beginBlock (none, 256);
        c.forEachStep (tr, [&] (int off, std::int64_t) { steps.push_back (pos + off); });
    }
    REQUIRE (steps.size() > 10);
    const double spacing = 0.25 * 60.0 * sr / 97.0;
    for (std::size_t i = 1; i < steps.size(); ++i)
        CHECK (std::fabs ((double) (steps[i] - steps[i - 1]) - spacing) <= 1.0);
}
