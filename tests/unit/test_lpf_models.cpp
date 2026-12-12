// NOC-DSP-LPF-002 part 1: the three nonlinear LPF candidates.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <complex>
#include <random>
#include <vector>

#include "dsp/filters/LadderLowpass.h"
#include "dsp/filters/LpfModels.h"

using namespace nocturne::dsp;

namespace
{
constexpr double kSr = 48000.0;
constexpr double kPiD = 3.141592653589793;

template <typename F>
std::vector<double> run (F& f, const std::vector<double>& in, double fc, float res)
{
    std::vector<double> out (in.size());
    for (size_t i = 0; i < in.size(); ++i)
        out[i] = f.process ((float) in[i], fc, res);
    return out;
}

std::vector<double> sine (double hz, double amp, int n)
{
    std::vector<double> v ((size_t) n);
    for (int i = 0; i < n; ++i)
        v[(size_t) i] = amp * std::sin (2.0 * kPiD * hz * i / kSr);
    return v;
}

double magnitudeAt (const std::vector<double>& x, size_t from, double hz)
{
    std::complex<double> acc;
    for (size_t i = from; i < x.size(); ++i)
        acc += x[i] * std::polar (1.0, -2.0 * kPiD * hz * (double) i / kSr);
    return 2.0 * std::abs (acc) / (double) (x.size() - from);
}

/** THD of a steady tone: harmonics 2..10 relative to the fundamental. */
double thd (const std::vector<double>& x, size_t from, double hz)
{
    const double f = magnitudeAt (x, from, hz);
    double h = 0.0;
    for (int n = 2; n <= 10; ++n)
        h += std::pow (magnitudeAt (x, from, hz * n), 2.0);
    return std::sqrt (h) / f;
}

/** Frequency of a steady oscillation from rising zero crossings. */
double zeroCrossingHz (const std::vector<double>& x, size_t from)
{
    double first = -1.0, last = -1.0;
    int count = 0;
    for (size_t i = from + 1; i < x.size(); ++i)
        if (x[i - 1] < 0.0 && x[i] >= 0.0)
        {
            const double t = (double) (i - 1) + x[i - 1] / (x[i - 1] - x[i]);
            if (first < 0.0)
                first = t;
            last = t;
            ++count;
        }
    return count > 1 ? (count - 1) * kSr / (last - first) : 0.0;
}
} // namespace

TEST_CASE ("LPF candidates: small signals behave like the linear 4-pole", "[lpf][lpf-models]")
{
    // At 1e-4 the tanh is linear: the two TPT candidates equal the baseline's
    // linear ZDF solve (same g, k and output gain), sample by sample.
    std::vector<double> imp (4800, 0.0);
    imp[0] = 1e-4;
    for (const float res : { 0.0f, 0.5f, 0.9f })
        for (const double fc : { 200.0, 2000.0, 12000.0 })
        {
            LadderLowpass base;
            lpf::TptNl t;
            lpf::Newton nw;
            base.prepare (kSr);
            t.prepare (kSr);
            nw.prepare (kSr);
            const auto b = run (base, imp, fc, res), a = run (t, imp, fc, res), c = run (nw, imp, fc, res);
            double eT = 0.0, eN = 0.0, peak = 0.0;
            for (size_t i = 0; i < imp.size(); ++i)
            {
                eT = std::max (eT, std::abs (a[i] - b[i]));
                eN = std::max (eN, std::abs (c[i] - b[i]));
                peak = std::max (peak, std::abs (b[i]));
            }
            CAPTURE (res, fc, eT / peak, eN / peak);
            CHECK (eT < 1e-6 * peak);
            CHECK (eN < 1e-6 * peak);
        }
    // The ODE runs in real time: at the cutoff (no resonance) four poles give 1/4.
    lpf::Ode o;
    o.prepare (kSr);
    const auto y = run (o, sine (1000.0, 1e-3, 24000), 1000.0, 0.0f);
    CHECK (magnitudeAt (y, 12000, 1000.0) / 1e-3 == Catch::Approx (0.25).epsilon (0.02));
}

TEST_CASE ("LPF candidates: the tanh knee saturates loud input, quiet input stays clean", "[lpf][lpf-models]")
{
    auto check = [] (auto& f, const char* name) {
        f.prepare (kSr);
        // an OTA stage distorts when its input runs ahead of its output: near the cutoff
        const auto quiet = run (f, sine (110.0, 0.01, 24000), 150.0, 0.0f);
        f.reset();
        const auto loud = run (f, sine (110.0, 2.0, 24000), 150.0, 0.0f);
        const double tq = thd (quiet, 4800, 110.0), tl = thd (loud, 4800, 110.0);
        CAPTURE (name, tq, tl);
        CHECK (tq < 1e-3);
        CHECK (tl > 0.01);
    };
    lpf::TptNl t;
    lpf::Newton n;
    lpf::Ode o;
    check (t, "tpt");
    check (n, "newton");
    check (o, "ode");
}

TEST_CASE ("LPF candidates self-oscillate below the cutoff at a bounded, steady level", "[lpf][lpf-models]")
{
    // Saturated, the tanh stages slow down: the oscillation sits below fc.
    // Measured f/fc: Newton and Ode 0.851 at 220 / 1000 / 4000 Hz (track the
    // cutoff to 0.1 %); TptNl 0.87 / 0.92 / 0.98 — its one-step linearisation is
    // inexact at full oscillation, so its pitch drifts ~2 semitones over the range.
    auto check = [] (auto& f, const char* name, double fc, double ratioLo, double ratioHi) {
        f.prepare (kSr);
        std::vector<double> in (96000, 0.0);
        in[0] = 0.01; // a kick
        const auto y = run (f, in, fc, 1.0f);
        double peak1 = 0.0, peak2 = 0.0;
        for (size_t i = 48000; i < 72000; ++i)
            peak1 = std::max (peak1, std::abs (y[i]));
        for (size_t i = 72000; i < 96000; ++i)
            peak2 = std::max (peak2, std::abs (y[i]));
        const double hz = zeroCrossingHz (y, 48000);
        CAPTURE (name, fc, hz, peak1, peak2);
        CHECK (hz / fc > ratioLo);
        CHECK (hz / fc < ratioHi);
        CHECK (peak2 > 0.2);                                  // oscillating
        CHECK (peak2 < 4.0);                                  // bounded
        CHECK (peak2 == Catch::Approx (peak1).epsilon (0.02)); // steady
    };
    for (const double fc : { 220.0, 1000.0, 4000.0 })
    {
        lpf::TptNl t;
        lpf::Newton n;
        lpf::Ode o;
        check (t, "tpt", fc, 0.85, 1.0);
        check (n, "newton", fc, 0.846, 0.856);
        check (o, "ode", fc, 0.846, 0.856);
    }
}

TEST_CASE ("LPF Newton: iterations bounded, no fallback in normal use, exact fallback when capped", "[lpf][lpf-models]")
{
    std::mt19937 rng (5);
    std::uniform_real_distribution<float> u (-3.0f, 3.0f);
    lpf::Newton n;
    n.prepare (kSr);
    int maxIt = 0;
    long sumIt = 0;
    double maxRes = 0.0;
    bool finite = true;
    for (int i = 0; i < 96000; ++i)
    {
        const double fc = 50.0 + 15000.0 * (0.5 + 0.5 * std::sin (i * 1e-4));
        const float y = n.process (u (rng), fc, (float) (0.5 + 0.5 * std::sin (i * 3e-5)));
        finite = finite && std::isfinite (y);
        maxIt = std::max (maxIt, n.getLastIterations());
        sumIt += n.getLastIterations();
        maxRes = std::max (maxRes, n.getLastResidual());
    }
    const double meanIt = (double) sumIt / 96000.0;
    CAPTURE (maxIt, meanIt, maxRes, n.getFallbacks());
    CHECK (finite);
    CHECK (maxIt <= lpf::Newton::kMaxIterations);
    CHECK (meanIt < 4.5);          // measured 4.07: quadratic convergence from the TptNl start
    CHECK (maxRes < 1e-9);         // the trapezoidal equations really are solved
    CHECK (n.getFallbacks() == 0); // full-scale x3 noise, swept cutoff and resonance

    // With no iteration allowed nothing converges: every sample takes the
    // TptNl answer, so the output equals TptNl exactly.
    lpf::Newton capped;
    lpf::TptNl t;
    capped.prepare (kSr);
    capped.setIterationCap (0);
    t.prepare (kSr);
    const auto in = sine (110.0, 2.0, 4800);
    const auto a = run (capped, in, 3000.0, 0.7f), b = run (t, in, 3000.0, 0.7f);
    CHECK (a == b);
    CHECK (capped.getFallbacks() == 4800);
    CHECK (capped.getLastIterations() == 0);
}

TEST_CASE ("LPF Newton: no fallback for a loud saw or square into a wide-open, self-oscillating filter", "[lpf][lpf-models]")
{
    // An undamped Newton falls into a 2-cycle here (step stuck at ~10); the
    // backtracking line search removes it. Measured worst case: 10 iterations
    // for the +-100 square (the input limit), 7 for the saws.
    for (const double sr : { 48000.0, 96000.0 })
        for (const double amp : { 1.0, 2.0, 5.0, 100.0 })
        {
            lpf::Newton n;
            n.prepare (sr);
            int maxIt = 0;
            for (int i = 0; i < (int) sr; ++i)
            {
                const double ph = std::fmod (110.0 * i / sr, 1.0);
                const double x = amp > 50.0 ? (ph < 0.5 ? amp : -amp) : amp * (2.0 * ph - 1.0);
                n.process ((float) x, 0.44 * sr, 1.0f);
                maxIt = std::max (maxIt, n.getLastIterations());
            }
            CAPTURE (sr, amp, maxIt);
            CHECK (n.getFallbacks() == 0);
        }
}

TEST_CASE ("LPF Ode: fourth-order accurate against a 64-substep reference", "[lpf][lpf-models]")
{
    auto maxError = [] (int substeps) {
        lpf::Ode a, ref;
        a.prepare (kSr);
        ref.prepare (kSr);
        a.setSubsteps (substeps);
        ref.setSubsteps (64);
        double e = 0.0;
        for (int i = 0; i < 9600; ++i)
        {
            const float x = (float) (2.0 * std::sin (2.0 * kPiD * 440.0 * i / kSr));
            e = std::max (e, std::abs ((double) a.process (x, 8000.0, 0.9f) - (double) ref.process (x, 8000.0, 0.9f)));
        }
        return e;
    };
    const double e4 = maxError (lpf::Ode::kSubsteps), e8 = maxError (8);
    CAPTURE (e4, e8); // measured 3.0e-5 and 2.0e-6 (peak output 0.63)
    CHECK (e4 < 1e-4);
    CHECK (e4 / e8 > 10.0); // halving h divides the error by ~16 (2^4)
}

TEST_CASE ("LPF candidates: self-oscillation ratio holds at 96 kHz up to 10 kHz", "[lpf][lpf-models]")
{
    // At 48 kHz, Newton's oscillation locks to whole or simple-fraction sample
    // periods above ~6 kHz (e.g. exactly 8 kHz = 48 kHz / 6 for fc = 10 kHz);
    // at 96 kHz the ratio holds (Newton measured 0.852 at 10 kHz).
    constexpr double sr = 96000.0;
    auto ratio = [] (auto& f, double fc) {
        f.prepare (sr);
        std::vector<double> y (192000);
        for (size_t i = 0; i < y.size(); ++i)
            y[i] = f.process (i == 0 ? 0.01f : 0.0f, fc, 1.0f);
        double first = -1.0, last = -1.0;
        int count = 0;
        for (size_t i = 96001; i < y.size(); ++i)
            if (y[i - 1] < 0.0 && y[i] >= 0.0)
            {
                const double t = (double) (i - 1) + y[i - 1] / (y[i - 1] - y[i]);
                if (first < 0.0)
                    first = t;
                last = t;
                ++count;
            }
        return (count - 1) * sr / (last - first) / fc;
    };
    for (const double fc : { 1000.0, 10000.0 })
    {
        lpf::Newton n;
        lpf::Ode o;
        const double rn = ratio (n, fc), ro = ratio (o, fc);
        CAPTURE (fc, rn, ro);
        CHECK (rn > 0.846);
        CHECK (rn < 0.856);
        CHECK (ro > 0.846);
        CHECK (ro < 0.856);
    }
}

TEST_CASE ("LPF candidates: a decay reaches exact zero (no denormal tail)", "[lpf][lpf-models]")
{
    auto check = [] (auto& f, const char* name) {
        f.prepare (kSr);
        f.process (1.0f, 1000.0, 0.5f);
        float y = 1.0f;
        for (int i = 0; i < 48000; ++i)
            y = f.process (0.0f, 1000.0, 0.5f);
        CAPTURE (name, y);
        CHECK (y == 0.0f);
    };
    lpf::TptNl t;
    lpf::Newton n;
    lpf::Ode o;
    check (t, "tpt");
    check (n, "newton");
    check (o, "ode");
}

TEST_CASE ("LPF candidates: Newton is the exact solution the TptNl estimate approximates", "[lpf][lpf-models]")
{
    // Driven hard, the one-step estimate and the exact solve differ a little;
    // the exact one has (by construction) no equation residual.
    lpf::Newton n;
    lpf::TptNl t;
    n.prepare (kSr);
    t.prepare (kSr);
    const auto in = sine (110.0, 2.0, 24000);
    const auto a = run (n, in, 150.0, 0.5f), b = run (t, in, 150.0, 0.5f);
    double diff = 0.0, peak = 0.0;
    for (size_t i = 0; i < in.size(); ++i)
    {
        diff = std::max (diff, std::abs (a[i] - b[i]));
        peak = std::max (peak, std::abs (a[i]));
    }
    CAPTURE (diff, peak);
    CHECK (diff > 1e-4 * peak); // they really differ when driven
    CHECK (diff < 0.1 * peak);  // but not by much
}

TEST_CASE ("LPF candidates: extremes stay finite, reset clears", "[lpf][lpf-models]")
{
    auto check = [] (auto& f, const char* name) {
        f.prepare (kSr);
        bool finite = true;
        const float ins[] = { 1e6f, -1e6f, NAN, INFINITY, 0.0f, 1.0f };
        const double fcs[] = { 0.0, 1e9, NAN, -5.0, 1000.0 };
        const float rs[] = { 0.0f, 1.0f, 5.0f, NAN, -1.0f };
        for (const float x : ins)
            for (const double fc : fcs)
                for (const float r : rs)
                    for (int i = 0; i < 64; ++i)
                        finite = finite && std::isfinite (f.process (x, fc, r));
        CAPTURE (name);
        CHECK (finite);
        f.reset();
        bool silent = true;
        for (int i = 0; i < 64; ++i)
            silent = silent && f.process (0.0f, 1000.0, 1.0f) == 0.0f;
        CHECK (silent);
    };
    lpf::TptNl t;
    lpf::Newton n;
    lpf::Ode o;
    check (t, "tpt");
    check (n, "newton");
    check (o, "ode");
}

TEST_CASE ("LPF candidates: one bad input sample does not stop a self-oscillating filter", "[lpf][lpf-models]")
{
    auto check = [] (auto& f, const char* name) {
        f.prepare (kSr);
        f.process (0.01f, 1000.0, 1.0f);
        for (int i = 0; i < 48000; ++i)
            f.process (0.0f, 1000.0, 1.0f);
        f.process (NAN, 1000.0, 1.0f); // treated as silence
        double peak = 0.0;
        for (int i = 0; i < 4800; ++i)
            peak = std::max (peak, (double) std::abs (f.process (0.0f, 1000.0, 1.0f)));
        CAPTURE (name, peak);
        CHECK (peak > 0.2);
    };
    lpf::TptNl t;
    lpf::Newton n;
    lpf::Ode o;
    check (t, "tpt");
    check (n, "newton");
    check (o, "ode");
}

TEST_CASE ("LPF candidates: input beyond +-100 is limited to +-100", "[lpf][lpf-models]")
{
    auto check = [] (auto& a, auto& b, const char* name) {
        a.prepare (kSr);
        b.prepare (kSr);
        bool same = true;
        for (int i = 0; i < 4800; ++i)
        {
            const float sgn = (i / 100) % 2 ? -1.0f : 1.0f;
            same = same && a.process (sgn * 1.0e6f, 2000.0, 0.8f) == b.process (sgn * 100.0f, 2000.0, 0.8f);
        }
        CAPTURE (name);
        CHECK (same);
    };
    lpf::TptNl t1, t2;
    lpf::Newton n1, n2;
    lpf::Ode o1, o2;
    check (t1, t2, "tpt");
    check (n1, n2, "newton");
    check (o1, o2, "ode");
}
