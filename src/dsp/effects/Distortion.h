// Nocturne — stereo distortion (NOC-DSP-DIST-001, #26).
//
// One amount knob [D OM p.48], on the summed stereo voice bus, before the
// effects (order hypothesis, U-OUT-3). The transfer curve, drive range and
// smoothing are INFERRED (U-DIST-1): nothing here is a hardware measurement.
// Design and measurements: docs/architecture/DISTORTION.md.
//
// Curve. f(x) = tanh (g x) / tanh (g), g = kMaxDrive * amount. Odd, so only
// odd harmonics; full scale in gives full scale out; the small-signal gain is
// g / tanh (g) (1 at amount 0, about 5 = +14 dB at full amount).
//
// Aliasing. The curve runs at 4x the base rate (two 2x stages of polyphase
// IIR half-band filters, low latency, no host latency report) and each 4x
// sample uses first-order antiderivative antialiasing (ADAA), followed by a
// fixed 5-tap EQ that cancels ADAA's droop inside the base band.
//
// Amount 0. The output is the input, bit for bit. Turning the knob up from 0
// (or back down to 0) crossfades between the input and the processed signal
// over kFadeMs, since the filters add a small phase shift. While bypassed
// nothing runs; leaving bypass starts the filters from rest, and their
// start-up transient enters at the fade's first, tiny weights.
//
// No allocation, no JUCE. Each channel is independent.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace nocturne::dsp::fx
{
/** 2x up/down sampler with two allpass paths (polyphase IIR half-band).
    Coefficients: elliptic half-band design, kSections first-order sections
    split over two paths, transition band kTransition of the high rate. */
class IirHalfBand2x
{
public:
    static constexpr int kSections = 8;
    static constexpr double kTransition = 0.04;

    IirHalfBand2x() noexcept
    {
        const auto c = coefficients();
        for (int i = 0; i < kSections; ++i)
        {
            auto& up = (i % 2 == 0) ? upA : upB;
            auto& dn = (i % 2 == 0) ? dnA : dnB;
            up.a[(size_t) (i / 2)] = c[(size_t) i];
            dn.a[(size_t) (i / 2)] = c[(size_t) i];
        }
    }

    void reset() noexcept
    {
        upA.reset();
        upB.reset();
        dnA.reset();
        dnB.reset();
    }

    /** One base-rate sample in; `inner` is called on two high-rate samples in
        time order; one base-rate sample out. */
    template <typename Inner>
    double process (double x, Inner&& inner) noexcept
    {
        const double first = upA.step (x);
        const double second = upB.step (x);
        const double y1 = inner (first);
        const double y2 = inner (second);
        return 0.5 * (dnA.step (y2) + dnB.step (y1));
    }

    static std::array<double, kSections> coefficients() noexcept
    {
        constexpr double pi = 3.14159265358979323846;
        const double k = std::pow (std::tan ((1.0 - 2.0 * kTransition) * pi / 4.0), 2.0);
        const double kk = std::pow (1.0 - k * k, 0.25);
        const double e = 0.5 * (1.0 - kk) / (1.0 + kk);
        const double e4 = e * e * e * e;
        const double q = e * (1.0 + e4 * (2.0 + e4 * (15.0 + 150.0 * e4)));
        constexpr int order = 2 * kSections + 1;
        std::array<double, kSections> c {};
        for (int i = 0; i < kSections; ++i)
        {
            const int ci = i + 1;
            double num = 0.0, den = 1.0;
            for (int j = 0; j < 20; ++j)
                num += ((j & 1) ? -1.0 : 1.0) * std::pow (q, j * (j + 1)) * std::sin ((2 * j + 1) * ci * pi / order);
            for (int j = 1; j < 20; ++j)
                den += 2.0 * ((j & 1) ? -1.0 : 1.0) * std::pow (q, j * j) * std::cos (2.0 * j * ci * pi / order);
            const double w = 2.0 * std::pow (q, 0.25) * num / den;
            const double w2 = w * w;
            const double a = std::sqrt ((1.0 - w2 * k) * (1.0 - w2 / k)) / (1.0 + w2);
            c[(size_t) i] = (1.0 - a) / (1.0 + a);
        }
        return c;
    }

private:
    struct Path
    {
        std::array<double, kSections / 2> a {}, x1 {}, y1 {};
        void reset() noexcept
        {
            x1.fill (0.0);
            y1.fill (0.0);
        }
        double step (double x) noexcept
        {
            for (size_t s = 0; s < a.size(); ++s)
            {
                double y = a[s] * (x - y1[s]) + x1[s];
                if (std::abs (y) < 1e-30) // flush denormals in silence
                    y = 0.0;
                x1[s] = x;
                y1[s] = y;
                x = y;
            }
            return x;
        }
    };
    Path upA, upB, dnA, dnB;
};

/** The curve f(x) = tanh (g x) / tanh (g) with first-order ADAA, then a fixed
    5-tap EQ for ADAA's droop.

    First-order ADAA returns the average of f over each high-rate step: f
    filtered by a one-sample box, half a sample late. For the linear part of
    the signal that box is exactly the two-point average, gain cos (w/2),
    -0.56 dB at 20 kHz in a 44.1 kHz base rate. The symmetric 5-tap EQ
    matches 1 / cos (w/2) through the w^4 term: within 0.01 dB up to the base
    Nyquist (w = pi/4 at 4x). Treating the whole curve the same way keeps its
    linear and nonlinear parts aligned (splitting them misaligns by half a
    sample: +2.8 dB at 15 kHz, docs/architecture/DISTORTION.md). The ADAA step
    is computed on the residual r = f - c x (the linear part's average is
    exact), which keeps it well conditioned. Total delay: 2.5 high-rate samples. */
class AdaaTanh
{
public:
    static constexpr double kEq0 = 1.390625, kEq1 = -0.21875, kEq2 = 0.0234375;

    void reset() noexcept
    {
        xPrev = 0.0;
        ys.fill (0.0);
        rPrevIntegral = 0.0;
        gPrevIntegral = -1.0;
    }

    void setDrive (double drive) noexcept
    {
        g = drive;
        tg = std::tanh (g);
        c = g / tg;
    }

    double linearGain() const noexcept { return c; }
    double curve (double x) const noexcept { return std::tanh (g * x) / tg; }

    double process (double x) noexcept
    {
        if (gPrevIntegral != g) // the drive moved: the stored antiderivative is stale
        {
            rPrevIntegral = residualIntegral (xPrev);
            gPrevIntegral = g;
        }
        const double ri = residualIntegral (x);
        const double d = x - xPrev;
        const double r = std::abs (d) > 1e-5 ? (ri - rPrevIntegral) / d : residual (0.5 * (x + xPrev));
        const double avg = c * 0.5 * (x + xPrev) + r; // average of f over the step
        xPrev = x;
        rPrevIntegral = ri;
        for (size_t k = ys.size() - 1; k > 0; --k)
            ys[k] = ys[k - 1];
        ys[0] = avg;
        return kEq0 * ys[2] + kEq1 * (ys[1] + ys[3]) + kEq2 * (ys[0] + ys[4]);
    }

private:
    static double logCosh (double u) noexcept
    {
        const double a = std::abs (u);
        if (a < 1.0) // cosh u - 1 = 2 sinh^2 (u/2): ln cosh stays accurate at small u
        {
            const double sh = std::sinh (0.5 * a);
            return std::log1p (2.0 * sh * sh);
        }
        return a + std::log1p (std::exp (-2.0 * a)) - 0.6931471805599453;
    }
    double residual (double x) const noexcept { return curve (x) - c * x; }
    double residualIntegral (double x) const noexcept { return logCosh (g * x) / (g * tg) - 0.5 * c * x * x; }

    double g = 1.0, tg = std::tanh (1.0), c = 1.0 / std::tanh (1.0);
    double xPrev = 0.0;
    std::array<double, 5> ys {};
    double rPrevIntegral = 0.0, gPrevIntegral = -1.0;
};

class Distortion
{
public:
    static constexpr double kMaxDrive = 5.0;   // g at full amount (INFERRED, U-DIST-1)
    static constexpr double kMinDrive = 1e-3;  // below this the curve is used at this g (still linear to ~1e-7)
    static constexpr double kSmoothMs = 20.0;  // amount glide
    static constexpr double kFadeMs = 10.0;    // dry <-> processed crossfade at amount 0

    void prepare (double sampleRate) noexcept
    {
        const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        smoothCoef = 1.0 - std::exp (-1.0 / (kSmoothMs * 1e-3 * sr));
        fadeLength = std::max (1, (int) std::ceil (kFadeMs * 1e-3 * sr));
        reset();
    }

    void reset() noexcept
    {
        resetChannels();
        drive = target * kMaxDrive;
        fadePos = target > 0.0 ? fadeLength : 0;
        wet = fadePos == 0 ? 0.0 : 1.0;
    }

    /** amount in [0, 1] (knob / 127). Non-finite counts as 0. */
    void setAmount (double amount) noexcept
    {
        target = std::isfinite (amount) ? std::min (std::max (amount, 0.0), 1.0) : 0.0;
    }

    /** True while the output is the input, bit for bit. */
    bool isBypassed() const noexcept { return target == 0.0 && fadePos == 0; }

    /** In place. Pass the same pointer twice for a mono bus (one channel's state). */
    void process (float* left, float* right, int n) noexcept
    {
        const bool mono = right == left || right == nullptr;
        for (int i = 0; i < n; ++i)
        {
            drive += (target * kMaxDrive - drive) * smoothCoef;
            if (std::abs (drive - target * kMaxDrive) < 1e-9)
                drive = target * kMaxDrive;
            const double g = std::max (drive, kMinDrive);
            // Counted in samples so the fade ends exactly (0 and 1 are exact).
            if (target > 0.0 && fadePos < fadeLength)
            {
                if (fadePos == 0) // leaving bypass: start the filters from rest
                    resetChannels();
                ++fadePos;
            }
            else if (target == 0.0 && fadePos > 0)
                --fadePos;
            wet = fadePos == fadeLength ? 1.0 : (double) fadePos / fadeLength;

            left[i] = processSample (channels[0], left[i], g);
            if (! mono)
                right[i] = processSample (channels[1], right[i], g);
        }
    }

private:
    void resetChannels() noexcept
    {
        for (auto& ch : channels)
        {
            ch.outer.reset();
            ch.inner.reset();
            ch.shaper.reset();
        }
    }

    struct Channel
    {
        IirHalfBand2x outer, inner;
        AdaaTanh shaper;
    };

    float processSample (Channel& ch, float in, double g) noexcept
    {
        const double x = std::isfinite (in) ? (double) in : 0.0;
        if (wet == 0.0)
            return in; // bypass: the input, bit for bit, and no work
        ch.shaper.setDrive (g);
        const double y = ch.outer.process (x, [&] (double u) {
            return ch.inner.process (u, [&] (double v) { return ch.shaper.process (v); });
        });
        if (wet == 1.0)
            return (float) y;
        return (float) (x + wet * (y - x));
    }

    std::array<Channel, 2> channels {};
    double target = 0.0, drive = 0.0, wet = 0.0;
    double smoothCoef = 0.0;
    int fadeLength = 1, fadePos = 0;
};
} // namespace nocturne::dsp::fx
