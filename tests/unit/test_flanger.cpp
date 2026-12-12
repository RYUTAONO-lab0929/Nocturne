// Tests for the flangers 1/2 (NOC-FX-FL).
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
constexpr double kD = 96.0; // centre delay at 48 kHz: 2 ms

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

Type typeOf (FlangerModel m) { return m == FlangerModel::fl1 ? Type::flanger1 : Type::flanger2; }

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

double gainAt (const std::vector<double>& ir, double f)
{
    std::complex<double> h = 0.0;
    for (size_t i = 0; i < ir.size(); ++i)
        h += ir[i] * std::polar (1.0, -2.0 * kPiD * f * (double) i / kSr);
    return std::abs (h);
}

double expectedQuadrature (double fb) { return (1.0 - fb) * std::sqrt (2.0) / (2.0 * std::sqrt (1.0 + fb * fb)); }
} // namespace

TEST_CASE ("Flanger curves: rate, depth, delay 0.5 .. 8 ms around 2 ms, triangle", "[fx][fl]")
{
    CHECK (Flanger::rateHz (0.0f) == Catch::Approx (0.05));
    CHECK (Flanger::rateHz (1.0f) == Catch::Approx (10.0));
    CHECK (Flanger::rateHz (0.5f) == Catch::Approx (std::sqrt (0.5)));
    CHECK (Flanger::rateHz (NAN) == Catch::Approx (0.05));
    CHECK (Flanger::depth (5.0f) == 1.0);
    CHECK (Flanger::depth (NAN) == 0.0);
    CHECK (Flanger::centreSeconds() == Catch::Approx (0.002));
    CHECK (Flanger::delaySeconds (1.0, 1.0) == Catch::Approx (0.008));
    CHECK (Flanger::delaySeconds (-1.0, 1.0) == Catch::Approx (0.0005));
    CHECK (Flanger::delaySeconds (1.0, 0.0) == Catch::Approx (0.002));
    CHECK (Flanger::delaySeconds (1.0, 0.5) == Catch::Approx (0.004));
    CHECK (Flanger::triangle (0.0) == -1.0);
    CHECK (Flanger::triangle (0.5) == 1.0);
    CHECK (Flanger::triangle (0.25) == 0.0); // straight lines between the corners
    CHECK (Flanger::triangle (0.75) == 0.0);
    CHECK (Flanger::triangle (0.125) == -0.5);
    CHECK (Flanger::triangle (0.375) == 0.5);
    CHECK (Flanger::triangle (0.875) == -0.5);
    CHECK (flangerFeedback (FlangerModel::fl1) == 0.85);
    CHECK (flangerFeedback (FlangerModel::fl2) == 0.3);
}

TEST_CASE ("Flanger static response: comb of exact notches, unity peaks, resonance by model", "[fx][fl]")
{
    for (auto m : { FlangerModel::fl1, FlangerModel::fl2 })
    {
        INFO ("model " << (int) m);
        Flanger fl (m);
        const auto ir = impulse (fl, params (typeOf (m), 0.5f, 0.0f));
        for (int k = 0; k < 20; ++k) // notches at odd multiples of 1/(2D) = 250 Hz
            CHECK (gainAt (ir, (2 * k + 1) * kSr / (2.0 * kD)) < 1e-3);
        for (int k = 0; k < 10; ++k) // peaks (DC included) at multiples of 1/D = 500 Hz
            CHECK (gainAt (ir, k * kSr / kD) == Catch::Approx (1.0).margin (1e-3));
        CHECK (gainAt (ir, kSr / (4.0 * kD)) == Catch::Approx (expectedQuadrature (fl.getFeedback())).margin (1e-3));
        Flanger again (m);
        const auto irR = impulse (again, params (typeOf (m), 0.5f, 0.0f), true);
        for (size_t i = 0; i < 2000; ++i)
            REQUIRE (irR[i] == ir[i]); // depth 0: both channels at 2 ms
    }
}

TEST_CASE ("Flanger with a fractional delay matches the linear-interpolated comb (44.1 kHz: 88.2 samples)", "[fx][fl]")
{
    // read (88.2) = 0.8 w[n-88] + 0.2 w[n-89], so the loop term is
    // E = 0.8 z^-88 + 0.2 z^-89 and H = (1 - fb)(1 + E) / (2 (1 - fb E)).
    const double sr = 44100.0;
    for (auto m : { FlangerModel::fl1, FlangerModel::fl2 })
    {
        INFO ("model " << (int) m);
        Flanger fl (m);
        fl.prepare (sr, 512);
        const int n = 44100;
        std::vector<float> l ((size_t) n, 0.0f), r ((size_t) n, 0.0f);
        l[0] = r[0] = 1.0f;
        for (int s = 0; s < n; s += 512)
            fl.process (l.data() + s, r.data() + s, std::min (512, n - s), params (typeOf (m), 0.5f, 0.0f), {});
        const double fb = fl.getFeedback();
        CHECK (l == r); // both channels read the same fractional delay at depth 0
        for (double f : { 100.0, 250.0, 1000.0, 3000.0, 7777.0, 15000.0 })
        {
            INFO ("f " << f);
            const double w = 2.0 * kPiD * f / sr;
            const auto E = 0.8 * std::polar (1.0, -88.0 * w) + 0.2 * std::polar (1.0, -89.0 * w);
            const auto H = (1.0 - fb) * (1.0 + E) / (2.0 * (1.0 - fb * E));
            std::complex<double> h = 0.0;
            for (int i = 0; i < n; ++i)
                h += (double) l[(size_t) i] * std::polar (1.0, -w * i);
            CHECK (std::abs (h - H) < 2e-3);
        }
    }
}

TEST_CASE ("Flanger at 22.05 and 192 kHz: full sweep stays finite and bounded", "[fx][fl]")
{
    for (double sr : { 22050.0, 192000.0 })
        for (auto m : { FlangerModel::fl1, FlangerModel::fl2 })
        {
            INFO ("sr " << sr << " model " << (int) m);
            Flanger fl (m);
            fl.prepare (sr, 256);
            unsigned seed = 3;
            bool ok = true;
            double minD = 1e9, maxD = 0;
            std::vector<float> l (256), r (256);
            for (int blk = 0; blk < (int) (3.0 * sr / 256); ++blk)
            {
                for (int i = 0; i < 256; ++i)
                {
                    seed = seed * 1664525u + 1013904223u;
                    l[(size_t) i] = r[(size_t) i] = (seed >> 31) ? 1.0f : -1.0f;
                }
                fl.process (l.data(), r.data(), 256, params (typeOf (m), 0.8f, 1.0f), {});
                minD = std::min (minD, fl.lastDelaySamplesLeft());
                maxD = std::max (maxD, fl.lastDelaySamplesLeft());
                for (size_t i = 0; i < 256; ++i)
                    ok = ok && std::isfinite (l[i]) && std::isfinite (r[i]) && std::abs (l[i]) <= 2.5f && std::abs (r[i]) <= 2.5f;
            }
            CHECK (ok);
            CHECK (minD == Catch::Approx (0.0005 * sr).epsilon (0.01));
            CHECK (maxD == Catch::Approx (0.008 * sr).epsilon (0.01));
        }
}

TEST_CASE ("Distinct algorithms: FL1 vs FL2, flanger comb vs phaser and the rest", "[fx][fl][ph][ddl][cho]")
{
    Flanger f1 (FlangerModel::fl1), f2 (FlangerModel::fl2);
    const auto ir1 = impulse (f1, params (Type::flanger1, 0.5f, 0.0f));
    const auto ir2 = impulse (f2, params (Type::flanger2, 0.5f, 0.0f));
    // same notches, very different peak width: 0.081 vs 0.474 at quarter spacing
    CHECK (gainAt (ir1, 125.0) < 0.1);
    CHECK (gainAt (ir2, 125.0) > 0.4);
    // FL1 rings much longer
    double tail1 = 0, tail2 = 0;
    for (size_t i = 2000; i < 4000; ++i)
    {
        tail1 += std::abs (ir1[i]);
        tail2 += std::abs (ir2[i]);
    }
    CHECK (tail1 > 100.0 * tail2);

    // Phasers have only 2-3 notches: at the flanger's 20 notches PH1 is a notch at most 3 times
    Phaser ph (PhaserModel::ph1);
    const auto irP = impulse (ph, params (Type::phaser1, 0.5f, 0.0f));
    int phaserNotches = 0;
    for (int k = 0; k < 20; ++k)
        if (gainAt (irP, (2 * k + 1) * kSr / (2.0 * kD)) < 0.01)
            ++phaserNotches;
    CHECK (phaserNotches <= 3);
    // Fixed delays and still chorus are flat there
    DigitalDelay ddl;
    Chorus cho;
    const auto irD = impulse (ddl, params (Type::ddl, 0.2f, 0.0f));
    const auto irC = impulse (cho, params (Type::chorus, 0.5f, 0.0f));
    for (int k = 0; k < 5; ++k)
    {
        const double f = (2 * k + 1) * kSr / (2.0 * kD);
        CHECK (gainAt (irD, f) == Catch::Approx (1.0).margin (0.05));
        CHECK (gainAt (irC, f) == Catch::Approx (1.0).margin (1e-3));
    }
}

TEST_CASE ("Flanger sweep: 0.5 .. 8 ms at depth 1, at the set rate, right a quarter cycle behind", "[fx][fl]")
{
    for (auto m : { FlangerModel::fl1, FlangerModel::fl2 })
    {
        INFO ("model " << (int) m);
        Flanger fl (m);
        fl.prepare (kSr, 256);
        const double rate = Flanger::rateHz (0.75f);
        std::vector<double> dl, dr;
        std::vector<float> l (1, 0.0f), r (1, 0.0f);
        const int n = (int) (2.5 * kSr / rate);
        for (int i = 0; i < n; ++i)
        {
            fl.process (l.data(), r.data(), 1, params (typeOf (m), 0.75f, 1.0f), {});
            dl.push_back (fl.lastDelaySamplesLeft());
            dr.push_back (fl.lastDelaySamplesRight());
        }
        CHECK (*std::min_element (dl.begin(), dl.end()) == Catch::Approx (0.0005 * kSr).epsilon (1e-3));
        CHECK (*std::max_element (dl.begin(), dl.end()) == Catch::Approx (0.008 * kSr).epsilon (1e-3));
        std::vector<int> xl, xr;
        for (int i = 1; i < n; ++i)
        {
            if (dl[(size_t) i - 1] < kD && dl[(size_t) i] >= kD)
                xl.push_back (i);
            if (dr[(size_t) i - 1] < kD && dr[(size_t) i] >= kD)
                xr.push_back (i);
        }
        REQUIRE (xl.size() >= 2);
        REQUIRE (! xr.empty());
        CHECK (xl[1] - xl[0] == Catch::Approx (kSr / rate).margin (2.0));
        const double lag = std::fmod ((double) (xr[0] - xl[0]) * rate / kSr + 10.0, 1.0);
        CHECK (lag == Catch::Approx (0.25).margin (0.002));
    }
}

TEST_CASE ("Flanger right channel's sound lags the left by a quarter cycle", "[fx][fl]")
{
    for (auto m : { FlangerModel::fl1, FlangerModel::fl2 })
    {
        INFO ("model " << (int) m);
        Flanger fl (m);
        fl.prepare (kSr, 96);
        const float p1 = (float) (std::log (0.5 / 0.05) / std::log (200.0)); // 0.5 Hz
        REQUIRE (Flanger::rateHz (p1) == Catch::Approx (0.5));
        std::vector<double> eL, eR;
        std::vector<float> l (96), r (96);
        int n = 0;
        for (int b = 0; b < 3000; ++b)
        {
            for (int i = 0; i < 96; ++i, ++n)
                l[(size_t) i] = r[(size_t) i] = static_cast<float> (0.5 * std::sin (2.0 * kPiD * 1000.0 * n / kSr));
            fl.process (l.data(), r.data(), 96, params (typeOf (m), p1, 1.0f), {});
            double sl = 0, s2 = 0;
            for (int i = 0; i < 96; ++i)
            {
                sl += (double) l[(size_t) i] * l[(size_t) i];
                s2 += (double) r[(size_t) i] * r[(size_t) i];
            }
            eL.push_back (sl);
            eR.push_back (s2);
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
        CHECK (best == Catch::Approx (250).margin (3));
    }
}

TEST_CASE ("Flangers ignore Clock Sync; extremes stay finite and bounded", "[fx][fl]")
{
    for (auto m : { FlangerModel::fl1, FlangerModel::fl2 })
    {
        INFO ("model " << (int) m);
        Flanger a (m), b (m);
        CHECK (impulse (a, params (typeOf (m), 0.6f, 0.8f, true)) == impulse (b, params (typeOf (m), 0.6f, 0.8f, false)));
        for (float p1 : { 0.0f, 1.0f })
            for (float p2 : { 0.0f, 1.0f })
            {
                Flanger fl (m);
                fl.prepare (kSr, 256);
                unsigned seed = 9;
                bool ok = true;
                std::vector<float> l (256), r (256);
                for (int blk = 0; blk < 400; ++blk)
                {
                    for (int i = 0; i < 256; ++i)
                    {
                        seed = seed * 1664525u + 1013904223u;
                        l[(size_t) i] = r[(size_t) i] = (seed >> 31) ? 1.0f : -1.0f;
                    }
                    fl.process (l.data(), r.data(), 256, params (typeOf (m), p1, p2), {});
                    for (size_t i = 0; i < 256; ++i)
                        ok = ok && std::isfinite (l[i]) && std::isfinite (r[i]) && std::abs (l[i]) <= 2.5f && std::abs (r[i]) <= 2.5f;
                }
                CHECK (ok);
            }
        Flanger fl (m);
        fl.prepare (kSr, 64);
        std::vector<float> l (64, 0.5f), r (64, 0.5f);
        fl.process (l.data(), r.data(), 64, params (typeOf (m), NAN, -INFINITY), {});
        for (float x : l)
            CHECK (std::isfinite (x));
    }
}

TEST_CASE ("Flanger tail goes exactly silent; tiny signals still pass", "[fx][fl]")
{
    // FL1 at 2 ms: 0.85 per 96 samples reaches the 1e-15 flush after ~20 400 samples.
    for (auto m : { FlangerModel::fl1, FlangerModel::fl2 })
    {
        INFO ("model " << (int) m);
        Flanger fl (m);
        const auto ir = impulse (fl, params (typeOf (m), 0.5f, 0.0f));
        bool silent = true;
        for (size_t i = 24000; i < ir.size(); ++i)
            silent = silent && ir[i] == 0.0;
        CHECK (silent);
        for (float level : { 1.0e-9f, 1.0e-13f })
        {
            Flanger t (m);
            t.prepare (kSr, 4800);
            std::vector<float> l (4800, level), r (4800, level);
            t.process (l.data(), r.data(), 4800, params (typeOf (m), 0.5f, 0.0f), {});
            CHECK (l.back() == Catch::Approx (level).epsilon (0.01)); // DC gain 1
            CHECK (r.back() == Catch::Approx (level).epsilon (0.01));
        }
    }
}

TEST_CASE ("Flanger depth glides (~20 ms); reset restarts the LFO at the new depth and clears both lines", "[fx][fl]")
{
    Flanger fl (FlangerModel::fl1);
    fl.prepare (kSr, 1000);
    std::vector<float> l (1000, 0.0f), r (1000, 0.0f);
    fl.process (l.data(), r.data(), 1000, params (Type::flanger1, 0.0f, 0.0f), {});
    std::vector<float> bl (960, 0.0f), br (960, 0.0f);
    fl.process (bl.data(), br.data(), 960, params (Type::flanger1, 0.0f, 1.0f), {});
    const double grown = 1.0 - std::exp (-960.0 / (0.020 * kSr));
    const double tri = Flanger::triangle (1959.0 * Flanger::rateHz (0.0f) / kSr);
    CHECK (fl.lastDelaySamplesLeft() == Catch::Approx (Flanger::delaySeconds (tri, grown) * kSr).epsilon (1e-3));

    fl.reset();
    CHECK (fl.lfoPhase() == 0.0);
    std::vector<float> s (721, 0.0f), s2 (721, 0.0f);
    fl.process (s.data(), s2.data(), 721, params (Type::flanger1, 0.0f, 0.5f), {});
    CHECK (fl.lastDelaySamplesLeft() == Catch::Approx (Flanger::delaySeconds (Flanger::triangle (720.0 * Flanger::rateHz (0.0f) / kSr), 0.5) * kSr).epsilon (1e-6));

    std::vector<float> L (512, 0.9f), R (512, -0.9f);
    fl.process (L.data(), R.data(), 512, params (Type::flanger1, 0.5f, 0.5f), {});
    fl.reset();
    std::fill (L.begin(), L.end(), 0.0f);
    std::fill (R.begin(), R.end(), 0.0f);
    fl.process (L.data(), R.data(), 512, params (Type::flanger1, 0.5f, 0.5f), {});
    bool silent = true;
    for (size_t i = 0; i < 512; ++i)
        silent = silent && L[i] == 0.0f && R[i] == 0.0f;
    CHECK (silent);
}

TEST_CASE ("Flanger output does not depend on block size; channels are independent", "[fx][fl]")
{
    for (auto m : { FlangerModel::fl1, FlangerModel::fl2 })
    {
        INFO ("model " << (int) m);
        Flanger big (m), small (m);
        big.prepare (kSr, 960);
        small.prepare (kSr, 960);
        std::vector<float> l1 (960), r1 (960);
        for (int i = 0; i < 960; ++i)
            l1[(size_t) i] = r1[(size_t) i] = static_cast<float> (0.5 * std::sin (2.0 * kPiD * 440.0 * i / kSr));
        auto l2 = l1, r2 = r1;
        std::vector<float> z (480, 0.0f), z2 (480, 0.0f);
        big.process (z.data(), z2.data(), 480, params (typeOf (m), 0.8f, 0.0f), {});
        for (int i = 0; i < 480; ++i)
            small.process (z.data() + i, z2.data() + i, 1, params (typeOf (m), 0.8f, 0.0f), {});
        big.process (l1.data(), r1.data(), 960, params (typeOf (m), 0.8f, 1.0f), {});
        for (int i = 0; i < 960; ++i)
            small.process (l2.data() + i, r2.data() + i, 1, params (typeOf (m), 0.8f, 1.0f), {});
        CHECK (l1 == l2);
        CHECK (r1 == r2);

        Flanger fl (m);
        fl.prepare (kSr, 2048);
        std::vector<float> l (2048, 0.0f), r (2048, 0.0f);
        l[0] = 1.0f;
        fl.process (l.data(), r.data(), 2048, params (typeOf (m), 0.5f, 0.7f), {});
        bool silent = true;
        for (float x : r)
            silent = silent && x == 0.0f;
        CHECK (silent);
    }
}

TEST_CASE ("Flanger sweep is smooth: no zipper grit on a low tone (interpolated reads while moving)", "[fx][fl]")
{
    // Second-difference energy of a 100 Hz tone through a full-depth sweep,
    // relative to its energy: ~3e-8 measured with interpolation; reading whole
    // samples while sweeping makes steps that raise it above 3e-6.
    for (auto m : { FlangerModel::fl1, FlangerModel::fl2 })
    {
        INFO ("model " << (int) m);
        Flanger fl (m);
        fl.prepare (kSr, 256);
        std::vector<float> l (256), r (256);
        int n = 0;
        double hfL = 0, hfR = 0, totL = 0, totR = 0;
        float l1 = 0, l2 = 0, r1 = 0, r2 = 0;
        for (int b = 0; b < 375; ++b)
        {
            for (int i = 0; i < 256; ++i, ++n)
                l[(size_t) i] = r[(size_t) i] = static_cast<float> (0.5 * std::sin (2.0 * kPiD * 100.0 * n / kSr));
            fl.process (l.data(), r.data(), 256, params (typeOf (m), 0.6f, 1.0f), {});
            for (size_t i = 0; i < 256; ++i)
            {
                if (b >= 20)
                {
                    const double dL = l[i] - 2.0 * l1 + l2, dR = r[i] - 2.0 * r1 + r2;
                    hfL += dL * dL;
                    hfR += dR * dR;
                    totL += (double) l[i] * l[i];
                    totR += (double) r[i] * r[i];
                }
                l2 = l1;
                l1 = l[i];
                r2 = r1;
                r1 = r[i];
            }
        }
        CHECK (hfL / totL < 3e-7);
        CHECK (hfR / totR < 3e-7);
    }
}
