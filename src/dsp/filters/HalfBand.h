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

/** 2x up/down sampler around a per-sample high-rate process, polyphase form.

    Up: the zero-stuffed stream is 2x[0], 0, 2x[1], 0, ... so the even
    high-rate output uses only the even-index taps (all non-zero) on the input
    history, and the odd output is just the centre tap on x[n - 23].
    Down: the kept (even) high-rate output needs the even-index taps on the
    even inner outputs plus the centre tap on the odd inner output from
    2n - kCentre; the discarded odd output is never computed.
    Identical, to rounding, to filtering with HalfBand twice per stage; about
    2 * 48 + 2 multiply-adds per base-rate sample. */
class Oversampler2x
{
public:
    static constexpr int kPhase = (HalfBand::kTaps + 1) / 2; // 48 even-index taps
    static constexpr int kHalfCentre = (HalfBand::kCentre - 1) / 2; // 23

    Oversampler2x() noexcept
    {
        for (int j = 0; j < kPhase; ++j)
            even[(size_t) j] = hb.tap (2 * j);
        centre = hb.tap (HalfBand::kCentre);
    }

    void reset() noexcept
    {
        xs.fill (0.0);
        as.fill (0.0);
        bs.fill (0.0);
        xPos = aPos = bPos = 0;
    }

    /** Runs `inner` twice at the high rate; returns one base-rate sample.
        Latency: exactly HalfBand::kCentre base-rate samples. */
    template <typename Inner>
    double process (double x, Inner&& inner) noexcept
    {
        push (xs, xPos, kPhase, 2.0 * x); // gain 2 for the zero-stuffing
        double upEven = 0.0;
        for (int j = 0; j < kPhase; ++j)
            upEven += even[(size_t) j] * xs[(size_t) (xPos + j)];
        const double upOdd = centre * xs[(size_t) (xPos + kHalfCentre)];

        const double a = inner (upEven);
        const double b = inner (upOdd);

        push (as, aPos, kPhase, a);
        double r = centre * bs[(size_t) (bPos + kHalfCentre)]; // b from 2n - kCentre
        for (int j = 0; j < kPhase; ++j)
            r += even[(size_t) j] * as[(size_t) (aPos + j)];
        push (bs, bPos, kBHist, b);
        return r;
    }

    static constexpr int latencySamples() noexcept { return HalfBand::kCentre; }

private:
    static constexpr int kBHist = kHalfCentre + 1;

    /** Mirrored ring: after the push, buf[pos + k] is the k-th most recent value. */
    template <size_t N>
    static void push (std::array<double, N>& buf, int& pos, int len, double v) noexcept
    {
        pos = pos == 0 ? len - 1 : pos - 1;
        buf[(size_t) pos] = v;
        buf[(size_t) (pos + len)] = v;
    }

    HalfBand hb;
    std::array<double, kPhase> even {};
    double centre = 0.0;
    std::array<double, 2 * kPhase> xs {}, as {};
    std::array<double, 2 * kBHist> bs {};
    int xPos = 0, aPos = 0, bPos = 0;
};
} // namespace nocturne::dsp
