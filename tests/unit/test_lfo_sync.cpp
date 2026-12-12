// Tests for LFO clock sync (NOC-MOD-LFO-001 sync, issue #27).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "dsp/params/HardwareMapping.h"
#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

namespace
{
constexpr double kSr = 48000.0;
constexpr double kRate = 120.0 / (60.0 * kSr); // quarter notes per sample at 120 BPM

SynthParams syncedParams (double periodPpq, int shape = 0)
{
    SynthParams p;
    p.lfo.sync = true;
    p.lfo.syncPeriodPpq = periodPpq;
    p.lfo.shape = shape;
    return p;
}

double frac (double x) { return x - std::floor (x); }
} // namespace

TEST_CASE ("Sync divisions: Freq knob selects slow-to-fast divisions over equal ranges", "[lfosync]")
{
    CHECK (hw::lfoSyncPeriodPpq (0) == 32.0);    // 8 bars
    CHECK (hw::lfoSyncPeriodPpq (254) == 0.0625); // 1/64
    CHECK (hw::kLfoSyncDivisionCount == 19);
    int previous = -1, changes = 0;
    double previousPeriod = 1e9;
    for (int v = 0; v <= 254; ++v)
    {
        const int i = hw::lfoSyncIndex ((float) v);
        CHECK (i >= previous); // monotonic
        changes += i != previous ? 1 : 0;
        previous = i;
        CHECK (hw::lfoSyncPeriodPpq ((float) v) <= previousPeriod); // never slower when turned up
        previousPeriod = hw::lfoSyncPeriodPpq ((float) v);
    }
    CHECK (changes == hw::kLfoSyncDivisionCount); // every division reachable
    // equal ranges: each division covers 13 or 14 of the 255 knob values
    std::vector<int> width (hw::kLfoSyncDivisionCount, 0);
    for (int v = 0; v <= 254; ++v)
        ++width[(size_t) hw::lfoSyncIndex ((float) v)];
    for (int w : width)
        CHECK ((w == 13 || w == 14));
    for (int i = 1; i < hw::kLfoSyncDivisionCount; ++i)
        CHECK (hw::kLfoSyncDivisions[i] < hw::kLfoSyncDivisions[i - 1]); // strictly faster
    // Exact knob ranges (documented in MODULATION_MODEL.md).
    CHECK (hw::lfoSyncIndex (13) == 0);
    CHECK (hw::lfoSyncIndex (14) == 1);
    CHECK (hw::lfoSyncIndex (107) == 7);
    CHECK (hw::lfoSyncIndex (108) == 8); // quarter notes 108-120
    CHECK (hw::lfoSyncPeriodPpq (108) == 1.0);
    CHECK (hw::lfoSyncIndex (241) == 17);
    CHECK (hw::lfoSyncIndex (242) == 18);
}

TEST_CASE ("Synced LFO phase follows the musical position for any render split", "[lfosync]")
{
    for (double period : { 1.0, 0.75, 4.0, 1.0 / 6.0 })
        for (int chunk : { 1, 32, 37, 512, 2048 })
        {
            INFO ("period " << period << " chunk " << chunk);
            SynthEngine e;
            e.prepare (kSr, 4096);
            e.setParams (syncedParams (period));
            std::vector<float> l (4096), r (4096);
            const double ppq0 = 7.3;
            std::int64_t done = 0;
            bool ok = true;
            while (done < 48000)
            {
                const int n = (int) std::min<std::int64_t> (chunk, 48000 - done);
                e.setTransport (ppq0 + done * kRate, kRate);
                e.render (l.data(), r.data(), n);
                done += n;
                // phase of the last rendered sample
                const double expected = frac ((ppq0 + (done - 1) * kRate) / period);
                ok = ok && std::abs (e.getLfoPhase() - expected) < 1e-9;
            }
            CHECK (ok);
        }
}

TEST_CASE ("Synced LFO ignores the free rate and key reset; follows host jumps", "[lfosync]")
{
    SynthEngine e;
    e.prepare (kSr, 512);
    auto p = syncedParams (1.0);
    p.lfo.rateHz = 400.0f; // would be audible-rate if it were used
    e.setParams (p);
    std::vector<float> l (512), r (512);
    e.setTransport (0.25, kRate);
    e.render (l.data(), r.data(), 100);
    CHECK (e.getLfoPhase() == Catch::Approx (frac (0.25 + 99 * kRate)));
    e.noteOn (60, 1.0f); // no other notes held: would reset a free LFO
    e.setTransport (0.25 + 100 * kRate, kRate);
    e.render (l.data(), r.data(), 1);
    CHECK (e.getLfoPhase() == Catch::Approx (frac (0.25 + 100 * kRate)).margin (1e-12));
    // Host loops back to PPQ 0: the LFO follows immediately.
    e.setTransport (0.0, kRate);
    e.render (l.data(), r.data(), 1);
    CHECK (e.getLfoPhase() == 0.0);

    // Without sync the same note does reset the LFO (regression guard).
    SynthEngine f;
    f.prepare (kSr, 512);
    SynthParams free;
    free.lfo.rateHz = 3.0f;
    f.setParams (free);
    f.render (l.data(), r.data(), 300);
    REQUIRE (f.getLfoPhase() > 0.01);
    f.noteOn (60, 1.0f);
    CHECK (f.getLfoPhase() == 0.0);
}

TEST_CASE ("Synced random shape: one value per clock cycle, not redrawn by key presses", "[lfosync]")
{
    SynthEngine e;
    e.prepare (kSr, 64);
    e.setParams (syncedParams (0.25, 4)); // random, sixteenths: 6000 samples per cycle at 120 BPM
    std::vector<float> l (64), r (64);
    std::vector<float> perSample;
    for (int i = 0; i < 4 * 6000; ++i)
    {
        e.setTransport (i * kRate, kRate);
        e.render (l.data(), r.data(), 1);
        perSample.push_back (e.getLfoValue());
        if (i == 9000)
            e.noteOn (60, 1.0f); // mid-cycle, no notes held: must not redraw while synced
    }
    for (int cyc = 0; cyc < 4; ++cyc)
    {
        INFO ("cycle " << cyc);
        const float v = perSample[(size_t) (cyc * 6000)];
        bool constant = true;
        for (int i = cyc * 6000; i < (cyc + 1) * 6000; ++i)
            constant = constant && perSample[(size_t) i] == v;
        CHECK (constant);
        if (cyc > 0)
            CHECK (v != perSample[(size_t) ((cyc - 1) * 6000)]); // fresh value each cycle
    }

    // A small backward correction inside the cycle (host tempo ramp) keeps the value;
    // a jump into another cycle (loop) draws a new one.
    SynthEngine g;
    g.prepare (kSr, 512);
    g.setParams (syncedParams (4.0, 4));
    std::vector<float> gl (512), gr (512);
    g.setTransport (1.0, kRate);
    g.render (gl.data(), gr.data(), 512);
    const float inCycle = g.getLfoValue();
    g.setTransport (1.0 + 507 * kRate, kRate); // 5 samples behind the prediction
    g.render (gl.data(), gr.data(), 512);
    CHECK (g.getLfoValue() == inCycle);
    g.setTransport (1.0 + 0.5 * kRate, kRate); // still cycle 0, further back
    g.render (gl.data(), gr.data(), 1);
    CHECK (g.getLfoValue() == inCycle);
    g.setTransport (5.0, kRate); // next cycle
    g.render (gl.data(), gr.data(), 1);
    const float next = g.getLfoValue();
    CHECK (next != inCycle);
    g.setTransport (1.0, kRate); // loop back into cycle 0: new value, not the old one
    g.render (gl.data(), gr.data(), 1);
    CHECK (g.getLfoValue() != next);

    // Free-running (not synced): the same key press redraws immediately (key reset).
    SynthEngine f;
    f.prepare (kSr, 64);
    SynthParams free;
    free.lfo.shape = 4;
    free.lfo.rateHz = 0.1f; // one value for 10 s
    f.setParams (free);
    f.render (l.data(), r.data(), 64);
    const float before = f.getLfoValue();
    f.noteOn (60, 1.0f);
    f.render (l.data(), r.data(), 1);
    CHECK (f.getLfoValue() != before);
}

TEST_CASE ("Without a host position the synced LFO runs at 120 BPM", "[lfosync]")
{
    SynthEngine e;
    e.prepare (kSr, 24000);
    e.setParams (syncedParams (1.0));
    std::vector<float> l (24000), r (24000);
    e.render (l.data(), r.data(), 12000); // half a beat at 120 BPM
    CHECK (e.getLfoPhase() == Catch::Approx (11999 * kRate));
    e.render (l.data(), r.data(), 12000); // continues
    CHECK (e.getLfoPhase() == Catch::Approx (frac (23999 * kRate)));
    // Invalid transport values are ignored: the clock keeps its own position and rate.
    e.setTransport (0.3, kRate);
    e.setTransport (NAN, kRate);
    e.render (l.data(), r.data(), 1);
    CHECK (e.getLfoPhase() == Catch::Approx (0.3).margin (1e-9));
    e.setTransport (5.0, -1.0);
    e.setTransport (INFINITY, kRate);
    e.render (l.data(), r.data(), 1);
    CHECK (e.getLfoPhase() == Catch::Approx (0.3 + kRate).margin (1e-9));
}
