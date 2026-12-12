// Oscillator aliasing measurement (NOC-DSP-OSC-006, #24). Simulation of the
// models only; no hardware data. Used by tools/analysis/osc_alias.cpp (the
// tables in docs/validation/OSC_ALIASING.md) and by tests/unit/test_osc_alias.cpp.
//
// Method. Every test signal is made exactly periodic: its fundamental is an
// odd whole number m of FFT bins (bin = base rate / 65536), and the phase
// increments are then exact binary fractions, so all its harmonics fall on
// bins k*m. The oscillators run at N x the base rate (N = 1, 2, 4, 8) and are
// brought back to the base rate by a cascade of HalfBand decimators (the
// project's 95-tap half-band, the one the LPF uses). The result is
// Blackman-Harris windowed (4-term, sidelobes about -92 dB). Inside 20 Hz-20 kHz,
// power within +-kGuard bins of a harmonic is "signal"; everything else is
// alias. Aliases that happen to land within kGuard bins of a harmonic are
// counted as signal; fundamentalBins() picks pitches whose first kFolds
// folds land well clear of the harmonics (checked in the tests).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>

#include "dsp/filters/HalfBand.h"
#include "dsp/oscillators/VcoOscillator.h"

namespace nocturne::analysis
{
constexpr int kFftSize = 65536;
constexpr int kGuard = 5;
constexpr double kTwoPi = 6.283185307179586;

/** A 2:1 decimator: every input sample is stored, the filter is evaluated
    only for the samples that are kept (as a real implementation would). */
class Decimator2x
{
public:
    /** Push two high-rate samples, get one low-rate sample. */
    double process (double a, double b) noexcept
    {
        push (a);
        push (b);
        double acc = hb.tap (dsp::HalfBand::kCentre) * buf[(size_t) (pos + dsp::HalfBand::kCentre)];
        for (int n = 0; n < dsp::HalfBand::kTaps; n += 2)
            acc += hb.tap (n) * buf[(size_t) (pos + n)];
        return acc;
    }

private:
    void push (double x) noexcept
    {
        pos = pos == 0 ? dsp::HalfBand::kTaps - 1 : pos - 1;
        buf[(size_t) pos] = x;
        buf[(size_t) (pos + dsp::HalfBand::kTaps)] = x;
    }
    dsp::HalfBand hb;
    std::array<double, 2 * dsp::HalfBand::kTaps> buf {};
    int pos = 0;
};

/** log2(N) decimators in cascade; N = 1 passes through. */
class Decimator
{
public:
    explicit Decimator (int factor) : n (factor), stages (factor >= 8 ? 3 : factor >= 4 ? 2 : factor >= 2 ? 1 : 0) {}

    /** `in` holds N high-rate samples; returns the base-rate sample. */
    double process (const double* in) noexcept
    {
        double a[8];
        for (int i = 0; i < n; ++i)
            a[i] = in[i];
        int len = n;
        for (int s = 0; s < stages; ++s)
        {
            for (int i = 0; i < len / 2; ++i)
                a[i] = d[(size_t) s].process (a[2 * i], a[2 * i + 1]);
            len /= 2;
        }
        return a[0];
    }

private:
    int n, stages;
    std::array<Decimator2x, 3> d;
};

enum class Case
{
    saw,        // shape 0.5
    pulse10,    // shape 1, pulse width 0.1
    sync,       // osc 1 saw hard-synced to osc 2 (the fundamental), ratio 2.71
    syncPulse,  // the same with osc 1 a 30 % pulse
    pwmAudio,   // osc 1 pulse at 3 f0, Poly Mod -> PW 1 from osc 2 triangle at 2 f0
    fmAudio,    // osc 1 saw, Poly Mod -> Freq 1 (+-1 octave) from osc 2 triangle at f0, mean 2 f0
    pwmDeep,    // osc 1 pulse at f0, full Poly Mod -> PW 1 (+-0.45) from osc 2 triangle at 5 f0
    pwmJump,    // osc 1 pulse at 3 f0, full Poly Mod -> PW 1 (+-0.45) from osc 2 square at 2 f0
    naiveSaw    // reference: a saw with no BLEP correction (base rate only)
};

inline const char* caseName (Case c)
{
    switch (c)
    {
        case Case::saw: return "saw";
        case Case::pulse10: return "pulse 10%";
        case Case::sync: return "hard sync x2.71";
        case Case::syncPulse: return "sync, 30% pulse";
        case Case::pwmAudio: return "audio-rate PWM";
        case Case::fmAudio: return "audio-rate FM";
        case Case::pwmDeep: return "deep PWM, osc 2 x5";
        case Case::pwmJump: return "PWM from a square";
        case Case::naiveSaw: return "naive saw";
    }
    return "?";
}

/** Fundamental of the periodic test signal for a nominal pitch, in bins.
    An alias of harmonic h folded j times around a rate of N x the base rate
    lands (j * N * kFftSize) mod m bins away from the harmonic grid, so a
    careless m (for example 151 at 48 kHz, where 65536 mod 151 = 2) puts every
    alias next to a harmonic, where it would be counted as signal. Within +-5 %
    of the nominal pitch, this picks the odd m whose offsets for j <= kFolds and
    N = 1, 2, 4, 8 stay furthest from the grid (folds at the oscillator rate
    and at every decimator stage). */
constexpr int kFolds = 4; // the first folds carry nearly all the alias power (BLEP residuals fall fast)
inline int foldClearance (int m)
{
    int worst = m;
    for (const int n : { 1, 2, 4, 8 })
        for (int j = 1; j <= kFolds; ++j)
        {
            const int r = (int) (((long long) j * n * kFftSize) % m);
            worst = std::min (worst, std::min (r, m - r));
        }
    return worst;
}
inline int fundamentalBins (double baseRate, double nominalHz)
{
    const int centre = (int) std::lround (nominalHz * kFftSize / baseRate);
    const int span = std::max (2, centre * 5 / 100);
    int best = centre | 1, bestClear = -1;
    for (int m = std::max (3, centre - span) | 1; m <= centre + span; m += 2)
    {
        const int c = foldClearance (m);
        if (c > bestClear || (c == bestClear && std::abs (m - centre) < std::abs (best - centre)))
        {
            best = m;
            bestClear = c;
        }
    }
    return best;
}

/** Renders kFftSize base-rate samples of `c` with the oscillators at factor x baseRate. */
inline std::vector<double> render (Case c, double baseRate, int m, int factor)
{
    const double f0 = m * baseRate / kFftSize;
    const double rate = baseRate * factor;
    dsp::VcoOscillator osc1, osc2;
    osc1.prepare (rate);
    osc2.prepare (rate);
    Decimator dec (factor);

    // FM: osc 1's mean frequency must be exactly 2 f0 for the signal to repeat
    // at f0. The mean of 2^(depth * o2) is taken over one analysis window of the
    // modulator itself (which repeats exactly in it) at this rate.
    constexpr double kFmDepthOct = 1.0;
    double fmScale = 1.0;
    if (c == Case::fmAudio)
    {
        dsp::VcoOscillator probe;
        probe.prepare (rate);
        probe.process (f0, 0.0f, 0.5f); // its output is one sample late: drop the start-up 0
        double sum = 0.0;
        const int len = kFftSize * factor;
        for (int i = 0; i < len; ++i)
            sum += std::exp2 (kFmDepthOct * probe.process (f0, 0.0f, 0.5f));
        fmScale = len / sum;
    }

    const int settle = 4096;
    std::vector<double> y;
    y.reserve ((size_t) kFftSize);
    double hi[8];
    double pendingSync = -1.0;
    double naivePhase = 0.0;
    for (int i = 0; i < settle + kFftSize; ++i)
    {
        for (int k = 0; k < factor; ++k)
        {
            double v = 0.0;
            switch (c)
            {
                case Case::saw: v = osc1.process (f0, 0.5f, 0.5f); break;
                case Case::pulse10: v = osc1.process (f0, 1.0f, 0.1f); break;
                case Case::sync:
                {
                    osc2.process (f0, 0.5f, 0.5f);
                    v = osc1.process (2.71 * f0, 0.5f, 0.5f, pendingSync);
                    pendingSync = osc2.getWrapFraction();
                    break;
                }
                case Case::syncPulse:
                {
                    osc2.process (f0, 0.5f, 0.5f);
                    v = osc1.process (2.71 * f0, 1.0f, 0.3f, pendingSync);
                    pendingSync = osc2.getWrapFraction();
                    break;
                }
                case Case::pwmAudio:
                {
                    const float o2 = osc2.process (2.0 * f0, 0.0f, 0.5f);
                    v = osc1.process (3.0 * f0, 1.0f, 0.5f + 0.45f * 0.5f * o2);
                    break;
                }
                case Case::fmAudio:
                {
                    const float o2 = osc2.process (f0, 0.0f, 0.5f);
                    v = osc1.process (2.0 * f0 * fmScale * std::exp2 (kFmDepthOct * o2), 0.5f, 0.5f);
                    break;
                }
                case Case::pwmDeep:
                {
                    const float o2 = osc2.process (5.0 * f0, 0.0f, 0.5f);
                    v = osc1.process (f0, 1.0f, 0.5f + 0.45f * o2);
                    break;
                }
                case Case::pwmJump:
                {
                    const float o2 = osc2.process (2.0 * f0, 1.0f, 0.5f);
                    v = osc1.process (3.0 * f0, 1.0f, 0.5f + 0.45f * o2);
                    break;
                }
                case Case::naiveSaw:
                {
                    v = 2.0 * naivePhase - 1.0;
                    naivePhase += f0 / rate;
                    naivePhase -= std::floor (naivePhase);
                    break;
                }
            }
            hi[k] = v;
        }
        const double out = dec.process (hi);
        if (i >= settle)
            y.push_back (out);
    }
    return y;
}

inline void fft (std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const auto w = std::polar (1.0, -kTwoPi / (double) len);
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> wk (1.0, 0.0);
            for (size_t k = 0; k < len / 2; ++k)
            {
                const auto u = a[i + k], v = a[i + k + len / 2] * wk;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                wk *= w;
            }
        }
    }
}

struct AliasResult
{
    double ratioDb;     // alias power / harmonic power, 20 Hz-20 kHz
    double worstDb;     // strongest alias bin relative to the strongest harmonic bin
    double fundamental; // amplitude at the fundamental bin (window-normalised)
};

/** Measures a periodic signal whose fundamental is m bins. */
inline AliasResult measure (const std::vector<double>& x, double baseRate, int m)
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
    const double bin = baseRate / kFftSize;
    const int lo = (int) std::ceil (20.0 / bin), hi = (int) std::floor (20000.0 / bin);
    double sig = 0.0, alias = 0.0, peakSig = 0.0, peakAlias = 0.0;
    for (int k = lo; k <= hi; ++k)
    {
        const double p = std::norm (a[(size_t) k]);
        const int r = k % m;
        const bool harmonic = r <= kGuard || m - r <= kGuard;
        if (harmonic)
        {
            sig += p;
            peakSig = std::max (peakSig, p);
        }
        else
        {
            alias += p;
            peakAlias = std::max (peakAlias, p);
        }
    }
    auto db = [] (double r) { return 10.0 * std::log10 (r + 1e-300); };
    return { db (alias / sig), db (peakAlias / peakSig), 2.0 * std::abs (a[(size_t) m]) / wsum };
}
} // namespace nocturne::analysis
