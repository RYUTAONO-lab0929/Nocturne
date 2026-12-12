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
    // (1 - fb)(1 + A) / (2 (1 - fb A)) at A = -j: (1 - fb) sqrt 2 / (2 sqrt (1 + fb^2))
    auto expected = [] (double fb) { return (1.0 - fb) * std::sqrt (2.0) / (2.0 * std::sqrt (1.0 + fb * fb)); };
    CHECK (g3 == Catch::Approx (expected (0.0)).margin (1e-3)); // 0.707
    CHECK (g2 == Catch::Approx (expected (0.3)).margin (1e-3)); // 0.474
    CHECK (g1 == Catch::Approx (expected (0.7)).margin (1e-3)); // 0.174: high resonance, much narrower peaks
}

TEST_CASE ("Phaser peaks between notches have gain 1 at every sample rate (no unit-delay loss)", "[fx][ph]")
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        for (auto m : { PhaserModel::ph1, PhaserModel::ph2, PhaserModel::ph3 })
        {
            INFO ("sr " << sr << " model " << (int) m);
            Phaser ph (m);
            ph.prepare (sr, 512);
            const int n = (int) sr;
            std::vector<float> l ((size_t) n, 0.0f), r ((size_t) n, 0.0f);
            l[0] = 1.0f;
            for (int s = 0; s < n; s += 512)
                ph.process (l.data() + s, r.data() + s, std::min (512, n - s), params (typeOf (m), 0.5f, 0.0f), {});
            const int stages = ph.getVoicing().stages;
            // chain phase -360 deg * j (A = 1): each stage 2 pi j / stages, j = 1 .. stages/2 - 1, plus the top one
            for (int j = 1; j < stages / 2; ++j)
            {
                const double f = sr / kPiD * std::atan (std::tan (kPiD * ph.centreHz() / sr) * std::tan (kPiD * j / stages));
                std::complex<double> h = 0.0;
                for (int i = 0; i < n; ++i)
                    h += (double) l[(size_t) i] * std::polar (1.0, -2.0 * kPiD * f * i / sr);
                CHECK (std::abs (h) == Catch::Approx (1.0).margin (2e-3));
            }
        }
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

TEST_CASE ("Phaser right channel's sound lags a quarter cycle (PH1/PH2) or matches the left (PH3)", "[fx][ph]")
{
    for (auto m : { PhaserModel::ph1, PhaserModel::ph2, PhaserModel::ph3 })
    {
        INFO ("model " << (int) m);
        Phaser ph (m);
        ph.prepare (kSr, 96);
        // 1 kHz tone, 2 periods per 96-sample block; LFO 0.5 Hz -> 1000 blocks per cycle
        const float p1 = (float) (std::log (0.5 / 0.05) / std::log (200.0));
        REQUIRE (Phaser::rateHz (p1) == Catch::Approx (0.5));
        std::vector<double> eL, eR;
        std::vector<float> l (96), r (96);
        int n = 0;
        for (int b = 0; b < 3000; ++b)
        {
            for (int i = 0; i < 96; ++i, ++n)
                l[(size_t) i] = r[(size_t) i] = static_cast<float> (0.5 * std::sin (2.0 * kPiD * 1000.0 * n / kSr));
            ph.process (l.data(), r.data(), 96, params (typeOf (m), p1, 1.0f), {});
            double sl = 0, sr2 = 0;
            for (int i = 0; i < 96; ++i)
            {
                sl += (double) l[(size_t) i] * l[(size_t) i];
                sr2 += (double) r[(size_t) i] * r[(size_t) i];
            }
            eL.push_back (sl);
            eR.push_back (sr2);
        }
        int best = -1;
        double bestErr = 1e300;
        for (int s = 0; s < 1000; ++s)
        {
            double err = 0;
            for (int i = 500; i < 1500; ++i)
                err += (eL[(size_t) i] - eR[(size_t) (i + s)]) * (eL[(size_t) i] - eR[(size_t) (i + s)]);
            if (err < bestErr)
            {
                bestErr = err;
                best = s;
            }
        }
        if (m == PhaserModel::ph3)
            CHECK (eL == eR);
        else
            CHECK (best == Catch::Approx (250).margin (3)); // right = left delayed by 1/4 cycle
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
    // At the centre frequency the resonant PH1 tail falls below the 1e-15
    // flush well within 0.25 s.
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

    // PH1 (resonant): its states too reach exactly zero well within 0.25 s.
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
    // one 960-sample block: the glide must run per sample, not per block
    std::vector<float> bl (960, 0.0f), br (960, 0.0f);
    ph.process (bl.data(), br.data(), 960, params (Type::phaser1, 0.0f, 1.0f), {});
    n += 960;
    double f = ph.lastBreakHzLeft();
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
    for (auto m : { PhaserModel::ph1, PhaserModel::ph2, PhaserModel::ph3 })
    {
        INFO ("model " << (int) m);
        Phaser ph (m);
        ph.prepare (kSr, 512);
        std::vector<float> l (512, 0.0f), r (512, 0.0f);
        l[0] = 1.0f; // impulse on the left only
        ph.process (l.data(), r.data(), 512, params (typeOf (m), 0.5f, 0.7f), {});
        bool silent = true;
        for (float x : r)
            silent = silent && x == 0.0f;
        CHECK (silent);
    }
}

TEST_CASE ("Phaser passes tiny signals (down to 1e-13; the flush acts below 1e-15)", "[fx][ph]")
{
    for (float level : { 1.0e-9f, 1.0e-13f })
        for (auto m : { PhaserModel::ph1, PhaserModel::ph2, PhaserModel::ph3 })
        {
            INFO ("model " << (int) m << " level " << level);
            Phaser ph (m);
            ph.prepare (kSr, 4800);
            std::vector<float> l (4800, level), r (4800, level);
            ph.process (l.data(), r.data(), 4800, params (typeOf (m), 0.5f, 0.0f), {});
            CHECK (l.back() == Catch::Approx (level).epsilon (0.01)); // DC gain 1
            CHECK (r.back() == Catch::Approx (level).epsilon (0.01));
        }
}

TEST_CASE ("Phaser output does not depend on block size (glides run per sample)", "[fx][ph]")
{
    for (auto m : { PhaserModel::ph1, PhaserModel::ph2, PhaserModel::ph3 })
    {
        INFO ("model " << (int) m);
        Phaser big (m), small (m);
        big.prepare (kSr, 960);
        small.prepare (kSr, 960);
        std::vector<float> l1 (960), r1 (960);
        for (int i = 0; i < 960; ++i)
            l1[(size_t) i] = r1[(size_t) i] = static_cast<float> (0.5 * std::sin (2.0 * kPiD * 440.0 * i / kSr));
        auto l2 = l1, r2 = r1;
        // depth 0 for a while, then a step to full depth
        std::vector<float> z (480, 0.0f), z2 (480, 0.0f);
        big.process (z.data(), z2.data(), 480, params (typeOf (m), 0.8f, 0.0f), {});
        for (int i = 0; i < 480; ++i)
            small.process (z.data() + i, z2.data() + i, 1, params (typeOf (m), 0.8f, 0.0f), {});
        big.process (l1.data(), r1.data(), 960, params (typeOf (m), 0.8f, 1.0f), {});
        for (int i = 0; i < 960; ++i)
            small.process (l2.data() + i, r2.data() + i, 1, params (typeOf (m), 0.8f, 1.0f), {});
        CHECK (l1 == l2);
        CHECK (r1 == r2);
    }
}
