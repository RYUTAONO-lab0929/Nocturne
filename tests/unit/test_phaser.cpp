// Tests for the phasers 1/2/3 (NOC-FX-PH).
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

Type typeOf (PhaserModel m)
{
    return m == PhaserModel::ph1 ? Type::phaser1 : m == PhaserModel::ph2 ? Type::phaser2 : Type::phaser3;
}

/** Impulse response of the left (or right) channel over 1 s. */
std::vector<double> impulse (Processor& fx, const SlotParams& p, bool rightChannel = false)
{
    fx.prepare (kSr, 512);
    const int n = 48000;
    std::vector<float> l ((size_t) n, 0.0f), r ((size_t) n, 0.0f);
    l[0] = r[0] = 1.0f;
    for (int s = 0; s < n; s += 512)
        fx.process (l.data() + s, r.data() + s, std::min (512, n - s), p, {});
    const auto& v = rightChannel ? r : l;
    return { v.begin(), v.end() };
}

/** Frequency response at f, from the impulse response (depth 0: time-invariant). */
std::complex<double> response (const std::vector<double>& ir, double f)
{
    std::complex<double> h = 0.0;
    for (size_t i = 0; i < ir.size(); ++i)
        h += ir[i] * std::polar (1.0, -2.0 * kPiD * f * (double) i / kSr);
    return h;
}

/** Frequency where each all-pass stage has the given phase lag (radians),
    with all stages at the break frequency fc. */
double atStagePhase (double fc, double lag)
{
    return kSr / kPiD * std::atan (std::tan (kPiD * fc / kSr) * std::tan (lag / 2.0));
}

std::vector<double> notches (const Phaser& ph)
{
    const int n = ph.getVoicing().stages;
    std::vector<double> f;
    for (int k = 0; k < n / 2; ++k) // chain phase -(2k+1)*180 deg
        f.push_back (atStagePhase (ph.centreHz(), (2 * k + 1) * kPiD / n));
    return f;
}

double quadratureGain (Phaser& ph)
{
    // chain phase -90 deg: each stage -90/n deg
    const auto ir = impulse (ph, params (typeOf (ph.getModel()), 0.5f, 0.0f));
    return std::abs (response (ir, atStagePhase (ph.centreHz(), kPiD / 2.0 / ph.getVoicing().stages)));
}
} // namespace

TEST_CASE ("Phaser curves: rate 0.05 .. 10 Hz exponential, depth, break frequency", "[fx][ph]")
{
    CHECK (Phaser::rateHz (0.0f) == Catch::Approx (0.05));
    CHECK (Phaser::rateHz (1.0f) == Catch::Approx (10.0));
    CHECK (Phaser::rateHz (0.5f) == Catch::Approx (std::sqrt (0.5)));
    CHECK (Phaser::rateHz (NAN) == Catch::Approx (0.05));
    CHECK (Phaser::depth (2.0f) == 1.0);
    CHECK (Phaser::depth (-INFINITY) == 0.0);
    CHECK (Phaser::coefficient (kSr / 4.0, kSr) == Catch::Approx (0.0).margin (1e-12));
    Phaser p1 (PhaserModel::ph1), p3 (PhaserModel::ph3);
    CHECK (p1.centreHz() == Catch::Approx (std::sqrt (150.0 * 5000.0)));
    CHECK (p1.breakHz (1.0, 1.0) == Catch::Approx (5000.0));
    CHECK (p1.breakHz (-1.0, 1.0) == Catch::Approx (150.0));
    CHECK (p1.breakHz (1.0, 0.0) == Catch::Approx (p1.centreHz()));
    CHECK (p1.breakHz (1.0, 0.5) == Catch::Approx (p1.centreHz() * std::pow (5000.0 / 150.0, 0.25)));
    CHECK (p3.breakHz (1.0, 1.0) == Catch::Approx (2500.0));
    CHECK (p3.breakHz (-1.0, 1.0) == Catch::Approx (100.0));
}

TEST_CASE ("Phaser voicings: PH1/PH2 six stages, high vs lower feedback; PH3 four stages, none", "[fx][ph]")
{
    CHECK (phaserVoicing (PhaserModel::ph1).stages == 6);
    CHECK (phaserVoicing (PhaserModel::ph2).stages == 6);
    CHECK (phaserVoicing (PhaserModel::ph3).stages == 4);
    CHECK (phaserVoicing (PhaserModel::ph1).feedback == 0.7);
    CHECK (phaserVoicing (PhaserModel::ph2).feedback == 0.3);
    CHECK (phaserVoicing (PhaserModel::ph3).feedback == 0.0);
    CHECK (phaserVoicing (PhaserModel::ph1).stereoOffset == 0.25);
    CHECK (phaserVoicing (PhaserModel::ph2).stereoOffset == 0.25);
    CHECK (phaserVoicing (PhaserModel::ph3).stereoOffset == 0.0);
}

TEST_CASE ("Phaser static response: exact notches, unity DC gain, resonance by model", "[fx][ph]")
{
    for (auto m : { PhaserModel::ph1, PhaserModel::ph2, PhaserModel::ph3 })
    {
        INFO ("model " << (int) m);
        Phaser ph (m);
        const auto ir = impulse (ph, params (typeOf (m), 0.5f, 0.0f));
        const auto f = notches (ph);
        CHECK (f.size() == (size_t) ph.getVoicing().stages / 2);
        for (double fn : f)
            CHECK (std::abs (response (ir, fn)) < 1e-3);
        CHECK (std::abs (response (ir, 0.0)) == Catch::Approx (1.0).margin (1e-3));
        // both channels (depth 0: same break frequency)
        Phaser again (m);
        const auto irR = impulse (again, params (typeOf (m), 0.5f, 0.0f), true);
        for (size_t i = 0; i < 2000; ++i)
            REQUIRE (irR[i] == Catch::Approx (ir[i]).margin (1e-12));
    }
    Phaser a (PhaserModel::ph1), b (PhaserModel::ph2), c (PhaserModel::ph3);
    const double g1 = quadratureGain (a), g2 = quadratureGain (b), g3 = quadratureGain (c);
    CHECK (g3 == Catch::Approx (std::sqrt (0.5)).margin (1e-3)); // no feedback: |1 - j| / 2
    CHECK (g2 < 0.6);
    CHECK (g2 > 0.35);
    CHECK (g1 < 0.3); // high resonance: the peaks between notches are much narrower
}

TEST_CASE ("Distinct algorithms: phasers differ from each other and from the delays/chorus", "[fx][ph][ddl][cho]")
{
    Phaser p1 (PhaserModel::ph1), p3 (PhaserModel::ph3);
    const auto n1 = notches (p1);
    const auto ir3 = impulse (p3, params (Type::phaser3, 0.5f, 0.0f));
    // PH3 has two notches, elsewhere: at PH1's notches it passes clearly
    for (double f : n1)
        CHECK (std::abs (response (ir3, f)) > 0.1);
    // PH1 vs PH2: same notches, different resonance (quadrature gains above)
    // Fixed delays / still chorus are flat: |H| = 1 at the phaser notches
    DigitalDelay ddl;
    Chorus cho;
    const auto irD = impulse (ddl, params (Type::ddl, 0.2f, 0.0f));
    const auto irC = impulse (cho, params (Type::chorus, 0.5f, 0.0f));
    for (double f : n1)
    {
        CHECK (std::abs (response (irD, f)) == Catch::Approx (1.0).margin (0.05)); // fractional read: slight treble loss only
        CHECK (std::abs (response (irC, f)) == Catch::Approx (1.0).margin (1e-3));
    }
}

TEST_CASE ("Phaser sweep: full range at depth 1, at the set rate; stereo offset by model", "[fx][ph]")
{
    for (auto m : { PhaserModel::ph1, PhaserModel::ph2, PhaserModel::ph3 })
    {
        INFO ("model " << (int) m);
        Phaser ph (m);
        ph.prepare (kSr, 256);
        const auto& v = ph.getVoicing();
        const double rate = Phaser::rateHz (0.75f);
        std::vector<double> fl, fr;
        std::vector<float> l (1, 0.0f), r (1, 0.0f);
        const int n = (int) (2.5 * kSr / rate);
        for (int i = 0; i < n; ++i)
        {
            ph.process (l.data(), r.data(), 1, params (typeOf (m), 0.75f, 1.0f), {});
            fl.push_back (ph.lastBreakHzLeft());
            fr.push_back (ph.lastBreakHzRight());
        }
        CHECK (*std::min_element (fl.begin(), fl.end()) == Catch::Approx (v.minHz).epsilon (1e-3));
        CHECK (*std::max_element (fl.begin(), fl.end()) == Catch::Approx (v.maxHz).epsilon (1e-3));
        // rising crossings of the centre: one per cycle
        std::vector<int> xl, xr;
        for (int i = 1; i < n; ++i)
        {
            if (fl[(size_t) i - 1] < ph.centreHz() && fl[(size_t) i] >= ph.centreHz())
                xl.push_back (i);
            if (fr[(size_t) i - 1] < ph.centreHz() && fr[(size_t) i] >= ph.centreHz())
                xr.push_back (i);
        }
        REQUIRE (xl.size() >= 2);
        REQUIRE (! xr.empty());
        CHECK (xl[1] - xl[0] == Catch::Approx (kSr / rate).margin (2.0));
        const double expectedLag = m == PhaserModel::ph3 ? 0.0 : 0.25; // PH3 mono-style
        const double lag = std::fmod ((double) (xr[0] - xl[0]) * rate / kSr + 10.0, 1.0);
        CHECK (std::min (lag, 1.0 - lag) == Catch::Approx (expectedLag).margin (0.002));
        if (expectedLag > 0.0)
            CHECK (lag == Catch::Approx (expectedLag).margin (0.002)); // right lags
    }
}

TEST_CASE ("Phaser sweep moves the notches: a steady tone swells and dips", "[fx][ph]")
{
    Phaser ph (PhaserModel::ph2);
    ph.prepare (kSr, 480);
    std::vector<float> l (480), r (480);
    double lo = 1e9, hi = 0.0;
    int n = 0;
    for (int b = 0; b < 400; ++b) // 4 s at 1 Hz-ish
    {
        for (int i = 0; i < 480; ++i, ++n)
            l[(size_t) i] = r[(size_t) i] = static_cast<float> (0.5 * std::sin (2.0 * kPiD * 700.0 * n / kSr));
        ph.process (l.data(), r.data(), 480, params (Type::phaser2, 0.5f, 1.0f), {});
        if (b < 20)
            continue;
        double peak = 0.0;
        for (float x : l)
            peak = std::max (peak, (double) std::abs (x));
        lo = std::min (lo, peak);
        hi = std::max (hi, peak);
    }
    CHECK (hi > 0.4);
    CHECK (lo < 0.1 * hi);
}

TEST_CASE ("Phasers ignore Clock Sync; extremes stay finite and bounded", "[fx][ph]")
{
    for (auto m : { PhaserModel::ph1, PhaserModel::ph2, PhaserModel::ph3 })
    {
        INFO ("model " << (int) m);
        Phaser a (m), b (m);
        CHECK (impulse (a, params (typeOf (m), 0.6f, 0.8f, true)) == impulse (b, params (typeOf (m), 0.6f, 0.8f, false)));
        for (float p1 : { 0.0f, 1.0f })
            for (float p2 : { 0.0f, 1.0f })
            {
                Phaser ph (m);
                ph.prepare (kSr, 256);
                unsigned seed = 5;
                bool ok = true;
                std::vector<float> l (256), r (256);
                for (int blk = 0; blk < 400; ++blk)
                {
                    for (int i = 0; i < 256; ++i)
                    {
                        seed = seed * 1664525u + 1013904223u;
                        l[(size_t) i] = r[(size_t) i] = (seed >> 31) ? 1.0f : -1.0f;
                    }
                    ph.process (l.data(), r.data(), 256, params (typeOf (m), p1, p2), {});
                    for (size_t i = 0; i < 256; ++i)
                        ok = ok && std::isfinite (l[i]) && std::isfinite (r[i]) && std::abs (l[i]) <= 2.5f && std::abs (r[i]) <= 2.5f;
                }
                CHECK (ok); // all-pass chains keep energy, not peaks: +/-1 noise reaches ~2.1 (measured)
            }
        Phaser ph (m);
        ph.prepare (kSr, 64);
        std::vector<float> l (64, 0.5f), r (64, 0.5f);
        ph.process (l.data(), r.data(), 64, params (typeOf (m), NAN, INFINITY), {});
        for (float x : l)
            CHECK (std::isfinite (x));
    }
}

TEST_CASE ("Phaser tail goes exactly silent (no lingering tiny values)", "[fx][ph]")
{
    // At the centre frequency PH1's resonant tail lasts ~0.19 s down to the
    // 1e-15 flush (measured); without the flush the float output would keep
    // tiny non-zero values about three times as long.
    for (auto m : { PhaserModel::ph1, PhaserModel::ph2, PhaserModel::ph3 })
    {
        INFO ("model " << (int) m);
        Phaser ph (m);
        const auto ir = impulse (ph, params (typeOf (m), 0.5f, 0.0f));
        bool silent = true;
        for (size_t i = 12000; i < ir.size(); ++i)
            silent = silent && ir[i] == 0.0;
        CHECK (silent);
    }
    // The filter states themselves reach exactly zero (PH3 at its centre:
    // < 1e-15 after ~530 samples; unflushed they would still be ~1e-68 here).
    Phaser ph (PhaserModel::ph3);
    ph.prepare (kSr, 512);
    std::vector<float> l (2400, 0.0f), r (2400, 0.0f);
    l[0] = r[0] = 1.0f;
    ph.process (l.data(), r.data(), 2400, params (Type::phaser3, 0.5f, 0.0f), {});
    CHECK (ph.stateIsZero());
    l[0] = 1.0f;
    ph.process (l.data(), r.data(), 1, params (Type::phaser3, 0.5f, 0.0f), {});
    CHECK (! ph.stateIsZero());

    // PH1's feedback path: states zero by ~9100 samples (measured); without
    // flushing the fed-back value they stay non-zero for over a second.
    Phaser p1 (PhaserModel::ph1);
    p1.prepare (kSr, 512);
    std::vector<float> L (12000, 0.0f), R (12000, 0.0f);
    L[0] = R[0] = 1.0f;
    p1.process (L.data(), R.data(), 12000, params (Type::phaser1, 0.5f, 0.0f), {});
    CHECK (p1.stateIsZero());
}

TEST_CASE ("Phaser depth glides (~20 ms); reset starts at the new depth and clears both channels", "[fx][ph]")
{
    Phaser ph (PhaserModel::ph1);
    ph.prepare (kSr, 256);
    std::vector<float> l (1, 0.0f), r (1, 0.0f);
    int n = 0;
    auto step = [&] (float p2) {
        ph.process (l.data(), r.data(), 1, params (Type::phaser1, 0.0f, p2), {});
        ++n;
        return ph.lastBreakHzLeft();
    };
    for (int i = 0; i < 1000; ++i)
        step (0.0f);
    double f = 0.0;
    for (int i = 0; i < 960; ++i)
        f = step (1.0f);
    const double grown = 1.0 - std::exp (-960.0 / (0.020 * kSr));
    const double lfo = std::sin (2.0 * kPiD * (n - 1) * Phaser::rateHz (0.0f) / kSr);
    CHECK (f == Catch::Approx (ph.breakHz (lfo, grown)).epsilon (1e-3));

    ph.reset();
    CHECK (ph.lfoPhase() == 0.0);
    n = 0;
    for (int i = 0; i <= 720; ++i)
        f = step (0.5f);
    CHECK (f == Catch::Approx (ph.breakHz (std::sin (2.0 * kPiD * 720.0 * Phaser::rateHz (0.0f) / kSr), 0.5)).epsilon (1e-6));

    // state cleared: after loud input, reset, then silence in -> silence out (both channels)
    std::vector<float> L (256, 0.9f), R (256, -0.9f);
    ph.process (L.data(), R.data(), 256, params (Type::phaser1, 0.5f, 0.5f), {});
    ph.reset();
    std::fill (L.begin(), L.end(), 0.0f);
    std::fill (R.begin(), R.end(), 0.0f);
    ph.process (L.data(), R.data(), 256, params (Type::phaser1, 0.5f, 0.5f), {});
    bool silent = true;
    for (size_t i = 0; i < 256; ++i)
        silent = silent && L[i] == 0.0f && R[i] == 0.0f;
    CHECK (silent);
}

TEST_CASE ("Phaser channels are independent (right does not read the left's state)", "[fx][ph]")
{
    Phaser ph (PhaserModel::ph3);
    ph.prepare (kSr, 512);
    std::vector<float> l (512, 0.0f), r (512, 0.0f);
    l[0] = 1.0f; // impulse on the left only
    ph.process (l.data(), r.data(), 512, params (Type::phaser3, 0.5f, 0.0f), {});
    for (float x : r)
        CHECK (x == 0.0f);
}
