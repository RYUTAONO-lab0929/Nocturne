// NOC-DSP-DIST-001 (#26): the stereo distortion (docs/architecture/DISTORTION.md).
// Acceptance: alias-safe, bit-exact bypass at 0. Curve and drive range are
// INFERRED (U-DIST-1); the tests pin the design, not the hardware.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

#include "../../tools/analysis/OscAlias.h"
#include "dsp/effects/Distortion.h"
#include "dsp/params/HardwareMapping.h"

using namespace nocturne;
using namespace nocturne::analysis;
using dsp::fx::Distortion;

namespace
{
// Window-normalised amplitudes of harmonics 1..count of a periodic signal of m bins.
std::vector<double> harmonics (const std::vector<double>& x, int m, int count)
{
    std::vector<std::complex<double>> a ((size_t) kFftSize);
    double wsum = 0.0;
    for (int i = 0; i < kFftSize; ++i)
    {
        const double t = kTwoPi * i / kFftSize;
        const double w = 0.35875 - 0.48829 * std::cos (t) + 0.14128 * std::cos (2 * t) - 0.01168 * std::cos (3 * t);
        wsum += w;
        a[(size_t) i] = x[(size_t) i] * w;
    }
    fft (a);
    std::vector<double> h ((size_t) count + 1, 0.0);
    for (int k = 1; k <= count; ++k)
    {
        REQUIRE ((long long) k * m < kFftSize / 2); // a harmonic above Nyquist has no bin
        h[(size_t) k] = 2.0 * std::abs (a[(size_t) (k * m)]) / wsum;
    }
    return h;
}

/** kFftSize samples of the distortion's left output for a sine of m bins, after settling. */
std::vector<double> renderSine (double sr, double amount, double amp, int m)
{
    const double f0 = m * sr / kFftSize;
    Distortion d;
    d.setAmount (amount);
    d.prepare (sr); // starts at the amount, fully processed
    std::vector<double> y ((size_t) kFftSize);
    for (int i = -8192; i < kFftSize; ++i)
    {
        float l = (float) (amp * std::sin (kTwoPi * f0 * i / sr)), r = l;
        d.process (&l, &r, 1);
        if (i >= 0)
            y[(size_t) i] = l;
    }
    return y;
}

/** The same curve with no oversampling and no ADAA (the alias reference). */
std::vector<double> renderNaive (double sr, double amount, double amp, int m)
{
    const double f0 = m * sr / kFftSize;
    const double g = amount * Distortion::kMaxDrive;
    std::vector<double> y ((size_t) kFftSize);
    for (int i = 0; i < kFftSize; ++i)
        y[(size_t) i] = std::tanh (g * (double) (float) (amp * std::sin (kTwoPi * f0 * i / sr))) / std::tanh (g);
    return y;
}

std::vector<float> noise (int n, float scale, unsigned seed)
{
    std::mt19937 rng (seed);
    std::normal_distribution<float> dist (0.0f, scale);
    std::vector<float> v ((size_t) n);
    for (auto& s : v)
        s = dist (rng);
    return v;
}
} // namespace

TEST_CASE ("Distortion: amount 0 is a bit-exact bypass", "[dist]")
{
    auto inL = noise (4096, 2.0f, 1), inR = noise (4096, 0.5f, 2);
    inL[100] = 1e30f;
    inL[200] = -std::numeric_limits<float>::infinity();
    inR[300] = std::numeric_limits<float>::denorm_min();

    SECTION ("fresh, at the default amount")
    {
        Distortion d;
        d.prepare (48000.0);
        CHECK (d.isBypassed());
        auto l = inL, r = inR;
        d.process (l.data(), r.data(), (int) l.size());
        CHECK (std::memcmp (l.data(), inL.data(), l.size() * sizeof (float)) == 0);
        CHECK (std::memcmp (r.data(), inR.data(), r.size() * sizeof (float)) == 0);
    }
    SECTION ("after distorting, once the fade back to 0 is over")
    {
        Distortion d;
        d.prepare (48000.0);
        d.setAmount (1.0);
        auto warm = noise (4800, 0.7f, 3), warmR = warm;
        d.process (warm.data(), warmR.data(), (int) warm.size());
        d.setAmount (0.0);
        const int fade = 480; // 10 ms
        auto tail = noise (fade, 0.7f, 4), tailR = tail;
        d.process (tail.data(), tailR.data(), fade);
        CHECK (d.isBypassed());
        auto l = inL, r = inR;
        d.process (l.data(), r.data(), (int) l.size());
        CHECK (std::memcmp (l.data(), inL.data(), l.size() * sizeof (float)) == 0);
        CHECK (std::memcmp (r.data(), inR.data(), r.size() * sizeof (float)) == 0);
    }
    SECTION ("a mono bus (same pointer twice)")
    {
        Distortion d;
        d.prepare (44100.0);
        auto m = inL;
        d.process (m.data(), m.data(), (int) m.size());
        CHECK (std::memcmp (m.data(), inL.data(), m.size() * sizeof (float)) == 0);
    }
}

TEST_CASE ("Distortion: the fade to and from 0 takes kFadeMs and has no jump", "[dist]")
{
    const double sr = 48000.0;
    const int fade = 480; // 10 ms at 48 kHz (the documented fade, DISTORTION.md)
    Distortion d;
    d.prepare (sr);
    std::vector<float> y;
    auto run = [&] (int n) {
        for (int i = 0; i < n; ++i)
        {
            const int k = (int) y.size();
            float l = (float) (0.5 * std::sin (kTwoPi * 220.0 * k / sr)), r = l;
            d.process (&l, &r, 1);
            y.push_back (l);
        }
    };
    run (1000);
    d.setAmount (1.0);
    CHECK_FALSE (d.isBypassed());
    run (4800);
    d.setAmount (0.0);
    run (fade - 1);
    CHECK_FALSE (d.isBypassed()); // still fading out
    run (1);
    CHECK (d.isBypassed());
    run (1000);
    // A 220 Hz sine at 0.5 moves at most about 0.0145 per sample; driven to full
    // amount it moves at most about 5x that near zero crossings. A switch with no
    // fade, or a filter restart, jumps far more.
    double worst = 0.0;
    for (size_t i = 1; i < y.size(); ++i)
        worst = std::max (worst, (double) std::abs (y[i] - y[i - 1]));
    CHECK (worst < 0.08);
}

TEST_CASE ("Distortion: curve and drive range (third harmonic and gain at small level)", "[dist]")
{
    // f(x) = tanh (g x) / tanh (g), g = 5 * amount. For x = A sin, with u = g A small:
    // H1 = (u - u^3/4) / tanh g, H3 = (u^3/12 - u^5/24) / tanh g (series of tanh).
    const double sr = 48000.0;
    const int m = fundamentalBins (sr, 1000.0);
    for (const double amount : { 0.1, 0.2, 0.4 })
    {
        const double g = Distortion::kMaxDrive * amount;
        CHECK (g == Catch::Approx (5.0 * amount)); // the documented range end
        const double a = 0.1 / g;                  // u = 0.1
        const double u = g * a;
        const auto h = harmonics (renderSine (sr, amount, a, m), m, 5);
        const double h1 = (u - u * u * u / 4.0) / std::tanh (g);
        const double h3 = (u * u * u / 12.0 - std::pow (u, 5) / 24.0) / std::tanh (g);
        CAPTURE (amount, h[1], h1, h[3], h3);
        CHECK (h[1] == Catch::Approx (h1).epsilon (1e-3));
        CHECK (h[3] == Catch::Approx (h3).epsilon (0.01));
        CHECK (h[2] < 1e-7 * h[1]); // odd curve: no even harmonics
        CHECK (h[4] < 1e-7 * h[1]);
    }
}

TEST_CASE ("Distortion: THD rises with the amount; full scale stays near full scale", "[dist]")
{
    const double sr = 48000.0;
    const int m = fundamentalBins (sr, 500.0);
    double previous = 0.0;
    for (const double amount : { 0.05, 0.1, 0.2, 0.4, 0.6, 0.8, 1.0 })
    {
        const auto h = harmonics (renderSine (sr, amount, 0.5, m), m, 15);
        double sum = 0.0;
        for (int k = 2; k <= 15; ++k)
            sum += h[(size_t) k] * h[(size_t) k];
        const double thd = std::sqrt (sum) / h[1];
        CAPTURE (amount, thd);
        CHECK (thd > previous * 1.2);
        previous = thd;
    }
    CHECK (previous > 0.15); // full amount at half scale: clearly distorted
    // f(1) = 1: a full-scale sine comes out with its peaks near full scale.
    const auto y = renderSine (sr, 1.0, 1.0, m);
    double peak = 0.0;
    for (const double s : y)
        peak = std::max (peak, std::abs (s));
    CHECK (peak > 0.97);
    CHECK (peak < 1.1);
}

TEST_CASE ("Distortion: alias-safe (4x IIR oversampling + ADAA)", "[dist]")
{
    // Alias power / harmonic power inside 20 Hz-20 kHz, measured as in
    // docs/validation/OSC_ALIASING.md. Thresholds are the measured values
    // (DISTORTION.md) with a few dB of margin.
    struct Case
    {
        double sr, hz, amount, amp, maxDb;
    };
    const Case cases[] = {
        { 44100.0, 3000.0, 1.0, 1.0, -105.0 },  { 44100.0, 6000.0, 1.0, 1.0, -95.0 },
        { 44100.0, 10000.0, 1.0, 1.0, -62.0 },  { 48000.0, 10000.0, 1.0, 1.0, -70.0 },
        { 48000.0, 6000.0, 0.5, 0.5, -130.0 },  { 48000.0, 10000.0, 0.5, 0.5, -120.0 },
        { 96000.0, 10000.0, 1.0, 1.0, -110.0 }, { 96000.0, 6000.0, 1.0, 1.0, -112.0 },
    };
    for (const auto& c : cases)
    {
        const int m = fundamentalBins (c.sr, c.hz);
        const auto ours = measure (renderSine (c.sr, c.amount, c.amp, m), c.sr, m);
        const auto naive = measure (renderNaive (c.sr, c.amount, c.amp, m), c.sr, m);
        CAPTURE (c.sr, c.hz, c.amount, c.amp, ours.ratioDb, naive.ratioDb);
        CHECK (ours.ratioDb < c.maxDb);
        CHECK (ours.ratioDb < naive.ratioDb - 50.0);
    }
}

TEST_CASE ("Distortion: flat passband at a tiny amount (the filters are transparent)", "[dist]")
{
    for (const double sr : { 44100.0, 48000.0 })
        for (const double hz : { 20.0, 1000.0, 10000.0, 16000.0, 19000.0, 20000.0 })
        {
            Distortion d;
            d.setAmount (1e-4);
            d.prepare (sr);
            double sc = 0.0, ss = 0.0;
            const int n = (int) sr, skip = 2000;
            for (int i = 0; i < n + skip; ++i)
            {
                const double ph = kTwoPi * hz * i / sr;
                float l = (float) (0.5 * std::sin (ph)), r = l;
                d.process (&l, &r, 1);
                if (i >= skip)
                {
                    sc += l * std::cos (ph);
                    ss += l * std::sin (ph);
                }
            }
            const double gainDb = 20.0 * std::log10 (2.0 * std::hypot (sc, ss) / n / 0.5);
            CAPTURE (sr, hz, gainDb);
            CHECK (std::abs (gainDb) < 0.01);
        }
}

TEST_CASE ("Distortion: channels are independent and identical", "[dist]")
{
    const auto a = noise (2048, 0.6f, 7), b = noise (2048, 0.3f, 8);
    Distortion d1, d2;
    for (auto* d : { &d1, &d2 })
    {
        d->setAmount (0.7);
        d->prepare (48000.0);
    }
    auto l1 = a, r1 = b, l2 = b, r2 = a;
    d1.process (l1.data(), r1.data(), 2048);
    d2.process (l2.data(), r2.data(), 2048);
    CHECK (std::memcmp (l1.data(), r2.data(), 2048 * sizeof (float)) == 0);
    CHECK (std::memcmp (r1.data(), l2.data(), 2048 * sizeof (float)) == 0);

    Distortion d3;
    d3.setAmount (1.0);
    d3.prepare (48000.0);
    auto l3 = a;
    std::vector<float> r3 (2048, 0.0f);
    d3.process (l3.data(), r3.data(), 2048);
    for (const float s : r3)
        REQUIRE (s == 0.0f); // nothing leaks from left to right
}

TEST_CASE ("Distortion: non-finite input becomes silence for that sample, state recovers", "[dist]")
{
    auto in = noise (1024, 0.5f, 9);
    auto bad = in;
    bad[10] = std::numeric_limits<float>::quiet_NaN();
    bad[20] = std::numeric_limits<float>::infinity();
    auto good = in;
    good[10] = 0.0f;
    good[20] = 0.0f;
    Distortion d1, d2;
    for (auto* d : { &d1, &d2 })
    {
        d->setAmount (1.0);
        d->prepare (48000.0);
    }
    auto r1 = bad, r2 = good;
    d1.process (bad.data(), r1.data(), 1024);
    d2.process (good.data(), r2.data(), 1024);
    for (int i = 0; i < 1024; ++i)
    {
        REQUIRE (std::isfinite (bad[(size_t) i]));
        REQUIRE (bad[(size_t) i] == good[(size_t) i]);
    }
}

TEST_CASE ("Distortion: panel amount 0-127 maps linearly to 0-1", "[dist]")
{
    namespace hw = dsp::hw;
    CHECK (hw::distortionAmount (0.0f) == 0.0f);
    CHECK (hw::distortionAmount (127.0f) == 1.0f);
    CHECK (hw::distortionAmount (63.5f) == Catch::Approx (0.5f));
    CHECK (hw::distortionAmount (-5.0f) == 0.0f);
    CHECK (hw::distortionAmount (500.0f) == 1.0f);
    CHECK (hw::distortionAmount (std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    CHECK (dsp::hw::HardwareValues {}.distortion == 0.0f); // default: bypass
}

TEST_CASE ("Distortion: half-band upsampler rejects images by >= 95 dB up to 0.45 fs", "[dist]")
{
    // Upsample a tone at f (base rate 1) and compare the image at 1 - f with the
    // tone at f in the 2x stream. The design's stopband starts at 0.54 of the
    // base rate (transition 0.04 of the high rate), so every f <= 0.45 has its
    // image in the stopband.
    for (const double f : { 0.05, 0.2, 0.35, 0.42, 0.45 })
    {
        dsp::fx::IirHalfBand2x hb;
        std::vector<double> up;
        const int n = 1 << 14, skip = 4096;
        for (int i = 0; i < n + skip; ++i)
            hb.process (std::sin (kTwoPi * f * i), [&] (double v) {
                if (i >= skip)
                    up.push_back (v);
                return v;
            });
        auto tone = [&] (double fHigh) { // fHigh in cycles per high-rate sample
            double c = 0.0, s = 0.0, w = 0.0;
            for (size_t k = 0; k < up.size(); ++k)
            {
                const double win = 0.5 - 0.5 * std::cos (kTwoPi * (double) k / (double) up.size());
                c += up[k] * win * std::cos (kTwoPi * fHigh * (double) k);
                s += up[k] * win * std::sin (kTwoPi * fHigh * (double) k);
                w += win;
            }
            return 2.0 * std::hypot (c, s) / w;
        };
        const double wanted = tone (f / 2.0), image = tone ((1.0 - f) / 2.0);
        const double rejectionDb = 20.0 * std::log10 (wanted / image);
        CAPTURE (f, wanted, rejectionDb);
        CHECK (wanted == Catch::Approx (1.0).epsilon (1e-3));
        CHECK (rejectionDb > 95.0); // measured 99.4-103.7 dB
    }
}

TEST_CASE ("Distortion: harmonics follow the static curve up to high frequencies", "[dist]")
{
    // The reference is the static curve's Fourier series, by direct numerical
    // integration (independent of the oversampling and ADAA). The linear part
    // and the ADAA residual must describe the same instant; misaligned by half a
    // high-rate sample, H1 came out +1.5 dB at 10 kHz and +2.8 dB at 15 kHz.
    auto staticHarmonic = [] (double g, double amp, int k) {
        const int n = 1 << 14;
        double sum = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double th = kTwoPi * i / n;
            sum += std::tanh (g * amp * std::sin (th)) / std::tanh (g) * std::sin (k * th);
        }
        return std::abs (2.0 * sum / n);
    };
    struct Case
    {
        double sr, hz, amount, amp;
    };
    const Case cases[] = { { 48000.0, 1000.0, 1.0, 1.0 }, { 48000.0, 6000.0, 1.0, 1.0 },  { 48000.0, 10000.0, 1.0, 1.0 },
                           { 48000.0, 15000.0, 1.0, 1.0 }, { 44100.0, 15000.0, 1.0, 1.0 }, { 48000.0, 15000.0, 1.0, 0.5 },
                           { 96000.0, 15000.0, 1.0, 1.0 } };
    for (const auto& c : cases)
    {
        const int m = fundamentalBins (c.sr, c.hz);
        const double g = c.amount * Distortion::kMaxDrive;
        const bool withH3 = 3.0 * c.hz < 20000.0;
        const auto h = harmonics (renderSine (c.sr, c.amount, c.amp, m), m, withH3 ? 3 : 1);
        const double h1Db = 20.0 * std::log10 (h[1] / staticHarmonic (g, c.amp, 1));
        CAPTURE (c.sr, c.hz, c.amp, h1Db);
        CHECK (std::abs (h1Db) < 0.3);
        if (withH3)
        {
            const double h3Db = 20.0 * std::log10 (h[3] / staticHarmonic (g, c.amp, 3));
            CAPTURE (h3Db);
            CHECK (std::abs (h3Db) < 0.3);
        }
    }
}

TEST_CASE ("Distortion: a mono bus is processed once, like the left of a stereo pair", "[dist]")
{
    const auto in = noise (2048, 0.5f, 11);
    Distortion mono, stereo;
    for (auto* d : { &mono, &stereo })
    {
        d->setAmount (0.8);
        d->prepare (48000.0);
    }
    auto m = in, l = in, r = in;
    mono.process (m.data(), m.data(), 2048);
    stereo.process (l.data(), r.data(), 2048);
    CHECK (std::memcmp (m.data(), l.data(), 2048 * sizeof (float)) == 0);
    double diff = 0.0;
    for (int i = 0; i < 2048; ++i)
        diff = std::max (diff, (double) std::abs (m[(size_t) i] - in[(size_t) i]));
    CHECK (diff > 0.05); // and it was processed
}

TEST_CASE ("Distortion: prepare starts at the current amount (no fade-in)", "[dist]")
{
    // A constant 0.1 into full drive settles at f(0.1) = tanh (0.5) / tanh (5)
    // = 0.4623 within a few samples. Fading in over 480 samples, 200 samples in
    // it would still be well below that.
    Distortion d;
    d.setAmount (1.0);
    d.prepare (48000.0);
    CHECK_FALSE (d.isBypassed());
    std::vector<float> l (200, 0.1f), r (200, 0.1f);
    d.process (l.data(), r.data(), 200);
    CHECK (l.back() == Catch::Approx (std::tanh (0.5) / std::tanh (5.0)).epsilon (1e-3));
}
