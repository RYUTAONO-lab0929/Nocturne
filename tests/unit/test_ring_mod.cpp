// Tests for the ring modulator (NOC-FX-RING).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <complex>
#include <vector>

#include "dsp/effects/Effects.h"

using namespace nocturne::dsp::fx;

namespace
{
constexpr double kSr = 48000.0;
constexpr double kPiD = 3.141592653589793;

SlotParams params (float p1, float p2, bool sync = false, Type t = Type::ringMod)
{
    SlotParams p;
    p.type = t;
    p.mix = 1.0f;
    p.param1 = p1;
    p.param2 = p2;
    p.sync = sync;
    return p;
}

Clock held (int note)
{
    Clock c;
    c.lowestNote = note;
    return c;
}

/** Param 1 that gives a free carrier of `hz` (as a float: carriers then
    match to ~1e-7 relative, hence the 1e-6 tolerances below). */
float p1ForHz (double hz) { return (float) (std::log (hz / 10.0) / std::log (500.0)); }

/** Runs 1 s of a 0.5-amplitude sine at f through fx (after 0.1 s settling)
    and returns the amplitude spectrum function of the left channel. */
std::vector<float> run (Processor& fx, const SlotParams& p, double f, const Clock& c = {}, bool right = false)
{
    fx.prepare (kSr, 480);
    const int n = 52800;
    std::vector<float> l ((size_t) n), r ((size_t) n);
    for (int i = 0; i < n; ++i)
        l[(size_t) i] = r[(size_t) i] = static_cast<float> (0.5 * std::sin (2.0 * kPiD * f * i / kSr));
    for (int s = 0; s < n; s += 480)
        fx.process (l.data() + s, r.data() + s, std::min (480, n - s), p, c);
    const auto& v = right ? r : l;
    return { v.begin() + 4800, v.end() }; // the last 1 s
}

double amplitudeAt (const std::vector<float>& y, double f)
{
    std::complex<double> s = 0.0;
    for (size_t i = 0; i < y.size(); ++i)
        s += (double) y[i] * std::polar (1.0, -2.0 * kPiD * f * (double) i / kSr);
    return 2.0 * std::abs (s) / (double) y.size();
}
} // namespace

TEST_CASE ("Ring mod curves: free 10 Hz .. 5 kHz, tracked note +/-2 octaves, tracking switch", "[fx][ring]")
{
    CHECK (RingModulator::freeHz (0.0f) == Catch::Approx (10.0));
    CHECK (RingModulator::freeHz (1.0f) == Catch::Approx (5000.0));
    CHECK (RingModulator::freeHz (0.5f) == Catch::Approx (10.0 * std::sqrt (500.0)));
    CHECK (RingModulator::freeHz (NAN) == Catch::Approx (10.0));
    CHECK (RingModulator::noteHz (69) == Catch::Approx (440.0));
    CHECK (RingModulator::noteHz (57) == Catch::Approx (220.0));
    CHECK (RingModulator::trackedHz (69, 0.5f) == Catch::Approx (440.0));
    CHECK (RingModulator::trackedHz (69, 1.0f) == Catch::Approx (1760.0));
    CHECK (RingModulator::trackedHz (69, 0.0f) == Catch::Approx (110.0));
    CHECK (RingModulator::trackedHz (69, 0.75f) == Catch::Approx (880.0));
    CHECK_FALSE (RingModulator::tracking (0.49f));
    CHECK (RingModulator::tracking (0.5f));
    CHECK_FALSE (RingModulator::tracking (NAN));
}

TEST_CASE ("Ring mod: a sine becomes the sum and difference tones only", "[fx][ring]")
{
    RingModulator rm;
    const auto y = run (rm, params (p1ForHz (300.0), 0.0f), 1000.0);
    CHECK (rm.carrierHz() == Catch::Approx (300.0).epsilon (1e-6));
    CHECK (amplitudeAt (y, 700.0) == Catch::Approx (0.25).margin (2e-3));  // 0.5 sin a sin b = 0.25 (cos(a-b) - cos(a+b))
    CHECK (amplitudeAt (y, 1300.0) == Catch::Approx (0.25).margin (2e-3));
    CHECK (amplitudeAt (y, 1000.0) < 1e-3); // the input frequency itself is gone
    CHECK (amplitudeAt (y, 300.0) < 1e-3);  // and so is the carrier (balanced)
}

TEST_CASE ("Distinct: every other shipped effect keeps the input frequency; the ring mod removes it", "[fx][ring][ddl][bbd][cho][ph][fl]")
{
    RingModulator rm;
    CHECK (amplitudeAt (run (rm, params (p1ForHz (300.0), 0.0f), 1000.0), 1000.0) < 1e-3);
    for (Type t : { Type::bbd, Type::ddl, Type::chorus, Type::phaser1, Type::phaser2, Type::phaser3, Type::flanger1, Type::flanger2 })
    {
        INFO ("type " << (int) t);
        auto fx = makeEffect (t);
        REQUIRE (fx != nullptr);
        // > 10x the ring mod's residue (PH1's resonance dips near 1 kHz: ~0.04 of 0.5)
        CHECK (amplitudeAt (run (*fx, params (0.3f, 0.0f, false, t), 1000.0), 1000.0) > 0.01);
    }
}

TEST_CASE ("Ring mod tracking: the carrier follows the lowest held note", "[fx][ring]")
{
    {
        RingModulator rm; // A3 = 220 Hz at unison: 1 kHz -> 780 and 1220 Hz
        const auto y = run (rm, params (0.5f, 1.0f), 1000.0, held (57));
        CHECK (rm.carrierHz() == Catch::Approx (220.0).epsilon (1e-6));
        CHECK (amplitudeAt (y, 780.0) == Catch::Approx (0.25).margin (2e-3));
        CHECK (amplitudeAt (y, 1220.0) == Catch::Approx (0.25).margin (2e-3));
    }
    {
        RingModulator rm; // Param 1 at 0.75: one octave up
        run (rm, params (0.75f, 1.0f), 1000.0, held (57));
        CHECK (rm.carrierHz() == Catch::Approx (440.0).epsilon (1e-6));
    }
    {
        RingModulator rm; // tracking off: the held note is ignored
        run (rm, params (p1ForHz (300.0), 0.0f), 1000.0, held (57));
        CHECK (rm.carrierHz() == Catch::Approx (300.0).epsilon (1e-6));
    }
    {
        RingModulator rm; // tracking is capped at 5 kHz (note 127 two octaves up would be ~50 kHz)
        run (rm, params (1.0f, 1.0f), 1000.0, held (127));
        CHECK (rm.carrierHz() == Catch::Approx (5000.0).epsilon (1e-6));
    }
    {
        RingModulator rm; // a note number outside MIDI is ignored: free frequency
        run (rm, params (p1ForHz (300.0), 1.0f), 1000.0, held (999));
        CHECK (rm.carrierHz() == Catch::Approx (300.0).epsilon (1e-6));
    }
    {
        RingModulator rm; // tracking on but no note yet: free frequency
        run (rm, params (p1ForHz (300.0), 1.0f), 1000.0, held (-1));
        CHECK (rm.carrierHz() == Catch::Approx (300.0).epsilon (1e-6));
    }
    {
        // After the note is released the last tracked frequency stays (tails do not jump)
        RingModulator rm;
        rm.prepare (kSr, 480);
        std::vector<float> l (480, 0.0f), r (480, 0.0f);
        for (int b = 0; b < 20; ++b)
            rm.process (l.data(), r.data(), 480, params (0.5f, 1.0f), held (45));
        for (int b = 0; b < 20; ++b)
            rm.process (l.data(), r.data(), 480, params (0.5f, 1.0f), held (-1));
        CHECK (rm.carrierHz() == Catch::Approx (110.0).epsilon (1e-6));
        // the held note is remembered while tracking is off too: on(45), off(60), on again -> 60
        rm.process (l.data(), r.data(), 480, params (0.5f, 0.0f), held (60));
        rm.process (l.data(), r.data(), 480, params (0.5f, 0.0f), held (-1));
        for (int b = 0; b < 20; ++b)
            rm.process (l.data(), r.data(), 480, params (0.5f, 1.0f), held (-1));
        CHECK (rm.carrierHz() == Catch::Approx (RingModulator::noteHz (60)).epsilon (1e-6));
        // ... and a reset forgets it
        rm.reset();
        rm.process (l.data(), r.data(), 480, params (p1ForHz (300.0), 1.0f), held (-1));
        CHECK (rm.carrierHz() == Catch::Approx (300.0).epsilon (1e-6));
    }
}

TEST_CASE ("Ring mod carrier glides (~10 ms), starts at its target after a reset", "[fx][ring]")
{
    RingModulator rm;
    rm.prepare (kSr, 480);
    std::vector<float> l (480, 0.0f), r (480, 0.0f);
    rm.process (l.data(), r.data(), 480, params (p1ForHz (100.0), 0.0f), {});
    CHECK (rm.carrierHz() == Catch::Approx (100.0).epsilon (1e-6)); // primed: no glide from nowhere
    rm.process (l.data(), r.data(), 480, params (p1ForHz (1600.0), 0.0f), {});
    // log2 glide: after 480 samples (1 - e^-1) of the 4 octaves
    const double expected = 100.0 * std::exp2 (4.0 * (1.0 - std::exp (-480.0 / (0.010 * kSr))));
    CHECK (rm.carrierHz() == Catch::Approx (expected).epsilon (1e-6));
    rm.reset();
    CHECK (rm.carrierPhase() == 0.0);
    rm.process (l.data(), r.data(), 1, params (p1ForHz (1600.0), 0.0f), {});
    CHECK (rm.carrierHz() == Catch::Approx (1600.0).epsilon (1e-6));
}

TEST_CASE ("Ring mod: one carrier for both channels, channels independent, block-size invariant", "[fx][ring]")
{
    RingModulator a, b;
    const auto yl = run (a, params (0.6f, 0.0f), 777.0);
    const auto yr = run (b, params (0.6f, 0.0f), 777.0, {}, true);
    CHECK (yl == yr);

    RingModulator rm;
    rm.prepare (kSr, 512);
    std::vector<float> l (512, 0.0f), r (512, 0.0f);
    for (int i = 0; i < 512; ++i)
        l[(size_t) i] = 0.7f;
    rm.process (l.data(), r.data(), 512, params (0.6f, 0.0f), {});
    for (float x : r)
        CHECK (x == 0.0f);

    RingModulator big, small;
    big.prepare (kSr, 960);
    small.prepare (kSr, 960);
    std::vector<float> l1 (960), r1 (960);
    for (int i = 0; i < 960; ++i)
        l1[(size_t) i] = r1[(size_t) i] = static_cast<float> (0.5 * std::sin (2.0 * kPiD * 440.0 * i / kSr));
    auto l2 = l1, r2 = r1;
    std::vector<float> z (480, 0.0f), z2 (480, 0.0f);
    big.process (z.data(), z2.data(), 480, params (0.2f, 0.0f), {});
    for (int i = 0; i < 480; ++i)
        small.process (z.data() + i, z2.data() + i, 1, params (0.2f, 0.0f), {});
    big.process (l1.data(), r1.data(), 960, params (0.9f, 0.0f), {}); // a big jump: the glide runs per sample
    for (int i = 0; i < 960; ++i)
        small.process (l2.data() + i, r2.data() + i, 1, params (0.9f, 0.0f), {});
    CHECK (l1 == l2);
    CHECK (r1 == r2);
}

TEST_CASE ("Ring mod ignores Clock Sync; extremes finite and never louder than the input; silence stays silent", "[fx][ring]")
{
    RingModulator a, b;
    CHECK (run (a, params (0.6f, 0.0f, true), 500.0) == run (b, params (0.6f, 0.0f, false), 500.0));
    for (float p1 : { 0.0f, 1.0f })
        for (float p2 : { 0.0f, 1.0f })
            for (int note : { -1, 0, 127 })
            {
                RingModulator rm;
                rm.prepare (kSr, 256);
                unsigned seed = 21;
                bool ok = true;
                std::vector<float> l (256), r (256);
                for (int blk = 0; blk < 200; ++blk)
                {
                    for (int i = 0; i < 256; ++i)
                    {
                        seed = seed * 1664525u + 1013904223u;
                        l[(size_t) i] = r[(size_t) i] = (seed >> 31) ? 1.0f : -1.0f;
                    }
                    rm.process (l.data(), r.data(), 256, params (p1, p2), held (note));
                    for (size_t i = 0; i < 256; ++i)
                        ok = ok && std::isfinite (l[i]) && std::abs (l[i]) <= 1.0f && std::abs (r[i]) <= 1.0f;
                }
                CHECK (ok);
                CHECK (rm.carrierHz() <= 0.45 * kSr * (1.0 + 1e-12)); // clamped (log2/exp2 round trip)
            }
    RingModulator rm;
    rm.prepare (kSr, 64);
    std::vector<float> l (64, 0.5f), r (64, 0.5f);
    rm.process (l.data(), r.data(), 64, params (NAN, INFINITY), held (999));
    for (float x : l)
        CHECK (std::isfinite (x));
    std::vector<float> s (512, 0.0f), s2 (512, 0.0f);
    rm.process (s.data(), s2.data(), 512, params (0.7f, 0.0f), {});
    for (float x : s)
        CHECK (x == 0.0f);
}

TEST_CASE ("Ring mod output follows the gliding carrier sample by sample (DC in -> carrier out)", "[fx][ring]")
{
    // With DC 1.0 in, the output is the carrier itself; rebuild it independently.
    RingModulator rm;
    rm.prepare (kSr, 480);
    const float pA = p1ForHz (200.0), pB = p1ForHz (2000.0);
    std::vector<float> l (960, 1.0f), r (960, 1.0f);
    rm.process (l.data(), r.data(), 480, params (pA, 0.0f), {});
    rm.process (l.data() + 480, r.data() + 480, 480, params (pB, 0.0f), {});
    const double coeff = 1.0 - std::exp (-1.0 / (0.010 * kSr));
    const double tA = std::log2 (RingModulator::freeHz (pA)), tB = std::log2 (RingModulator::freeHz (pB));
    double logHz = tA, phase = 0.0, maxErr = 0.0;
    for (int i = 0; i < 960; ++i)
    {
        const double target = i < 480 ? tA : tB;
        logHz += coeff * (target - logHz);
        maxErr = std::max (maxErr, std::abs ((double) l[(size_t) i] - std::sin (2.0 * kPiD * phase)));
        phase += std::exp2 (logHz) / kSr;
        phase -= std::floor (phase);
    }
    CHECK (maxErr < 1e-5);
    CHECK (rm.carrierPhase() >= 0.0);
    CHECK (rm.carrierPhase() < 1.0); // wrapped
}

TEST_CASE ("Ring mod carrier stays in tune over 10 s (double-precision phase)", "[fx][ring]")
{
    RingModulator rm;
    rm.prepare (kSr, 4800);
    const float p1 = 0.77f;
    const double f = RingModulator::freeHz (p1);
    std::vector<float> l (4800), r (4800);
    double maxErr = 0.0;
    for (int b = 0; b < 100; ++b) // 10 s
    {
        std::fill (l.begin(), l.end(), 1.0f);
        std::fill (r.begin(), r.end(), 1.0f);
        rm.process (l.data(), r.data(), 4800, params (p1, 0.0f), {});
        if (b < 99)
            continue;
        for (int i = 0; i < 4800; ++i)
        {
            const double n = 99.0 * 4800.0 + i;
            const double ph = std::fmod (f * n / kSr, 1.0);
            maxErr = std::max (maxErr, std::abs ((double) l[(size_t) i] - std::sin (2.0 * kPiD * ph)));
        }
    }
    CHECK (maxErr < 1e-4); // a float phase step would drift ~1e-3 of a cycle by now
}
