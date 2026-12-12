#pragma once
// SPDX-License-Identifier: AGPL-3.0-only
// NOC-DSP-MIX-001 part 2 (#19): the mixer's summing stage, as it drives the LPF.
// Rationale and THD-vs-level curve: docs/architecture/MIXER_MODEL.md.
// Evidence: INFERRED (no hardware measurement; U-FLT-3 stays open).
//
// Model: a summing amplifier that is linear up to a knee, then bends smoothly
// toward its supply rail. Below the knee it is exactly linear, so ordinary
// levels (one source at full level, peak 0.5 after the 0.5 mixer gain) pass
// untouched; several sources at full level overdrive it. The two rails are
// not equal, so a driven mix gains even harmonics as well as odd ones.
// Above the knee k with room d = ceiling - k:
//     y = k + d * u / sqrt(1 + u^2),  u = (|x| - k) / d
// which has slope 1 and curvature 0 at the knee (C2) and approaches the
// ceiling. It is not a tanh: a tanh bends from zero and would colour every level.
//
// The Voice applies it inside the LPF's oversampled path (at 2x below
// 176.4 kHz), so its harmonics above the base Nyquist are filtered out by the
// LPF's decimator instead of folding back.

#include <cmath>

namespace nocturne::dsp::mixer
{
inline constexpr double kPosKnee = 0.60;
inline constexpr double kPosCeiling = 1.20;
inline constexpr double kNegKnee = 0.55;
inline constexpr double kNegCeiling = 1.10;

/** One side of the curve, for x >= 0. */
inline double bend (double x, double knee, double ceiling) noexcept
{
    if (x <= knee)
        return x;
    const double d = ceiling - knee;
    const double u = (x - knee) / d;
    return knee + d * u / std::sqrt (1.0 + u * u);
}

/** The summing stage's transfer curve (unit gain below the knees). */
inline double shape (double x) noexcept
{
    return x >= 0.0 ? bend (x, kPosKnee, kPosCeiling) : -bend (-x, kNegKnee, kNegCeiling);
}
} // namespace nocturne::dsp::mixer
