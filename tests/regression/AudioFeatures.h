// Feature extractors for the audio regression tests (NOC-QA-002, #62).
//
// Small, dependency-free C++ versions of the definitions in the Python toolkit
// (tools/analysis/nocturne_analysis, docs/qa/ANALYSIS_TOOLKIT.md), so the
// regression suite runs under ctest without Python. Each extractor is checked
// against analytic signals in test_audio_regression.cpp ("feature extractors
// read known signals") before any render is judged with it; the error bounds
// found there are what the tolerances in tests/regression/README.md build on.
//
// Test code only: allocates freely, not for the audio thread.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace nocturne::regression
{
inline constexpr double kPiR = 3.14159265358979323846;

inline double toDb (double amplitudeRatio) { return 20.0 * std::log10 (std::max (amplitudeRatio, 1.0e-300)); }
inline double cents (double f, double ref) { return 1200.0 * std::log2 (f / ref); }
inline double noteHz (double note) { return 440.0 * std::exp2 ((note - 69.0) / 12.0); } // 12-TET, A4 = 440 Hz

/** RMS of x[from, to). */
inline double rms (const std::vector<float>& x, size_t from, size_t to)
{
    to = std::min (to, x.size());
    if (to <= from)
        return 0.0;
    double s = 0.0;
    for (size_t i = from; i < to; ++i)
        s += (double) x[i] * x[i];
    return std::sqrt (s / (double) (to - from));
}

inline double mean (const std::vector<float>& x, size_t from, size_t to)
{
    to = std::min (to, x.size());
    double s = 0.0;
    for (size_t i = from; i < to; ++i)
        s += x[i];
    return to > from ? s / (double) (to - from) : 0.0;
}

inline double peakAbs (const std::vector<float>& x, size_t from, size_t to)
{
    double m = 0.0;
    for (size_t i = from; i < std::min (to, x.size()); ++i)
        m = std::max (m, (double) std::abs (x[i]));
    return m;
}

/** Windowed single-frequency DFT over one segment. 4-term Blackman-Harris
    window (sidelobes -92 dB), amplitude-calibrated: a sine of amplitude A at
    frequency f reads A. Any frequency, not only bin centres. */
class Spectrum
{
public:
    Spectrum (const std::vector<float>& x, size_t from, size_t to, double sampleRate)
        : sr (sampleRate)
    {
        to = std::min (to, x.size());
        seg.assign (x.begin() + (long) from, x.begin() + (long) to);
        const size_t n = seg.size();
        w.resize (n);
        wsum = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double t = 2.0 * kPiR * (double) i / (double) (n - 1);
            w[i] = 0.35875 - 0.48829 * std::cos (t) + 0.14128 * std::cos (2.0 * t) - 0.01168 * std::cos (3.0 * t);
            wsum += w[i];
        }
    }

    double seconds() const { return (double) seg.size() / sr; }

    /** Amplitude of the component at frequency f (Hz). */
    double amplitude (double f) const
    {
        const double om = 2.0 * kPiR * f / sr;
        const double c = std::cos (om), s = std::sin (om);
        double re = 0.0, im = 0.0, pr = 1.0, pi = 0.0; // phasor e^{-j om n}, rotated in double
        for (size_t i = 0; i < seg.size(); ++i)
        {
            const double v = w[i] * seg[i];
            re += v * pr;
            im += v * pi;
            const double nr = pr * c + pi * s;
            pi = pi * c - pr * s;
            pr = nr;
        }
        return 2.0 * std::hypot (re, im) / wsum;
    }

    /** Frequency of the strongest component in [lo, hi]: a coarse grid
        finer than the main lobe, then golden-section search on |X(f)|. */
    double peakFrequency (double lo, double hi) const
    {
        const double lobe = 2.0 / seconds(); // half the main-lobe width is 4 bins; step at most 1/2 of that
        const int steps = std::max (16, (int) std::ceil ((hi - lo) / lobe));
        int best = 0;
        double bestA = -1.0;
        for (int k = 0; k <= steps; ++k)
        {
            const double a = amplitude (lo + (hi - lo) * k / steps);
            if (a > bestA)
            {
                bestA = a;
                best = k;
            }
        }
        double a = lo + (hi - lo) * std::max (0, best - 1) / steps;
        double b = lo + (hi - lo) * std::min (steps, best + 1) / steps;
        const double g = 0.5 * (std::sqrt (5.0) - 1.0);
        double x1 = b - g * (b - a), x2 = a + g * (b - a);
        double f1 = amplitude (x1), f2 = amplitude (x2);
        while (b - a > 1.0e-7 * b)
        {
            if (f1 < f2)
            {
                a = x1;
                x1 = x2;
                f1 = f2;
                x2 = a + g * (b - a);
                f2 = amplitude (x2);
            }
            else
            {
                b = x2;
                x2 = x1;
                f2 = f1;
                x1 = b - g * (b - a);
                f1 = amplitude (x1);
            }
        }
        return 0.5 * (a + b);
    }

    /** f0 of a periodic tone expected near `nominal`: the peak within +-60 cents. */
    double fundamental (double nominal) const { return peakFrequency (nominal * std::exp2 (-0.05), nominal * std::exp2 (0.05)); }

    /** Amplitudes of harmonics 1..count of f0 (index 0 = harmonic 1). */
    std::vector<double> harmonics (double f0, int count) const
    {
        std::vector<double> a ((size_t) count);
        for (int k = 1; k <= count; ++k)
            a[(size_t) k - 1] = amplitude (k * f0);
        return a;
    }

private:
    std::vector<double> seg, w;
    double wsum = 1.0;
    double sr;
};

/** Power-weighted mean frequency of a set of harmonics (the spectral centroid
    of a periodic tone, toolkit `spectral_centroid` restricted to its partials). */
inline double harmonicCentroid (const std::vector<double>& amps, double f0)
{
    double num = 0.0, den = 0.0;
    for (size_t k = 0; k < amps.size(); ++k)
    {
        const double p = amps[k] * amps[k];
        num += p * f0 * (double) (k + 1);
        den += p;
    }
    return den > 0.0 ? num / den : 0.0;
}

/** RMS envelope: frames of `frame` samples every `hop` samples; times are frame centres (s). */
struct Envelope
{
    std::vector<double> t, level;
};

inline Envelope rmsEnvelope (const std::vector<float>& x, double sr, size_t frame, size_t hop)
{
    Envelope e;
    for (size_t start = 0; start + frame <= x.size(); start += hop)
    {
        e.t.push_back (((double) start + 0.5 * (double) frame) / sr);
        e.level.push_back (rms (x, start, start + frame));
    }
    return e;
}

/** Least-squares slope (dB per second) of an envelope over the frames after
    `from` seconds whose level lies between `hiDb` and `loDb` below `refLevel`
    (toolkit `fit_exponential_decay`: log-linear fit between two levels).
    Returns 0 when fewer than 3 frames qualify. */
inline double decaySlopeDbPerSec (const Envelope& e, double from, double refLevel, double hiDb, double loDb)
{
    double st = 0.0, sy = 0.0, stt = 0.0, sty = 0.0;
    int n = 0;
    for (size_t i = 0; i < e.t.size(); ++i)
    {
        if (e.t[i] < from)
            continue;
        const double db = toDb (e.level[i] / refLevel);
        if (db > -hiDb || db < -loDb)
            continue;
        st += e.t[i];
        sy += db;
        stt += e.t[i] * e.t[i];
        sty += e.t[i] * db;
        ++n;
    }
    if (n < 3)
        return 0.0;
    return (n * sty - st * sy) / (n * stt - st * st);
}

/** First time (s) at or after `from` where the envelope reaches `level`, linearly interpolated between frames; -1 if never. */
inline double firstCrossing (const Envelope& e, double from, double level)
{
    for (size_t i = 1; i < e.t.size(); ++i)
    {
        if (e.t[i] < from)
            continue;
        if (e.level[i - 1] < level && e.level[i] >= level)
        {
            const double u = (level - e.level[i - 1]) / (e.level[i] - e.level[i - 1]);
            return e.t[i - 1] + u * (e.t[i] - e.t[i - 1]);
        }
    }
    return -1.0;
}

/** Zero-lag correlation coefficient of two channels (means removed), toolkit `stereo_correlation`. */
inline double correlation (const std::vector<float>& a, const std::vector<float>& b, size_t from, size_t to)
{
    const double ma = mean (a, from, to), mb = mean (b, from, to);
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (size_t i = from; i < std::min ({ to, a.size(), b.size() }); ++i)
    {
        const double x = a[i] - ma, y = b[i] - mb;
        ab += x * y;
        aa += x * x;
        bb += y * y;
    }
    return aa > 0.0 && bb > 0.0 ? ab / std::sqrt (aa * bb) : 0.0;
}
} // namespace nocturne::regression
