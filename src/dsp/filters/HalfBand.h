// 2x half-band resampling (NOC-DSP-LPF-002 part 2; reusable for NOC-DSP-OSC-006).
//
// Linear-phase FIR half-band, kTaps taps, Kaiser-windowed sinc with cutoff at
// a quarter of the high rate (the base-rate Nyquist). Every other tap except
// the centre is zero, so each up- or down-sampling step costs about kTaps/2
// multiplies. Coefficients are computed in the constructor (no allocation).
// Group delay: (kTaps - 1) / 2 high-rate samples per stage.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace nocturne::dsp
{
class HalfBand
{
public:
    static constexpr int kTaps = 95; // 4*24 - 1: the outermost taps are non-zero
    static constexpr int kCentre = (kTaps - 1) / 2;
    static constexpr double kBeta = 8.0; // Kaiser: ~ -80 dB stopband

    HalfBand() noexcept
    {
        auto bessel0 = [] (double x) {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 50; ++k)
            {
                term *= (x / (2.0 * k)) * (x / (2.0 * k));
                sum += term;
            }
            return sum;
        };
        const double norm = bessel0 (kBeta);
        double dc = 0.0;
        for (int n = 0; n < kTaps; ++n)
        {
            const int m = n - kCentre;
            double h = 0.5; // sinc(m/2)/2 at m = 0
            if (m != 0)
                h = (m % 2 == 0) ? 0.0 : std::sin (kPi * m / 2.0) / (kPi * m);
            const double r = (double) m / kCentre;
            h *= bessel0 (kBeta * std::sqrt (std::max (0.0, 1.0 - r * r))) / norm;
            taps[(size_t) n] = h;
            dc += h;
        }
        for (double& t : taps)
            t /= dc; // unity gain at DC
    }

    double tap (int n) const noexcept { return taps[(size_t) n]; }

    /** One high-rate sample through the filter (direct form, circular buffer). */
    double filter (double x) noexcept
    {
        pos = pos == 0 ? kTaps - 1 : pos - 1;
        buf[(size_t) pos] = x;
        buf[(size_t) (pos + kTaps)] = x; // mirrored so the read is contiguous
        double acc = taps[kCentre] * buf[(size_t) (pos + kCentre)];
        for (int n = 0; n < kTaps; n += 2) // odd offsets from the centre: the non-zero taps
            acc += taps[(size_t) n] * buf[(size_t) (pos + n)];
        return acc;
    }

    void reset() noexcept
    {
        buf.fill (0.0);
        pos = 0;
    }

private:
    static constexpr double kPi = 3.141592653589793;
    std::array<double, kTaps> taps {};
    std::array<double, 2 * kTaps> buf {};
    int pos = 0;
};

/** 2x up/down sampler around a per-sample high-rate process. */
class Oversampler2x
{
public:
    void reset() noexcept
    {
        up.reset();
        down.reset();
    }

    /** Runs `inner` twice at the high rate; returns one base-rate sample.
        Latency: 2 * HalfBand::kCentre high-rate samples = kCentre base samples. */
    template <typename Inner>
    double process (double x, Inner&& inner) noexcept
    {
        // Zero-stuffing, gain 2 to keep the pass-band level.
        const double a = inner (up.filter (2.0 * x));
        const double b = inner (up.filter (0.0));
        // Keep the even high-rate output: total delay 2 * kCentre high-rate
        // samples is then exactly kCentre base-rate samples.
        const double r = down.filter (a);
        down.filter (b);
        return r;
    }

    static constexpr int latencySamples() noexcept { return HalfBand::kCentre; }

private:
    HalfBand up, down;
};
} // namespace nocturne::dsp
