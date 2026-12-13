// Nocturne — velocity and aftertouch response curves (NOC-MOD-EXP-001, #29).
// SPDX-License-Identifier: AGPL-3.0-only
//
// The hardware has 8 velocity curves (OM p.16) and 8 aftertouch curves
// (ADD p.5, OS 1.6.7), both global. Their shapes are not documented
// (U-VEL-1, U-AT-1). Baseline (INFERRED): a family of power curves
// y = x^g, g = 2^((k - 3) / 2) for k = 0..7, from the most sensitive
// (g = 0.35) through linear (k = 3) to the hardest (g = 4). Every curve
// maps 0 to 0 and 1 to 1 and rises strictly in between.
#pragma once

#include <algorithm>
#include <cmath>
#include <limits>

namespace nocturne::dsp
{
inline constexpr int kNumResponseCurves = 8;
inline constexpr int kLinearResponseCurve = 3;

/** Exponent of curve `index` (clamped to 0..7). */
inline float responseCurveExponent (int index) noexcept
{
    const int k = std::clamp (index, 0, kNumResponseCurves - 1);
    return std::exp2 (0.5f * static_cast<float> (k - kLinearResponseCurve));
}

/** x in 0..1 (clamped; NaN gives 0) through curve `index`. The linear curve
    returns x unchanged, bit for bit. A positive x never gives 0 (a hard curve
    on a tiny velocity would otherwise turn a note-on into a silent note). */
inline float responseCurve (float x, int index) noexcept
{
    if (! (x > 0.0f))
        return 0.0f;
    x = std::min (x, 1.0f);
    if (std::clamp (index, 0, kNumResponseCurves - 1) == kLinearResponseCurve)
        return x;
    return std::max (std::pow (x, responseCurveExponent (index)), std::numeric_limits<float>::min());
}
} // namespace nocturne::dsp
