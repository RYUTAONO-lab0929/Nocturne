// Unit tests for the JUCE-free DSP core. Tolerances and their rationale are
// documented inline; see docs/validation/TEST_TOLERANCES.md.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <complex>
#include <vector>

#include "dsp/envelopes/AdsrEnvelope.h"
#include "dsp/filters/LadderLowpass.h"
#include "dsp/oscillators/VcoOscillator.h"
#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

namespace
{
// Frequency estimate from positive-going zero crossings with linear interpolation.
double estimateFrequency (const std::vector<float>& x, double sr)
{
    double first = -1.0, last = -1.0;
    int count = 0;
    for (size_t i = 1; i < x.size(); ++i)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f)
        {
            const double t = (double) (i - 1) + x[i - 1] / (double) (x[i - 1] - x[i]);
            if (first < 0.0)
                first = t;
            else
                ++count;
            last = t;
        }
    return count > 0 ? sr * count / (last - first) : 0.0;
}

double cents (double measured, double expected) { return 1200.0 * std::log2 (measured / expected); }

// Energy of DFT bins that are NOT near a harmonic of f0, relative to total energy.
double inharmonicEnergyRatio (const std::vector<float>& x, double sr, double f0)
{
    const size_t n = x.size();
    double total = 0.0, inharm = 0.0;
    for (size_t k = 1; k < n / 2; ++k)
    {
        std::complex<double> acc = 0.0;
        const double w = -2.0 * kPi * (double) k / (double) n;
        for (size_t i = 0; i < n; ++i)
        {
            const double hann = 0.5 - 0.5 * std::cos (2.0 * kPi * (double) i / (double) n);
            acc += hann * x[i] * std::polar (1.0, w * (double) i);
        }
        const double e = std::norm (acc);
        total += e;
        const double f = k * sr / (double) n;
        const double h = f / f0;
        if (std::abs (h - std::round (h)) * f0 > 4.0 * sr / (double) n)
            inharm += e;
    }
    return inharm / total;
}
} // namespace

TEST_CASE ("midiToHz matches equal temperament", "[tuning]")
{
    CHECK (midiToHz (69) == Catch::Approx (440.0));
    CHECK (midiToHz (57) == Catch::Approx (220.0));
    CHECK (midiToHz (60) == Catch::Approx (261.6255653).epsilon (1e-9));
}

TEST_CASE ("VCO pitch is within 1 cent across the keyboard", "[oscillator]")
{
    // Target from MASTER_PLAN section 13: +-1 cent with vintage disabled.
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
        for (int note : { 24, 45, 60, 69, 84, 96 })
            for (float shape : { 0.0f, 0.5f, 1.0f })
            {
                VcoOscillator osc;
                osc.prepare (sr);
                osc.setPhase (0.0);
                const double f = midiToHz (note);
                std::vector<float> buf ((size_t) sr);
                for (auto& s : buf)
                    s = osc.process (f, shape, 0.5f);
                const double measured = estimateFrequency (buf, sr);
                INFO ("sr=" << sr << " note=" << note << " shape=" << shape << " f=" << measured);
                CHECK (std::abs (cents (measured, f)) < 1.0);
            }
}

TEST_CASE ("VCO output stays bounded and finite", "[oscillator]")
{
    VcoOscillator osc;
    osc.prepare (48000.0);
    for (float shape = 0.0f; shape <= 1.0f; shape += 0.125f)
        for (float pw : { 0.02f, 0.3f, 0.5f, 0.98f })
            for (double f : { 20.0, 440.0, 8000.0, 20000.0 })
                for (int i = 0; i < 4800; ++i)
                {
                    const float y = osc.process (f, shape, pw);
                    REQUIRE (std::isfinite (y));
                    REQUIRE (std::abs (y) <= 2.0f);
                }
}

TEST_CASE ("PolyBLEP saw has far less aliasing than a naive saw", "[oscillator][aliasing]")
{
    const double sr = 48000.0, f0 = 3520.0 * 1.0137; // high, non-integer bin
    const size_t n = 4096;
    VcoOscillator osc;
    osc.prepare (sr);
    std::vector<float> bl (n), naive (n);
    double ph = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        bl[i] = osc.process (f0, 0.5f, 0.5f);
        naive[i] = (float) (2.0 * ph - 1.0);
        ph += f0 / sr;
        ph -= std::floor (ph);
    }
    const double rBl = inharmonicEnergyRatio (bl, sr, f0);
    const double rNaive = inharmonicEnergyRatio (naive, sr, f0);
    INFO ("blep=" << rBl << " naive=" << rNaive);
    CHECK (rBl < rNaive * 0.25); // at least 6 dB less alias energy
}

TEST_CASE ("PolyBLAMP triangle has less aliasing than a naive triangle", "[oscillator][aliasing]")
{
    const double sr = 48000.0, f0 = 5000.0 * 1.0137;
    const size_t n = 4096;
    VcoOscillator osc;
    osc.prepare (sr);
    osc.setPhase (0.0);
    std::vector<float> bl (n), naive (n);
    double ph = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        bl[i] = osc.process (f0, 0.0f, 0.5f);
        naive[i] = (float) (ph < 0.5 ? 4.0 * ph - 1.0 : 3.0 - 4.0 * ph);
        ph += f0 / sr;
        ph -= std::floor (ph);
    }
    const double rBl = inharmonicEnergyRatio (bl, sr, f0);
    const double rNaive = inharmonicEnergyRatio (naive, sr, f0);
    INFO ("blamp=" << rBl << " naive=" << rNaive);
    CHECK (rBl < rNaive * 0.25); // at least 6 dB less alias energy
}

TEST_CASE ("ADSR attack and release times follow the parameters", "[envelope]")
{
    const double sr = 48000.0;
    AdsrEnvelope env;
    env.prepare (sr);
    env.setParams ({ 0.1f, 0.2f, 0.5f, 0.3f });
    env.noteOn();
    int samplesToPeak = 0;
    while (env.getStage() == AdsrEnvelope::Stage::attack && samplesToPeak < 48000)
    {
        env.process();
        ++samplesToPeak;
    }
    // attack time defined as 0 -> 1.0; allow 1 sample of quantisation
    CHECK (std::abs (samplesToPeak - 0.1 * sr) <= 2.0);

    for (int i = 0; i < 48000; ++i)
        env.process();
    CHECK (env.getLevel() == Catch::Approx (0.5f).margin (1e-3));

    env.noteOff();
    int samplesToSilence = 0;
    while (env.isActive() && samplesToSilence < 96000)
    {
        env.process();
        ++samplesToSilence;
    }
    // release time is the time to fall 40 dB (to 1% of start) -> 0.5 -> 1e-4 is ~1.85x that
    const double expected = 0.3 * sr * std::log (0.5 / 1e-4) / std::log (100.0);
    CHECK (std::abs (samplesToSilence - expected) < 0.02 * expected);
}

TEST_CASE ("ADSR retrigger continues from current level (no click)", "[envelope]")
{
    AdsrEnvelope env;
    env.prepare (48000.0);
    env.setParams ({ 0.01f, 0.1f, 0.8f, 1.0f });
    env.noteOn();
    for (int i = 0; i < 4800; ++i)
        env.process();
    env.noteOff();
    for (int i = 0; i < 2400; ++i)
        env.process();
    const float before = env.getLevel();
    env.noteOn();
    const float after = env.process();
    CHECK (std::abs (after - before) < 0.01f);
}

TEST_CASE ("Low-pass attenuates ~24 dB/oct above cutoff", "[filter]")
{
    const double sr = 48000.0, fc = 500.0;
    auto gainAt = [&] (double f) {
        LadderLowpass lpf;
        lpf.prepare (sr);
        double peak = 0.0;
        for (int i = 0; i < 48000; ++i)
        {
            const float x = 0.05f * (float) std::sin (kTwoPi * f * i / sr); // small signal: linear region
            const float y = lpf.process (x, fc, 0.0f);
            if (i > 24000)
                peak = std::max (peak, (double) std::abs (y));
        }
        return 20.0 * std::log10 (peak / 0.05);
    };
    const double g2 = gainAt (2.0 * fc * 2.0);
    const double g4 = gainAt (2.0 * fc * 4.0);
    INFO ("gain at 2fc*2=" << g2 << " 2fc*4=" << g4);
    CHECK (gainAt (50.0) > -1.0);
    CHECK ((g2 - g4) > 20.0); // ideally 24 dB/oct, bilinear warping adds a little
    CHECK ((g2 - g4) < 28.0);
}

TEST_CASE ("Low-pass self-oscillates at max resonance and stays bounded", "[filter][stability]")
{
    const double sr = 48000.0;
    LadderLowpass lpf;
    lpf.prepare (sr);
    Random r (1);
    double peak = 0.0;
    for (int i = 0; i < (int) sr * 2; ++i)
    {
        const float in = i < 64 ? 0.1f * r.nextBipolar() : 0.0f; // short kick then silence
        const float y = lpf.process (in, 1000.0, 1.0f);
        REQUIRE (std::isfinite (y));
        if (i > sr)
            peak = std::max (peak, (double) std::abs (y));
    }
    CHECK (peak > 0.05); // sustained oscillation one second after excitation stopped
    CHECK (peak < 4.0);  // bounded
}

TEST_CASE ("High-pass removes low frequencies", "[filter]")
{
    const double sr = 48000.0;
    SvfHighpass hpf;
    hpf.prepare (sr);
    double peak = 0.0;
    for (int i = 0; i < 48000; ++i)
    {
        const float y = hpf.process ((float) std::sin (kTwoPi * 50.0 * i / sr), 1000.0, 0.0f);
        if (i > 24000)
            peak = std::max (peak, (double) std::abs (y));
    }
    CHECK (20.0 * std::log10 (peak) < -35.0); // 12 dB/oct: ~-52 dB ideal at 1/20 fc
}

TEST_CASE ("Engine plays 6 voices and steals the oldest for a 7th", "[voice]")
{
    SynthEngine e;
    e.prepare (48000.0, 512);
    std::vector<float> l (512), r (512);
    for (int n = 0; n < 6; ++n)
        e.noteOn (60 + n, 0.8f);
    e.render (l.data(), r.data(), 512);
    CHECK (e.activeVoiceCount() == 6);
    e.noteOn (80, 0.8f);
    bool has80 = false, has60 = false;
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
    {
        has80 |= e.getVoice (v).getNote() == 80;
        has60 |= e.getVoice (v).getNote() == 60;
    }
    CHECK (has80);
    CHECK_FALSE (has60); // the oldest note was stolen
}

TEST_CASE ("Sustain pedal holds notes until released", "[voice][midi]")
{
    SynthEngine e;
    e.prepare (48000.0, 256);
    e.setSustain (true);
    e.noteOn (60, 1.0f);
    e.noteOff (60);
    CHECK (e.getVoice (0).isGateOn());
    e.setSustain (false);
    CHECK_FALSE (e.getVoice (0).isGateOn());
}

TEST_CASE ("All Sound Off silences immediately", "[voice][midi]")
{
    SynthEngine e;
    e.prepare (48000.0, 256);
    std::vector<float> l (256), r (256);
    for (int n = 0; n < 6; ++n)
        e.noteOn (48 + n * 3, 1.0f);
    e.render (l.data(), r.data(), 256);
    e.allSoundOff();
    e.render (l.data(), r.data(), 256);
    // Only the master-volume smoother tail could remain; voices are reset.
    CHECK (e.activeVoiceCount() == 0);
    for (float s : l)
        CHECK (s == 0.0f);
}

TEST_CASE ("Engine output is finite under extreme parameters at all sample rates", "[stress]")
{
    for (double sr : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
    {
        SynthEngine e;
        e.prepare (sr, 2048);
        SynthParams p;
        p.osc2.level = 1.0f;
        p.subLevel = 1.0f;
        p.noiseLevel = 1.0f;
        p.lpfResonance = 1.0f;
        p.lpfEnvAmount = 1.0f;
        p.lpfKeyTrack = 1.0f;
        p.lpfCutoffHz = 20000.0f;
        p.hpfResonance = 1.0f;
        p.filterEnv = { 0.0005f, 0.001f, 1.0f, 0.001f };
        p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.001f };
        p.masterVolume = 1.0f;
        e.setParams (p);
        std::vector<float> l (2048), r (2048);
        for (int block = 0; block < 50; ++block)
        {
            for (int n = 0; n < 6; ++n)
                e.noteOn (block % 2 ? 127 - n : n, 1.0f);
            const int bs = (block * 37) % 2048 + 1; // varying block sizes
            e.render (l.data(), r.data(), bs);
            for (int i = 0; i < bs; ++i)
                REQUIRE (std::isfinite (l[(size_t) i]));
            if (block % 3 == 0)
                e.allNotesOff();
        }
    }
}
