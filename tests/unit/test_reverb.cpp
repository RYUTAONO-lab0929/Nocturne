// NOC-FX-HALL / NOC-FX-ROOM: impulse-response analysis of the FDN reverbs.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <memory>
#include <random>
#include <vector>

#include "dsp/effects/Effects.h"

using namespace nocturne::dsp::fx;

namespace
{
constexpr double kSr = 48000.0;

SlotParams params (Type t, float p1, float p2, bool sync = false)
{
    SlotParams s;
    s.type = t;
    s.mix = 1.0f;
    s.param1 = p1;
    s.param2 = p2;
    s.sync = sync;
    return s;
}

struct Ir
{
    std::vector<float> l, r;
};

/** Impulse response (unit impulse on both channels) of `n` samples. */
Ir impulse (Processor& fx, const SlotParams& p, int n, int block = 512)
{
    fx.prepare (kSr, block);
    Ir ir { std::vector<float> ((size_t) n, 0.0f), std::vector<float> ((size_t) n, 0.0f) };
    ir.l[0] = ir.r[0] = 1.0f;
    for (int i = 0; i < n; i += block)
        fx.process (ir.l.data() + i, ir.r.data() + i, std::min (block, n - i), p, {});
    return ir;
}

/** RT60 of the low band (one-pole 150 Hz low-pass of L+R), from the Schroeder
    backward-integrated energy between -5 and -25 dB. */
double measureRt60 (const Ir& ir)
{
    const size_t n = ir.l.size();
    std::vector<double> e (n);
    const double a = 1.0 - std::exp (-2.0 * 3.141592653589793 * 150.0 / kSr);
    double lp = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        lp += a * (0.5 * (ir.l[i] + ir.r[i]) - lp);
        e[i] = lp * lp;
    }
    for (size_t i = n - 1; i-- > 0;)
        e[i] += e[i + 1];
    size_t i5 = 0, i25 = 0;
    for (size_t i = 0; i < n; ++i)
    {
        const double db = 10.0 * std::log10 (e[i] / e[0]);
        if (i5 == 0 && db <= -5.0)
            i5 = i;
        if (db <= -25.0)
        {
            i25 = i;
            break;
        }
    }
    REQUIRE (i25 > i5);
    return 3.0 * (double) (i25 - i5) / kSr; // 20 dB -> 60 dB
}

Type typeOf (ReverbModel m)
{
    return m == ReverbModel::hall ? Type::hall : m == ReverbModel::room ? Type::room : Type::plate;
}

int firstNonZero (const std::vector<float>& v)
{
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] != 0.0f)
            return (int) i;
    return -1;
}

double energy (const std::vector<float>& v, size_t from, size_t to)
{
    double s = 0.0;
    for (size_t i = from; i < to && i < v.size(); ++i)
        s += (double) v[i] * v[i];
    return s;
}
} // namespace

TEST_CASE ("Reverb factory and voicings: hall is the larger space", "[fx][reverb]")
{
    auto hall = makeEffect (Type::hall);
    auto room = makeEffect (Type::room);
    REQUIRE (dynamic_cast<FdnReverb*> (hall.get()) != nullptr);
    REQUIRE (dynamic_cast<FdnReverb*> (room.get()) != nullptr);
    CHECK (static_cast<FdnReverb&> (*hall).getModel() == ReverbModel::hall);
    CHECK (static_cast<FdnReverb&> (*room).getModel() == ReverbModel::room);
    const auto& h = reverbVoicing (ReverbModel::hall);
    const auto& r = reverbVoicing (ReverbModel::room);
    CHECK (h.maxRt > r.maxRt);
    CHECK (h.minRt > r.minRt);
    CHECK (h.lineMs[0] > r.lineMs[7]); // every hall line is longer than every room line
    CHECK (h.preDelayMs > r.preDelayMs);

    FdnReverb fx (ReverbModel::hall);
    CHECK (fx.rt60 (0.0f) == Catch::Approx (1.0));
    CHECK (fx.rt60 (1.0f) == Catch::Approx (8.0));
    CHECK (fx.rt60 (0.5f) == Catch::Approx (std::sqrt (8.0))); // exponential
    CHECK (fx.rt60 (std::nanf ("")) == Catch::Approx (1.0));
    CHECK (fx.rt60 (5.0f) == Catch::Approx (8.0));
}

TEST_CASE ("Reverb time: measured RT60 of the low band follows Param 1", "[fx][reverb]")
{
    struct Case
    {
        ReverbModel m;
        float p1;
    };
    for (const auto c : { Case { ReverbModel::hall, 0.0f }, Case { ReverbModel::hall, 0.5f }, Case { ReverbModel::hall, 1.0f },
                          Case { ReverbModel::room, 0.0f }, Case { ReverbModel::room, 1.0f },
                          Case { ReverbModel::plate, 0.0f }, Case { ReverbModel::plate, 1.0f } })
    {
        FdnReverb fx (c.m);
        const Type t = typeOf (c.m);
        const double target = fx.rt60 (c.p1);
        const auto ir = impulse (fx, params (t, c.p1, 0.0f), (int) (target * kSr * 0.7));
        const double rt = measureRt60 (ir);
        CAPTURE ((int) c.m, c.p1, target, rt);
        CHECK (rt == Catch::Approx (target).epsilon (0.10)); // measured +1..-6 % (damping trims the low band slightly)
        CHECK (fx.currentRt60() == Catch::Approx (target).epsilon (1e-9));
    }
}

TEST_CASE ("Reverb treble dies sooner than the bass (damping)", "[fx][reverb]")
{
    FdnReverb fx (ReverbModel::hall);
    const auto ir = impulse (fx, params (Type::hall, 0.5f, 0.0f), (int) (1.5 * kSr));
    // Energy in the first difference (a crude high-pass) vs the signal, early and late.
    auto hiRatio = [&] (size_t a, size_t b) {
        double hi = 0.0, all = 0.0;
        for (size_t i = a; i < b; ++i)
        {
            const double d = (double) ir.l[i] - ir.l[i - 1];
            hi += d * d;
            all += (double) ir.l[i] * ir.l[i];
        }
        return hi / all;
    };
    const double early = hiRatio (4800, 14400), late = hiRatio (48000, 72000);
    CAPTURE (early, late);
    CHECK (late < 0.5 * early);
}

TEST_CASE ("Reverb pre-delay: nothing before the shortest line after the pre-delay", "[fx][reverb]")
{
    for (const auto m : { ReverbModel::hall, ReverbModel::room, ReverbModel::plate })
    {
        const Type t = typeOf (m);
        FdnReverb fx (m);
        const auto& v = fx.getVoicing();
        const auto ir = impulse (fx, params (t, 0.3f, 0.0f), 9600);
        const int expect = (int) std::round (v.preDelayMs * 0.001 * kSr) + (int) std::round (v.lineMs[0] * 0.001 * kSr);
        CAPTURE ((int) m);
        CHECK (firstNonZero (ir.l) == expect);
        CHECK (firstNonZero (ir.r) == expect);
    }
}

TEST_CASE ("Reverb early reflections: Param 2 adds exactly the tap pattern", "[fx][reverb]")
{
    for (const auto m : { ReverbModel::hall, ReverbModel::room, ReverbModel::plate })
    {
        const Type t = typeOf (m);
        FdnReverb a (m), b (m);
        const auto dry = impulse (a, params (t, 0.4f, 0.0f), 9600);
        const auto wet = impulse (b, params (t, 0.4f, 0.75f), 9600);
        std::vector<double> dl (9600, 0.0), dr (9600, 0.0);
        for (const auto& tap : a.getVoicing().taps)
        {
            const auto d = (size_t) std::round (tap.ms * 0.001 * kSr);
            dl[d] += 0.75 * tap.gainL;
            dr[d] += 0.75 * tap.gainR;
        }
        double maxErr = 0.0;
        for (size_t i = 0; i < 9600; ++i)
        {
            maxErr = std::max (maxErr, std::abs ((double) wet.l[i] - dry.l[i] - dl[i]));
            maxErr = std::max (maxErr, std::abs ((double) wet.r[i] - dry.r[i] - dr[i]));
        }
        CAPTURE ((int) m);
        CHECK (maxErr < 1e-6);
        CHECK (b.currentEarlyLevel() == Catch::Approx (0.75));
    }
}

TEST_CASE ("Reverb algorithms are distinct (IR) from each other and from the delays/modulators", "[fx][reverb]")
{
    FdnReverb hall (ReverbModel::hall), room (ReverbModel::room);
    const auto h = impulse (hall, params (Type::hall, 0.5f, 0.5f), 48000);
    const auto r = impulse (room, params (Type::room, 0.5f, 0.5f), 48000);
    // Room's first reflection comes long before the hall's; the hall rings longer.
    CHECK (firstNonZero (r.l) < firstNonZero (h.l));
    CHECK (firstNonZero (r.l) == (int) std::round (3.1 * 48.0));
    CHECK (firstNonZero (h.l) == (int) std::round (19.0 * 48.0));
    const double hTail = energy (h.l, 36000, 48000) / energy (h.l, 0, 48000);
    const double rTail = energy (r.l, 36000, 48000) / energy (r.l, 0, 48000);
    CAPTURE (hTail, rTail);
    CHECK (hTail > 10.0 * rTail);
    // A dense tail: in 150-200 ms (after the hall's 20 ms pre-delay and first
    // line round trips) most samples are non-zero; delays/modulators give at
    // most a few echoes there.
    int nonZero = 0;
    for (size_t i = 7200; i < 9600; ++i)
        nonZero += std::abs (h.l[i]) > 1e-6f ? 1 : 0;
    CHECK (nonZero > 2000);
    for (const auto other : { Type::bbd, Type::ddl, Type::chorus, Type::phaser1, Type::flanger1, Type::ringMod })
    {
        auto fx = makeEffect (other);
        const auto o = impulse (*fx, params (other, 0.5f, 0.5f), 9600);
        int nz = 0;
        for (size_t i = 7200; i < 9600; ++i)
            nz += std::abs (o.l[i]) > 1e-6f ? 1 : 0;
        CAPTURE ((int) other, nz);
        CHECK (nz < 200);
    }
}

TEST_CASE ("Reverb stereo: left and right tails are decorrelated", "[fx][reverb]")
{
    FdnReverb fx (ReverbModel::hall);
    const auto ir = impulse (fx, params (Type::hall, 0.6f, 0.0f), 48000);
    double lr = 0.0, ll = 0.0, rr = 0.0;
    for (size_t i = 9600; i < 48000; ++i)
    {
        lr += (double) ir.l[i] * ir.r[i];
        ll += (double) ir.l[i] * ir.l[i];
        rr += (double) ir.r[i] * ir.r[i];
    }
    const double corr = lr / std::sqrt (ll * rr);
    CAPTURE (corr);
    CHECK (std::abs (corr) < 0.3);
    CHECK (ll > 0.0);
    CHECK (rr == Catch::Approx (ll).epsilon (0.5)); // balanced
}

TEST_CASE ("Reverb input is mono: a left-only impulse equals half the both-channels one", "[fx][reverb]")
{
    FdnReverb a (ReverbModel::room), b (ReverbModel::room);
    const auto both = impulse (a, params (Type::room, 0.5f, 0.5f), 4800);
    b.prepare (kSr, 512);
    std::vector<float> l (4800, 0.0f), r (4800, 0.0f);
    l[0] = 1.0f;
    for (int i = 0; i < 4800; i += 512)
        b.process (l.data() + i, r.data() + i, std::min (512, 4800 - i), params (Type::room, 0.5f, 0.5f), {});
    double maxErr = 0.0;
    for (size_t i = 0; i < 4800; ++i)
        maxErr = std::max ({ maxErr, std::abs (l[i] - 0.5 * both.l[i]), std::abs (r[i] - 0.5 * both.r[i]) });
    CHECK (maxErr < 1e-6);
}

TEST_CASE ("Reverb time and reflections glide, primed at reset", "[fx][reverb]")
{
    FdnReverb fx (ReverbModel::room);
    fx.prepare (kSr, 480);
    std::vector<float> l (480, 0.0f), r (480, 0.0f);
    fx.process (l.data(), r.data(), 480, params (Type::room, 0.0f, 0.0f), {});
    CHECK (fx.currentRt60() == Catch::Approx (0.3).epsilon (1e-9)); // primed: no glide from a default
    CHECK (fx.currentEarlyLevel() == 0.0);
    fx.process (l.data(), r.data(), 480, params (Type::room, 1.0f, 1.0f), {});
    // after 10 ms of a 50 ms one-pole glide in ln-gain-per-sample and in level
    const double k = 1.0 - std::pow (1.0 - (1.0 - std::exp (-1.0 / (0.050 * kSr))), 480.0);
    const double d0 = -3.0 * std::log (10.0) / (0.3 * kSr), d1 = -3.0 * std::log (10.0) / (2.5 * kSr);
    const double d = d0 + k * (d1 - d0);
    CHECK (fx.currentRt60() == Catch::Approx (-3.0 * std::log (10.0) / (d * kSr)).epsilon (1e-6));
    CHECK (fx.currentEarlyLevel() == Catch::Approx (k).epsilon (1e-6));
    fx.reset();
    fx.process (l.data(), r.data(), 480, params (Type::room, 0.0f, 0.0f), {});
    CHECK (fx.currentRt60() == Catch::Approx (0.3).epsilon (1e-9));
}

TEST_CASE ("Reverb: block-size invariance, sync ignored, reset clears the tail", "[fx][reverb]")
{
    FdnReverb a (ReverbModel::hall), b (ReverbModel::hall), c (ReverbModel::hall);
    const auto big = impulse (a, params (Type::hall, 0.4f, 0.6f), 12000, 4000);
    const auto small = impulse (b, params (Type::hall, 0.4f, 0.6f), 12000, 1);
    const auto synced = impulse (c, params (Type::hall, 0.4f, 0.6f, true), 12000, 4000);
    CHECK (big.l == small.l);
    CHECK (big.r == small.r);
    CHECK (big.l == synced.l);

    // reset right after an impulse (still inside the pre-delay, taps and diffusers)
    a.reset();
    std::vector<float> l (12000, 0.0f), r (12000, 0.0f);
    l[0] = r[0] = 1.0f;
    a.process (l.data(), r.data(), 1, params (Type::hall, 0.4f, 0.6f), {});
    a.reset();
    l[0] = r[0] = 0.0f;
    a.process (l.data(), r.data(), 12000, params (Type::hall, 0.4f, 0.6f), {});
    CHECK (firstNonZero (l) == -1);
    CHECK (firstNonZero (r) == -1);
}

TEST_CASE ("Reverb extremes: bounded, finite, decays to exact silence", "[fx][reverb]")
{
    std::mt19937 rng (7);
    std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    for (const auto t : { Type::hall, Type::room, Type::plate })
        for (const float p1 : { 0.0f, 1.0f, std::nanf (""), INFINITY })
            for (const float p2 : { 0.0f, 1.0f, -INFINITY })
            {
                auto fx = makeEffect (t);
                fx->prepare (kSr, 512);
                std::vector<float> l (512), r (512);
                float peak = 0.0f;
                bool finite = true;
                for (int b = 0; b < 400; ++b) // ~4 s of full-scale noise
                {
                    for (int i = 0; i < 512; ++i)
                    {
                        l[(size_t) i] = u (rng);
                        r[(size_t) i] = u (rng);
                    }
                    fx->process (l.data(), r.data(), 512, params (t, p1, p2), {});
                    for (int i = 0; i < 512; ++i)
                    {
                        finite = finite && std::isfinite (l[(size_t) i]) && std::isfinite (r[(size_t) i]);
                        peak = std::max ({ peak, std::abs (l[(size_t) i]), std::abs (r[(size_t) i]) });
                    }
                }
                CAPTURE ((int) t, p1, p2, peak);
                CHECK (finite);
                CHECK (peak < 8.0f);
            }

    // After the input stops the room (shortest) decays to exact zeros (denormals flushed).
    FdnReverb fx (ReverbModel::room);
    fx.prepare (kSr, 4800);
    std::vector<float> l (4800, 0.5f), r (4800, -0.5f);
    fx.process (l.data(), r.data(), 4800, params (Type::room, 0.0f, 1.0f), {});
    bool silent = false;
    for (int b = 0; b < 400 && ! silent; ++b) // up to 40 s
    {
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        fx.process (l.data(), r.data(), 4800, params (Type::room, 0.0f, 1.0f), {});
        silent = firstNonZero (l) == -1 && firstNonZero (r) == -1;
    }
    CHECK (silent);
}

TEST_CASE ("Reverb feedback matrix: orthogonal Hadamard mixing spreads every line into all", "[fx][reverb]")
{
    constexpr int n = FdnReverb::kLines;
    for (int src = 0; src < n; ++src)
    {
        std::array<double, n> e {};
        e[(size_t) src] = 1.0;
        FdnReverb::mixLines (e);
        double energy = 0.0;
        for (int k = 0; k < n; ++k)
        {
            CAPTURE (src, k);
            // Sylvester Hadamard entry: (-1)^popcount(src & k) / sqrt(8)
            int bits = src & k, parity = 0;
            for (; bits != 0; bits &= bits - 1)
                parity ^= 1;
            CHECK (e[(size_t) k] == Catch::Approx ((parity ? -1.0 : 1.0) / std::sqrt (8.0)));
            energy += e[(size_t) k] * e[(size_t) k];
        }
        CHECK (energy == Catch::Approx (1.0)); // energy kept
        FdnReverb::mixLines (e); // H * H = I (symmetric orthogonal)
        for (int k = 0; k < n; ++k)
            CHECK (e[(size_t) k] == Catch::Approx (k == src ? 1.0 : 0.0).margin (1e-12));
    }
}

TEST_CASE ("Reverb matches an independent reference model sample by sample", "[fx][reverb]")
{
    // Re-derived from the documented structure: mono in, pre-delay, 4 all-pass
    // diffusers (g from the voicing), 8 lines (float storage) -> one-pole damping -> gain
    // 10^(-3 D / (RT fs)) -> Hadamard / sqrt 8 -> + 0.5 * (+-1 alternating) * v;
    // out = 0.35 * (sign pattern . lines) + ER taps * Param 2. Fixed settings, so no glide.
    for (const auto m : { ReverbModel::hall, ReverbModel::room, ReverbModel::plate })
    {
        const Type t = typeOf (m);
        FdnReverb fx (m);
        const auto& vc = fx.getVoicing();
        const float p1 = 0.3f, p2 = 0.8f;
        const int n = 12000;
        const auto ir = impulse (fx, params (t, p1, p2), n);

        auto smp = [] (double ms) { return (int) std::max (1.0, std::round (ms * 0.001 * kSr)); };
        const double rt = fx.rt60 (p1), dampA = 1.0 - std::exp (-2.0 * 3.141592653589793 * vc.dampHz / kSr);
        const int pre = smp (vc.preDelayMs);
        std::vector<double> x ((size_t) n, 0.0);
        x[0] = 1.0;
        std::array<std::vector<float>, 8> line;
        std::array<int, 8> D {};
        for (int k = 0; k < 8; ++k)
        {
            D[(size_t) k] = smp (vc.lineMs[(size_t) k]);
            line[(size_t) k].assign ((size_t) n + 1, 0.0f); // line[k][i] = value pushed at sample i
        }
        std::array<std::vector<float>, 4> dif;
        std::array<int, 4> Dd {};
        for (int k = 0; k < 4; ++k)
        {
            Dd[(size_t) k] = smp (vc.diffuserMs[(size_t) k]);
            dif[(size_t) k].assign ((size_t) n, 0.0f);
        }
        const double inS[8] = { 1, -1, 1, -1, 1, -1, 1, -1 }, oL[8] = { 1, 1, 1, 1, -1, -1, -1, -1 }, oR[8] = { 1, -1, -1, 1, 1, -1, -1, 1 };
        std::array<double, 8> damp {};
        auto past = [] (const std::vector<float>& v, int i, int d) { return i - d >= 0 ? (double) v[(size_t) (i - d)] : 0.0; };
        double maxErr = 0.0;
        for (int i = 0; i < n; ++i)
        {
            double erL = 0.0, erR = 0.0;
            for (const auto& tap : vc.taps)
            {
                const int d = smp (tap.ms);
                const double s = i - d >= 0 ? (double) (float) x[(size_t) (i - d)] : 0.0;
                erL += tap.gainL * s;
                erR += tap.gainR * s;
            }
            double v = i - pre >= 0 ? (double) (float) x[(size_t) (i - pre)] : 0.0;
            for (int k = 0; k < 4; ++k)
            {
                const double dl = past (dif[(size_t) k], i, Dd[(size_t) k]);
                const double w = v + vc.diffusion * dl;
                dif[(size_t) k][(size_t) i] = (float) w;
                v = dl - vc.diffusion * w;
            }
            double y[8], outL = 0.0, outR = 0.0;
            for (int k = 0; k < 8; ++k)
            {
                const double o = past (line[(size_t) k], i, D[(size_t) k]);
                outL += oL[k] * o;
                outR += oR[k] * o;
                damp[(size_t) k] += dampA * (o - damp[(size_t) k]);
                y[k] = std::pow (10.0, -3.0 * D[(size_t) k] / (rt * kSr)) * damp[(size_t) k];
            }
            double hY[8];
            for (int r = 0; r < 8; ++r)
            {
                hY[r] = 0.0;
                for (int c = 0; c < 8; ++c)
                    hY[r] += (__builtin_popcount (r & c) % 2 ? -1.0 : 1.0) * y[c] / std::sqrt (8.0);
            }
            for (int k = 0; k < 8; ++k)
                line[(size_t) k][(size_t) i] = (float) (hY[k] + 0.5 * inS[k] * v);
            const double refL = 0.35 * outL + p2 * erL, refR = 0.35 * outR + p2 * erR;
            maxErr = std::max ({ maxErr, std::abs (refL - ir.l[(size_t) i]), std::abs (refR - ir.r[(size_t) i]) });
        }
        CAPTURE ((int) m, maxErr);
        CHECK (maxErr < 1e-5);
    }
}

TEST_CASE ("Plate is distinct from hall and room: immediate onset, dense start, bright tail", "[fx][reverb]")
{
    FdnReverb plate (ReverbModel::plate), hall (ReverbModel::hall), room (ReverbModel::room);
    CHECK (dynamic_cast<FdnReverb*> (makeEffect (Type::plate).get())->getModel() == ReverbModel::plate);
    const auto& pv = plate.getVoicing();
    CHECK (pv.diffusion > reverbVoicing (ReverbModel::room).diffusion);
    CHECK (plate.rt60 (0.0f) == Catch::Approx (0.5));
    CHECK (plate.rt60 (1.0f) == Catch::Approx (5.0));

    // Same reverb time (1.5 s) for all three, so only the structure differs.
    auto p1For = [] (const FdnReverb& r, double rt) {
        const auto& v = r.getVoicing();
        return (float) (std::log (rt / v.minRt) / std::log (v.maxRt / v.minRt));
    };
    const auto ip = impulse (plate, params (Type::plate, p1For (plate, 1.5), 0.5f), 48000);
    const auto ih = impulse (hall, params (Type::hall, p1For (hall, 1.5), 0.5f), 48000);
    const auto ir = impulse (room, params (Type::room, p1For (room, 1.5), 0.5f), 48000);

    // Onset: the plate's first reflection at 1.3 ms, before the room's 3.1 ms.
    CHECK (firstNonZero (ip.l) == (int) std::round (1.3 * 48.0));
    CHECK (firstNonZero (ip.l) < firstNonZero (ir.l));
    // Late reverb alone (Param 2 = 0) starts after 1 ms pre-delay + the 4.1 ms line.
    FdnReverb late (ReverbModel::plate);
    const auto lateIr = impulse (late, params (Type::plate, 0.5f, 0.0f), 960);
    CHECK (firstNonZero (lateIr.l) == 48 + 197);
    // ... and its first sample is 0.35 (output) * 0.5 (input) * g^4 (four all-pass
    // diffusers pass -g immediately): pins the plate's diffusion g = 0.75.
    CHECK (lateIr.l[245] == Catch::Approx (0.35 * 0.5 * std::pow (0.75, 4)).epsilon (1e-6));

    // Density in 10-30 ms (late reverb only): the plate is already dense.
    auto density = [] (const Ir& x) {
        int nz = 0;
        for (size_t i = 480; i < 1440; ++i)
            nz += std::abs (x.l[i]) > 1e-6f ? 1 : 0;
        return nz;
    };
    FdnReverb p0 (ReverbModel::plate), h0 (ReverbModel::hall), r0 (ReverbModel::room);
    const int dp = density (impulse (p0, params (Type::plate, 0.5f, 0.0f), 1440));
    const int dr = density (impulse (r0, params (Type::room, 0.5f, 0.0f), 1440));
    const int dh = density (impulse (h0, params (Type::hall, 0.5f, 0.0f), 1440));
    CAPTURE (dp, dr, dh);
    CHECK (dp > 700);
    CHECK (dp > dr + 200);
    CHECK (dh == 0); // the hall has not started yet (20 ms pre-delay + 29.7 ms line)

    // Brightness: share of first-difference energy in 0.3-0.6 s of the tail.
    auto bright = [] (const Ir& x) {
        double hi = 0.0, all = 0.0;
        for (size_t i = 14400; i < 28800; ++i)
        {
            const double d = (double) x.l[i] - x.l[i - 1];
            hi += d * d;
            all += (double) x.l[i] * x.l[i];
        }
        return hi / all;
    };
    const double bp = bright (ip), bh = bright (ih), br = bright (ir);
    CAPTURE (bp, bh, br);
    CHECK (bp > 10.0 * br); // far brighter than the room (measured ~20x)
    CHECK (bp > bh);        // and at least as bright as the hall (measured ~1.1x)
}

TEST_CASE ("Reverb tails have no strong periodicity (line lengths not commensurate)", "[fx][reverb]")
{
    // Largest normalised autocorrelation of the left tail (0.2-1.0 s) over
    // lags 1-100 ms, at a 1.5 s reverb time. Measured: hall 0.21, room 0.37,
    // plate 0.37; plate lines in integer ratios (4, 6, 8, 8 ... 16 ms) give
    // 0.48, all-equal lines 0.91. An FDN tail always keeps some, so this only
    // catches gross cases: the same ratios with the first line at 4.1 ms
    // still give 0.37.
    struct Case
    {
        ReverbModel m;
        double limit;
    };
    for (const auto c : { Case { ReverbModel::hall, 0.30 }, Case { ReverbModel::room, 0.42 }, Case { ReverbModel::plate, 0.42 } })
    {
        FdnReverb fx (c.m);
        const auto& v = fx.getVoicing();
        const float p1 = (float) (std::log (1.5 / v.minRt) / std::log (v.maxRt / v.minRt));
        const auto ir = impulse (fx, params (typeOf (c.m), p1, 0.0f), 72000);
        double e = 0.0;
        for (size_t i = 9600; i < 48000; ++i)
            e += (double) ir.l[i] * ir.l[i];
        double worst = 0.0;
        for (size_t lag = 48; lag < 4800; ++lag)
        {
            double s = 0.0;
            for (size_t i = 9600; i < 48000; ++i)
                s += (double) ir.l[i] * ir.l[i + lag];
            worst = std::max (worst, std::abs (s) / e);
        }
        CAPTURE ((int) c.m, worst);
        CHECK (worst < c.limit);
    }
}
