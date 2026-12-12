// Nocturne nonlinear 4-pole low-pass candidates (NOC-DSP-LPF-002, part 1).
//
// Three candidate models of one generic textbook structure, compared before
// one replaces the baseline LadderLowpass. NOT a model of the Prophet-6
// circuit, and no claim of identity is made (issue #22 acceptance).
//
// Structure (INFERRED from docs/research/FILTER_MODEL.md: "classic 4-pole cascade with global
// negative feedback", Prophet-5 lineage): four buffered OTA integrators in
// series, each dy/dt = wc * tanh(x - y), with the input summed against k * y4.
// Units: 1.0 = full-scale signal; the tanh knee sits at that scale. Non-finite
// input is treated as silence, input beyond +-100 is limited.
//
//   * TptNl  — TPT (trapezoidal, zero-delay) cascade; each stage's tanh is
//              replaced by its secant slope at the previous sample's operating
//              point, so every sample is one linear ZDF solve. No iterations.
//   * Newton — the same trapezoidal equations solved exactly (nonlinear
//              state-space, 4 unknowns) with Newton steps (backtracking on
//              the residual) started from the TptNl estimate, at most
//              kMaxIterations per sample; when it does not converge (or goes
//              non-finite) the sample falls back to the TptNl answer and the
//              fallback is counted.
//   * Ode    — the continuous ODE integrated with explicit RK4, 4 substeps per
//              sample, cutoff not pre-warped (the ODE runs in real time).
//
// Resonance 0..1 maps to k = 4.2 * resonance (k = 4 is the oscillation
// threshold of four equal poles). Output: y4 with the baseline's pass-band
// compensation (1 + 0.5 k / 4.2), so the models differ only in their core.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "HalfBand.h"

namespace nocturne::dsp::lpf
{
inline constexpr double kPi = 3.141592653589793;
inline constexpr double kMaxK = 4.2;

inline double clampFc (double fc, double sr) noexcept { return std::clamp (std::isfinite (fc) ? fc : 10.0, 10.0, 0.45 * sr); }
inline double feedbackK (float res) noexcept { return kMaxK * std::clamp (std::isfinite (res) ? (double) res : 0.0, 0.0, 1.0); }
inline double outputGain (double k) noexcept { return 1.0 + 0.5 * k / kMaxK; }
/** tanh(d)/d, the secant slope through the origin (1 at d = 0). */
inline double secant (double d) noexcept { return std::abs (d) < 1e-6 ? 1.0 - d * d / 3.0 : std::tanh (d) / d; }
inline double flush (double v) noexcept { return std::isfinite (v) && std::abs (v) >= 1e-30 ? v : 0.0; }
/** Non-finite input counts as silence; very loud input is limited to +-100. */
inline double safeInput (double x) noexcept { return std::isfinite (x) ? std::clamp (x, -100.0, 100.0) : 0.0; }

/** TPT cascade with per-stage nonlinearity linearised at the previous operating point. */
class TptNl
{
public:
    void prepare (double sampleRate) noexcept
    {
        sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        reset();
    }
    void reset() noexcept
    {
        s.fill (0.0);
        d.fill (0.0);
    }

    /** One sample; also used by Newton as its fallback (state passed in). The
        stage outputs go to `ys`. */
    static double step (std::array<double, 4>& s, std::array<double, 4>& d, std::array<double, 4>& ys, double in, double g, double k) noexcept
    {
        // Stage i: y = s + g*T*(x - y)  ->  y = (s + g*T*x) / (1 + g*T) = G*x + S
        std::array<double, 4> G {}, S {};
        for (int i = 0; i < 4; ++i)
        {
            const double gt = g * secant (d[(size_t) i]);
            G[(size_t) i] = gt / (1.0 + gt);
            S[(size_t) i] = s[(size_t) i] / (1.0 + gt);
        }
        // y4 = A*x1 + B, chaining the stages
        double A = 1.0, B = 0.0;
        for (int i = 0; i < 4; ++i)
        {
            A *= G[(size_t) i];
            B = G[(size_t) i] * B + S[(size_t) i];
        }
        const double x1 = (in - k * B) / (1.0 + k * A);
        double x = x1;
        for (int i = 0; i < 4; ++i)
        {
            const double y = G[(size_t) i] * x + S[(size_t) i];
            const double diff = x - y;
            const double gt = g * secant (d[(size_t) i]);
            s[(size_t) i] = flush (y + gt * diff); // trapezoidal state: y + g*T*(x - y)
            d[(size_t) i] = flush (diff);
            ys[(size_t) i] = flush (y);
            x = y;
        }
        return ys[3];
    }

    float process (float in, double cutoffHz, float resonance) noexcept
    {
        const double g = std::tan (kPi * clampFc (cutoffHz, sr) / sr);
        const double k = feedbackK (resonance);
        std::array<double, 4> ys {};
        return static_cast<float> (outputGain (k) * step (s, d, ys, safeInput (in), g, k));
    }

private:
    double sr = 48000.0;
    std::array<double, 4> s {}, d {};
};

/** The trapezoidal equations solved exactly with bounded Newton iterations. */
class Newton
{
public:
    static constexpr int kMaxIterations = 12;
    static constexpr double kTolerance = 1e-10;
    static constexpr int kMaxHalvings = 6;

    void prepare (double sampleRate) noexcept
    {
        sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        reset();
    }
    void reset() noexcept
    {
        s.fill (0.0);
        d.fill (0.0);
        y.fill (0.0);
        lastIterations = 0;
        fallbacks = 0;
    }
    /** For tests: lower the iteration cap; 0 forces the fallback path on every sample. */
    void setIterationCap (int cap) noexcept { iterationCap = std::clamp (cap, 0, kMaxIterations); }
    int getLastIterations() const noexcept { return lastIterations; }
    /** Largest equation residual |F_i| of the last converged sample (0 after a fallback). */
    double getLastResidual() const noexcept { return lastResidual; }
    long getFallbacks() const noexcept { return fallbacks; }

    float process (float in, double cutoffHz, float resonance) noexcept
    {
        const double g = std::tan (kPi * clampFc (cutoffHz, sr) / sr);
        const double k = feedbackK (resonance);
        return static_cast<float> (step (safeInput (in), g, k));
    }

    /** One sample with precomputed g = tan(pi fc / fs) and k; u must already be
        finite and limited (see safeInput). Returns the compensated output. */
    double step (double u, double g, double k) noexcept
    {
        // Unknowns y1..y4. Residuals: F_i = y_i - s_i - g * tanh(x_i - y_i),
        // x_1 = u - k*y4, x_i = y_{i-1}. Start from the TptNl estimate (one
        // linearised solve on copies of the state): close, so few iterations.
        std::array<double, 4> v {};
        {
            auto s0 = s;
            auto d0 = d;
            TptNl::step (s0, d0, v, u, g, k);
        }
        // Residuals F_i(v) and the slopes dd_i = g * tanh'(x_i - v_i) at v.
        auto evaluate = [&] (const std::array<double, 4>& w, std::array<double, 4>& F, std::array<double, 4>& dd) {
            double norm = 0.0;
            for (int i = 0; i < 4; ++i)
            {
                const double x = i == 0 ? u - k * w[3] : w[(size_t) (i - 1)];
                const double t = std::tanh (x - w[(size_t) i]);
                dd[(size_t) i] = g * (1.0 - t * t);
                F[(size_t) i] = w[(size_t) i] - s[(size_t) i] - g * t;
                norm = std::max (norm, std::abs (F[(size_t) i]));
            }
            return norm;
        };
        std::array<double, 4> F {}, dd {};
        double norm = evaluate (v, F, dd);
        bool converged = false;
        int it = 0;
        while (it < iterationCap && std::isfinite (norm))
        {
            ++it;
            // Jacobian: J_ii = 1 + dd_i; J_i,i-1 = -dd_i (i > 0); J_0,3 = +dd_0 * k.
            // Solve J * delta = -F by forward substitution, each delta_i = a_i + b_i * delta_3.
            std::array<double, 4> ca {}, cb {}, delta {};
            ca[0] = -F[0] / (1.0 + dd[0]);
            cb[0] = -dd[0] * k / (1.0 + dd[0]);
            for (int i = 1; i < 4; ++i)
            {
                ca[(size_t) i] = (-F[(size_t) i] + dd[(size_t) i] * ca[(size_t) (i - 1)]) / (1.0 + dd[(size_t) i]);
                cb[(size_t) i] = dd[(size_t) i] * cb[(size_t) (i - 1)] / (1.0 + dd[(size_t) i]);
            }
            const double delta3 = ca[3] / (1.0 - cb[3]); // cb[3] <= 0: never singular
            double maxStep = 0.0;
            for (int i = 0; i < 4; ++i)
            {
                delta[(size_t) i] = ca[(size_t) i] + cb[(size_t) i] * delta3;
                maxStep = std::max (maxStep, std::abs (delta[(size_t) i]));
            }
            if (maxStep < kTolerance) // converged: take the full step, no line search
            {
                for (int i = 0; i < 4; ++i)
                    v[(size_t) i] += delta[(size_t) i];
                converged = true;
                break;
            }
            // Backtracking: deep in saturation a full step can overshoot into
            // a 2-cycle, so halve it (at most kMaxHalvings times) until the
            // largest residual shrinks. The accepted point's F and dd are reused.
            double lambda = 1.0;
            std::array<double, 4> trial {}, Ft {}, ddt {};
            double normT = 0.0;
            for (int h = 0; h <= kMaxHalvings; ++h)
            {
                for (int i = 0; i < 4; ++i)
                    trial[(size_t) i] = v[(size_t) i] + lambda * delta[(size_t) i];
                normT = evaluate (trial, Ft, ddt);
                if (normT < norm || h == kMaxHalvings)
                    break;
                lambda *= 0.5;
            }
            v = trial;
            F = Ft;
            dd = ddt;
            norm = normT;
        }
        lastIterations = it;
        double out;
        bool finite = true;
        for (const double val : v)
            finite = finite && std::isfinite (val);
        lastResidual = 0.0;
        if (converged && finite)
        {
            for (int i = 0; i < 4; ++i)
            {
                const double x = i == 0 ? u - k * v[3] : v[(size_t) (i - 1)];
                const double diff = x - v[(size_t) i];
                const double th = std::tanh (diff);
                // The residual reuses the tanh the state update needs anyway.
                lastResidual = std::max (lastResidual, std::abs (v[(size_t) i] - s[(size_t) i] - g * th));
                s[(size_t) i] = flush (v[(size_t) i] + g * th);
                d[(size_t) i] = flush (diff);
                y[(size_t) i] = flush (v[(size_t) i]);
            }
            out = y[3];
        }
        else
        {
            ++fallbacks;
            // Advances s, d and the stage outputs. Note: the state left behind
            // is TptNl's trapezoidal history (s = y + g*secant*diff), not the
            // exact model's (y + g*tanh(diff)); the next exact solve starts
            // from it. The difference is small and bounded.
            out = TptNl::step (s, d, y, u, g, k);
        }
        return outputGain (k) * out;
    }

private:
    double sr = 48000.0;
    int iterationCap = kMaxIterations;
    int lastIterations = 0;
    double lastResidual = 0.0;
    long fallbacks = 0;
    std::array<double, 4> s {}, d {}, y {};
};

/** The continuous ODE, explicit RK4 with 4 substeps per sample. */
class Ode
{
public:
    static constexpr int kSubsteps = 4;
    /** For tests: a reference with more substeps. Default kSubsteps. */
    void setSubsteps (int n) noexcept { substeps = std::clamp (n, 1, 256); }

    void prepare (double sampleRate) noexcept
    {
        sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        reset();
    }
    void reset() noexcept { y.fill (0.0); }

    float process (float in, double cutoffHz, float resonance) noexcept
    {
        const double wc = 2.0 * kPi * clampFc (cutoffHz, sr);
        const double k = feedbackK (resonance);
        const double h = 1.0 / (sr * substeps);
        const double u = safeInput (in); // input held over the sample
        auto f = [&] (const std::array<double, 4>& v) {
            std::array<double, 4> r {};
            for (int i = 0; i < 4; ++i)
            {
                const double x = i == 0 ? u - k * v[3] : v[(size_t) (i - 1)];
                r[(size_t) i] = wc * std::tanh (x - v[(size_t) i]);
            }
            return r;
        };
        for (int n = 0; n < substeps; ++n)
        {
            const auto k1 = f (y);
            std::array<double, 4> t {};
            for (int i = 0; i < 4; ++i)
                t[(size_t) i] = y[(size_t) i] + 0.5 * h * k1[(size_t) i];
            const auto k2 = f (t);
            for (int i = 0; i < 4; ++i)
                t[(size_t) i] = y[(size_t) i] + 0.5 * h * k2[(size_t) i];
            const auto k3 = f (t);
            for (int i = 0; i < 4; ++i)
                t[(size_t) i] = y[(size_t) i] + h * k3[(size_t) i];
            const auto k4 = f (t);
            for (int i = 0; i < 4; ++i)
                y[(size_t) i] = flush (y[(size_t) i] + h / 6.0 * (k1[(size_t) i] + 2.0 * k2[(size_t) i] + 2.0 * k3[(size_t) i] + k4[(size_t) i]));
        }
        return static_cast<float> (outputGain (k) * y[3]);
    }

private:
    double sr = 48000.0;
    int substeps = kSubsteps;
    std::array<double, 4> y {};
};
} // namespace nocturne::dsp::lpf

namespace nocturne::dsp
{
/** The selected LPF (docs/architecture/LPF_MODELS.md): the Newton model run at
    twice the sample rate below 176.4 kHz, with half-band resampling. At 2x its
    self-oscillation keeps the 0.851 f/fc ratio to at least 10 kHz (at 1x it
    mode-locks to the sample period above ~6 kHz), and harmonics of the tanh
    stages above the base Nyquist are filtered before decimation.
    Cutoff is the small-signal cutoff, clamped to [10 Hz, 0.45 * base rate];
    it is not rescaled for the self-oscillation pitch (see the doc).

    Per-rate factor (NOC-DSP-OSC-006, #24): from kOneXRate (176.4 kHz) up the
    core runs at 1x, i.e. at 176.4-192 kHz, as fast as it runs at 2x for an
    88.2-96 kHz host, so it sounds and aliases like a 96 kHz host (both
    tested): no resampling, no latency, half the cost. Against 2x at the same
    rate, hot input aliases more (inaudible at voice levels; see the doc).
    Below it, 2x with the half-band pair (latency 47 base samples). 1x at
    96 kHz was rejected: the self-oscillation mode-locks at a 20 kHz cutoff
    (ratio 0.80, not 0.851). */
class NewtonLowpass
{
public:
    static constexpr double kOneXRate = 176400.0;

    void prepare (double sampleRate) noexcept
    {
        baseRate = sampleRate > 0.0 ? sampleRate : 48000.0;
        twoX = baseRate < kOneXRate;
        core.prepare (twoX ? 2.0 * baseRate : baseRate);
        reset();
    }
    void reset() noexcept
    {
        core.reset();
        os.reset();
        inBand.reset();
    }

    float process (float in, double cutoffHz, float resonance) noexcept
    {
        return process (in, cutoffHz, resonance, [] (double v) noexcept { return v; });
    }

    /** As process(), with `pre` applied to the input at the core's rate (after
        upsampling at 2x), so its harmonics are filtered by the decimator.
        The Voice passes the mixer's summing stage (NOC-DSP-MIX-001). */
    template <typename Pre>
    float process (float in, double cutoffHz, float resonance, Pre&& pre) noexcept
    {
        // Clamp at the base rate, then one tan (for both high-rate samples at 2x).
        const double fc = lpf::clampFc (cutoffHz, baseRate);
        const double k = lpf::feedbackK (resonance);
        // Non-finite input is silence before it reaches the resampler's history.
        const double x = lpf::safeInput ((double) in);
        if (! twoX)
            return static_cast<float> (lpf::flush (core.step (pre (x), std::tan (lpf::kPi * fc / baseRate), k)));
        const double g = std::tan (lpf::kPi * fc / (2.0 * baseRate));
        const double y = os.process (x, [&] (double v) { return core.step (pre (lpf::safeInput (v)), g, k); });
        return static_cast<float> (lpf::flush (y));
    }

    /** Input already at the core rate (two samples per base sample, NOC-DSP-OSC-006
        part 3): for oscillators oversampled to the core's 2x rate. Only when
        isOversampled(). The input is first band-limited to the base Nyquist by
        the half-band at 2x: the core then sees the same band and latency as
        through process()'s upsampler (kCentre samples at 2x), so a voice can
        switch between the two without moving its controls. Without that band
        limit the core's own nonlinearity folds the oscillators' ultrasonic
        harmonics back (about -63 dB for two full-level saws at 48 kHz in Normal, simulated;
        -67 with the band limit; see test_quality_modes.cpp).
        AlignLatency = false: the caller has already band-limited and delayed it. */
    template <bool AlignLatency = true, typename Pre>
    float processAtCoreRate (double hiEven, double hiOdd, double cutoffHz, float resonance, Pre&& pre) noexcept
    {
        const double fc = lpf::clampFc (cutoffHz, baseRate);
        const double k = lpf::feedbackK (resonance);
        const double g = std::tan (lpf::kPi * fc / (2.0 * baseRate));
        double e = lpf::safeInput (hiEven), o = lpf::safeInput (hiOdd);
        if constexpr (AlignLatency)
        {
            e = inBand.filter (e);
            o = inBand.filter (o);
        }
        const double y = os.processDown (e, o, [&] (double v) { return core.step (pre (v), g, k); });
        return static_cast<float> (lpf::flush (y));
    }

    long getFallbacks() const noexcept { return core.getFallbacks(); }
    /** Latency at 2x (host rates below kOneXRate, 176.4 kHz): 47 base samples. */
    static constexpr int latencySamples() noexcept { return Oversampler2x::latencySamples(); }
    /** Latency at a given host rate: 47 below kOneXRate (176.4 kHz), 0 from it up. */
    static constexpr int latencySamplesAt (double sampleRate) noexcept
    {
        return sampleRate > 0.0 && sampleRate >= kOneXRate ? 0 : latencySamples();
    }
    /** Latency for the rate this filter was prepared at. */
    int latency() const noexcept { return twoX ? latencySamples() : 0; }
    bool isOversampled() const noexcept { return twoX; }

private:
    double baseRate = 48000.0;
    bool twoX = true;
    lpf::Newton core;
    Oversampler2x os;
    /** processAtCoreRate's input filter: the half-band at 2x, i.e. the same
        band limit (base Nyquist) and latency as the upsampler in process(). */
    HalfBand inBand;
};
} // namespace nocturne::dsp
