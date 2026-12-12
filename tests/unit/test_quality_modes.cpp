// SPDX-License-Identifier: AGPL-3.0-only
// NOC-DSP-OSC-006 part 3 (#24): oscillator quality modes in the Voice
// (docs/validation/OSC_ALIASING.md, "Quality modes").
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "../../tools/analysis/OscAlias.h"
#include "dsp/voices/SynthEngine.h"
#include "dsp/voices/Voice.h"

using namespace nocturne;
using dsp::SynthParams;
using dsp::Voice;

namespace
{
SynthParams openSaw (int quality)
{
    SynthParams p;
    p.oscQuality = quality;
    p.osc1.level = 1.0f;
    p.osc1.shape = 0.5f;
    p.osc2.level = 0.0f;
    p.lpfCutoffHz = 20000.0f;
    p.hpfCutoffHz = 20.0f;
    p.ampEnv = { 0.0f, 0.1f, 1.0f, 0.1f };
    p.ampVelocity = false;
    return p;
}

std::vector<double> renderVoice (const SynthParams& p, double sr, int note, int skip, int n)
{
    Voice v;
    v.prepare (sr, 7u);
    SynthParams q = p;
    std::vector<float> buf ((size_t) (skip + n), 0.0f);
    v.render (q, buf.data(), 1); // adopt the quality while idle
    std::fill (buf.begin(), buf.end(), 0.0f);
    v.start (note, 1.0f, 1);
    v.render (q, buf.data(), skip + n);
    return { buf.begin() + skip, buf.end() };
}

/** Windowed-sinc lowpass (cutoff fc), zero phase: compares the modes below
    the band where PolyBLEP's own response differs with the rate. */
std::vector<double> lowpass (const std::vector<double>& x, double fc, double sr)
{
    const int h = 255;
    std::vector<double> t ((size_t) (2 * h + 1));
    for (int k = -h; k <= h; ++k)
    {
        const double w = 0.42 + 0.5 * std::cos (3.141592653589793 * k / h) + 0.08 * std::cos (2.0 * 3.141592653589793 * k / h);
        const double a = 2.0 * fc / sr;
        t[(size_t) (k + h)] = w * (k == 0 ? a : std::sin (3.141592653589793 * a * k) / (3.141592653589793 * k));
    }
    std::vector<double> y;
    for (size_t i = (size_t) h; i + (size_t) h < x.size(); ++i)
    {
        double acc = 0.0;
        for (int k = -h; k <= h; ++k)
            acc += t[(size_t) (k + h)] * x[i - (size_t) k];
        y.push_back (acc);
    }
    return y;
}

double rms (const std::vector<double>& x)
{
    double s = 0.0;
    for (const double v : x)
        s += v * v;
    return std::sqrt (s / (double) x.size());
}
} // namespace

TEST_CASE ("Quality: oscillator factor per mode and host rate", "[quality]")
{
    struct Row { int quality; double sr; int factor; };
    const Row rows[] = { { 0, 44100, 1 }, { 0, 48000, 1 }, { 0, 96000, 1 }, { 0, 192000, 1 },
                         { 1, 44100, 2 }, { 1, 48000, 2 }, { 1, 88200, 1 }, { 1, 96000, 1 }, { 1, 176400, 1 }, { 1, 192000, 1 },
                         { 2, 44100, 4 }, { 2, 48000, 4 }, { 2, 88200, 2 }, { 2, 96000, 2 }, { 2, 176400, 1 }, { 2, 192000, 1 } };
    for (const auto& r : rows)
    {
        CAPTURE (r.quality, r.sr);
        CHECK (Voice::oscFactorFor (r.quality, r.sr) == r.factor);
    }
}

TEST_CASE ("Quality: every mode has the same latency and level (aligned to the sample)", "[quality]")
{
    // A saw at 110 Hz has almost no aliasing in any mode, so below 6 kHz (where
    // PolyBLEP's response hardly depends on the rate) the modes must give the
    // same waveform. Half a sample of misalignment would leave about -20 dB.
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const auto eco = lowpass (renderVoice (openSaw (0), sr, 45, 4096, 16384), 6000.0, sr);
        for (const int q : { 1, 2 })
        {
            const auto hi = lowpass (renderVoice (openSaw (q), sr, 45, 4096, 16384), 6000.0, sr);
            std::vector<double> d (eco.size());
            for (size_t i = 0; i < d.size(); ++i)
                d[i] = hi[i] - eco[i];
            const double rel = 20.0 * std::log10 (rms (d) / rms (eco));
            CAPTURE (sr, q, rel);
            CHECK (rel < -40.0);
        }
    }
}

TEST_CASE ("Quality: from 176.4 kHz every mode is the Eco engine, bit for bit", "[quality]")
{
    const auto eco = renderVoice (openSaw (0), 192000.0, 69, 0, 8192);
    const auto high = renderVoice (openSaw (2), 192000.0, 69, 0, 8192);
    CHECK (eco == high);
}

namespace
{
/** Hard sync (osc 1 slave at 2.71 x osc 2), exactly periodic at m bins. */
double syncAliasDb (int quality, double sr)
{
    const int m = analysis::fundamentalBins (sr, 1760.0);
    const double f0 = m * sr / analysis::kFftSize;
    SynthParams p = openSaw (quality);
    p.osc1Sync = true;
    p.osc2.level = 0.0f;
    p.osc2.fineCents = (float) (1200.0 * std::log2 (f0 / 440.0));
    p.osc1.fineCents = (float) (1200.0 * std::log2 (2.71 * f0 / 440.0));
    p.osc1.level = 1.0f;
    const auto y = renderVoice (p, sr, 69, 8192, analysis::kFftSize);
    return analysis::measure (y, sr, m).ratioDb;
}
} // namespace

TEST_CASE ("Quality: Normal and High reduce aliasing in the engine (hard sync at 1.8 kHz)", "[quality]")
{
    const double eco = syncAliasDb (0, 48000.0), normal = syncAliasDb (1, 48000.0), high = syncAliasDb (2, 48000.0);
    CAPTURE (eco, normal, high);
    CHECK (normal < eco - 15.0);
    CHECK (high < normal - 15.0);
}

TEST_CASE ("Quality: a change reaches a voice only when it is idle", "[quality]")
{
    Voice v;
    v.prepare (48000.0, 3u);
    SynthParams p = openSaw (0);
    std::vector<float> buf (256);
    v.render (p, buf.data(), 64);
    v.start (60, 1.0f, 1);
    v.render (p, buf.data(), 64);
    CHECK (v.getOscFactor() == 1);
    p.oscQuality = 2;
    v.render (p, buf.data(), 64);
    CHECK (v.getOscFactor() == 1); // the held note keeps its mode
    v.release();
    for (int i = 0; i < 200 && v.isActive(); ++i)
        v.render (p, buf.data(), 256);
    REQUIRE_FALSE (v.isActive());
    CHECK (v.getOscFactor() == 1); // not yet: no render since it went idle
    v.start (62, 1.0f, 2);         // the next note adopts it
    CHECK (v.getOscFactor() == 4);
}

namespace
{
double sawAliasDb (int quality, double sr, float level1, float level2)
{
    const int m = analysis::fundamentalBins (sr, 440.0);
    const double f0 = m * sr / analysis::kFftSize;
    SynthParams p = openSaw (quality);
    p.osc1.level = level1;
    p.osc2.level = level2;
    p.osc2.shape = 0.5f;
    p.osc1.fineCents = p.osc2.fineCents = (float) (1200.0 * std::log2 (f0 / 440.0));
    p.osc2.semitones = 12.0f;
    const auto y = renderVoice (p, sr, 69, 8192, analysis::kFftSize);
    return analysis::measure (y, sr, m).ratioDb;
}
} // namespace

TEST_CASE ("Quality: the oversampled stream is band-limited before the LPF core", "[quality]")
{
    // Fed the oscillators' ultrasonic harmonics, the core's own nonlinearity
    // folds them back (simulated: High -70.6 instead of -89.2 for one full-level
    // saw, Normal -63.1 instead of -66.8 for two); band-limited like
    // the upsampler's output, High reaches the oscillators' own floor.
    const double high = sawAliasDb (2, 48000.0, 1.0f, 0.0f);
    const double highHot = sawAliasDb (2, 48000.0, 1.0f, 1.0f); // two saws, mixer stage driven
    const double normalHot = sawAliasDb (1, 48000.0, 1.0f, 1.0f);
    CAPTURE (high, highHot, normalHot);
    CHECK (high < -82.0);
    CHECK (highHot < -76.0);
    CHECK (normalHot < -64.5); // -66.8; -63.1 without the band limit
}

TEST_CASE ("Quality: the sub oscillator and Poly Mod to the LPF match Eco", "[quality]")
{
    // Same comparison as the alignment test, with the sub oscillator (its
    // phase step must use the oscillator rate) and Osc 2 -> LPF Poly Mod
    // (the per-step values are averaged to the base rate, not summed).
    SynthParams sub = openSaw (0);
    sub.subLevel = 1.0f;
    SynthParams pm = openSaw (0);
    pm.osc2.level = 0.0f;
    pm.osc2.shape = 0.0f;  // triangle
    pm.osc2.semitones = -24.0f;
    pm.polyMod.osc2Amount = 0.3f;
    pm.polyMod.toLpf = true;
    pm.lpfCutoffHz = 1500.0f;
    for (const SynthParams* base : { &sub, &pm })
    {
        const double sr = 48000.0;
        const auto eco = lowpass (renderVoice (*base, sr, 45, 4096, 16384), 6000.0, sr);
        for (const int q : { 1, 2 })
        {
            SynthParams p = *base;
            p.oscQuality = q;
            const auto hi = lowpass (renderVoice (p, sr, 45, 4096, 16384), 6000.0, sr);
            std::vector<double> d (eco.size());
            for (size_t i = 0; i < d.size(); ++i)
                d[i] = hi[i] - eco[i];
            const double rel = 20.0 * std::log10 (rms (d) / rms (eco));
            CAPTURE (base == &sub ? "sub" : "poly mod", q, rel);
            CHECK (rel < -35.0);
        }
    }
}

TEST_CASE ("Quality: the engine passes it to a note started before any render", "[quality]")
{
    dsp::SynthEngine engine;
    engine.prepare (48000.0, 128);
    SynthParams p = openSaw (2);
    engine.setParams (p);
    engine.noteOn (60, 1.0f);
    int factor = 0;
    for (int v = 0; v < dsp::SynthEngine::kNumVoices; ++v)
        if (engine.getVoice (v).isActive())
            factor = engine.getVoice (v).getOscFactor();
    CHECK (factor == 4);
}

TEST_CASE ("Quality: noise is drawn once per sample and held over the steps", "[quality]")
{
    // Noise only: the same random values in every mode. The hold shifts them by
    // a fraction of a sample against Eco (about 5 us; inaudible), so below
    // 6 kHz they match only to about -10 dB (Normal) / -6 dB (High). Drawing
    // per step would give different, uncorrelated noise: about +3 dB.
    SynthParams p = openSaw (0);
    p.osc1.level = 0.0f;
    p.noiseLevel = 1.0f;
    const double sr = 48000.0;
    const auto eco = lowpass (renderVoice (p, sr, 60, 4096, 16384), 6000.0, sr);
    for (const int q : { 1, 2 })
    {
        p.oscQuality = q;
        const auto hi = lowpass (renderVoice (p, sr, 60, 4096, 16384), 6000.0, sr);
        std::vector<double> d (eco.size());
        for (size_t i = 0; i < d.size(); ++i)
            d[i] = hi[i] - eco[i];
        const double rel = 20.0 * std::log10 (rms (d) / rms (eco));
        CAPTURE (q, rel);
        CHECK (rel < -3.0);
    }
}
