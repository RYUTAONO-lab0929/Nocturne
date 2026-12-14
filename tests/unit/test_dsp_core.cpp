// Unit tests for the JUCE-free DSP core. Tolerances and their rationale are
// documented inline; see docs/validation/TEST_TOLERANCES.md.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <complex>
#include <algorithm>
#include <functional>
#include <vector>

#include "dsp/envelopes/AdsrEnvelope.h"
#include "dsp/filters/LadderLowpass.h"
#include "dsp/oscillators/VcoOscillator.h"
#include "dsp/vintage/SlopDrift.h"
#include "dsp/vintage/VintageSpread.h"
#include "dsp/modulation/Lfo.h"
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

TEST_CASE ("All Notes Off and All Sound Off leave the engine's sustain input down (#200)", "[voice][midi]")
{
    // The pedal is the caller's (the plug-in's arpeggiator lifts it on CC 120
    // and CC 121); after All Notes Off a note played while it is still down
    // must be held, as the MIDI 1.0 rule for All Notes Off has it (INFERRED).
    for (bool soundOff : { false, true })
    {
        INFO ((soundOff ? "All Sound Off" : "All Notes Off"));
        SynthEngine e;
        e.prepare (48000.0, 256);
        e.setSustain (true);
        e.noteOn (60, 1.0f);
        e.noteOff (60);
        REQUIRE (e.getVoice (0).isGateOn());
        if (soundOff)
            e.allSoundOff();
        else
            e.allNotesOff();
        for (int v = 0; v < SynthEngine::kNumVoices; ++v)
            CHECK_FALSE (e.getVoice (v).isGateOn()); // the held note ended
        e.noteOn (64, 1.0f);
        e.noteOff (64);
        int gated = 0;
        for (int v = 0; v < SynthEngine::kNumVoices; ++v)
            gated += e.getVoice (v).isGateOn() && e.getVoice (v).getNote() == 64 ? 1 : 0;
        CHECK (gated == 1); // held by the pedal, still down
        e.setSustain (false);
        for (int v = 0; v < SynthEngine::kNumVoices; ++v)
            CHECK_FALSE (e.getVoice (v).isGateOn());
    }
}

TEST_CASE ("prepare lifts the engine's sustain input (#200)", "[voice][midi]")
{
    SynthEngine e;
    e.prepare (48000.0, 256);
    e.setSustain (true);
    e.prepare (48000.0, 256); // re-activation: the pedal-up may never arrive
    e.noteOn (60, 1.0f);
    e.noteOff (60);
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
        CHECK_FALSE (e.getVoice (v).isGateOn());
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

namespace
{
// Magnitude of the DFT bin nearest to f (Hann window).
double binMagnitude (const std::vector<float>& x, double sr, double f)
{
    const size_t n = x.size();
    const double k = std::round (f * (double) n / sr);
    std::complex<double> acc = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        const double hann = 0.5 - 0.5 * std::cos (2.0 * kPi * (double) i / (double) n);
        acc += hann * x[i] * std::polar (1.0, -2.0 * kPi * k * (double) i / (double) n);
    }
    return std::abs (acc);
}
} // namespace

TEST_CASE ("Hard sync: slave output is periodic at the master frequency", "[oscillator][sync]")
{
    const double sr = 48000.0;
    const double fMaster = 220.0, fSlave = 220.0 * 2.37;
    VcoOscillator master, slave;
    master.prepare (sr);
    slave.prepare (sr);
    const size_t n = 8192;
    std::vector<float> y (n);
    double sync = -1.0;
    for (size_t i = 0; i < n; ++i)
    {
        master.process (fMaster, 0.5f, 0.5f);
        y[i] = slave.process (fSlave, 0.5f, 0.5f, sync);
        sync = master.getWrapFraction();
    }
    // With sync, energy sits on harmonics of the MASTER; without it, the slave's own pitch dominates.
    const double r = inharmonicEnergyRatio (y, sr, fMaster);
    INFO ("inharmonic ratio vs master = " << r);
    CHECK (r < 0.01);
}

TEST_CASE ("Hard sync is band-limited: far less aliasing than a naive synced saw", "[oscillator][sync][aliasing]")
{
    const double sr = 48000.0;
    const double fMaster = 1000.0 * 1.0137, fSlave = fMaster * 2.71;
    const size_t n = 4096;
    VcoOscillator master, slave, plainMaster, plainSlave;
    for (auto* o : { &master, &slave, &plainMaster, &plainSlave })
        o->prepare (sr);
    std::vector<float> bl (n), plain (n), naive (n);
    double sync = -1.0, plainSync = -1.0, pm = 0.0, ps = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        master.process (fMaster, 0.5f, 0.5f);
        bl[i] = slave.process (fSlave, 0.5f, 0.5f, sync);
        sync = master.getWrapFraction();

        // "Plain reset" reference: phase reset only, relying on the per-waveform
        // BLEP alone (no two-sided sync correction). The real code must beat it.
        plainMaster.process (fMaster, 0.5f, 0.5f);
        if (plainSync >= 0.0)
            plainSlave.setPhase (plainSync * fSlave / sr);
        plain[i] = plainSlave.process (fSlave, 0.5f, 0.5f);
        plainSync = plainMaster.getWrapFraction();

        naive[i] = (float) (2.0 * ps - 1.0);
        pm += fMaster / sr;
        ps += fSlave / sr;
        if (pm >= 1.0) { pm -= 1.0; ps = pm * fSlave / fMaster; }
        ps -= std::floor (ps);
    }
    const double rBl = inharmonicEnergyRatio (bl, sr, fMaster);
    const double rPlain = inharmonicEnergyRatio (plain, sr, fMaster);
    const double rNaive = inharmonicEnergyRatio (naive, sr, fMaster);
    INFO ("sync blep=" << rBl << " plain-reset=" << rPlain << " naive=" << rNaive);
    CHECK (rBl < rNaive * 0.25); // >= 6 dB below a naive synced saw
    CHECK (rBl < rPlain * 0.6);  // the two-sided correction itself must help (>= 2.2 dB)
}

TEST_CASE ("Sub oscillator stays band-limited when Osc 1 is hard-synced", "[oscillator][sub][sync]")
{
    const double sr = 48000.0;
    const double fMaster = 1000.0 * 1.0137, fSlave = fMaster * 2.37;
    const size_t n = 8192;
    VcoOscillator master, slave;
    SubOscillator sub;
    master.prepare (sr);
    slave.prepare (sr);
    sub.reset();
    std::vector<float> bl (n), naive (n);
    double sync = -1.0, pm = 0.0, ps = 0.0;
    bool flip = false;
    const double dtS = fSlave / sr;
    auto tri = [] (double p) { return p < 0.5 ? 4.0 * p - 1.0 : 3.0 - 4.0 * p; };
    for (size_t i = 0; i < n; ++i)
    {
        master.process (fMaster, 0.5f, 0.5f);
        slave.process (fSlave, 0.5f, 0.5f, sync);
        double ph = slave.getPhase() - dtS;
        ph -= std::floor (ph);
        bl[i] = sub.process (ph, dtS, slave.getWrapFraction(), slave.getLastSyncFraction(), slave.getLastSyncPhaseBefore());
        sync = master.getWrapFraction();

        // Naive reference: the divider toggles on every slave reset or wrap.
        naive[i] = (float) tri (0.5 * ((flip ? 1.0 : 0.0) + ps));
        pm += fMaster / sr;
        ps += dtS;
        if (pm >= 1.0) { pm -= 1.0; ps = pm * fSlave / fMaster; flip = ! flip; }
        else if (ps >= 1.0) { ps -= 1.0; flip = ! flip; }
    }
    // Both signals repeat every two master periods.
    const double rBl = inharmonicEnergyRatio (bl, sr, fMaster * 0.5);
    const double rNaive = inharmonicEnergyRatio (naive, sr, fMaster * 0.5);
    INFO ("sub under sync blep=" << rBl << " naive=" << rNaive);
    CHECK (rBl < rNaive * 0.25);
}

TEST_CASE ("Sub oscillator is a triangle one octave below Osc 1", "[oscillator][sub]")
{
    const double sr = 48000.0, f = 440.0 * 1.0137;
    VcoOscillator osc;
    SubOscillator sub;
    osc.prepare (sr);
    sub.reset();
    osc.setPhase (0.0);
    const size_t n = 16384;
    std::vector<float> y (n);
    const double dt = f / sr;
    for (size_t i = 0; i < n; ++i)
    {
        osc.process (f, 0.5f, 0.5f);
        double ph = osc.getPhase() - dt;
        ph -= std::floor (ph);
        y[i] = sub.process (ph, dt, osc.getWrapFraction());
    }
    const double fs = f / 2.0;
    CHECK (std::abs (cents (estimateFrequency (y, sr), fs)) < 1.0);
    const double h1 = binMagnitude (y, sr, fs), h2 = binMagnitude (y, sr, 2 * fs), h3 = binMagnitude (y, sr, 3 * fs);
    INFO ("h1=" << h1 << " h2=" << h2 << " h3=" << h3);
    CHECK (h2 / h1 < 0.01);                                  // no even harmonics
    CHECK (h3 / h1 == Catch::Approx (1.0 / 9.0).epsilon (0.15)); // triangle: 1/n^2
}

TEST_CASE ("Parameter changes are smoothed (no zipper steps)", "[voice][smoothing]")
{
    // Render the same note twice: once with Osc 1 level stepping 0 -> 1 at the
    // block boundary, once with level 1 throughout. The ratio step/reference
    // must ramp (5 ms de-zipper) instead of jumping to 1 immediately.
    auto render = [] (bool step) {
        SynthEngine e;
        e.prepare (48000.0, 4800);
        SynthParams p;
        p.osc1.level = step ? 0.0f : 1.0f;
        p.osc1.shape = 0.5f;
        p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
        p.lpfCutoffHz = 20000.0f;
        p.masterVolume = 1.0f;
        e.setParams (p);
        e.noteOn (45, 1.0f);
        std::vector<float> l (4800), r (4800);
        e.render (l.data(), r.data(), 4800);
        p.osc1.level = 1.0f;
        e.setParams (p);
        e.render (l.data(), r.data(), 4800);
        return l;
    };
    const auto stepped = render (true), reference = render (false);
    auto meanRatio = [&] (size_t a, size_t b) {
        double sum = 0.0;
        int count = 0;
        for (size_t i = a; i < b; ++i)
            if (std::abs (reference[i]) > 0.05f * SynthEngine::kVoiceBusGain) // same gate relative to the voice level
            {
                sum += stepped[i] / reference[i];
                ++count;
            }
        return count ? sum / count : -1.0;
    };
    const double early = meanRatio (0, 24), late = meanRatio (2400, 4800);
    INFO ("early ratio=" << early << " late ratio=" << late);
    CHECK (early > 0.0);
    CHECK (early < 0.5);                            // ramp still in progress after 0.5 ms
    CHECK (late == Catch::Approx (1.0).margin (0.02)); // fully settled after 50 ms
}

TEST_CASE ("Engine sync flag changes the spectrum", "[voice][sync]")
{
    auto render = [] (bool sync) {
        SynthEngine e;
        e.prepare (48000.0, 4096);
        SynthParams p;
        p.osc1.semitones = 7.3f;
        p.osc1Sync = sync;
        p.lpfCutoffHz = 20000.0f;
        p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
        e.setParams (p);
        e.noteOn (57, 1.0f);
        std::vector<float> l (8192), r (8192);
        e.render (l.data(), r.data(), 8192);
        return inharmonicEnergyRatio (l, 48000.0, midiToHz (57));
    };
    const double synced = render (true), free = render (false);
    INFO ("synced=" << synced << " free=" << free);
    CHECK (synced < 0.01); // locked to the master (Osc 2 at note pitch)
    CHECK (free > 0.1);    // unsynced Osc 1 at +7.3 st is inharmonic to the note
}

namespace
{
// Renders one note through the engine with only Osc 1 audible (Osc 2 still runs as modulator).
std::vector<float> renderPolyMod (const std::function<void (SynthParams&)>& setup, int note = 57, size_t n = 16384)
{
    SynthEngine e;
    e.prepare (48000.0, (int) n);
    SynthParams p;
    p.osc1.level = 1.0f;
    p.osc2.level = 0.0f;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    p.filterEnv = { 0.0005f, 0.001f, 1.0f, 0.1f }; // filter env sits at 1.0
    p.masterVolume = 1.0f;
    setup (p);
    e.setParams (p);
    e.noteOn (note, 1.0f);
    std::vector<float> l (n), r (n);
    e.render (l.data(), r.data(), (int) n);
    return std::vector<float> (l.begin() + 4096, l.end()); // skip attack
}
} // namespace

TEST_CASE ("Poly Mod Filter Env -> Freq 1 shifts pitch by the inferred depth", "[polymod]")
{
    for (float amt : { 0.25f, -0.25f })
    {
        const auto y = renderPolyMod ([&] (SynthParams& p) {
            p.polyMod.filterEnvAmount = amt;
            p.polyMod.toFreq1 = true;
        });
        // env = 1 at sustain; 0.25 * 4 octaves = +-1 octave
        const double expected = midiToHz (57) * std::exp2 (4.0 * amt);
        INFO ("amt=" << amt);
        CHECK (std::abs (cents (estimateFrequency (y, 48000.0), expected)) < 1.0);
    }
}

TEST_CASE ("Poly Mod Osc 2 -> Freq 1 produces FM sidebands only when routed", "[polymod][fm]")
{
    auto sideband = [] (bool routed) {
        const auto y = renderPolyMod ([&] (SynthParams& p) {
            p.osc1.shape = 0.0f; // triangle carrier: weak harmonics, sidebands easy to see
            p.osc2.shape = 0.0f;
            p.osc2.semitones = 7.0f;
            p.polyMod.osc2Amount = 0.1f;
            p.polyMod.toFreq1 = routed;
        });
        const double fc = midiToHz (57), fm = midiToHz (64);
        return binMagnitude (y, 48000.0, fc + fm) / binMagnitude (y, 48000.0, fc);
    };
    const double on = sideband (true), off = sideband (false);
    INFO ("sideband/carrier on=" << on << " off=" << off);
    CHECK (on > 0.05);  // >= -26 dB sideband
    CHECK (off < 0.005);
}

TEST_CASE ("Poly Mod -> PW 1 changes the pulse duty cycle", "[polymod]")
{
    auto evenRatio = [] (bool routed) {
        const auto y = renderPolyMod ([&] (SynthParams& p) {
            p.osc1.shape = 1.0f;
            p.osc1.pulseWidth = 0.5f; // square: no even harmonics
            p.polyMod.filterEnvAmount = 0.5f;
            p.polyMod.toPw1 = routed;
        });
        const double f = midiToHz (57);
        return binMagnitude (y, 48000.0, 2 * f) / binMagnitude (y, 48000.0, f);
    };
    const double on = evenRatio (true), off = evenRatio (false);
    INFO ("h2/h1 on=" << on << " off=" << off);
    CHECK (off < 0.01);
    CHECK (on > 0.2); // PW 0.5 + 0.225 -> strong 2nd harmonic
}

TEST_CASE ("Poly Mod -> LP filter opens the cutoff", "[polymod][filter]")
{
    auto brightness = [] (bool routed) {
        const auto y = renderPolyMod ([&] (SynthParams& p) {
            p.lpfCutoffHz = 200.0f;
            p.polyMod.filterEnvAmount = 0.5f; // +3.5 octaves
            p.polyMod.toLpf = routed;
        });
        const double f = midiToHz (57);
        return binMagnitude (y, 48000.0, 8 * f) / binMagnitude (y, 48000.0, f);
    };
    const double on = brightness (true), off = brightness (false);
    INFO ("h8/h1 on=" << on << " off=" << off);
    CHECK (on > 10.0 * off);
}

TEST_CASE ("Poly Mod -> HP filter raises the high-pass cutoff", "[polymod][filter]")
{
    auto fundamental = [] (bool routed) {
        const auto y = renderPolyMod ([&] (SynthParams& p) {
            p.hpfCutoffHz = 30.0f;
            p.polyMod.filterEnvAmount = 1.0f; // +7 octaves -> ~3.8 kHz
            p.polyMod.toHpf = routed;
        });
        return binMagnitude (y, 48000.0, midiToHz (57));
    };
    const double on = fundamental (true), off = fundamental (false);
    INFO ("fundamental on=" << on << " off=" << off);
    CHECK (on < 0.05 * off);
}

TEST_CASE ("Poly Mod amounts without destinations leave the sound bit-identical", "[polymod]")
{
    const auto plain = renderPolyMod ([] (SynthParams&) {});
    const auto unrouted = renderPolyMod ([] (SynthParams& p) {
        p.polyMod.filterEnvAmount = 1.0f;
        p.polyMod.osc2Amount = -1.0f;
    });
    REQUIRE (plain.size() == unrouted.size());
    bool identical = true;
    for (size_t i = 0; i < plain.size(); ++i)
        identical &= plain[i] == unrouted[i];
    CHECK (identical);
}

TEST_CASE ("Extreme Poly Mod stays finite and bounded", "[polymod][stress]")
{
    const auto y = renderPolyMod ([] (SynthParams& p) {
        p.osc2.semitones = 24.0f;
        p.osc1Sync = true;
        p.subLevel = 1.0f;
        p.lpfResonance = 1.0f;
        p.polyMod = { 1.0f, 1.0f, true, true, true, true, true };
    }, 100);
    for (float v : y)
    {
        REQUIRE (std::isfinite (v));
        // A blow-up check, not a level spec. The Newton OTA cascade
        // (NOC-DSP-LPF-002) has no summing-node clipper, so audio-rate cutoff FM
        // at full resonance pumps it harder than the old baseline: this patch
        // peaks at 4.90 before the voice-bus gain (baseline 1.54). Headroom is
        // NOC-DSP-MIX-001 / VCA-001 (project/blockers.md); ordinary levels are
        // pinned in test_newton_lowpass.cpp.
        REQUIRE (std::abs (v) < 6.0f * SynthEngine::kVoiceBusGain);
    }
}

TEST_CASE ("Poly Mod -> Shape 1 morphs the waveform in the right direction", "[polymod]")
{
    auto h2ratio = [] (bool routed, float amt) {
        const auto y = renderPolyMod ([&] (SynthParams& p) {
            p.osc1.shape = 0.0f; // triangle: no even harmonics
            p.polyMod.filterEnvAmount = amt;
            p.polyMod.toShape1 = routed;
        });
        const double f = midiToHz (57);
        return binMagnitude (y, 48000.0, 2 * f) / binMagnitude (y, 48000.0, f);
    };
    const double up = h2ratio (true, 0.5f), down = h2ratio (true, -0.5f), off = h2ratio (false, 0.5f);
    INFO ("h2/h1 up=" << up << " down=" << down << " off=" << off);
    CHECK (off < 0.01);
    CHECK (down < 0.01); // negative amount clamps at triangle
    CHECK (up > 0.3);    // +0.5 shape -> sawtooth (h2/h1 = 0.5)
}

TEST_CASE ("Poly Mod -> PW 1 direction follows the amount sign", "[polymod]")
{
    // The pulse is DC-compensated, so duty > 0.5 gives a short positive and a
    // long negative excursion: max(y) < |min(y)|. Duty < 0.5 is the reverse.
    auto asymmetry = [] (float amt) {
        const auto y = renderPolyMod ([&] (SynthParams& p) {
            p.osc1.shape = 1.0f;
            p.osc1.pulseWidth = 0.5f;
            p.polyMod.filterEnvAmount = amt;
            p.polyMod.toPw1 = true;
        });
        const auto [mn, mx] = std::minmax_element (y.begin(), y.end());
        return (double) *mx + (double) *mn; // > 0: positive side larger
    };
    const double wider = asymmetry (0.5f), narrower = asymmetry (-0.5f);
    INFO ("max+min wider=" << wider << " narrower=" << narrower);
    CHECK (wider < -0.1 * SynthEngine::kVoiceBusGain); // thresholds relative to the voice level
    CHECK (narrower > 0.1 * SynthEngine::kVoiceBusGain);
}

TEST_CASE ("Sub oscillator follows Poly Mod Freq 1 cleanly", "[polymod][sub]")
{
    auto render = [] (bool modulated) {
        return renderPolyMod ([&] (SynthParams& p) {
            p.osc1.level = 0.0f;
            p.subLevel = 1.0f;
            if (modulated)
            {
                p.polyMod.filterEnvAmount = 0.25f; // +1 octave on Osc 1
                p.polyMod.toFreq1 = true;
            }
            else
                p.osc1.semitones = 12.0f; // same pitch without modulation
        }, 81);
    };
    const auto mod = render (true), ref = render (false);
    const double fSub = midiToHz (81 + 12) / 2.0;
    const double rMod = inharmonicEnergyRatio (std::vector<float> (mod.begin(), mod.begin() + 4096), 48000.0, fSub);
    const double rRef = inharmonicEnergyRatio (std::vector<float> (ref.begin(), ref.begin() + 4096), 48000.0, fSub);
    INFO ("sub alias modulated=" << rMod << " reference=" << rRef);
    CHECK (std::abs (cents (estimateFrequency (mod, 48000.0), fSub)) < 1.0);
    CHECK (rMod < 2.0 * rRef + 1e-6); // modulation path must be as clean as a static pitch
}

TEST_CASE ("Slop drift has the documented-model statistics (OU, RMS, correlation time)", "[vintage][slop]")
{
    // Model constants are INFERRED (VINTAGE_MODEL.md M1); this checks the
    // implementation matches the model, not the hardware.
    const double sr = 48000.0;
    SlopDrift d;
    d.prepare (sr, 12345u);
    const int stride = SlopDrift::kControlInterval;
    std::vector<double> x;
    double maxStep = 0.0, prev = d.next (1.0f);
    for (int i = 1; i < (int) (sr * 400); ++i) // 400 s
    {
        const double v = d.next (1.0f);
        maxStep = std::max (maxStep, std::abs (v - prev));
        prev = v;
        if (i % stride == 0)
            x.push_back (v);
    }
    double mean = 0.0, var = 0.0;
    for (double v : x) mean += v;
    mean /= (double) x.size();
    for (double v : x) var += (v - mean) * (v - mean);
    var /= (double) x.size();
    const double rms = std::sqrt (var);
    const size_t lag = (size_t) (SlopDrift::kCorrelationSeconds * sr / stride);
    double ac = 0.0;
    for (size_t i = 0; i + lag < x.size(); ++i)
        ac += (x[i] - mean) * (x[i + lag] - mean);
    ac /= (double) (x.size() - lag) * var;
    INFO ("rms=" << rms << " mean=" << mean << " autocorr@tau=" << ac << " maxStep=" << maxStep);
    CHECK (rms == Catch::Approx (SlopDrift::kMaxRmsCents).epsilon (0.2));
    CHECK (std::abs (mean) < 5.0);
    CHECK (ac == Catch::Approx (std::exp (-1.0)).margin (0.12)); // OU: e^-1 at one correlation time
    // Smoothness: one control step moves ~rms*sqrt(2*(1-e^-dt/tau)) = ~0.9 cents
    // (4-sigma ~3.6 cents) spread over 32 samples -> ~0.11 cents/sample expected.
    // Per-sample white noise of the same RMS would jump ~25+ cents per sample.
    CHECK (maxStep < 0.25);
}

TEST_CASE ("Slop amount follows a squared curve and zero means no drift", "[vintage][slop]")
{
    auto rmsAt = [] (float slop) {
        SlopDrift d;
        d.prepare (48000.0, 7u);
        double acc = 0.0;
        const int n = 48000 * 200;
        for (int i = 0; i < n; ++i)
        {
            const double v = d.next (slop);
            acc += v * v;
        }
        return std::sqrt (acc / n);
    };
    CHECK (rmsAt (0.0f) == 0.0);
    const double half = rmsAt (0.5f), full = rmsAt (1.0f);
    INFO ("half=" << half << " full=" << full);
    CHECK (half / full == Catch::Approx (0.25).epsilon (0.01)); // same seed -> exact ratio
}

TEST_CASE ("Slop is reproducible per seed and independent across voices/oscillators", "[vintage][slop]")
{
    auto trace = [] (uint32_t seed) {
        SlopDrift d;
        d.prepare (48000.0, seed);
        std::vector<double> v;
        for (int i = 0; i < 48000 * 60; ++i)
        {
            const double c = d.next (1.0f);
            if (i % 480 == 0) v.push_back (c);
        }
        return v;
    };
    const auto a = trace (1u), a2 = trace (1u), b = trace (2u);
    CHECK (a == a2);
    double ma = 0, mb = 0, sab = 0, saa = 0, sbb = 0;
    for (size_t i = 0; i < a.size(); ++i) { ma += a[i]; mb += b[i]; }
    ma /= (double) a.size(); mb /= (double) b.size();
    for (size_t i = 0; i < a.size(); ++i)
    {
        sab += (a[i] - ma) * (b[i] - mb);
        saa += (a[i] - ma) * (a[i] - ma);
        sbb += (b[i] - mb) * (b[i] - mb);
    }
    const double corr = sab / std::sqrt (saa * sbb);
    INFO ("correlation between seeds = " << corr);
    CHECK (std::abs (corr) < 0.5);
}

namespace
{
// Pitch (cents vs A3) of one voice, sounding only Osc 1 or only Osc 2, measured
// over [skip, skip + len) samples. The slop schedule changes at `switchAt`.
double slopVoiceCents (int voiceIndex, bool osc2Only, float slopBefore, float slopAfter, int switchAt, int skip, int len)
{
    Voice voice;
    voice.prepare (48000.0, 0x1234u + 7919u * (uint32_t) voiceIndex); // as SynthEngine
    SynthParams p;
    p.osc1.level = osc2Only ? 0.0f : 1.0f;
    p.osc2.level = osc2Only ? 1.0f : 0.0f;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    voice.start (57, 1.0f, 1);
    std::vector<float> y ((size_t) (skip + len), 0.0f);
    p.slop = slopBefore;
    voice.render (p, y.data(), switchAt);
    p.slop = slopAfter;
    voice.render (p, y.data() + switchAt, skip + len - switchAt);
    const std::vector<float> w (y.begin() + skip, y.end());
    return cents (estimateFrequency (w, 48000.0), midiToHz (57));
}

double spreadOf (const std::vector<double>& c)
{
    double m = 0, s = 0;
    for (double x : c) m += x;
    m /= (double) c.size();
    for (double x : c) s += (x - m) * (x - m);
    return std::sqrt (s / (double) c.size());
}
} // namespace

TEST_CASE ("Slop drifts Osc 1 and Osc 2 of every voice, independently of each other", "[vintage][slop][voice]")
{
    std::vector<double> c1, c2;
    double meanAbsDiff = 0.0;
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
    {
        // 0.2 s window: drift (tau = 1 s) is roughly constant inside it
        c1.push_back (slopVoiceCents (v, false, 1.0f, 1.0f, 0, 9600, 9600));
        c2.push_back (slopVoiceCents (v, true, 1.0f, 1.0f, 0, 9600, 9600));
        meanAbsDiff += std::abs (c1.back() - c2.back()) / SynthEngine::kNumVoices;
    }
    INFO ("osc1 spread=" << spreadOf (c1) << " osc2 spread=" << spreadOf (c2) << " mean |c1-c2|=" << meanAbsDiff);
    CHECK (spreadOf (c1) > 2.0); // voices differ (Osc 1 drifts)
    CHECK (spreadOf (c2) > 2.0); // voices differ (Osc 2 drifts)
    CHECK (meanAbsDiff > 2.0);   // the two oscillators of one voice drift independently
}

TEST_CASE ("Slop 0 is exact tuning, also after turning the knob back down", "[vintage][slop][voice]")
{
    // Estimator resolution on a clean 1 s tone is far below 0.001 cents; the
    // smallest drift that could leak through (a residual slop of 1e-3) would
    // still be ~25e-6 * N(0,1) cents per oscillator, so we additionally require
    // the knob-return case to be within the same bound as never-touched.
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
        for (bool osc2 : { false, true })
        {
            const double never = slopVoiceCents (v, osc2, 0.0f, 0.0f, 0, 4800, 48000);
            const double back = slopVoiceCents (v, osc2, 1.0f, 0.0f, 24000, 48000, 48000); // 1 s after return
            INFO ("voice " << v << " osc2=" << osc2 << " never=" << never << " back=" << back);
            CHECK (std::abs (never) < 0.001);
            CHECK (std::abs (back) < 0.001);
        }
}

namespace
{
// One voice exactly as SynthEngine seeds it, rendered with Vintage on/off.
struct VintageRun
{
    std::vector<float> y;
    double attackSeconds = 0.0; // time for the amp env to reach 0.5
    VintageSpread spread;
};

VintageRun renderVintage (int voiceIndex, bool vintage, float slop, const std::function<void (SynthParams&)>& setup, int n,
                          int note = 57)
{
    Voice voice;
    voice.prepare (48000.0, 0x1234u + 7919u * (uint32_t) voiceIndex);
    SynthParams p;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    setup (p);
    p.vintage = vintage;
    p.slop = slop;
    voice.start (note, 1.0f, 1);
    VintageRun run;
    run.y.assign ((size_t) n, 0.0f);
    bool crossed = false;
    for (int i = 0; i < n; ++i)
    {
        voice.render (p, run.y.data() + i, 1);
        if (! crossed && voice.getAmpLevel() >= 0.5f)
        {
            crossed = true;
            run.attackSeconds = (i + 1) / 48000.0;
        }
    }
    run.spread = voice.getVintageSpread();
    return run;
}

double rmsOf (const std::vector<float>& x, size_t from)
{
    double acc = 0.0;
    for (size_t i = from; i < x.size(); ++i)
        acc += (double) x[i] * x[i];
    return std::sqrt (acc / (double) (x.size() - from));
}
} // namespace

TEST_CASE ("Vintage mode with Slop 0 is bit-identical to Vintage off", "[vintage][voice]")
{
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
    {
        auto setup = [] (SynthParams& p) { p.lpfCutoffHz = 1500.0f; p.ampEnv = { 0.05f, 0.2f, 0.6f, 0.2f }; };
        CHECK (renderVintage (v, true, 0.0f, setup, 9600).y == renderVintage (v, false, 0.0f, setup, 9600).y);
    }
}

TEST_CASE ("Vintage adds a static per-voice pitch offset on top of Slop drift", "[vintage][voice]")
{
    // Same seed -> same drift in both renders, so on-minus-off isolates the
    // static Vintage offset, which must equal z * kPitchCents * slop.
    std::vector<double> offsets;
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
        for (bool osc2 : { false, true })
        {
            auto setup = [osc2] (SynthParams& p) { p.osc1.level = osc2 ? 0.0f : 1.0f; p.osc2.level = osc2 ? 1.0f : 0.0f; };
            for (float slop : { 1.0f, 0.5f })
            {
                const auto on = renderVintage (v, true, slop, setup, 19200);
                const auto off = renderVintage (v, false, slop, setup, 19200);
                const std::vector<float> wOn (on.y.begin() + 9600, on.y.end()), wOff (off.y.begin() + 9600, off.y.end());
                const double diff = cents (estimateFrequency (wOn, 48000.0), estimateFrequency (wOff, 48000.0));
                const double expected = on.spread.pitchCents (osc2 ? VintageSpread::kOsc2 : VintageSpread::kOsc1, slop);
                INFO ("voice " << v << " osc2=" << osc2 << " slop=" << slop << " diff=" << diff << " expected=" << expected);
                // The drift moves inside the window and the two tones cross zero at
                // different instants, so the estimator sees slightly different
                // averages: allow 0.4 cents (offsets themselves span +-12 cents).
                CHECK (diff == Catch::Approx (expected).margin (0.4));
                if (slop == 1.0f)
                    offsets.push_back (expected);
            }
        }
    double m = 0, s = 0;
    for (double o : offsets) m += o;
    m /= (double) offsets.size();
    for (double o : offsets) s += (o - m) * (o - m);
    s = std::sqrt (s / (double) offsets.size());
    INFO ("spread of static offsets = " << s << " cents");
    CHECK (s > 2.0); // voices really differ
}

TEST_CASE ("Vintage spreads filter cutoff, envelope time and VCA gain per voice", "[vintage][voice]")
{
    int cutoffChecked = 0;
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
    {
        // VCA gain: triangle through an open filter, steady state.
        auto gainSetup = [] (SynthParams& p) { p.osc1.shape = 0.0f; p.osc2.level = 0.0f; };
        const auto gOn = renderVintage (v, true, 1.0f, gainSetup, 24000), gOff = renderVintage (v, false, 1.0f, gainSetup, 24000);
        const double gainRatio = rmsOf (gOn.y, 4800) / rmsOf (gOff.y, 4800);
        INFO ("voice " << v << " gain ratio=" << gainRatio << " expected=" << gOn.spread.ampGain (1.0f));
        CHECK (gainRatio == Catch::Approx (gOn.spread.ampGain (1.0f)).epsilon (0.01));

        // Amp attack time scales by exp(z * kEnvTimeLog).
        auto envSetup = [] (SynthParams& p) { p.ampEnv = { 0.1f, 0.3f, 1.0f, 0.3f }; };
        const auto eOn = renderVintage (v, true, 1.0f, envSetup, 24000), eOff = renderVintage (v, false, 1.0f, envSetup, 24000);
        const double timeRatio = eOn.attackSeconds / eOff.attackSeconds;
        INFO ("attack ratio=" << timeRatio << " expected=" << eOn.spread.timeScale (VintageSpread::kAA, 1.0f));
        CHECK (timeRatio == Catch::Approx (eOn.spread.timeScale (VintageSpread::kAA, 1.0f)).epsilon (0.02));

        // Cutoff: white noise (same seed in both renders, so pitch offsets do
        // not matter) through a 1 kHz LPF. Noise power ~ cutoff, so after removing
        // the VCA gain the power ratio must be 2^(z * kCutoffOctaves).
        const double zc = eOn.spread.z[VintageSpread::kCutoff];
        auto cutSetup = [] (SynthParams& p) {
            p.osc1.level = 0.0f;
            p.osc2.level = 0.0f;
            p.noiseLevel = 1.0f;
            p.lpfCutoffHz = 1000.0f;
        };
        const auto cOn = renderVintage (v, true, 1.0f, cutSetup, 48000), cOff = renderVintage (v, false, 1.0f, cutSetup, 48000);
        const double powerRatio = std::pow (rmsOf (cOn.y, 4800) / (rmsOf (cOff.y, 4800) * cOn.spread.ampGain (1.0f)), 2.0);
        const double expectedPower = std::exp2 (zc * VintageSpread::kCutoffOctaves);
        INFO ("z_cutoff=" << zc << " power ratio=" << powerRatio << " expected=" << expectedPower);
        CHECK (powerRatio == Catch::Approx (expectedPower).epsilon (0.03));
        ++cutoffChecked;
    }
    CHECK (cutoffChecked == SynthEngine::kNumVoices);
}

TEST_CASE ("Envelope time changes apply to the stage in progress", "[env]")
{
    // Regression: the coefficient used to be latched at noteOn, so a voice's
    // first note ignored the attack setting and knob moves were not heard
    // until the next stage.
    auto attackTime = [] (bool changeAfterNoteOn) {
        AdsrEnvelope env;
        env.prepare (48000.0);
        AdsrEnvelope::Params slow { 0.2f, 0.3f, 1.0f, 0.3f };
        env.setParams (changeAfterNoteOn ? AdsrEnvelope::Params {} : slow);
        env.noteOn();
        env.setParams (slow);
        for (int i = 0; i < 48000; ++i)
            if (env.process() >= 0.999f)
                return (i + 1) / 48000.0;
        return 1.0;
    };
    INFO ("set before=" << attackTime (false) << " set after noteOn=" << attackTime (true));
    CHECK (attackTime (true) == Catch::Approx (attackTime (false)).epsilon (0.001));
    CHECK (attackTime (true) == Catch::Approx (0.2).epsilon (0.01));
}

TEST_CASE ("Vintage spreads every stage of both envelopes independently", "[vintage][voice][env]")
{
    // For each envelope (filter, amp) and each time stage (A, D, R) the time to
    // cross level 0.5 scales by exp(z_stage * kEnvTimeLog) with its own deviate.
    struct Times { double a = 0, d = 0, r = 0; };
    auto measure = [] (int v, bool vintage, bool filter) {
        Voice voice;
        voice.prepare (48000.0, 0x1234u + 7919u * (uint32_t) v);
        SynthParams p;
        p.vintage = vintage;
        p.slop = 1.0f;
        const AdsrEnvelope::Params decayToZero { 0.05f, 0.2f, 0.0f, 0.3f };
        const AdsrEnvelope::Params holdFull { 0.05f, 0.2f, 1.0f, 0.3f };
        auto level = [&] { return filter ? voice.getFilterEnvLevel() : voice.getAmpLevel(); };
        float dummy = 0.0f;
        Times t;
        // Attack and decay: sustain 0 so the decay falls through 0.5.
        (filter ? p.filterEnv : p.ampEnv) = decayToZero;
        if (filter) p.ampEnv = holdFull; // keep the voice alive
        voice.start (57, 1.0f, 1);
        int peakAt = -1;
        for (int i = 0; i < 48000 && t.d == 0.0; ++i)
        {
            voice.render (p, &dummy, 1);
            if (t.a == 0.0 && level() >= 0.5f) t.a = (i + 1) / 48000.0;
            if (peakAt < 0 && level() >= 1.0f) peakAt = i;
            if (peakAt >= 0 && level() <= 0.5f) t.d = (i - peakAt) / 48000.0;
        }
        // Release: sustain full, note off, time to fall to 0.5.
        voice.prepare (48000.0, 0x1234u + 7919u * (uint32_t) v);
        p.filterEnv = p.ampEnv = holdFull;
        voice.start (57, 1.0f, 1);
        for (int i = 0; i < 24000; ++i) voice.render (p, &dummy, 1);
        voice.release();
        for (int i = 0; i < 96000 && t.r == 0.0; ++i)
        {
            voice.render (p, &dummy, 1);
            if (level() <= 0.5f) t.r = (i + 1) / 48000.0;
        }
        return t;
    };
    using VS = VintageSpread;
    for (int v = 0; v < SynthEngine::kNumVoices; ++v)
        for (bool filter : { false, true })
        {
            const Times on = measure (v, true, filter), off = measure (v, false, filter);
            Voice ref;
            ref.prepare (48000.0, 0x1234u + 7919u * (uint32_t) v);
            const auto& sp = ref.getVintageSpread();
            const double ea = sp.timeScale (filter ? VS::kFA : VS::kAA, 1.0f);
            const double ed = sp.timeScale (filter ? VS::kFD : VS::kAD, 1.0f);
            const double er = sp.timeScale (filter ? VS::kFR : VS::kAR, 1.0f);
            INFO ("voice " << v << (filter ? " filter" : " amp") << " A " << on.a / off.a << "/" << ea << " D "
                           << on.d / off.d << "/" << ed << " R " << on.r / off.r << "/" << er);
            REQUIRE (off.a > 0.0);
            REQUIRE (off.d > 0.0);
            REQUIRE (off.r > 0.0);
            CHECK (on.a / off.a == Catch::Approx (ea).epsilon (0.01));
            CHECK (on.d / off.d == Catch::Approx (ed).epsilon (0.01));
            CHECK (on.r / off.r == Catch::Approx (er).epsilon (0.01));
        }
}

TEST_CASE ("LFO rate is accurate across sample rates", "[lfo]")
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        for (float hz : { 0.1f, 1.0f, 10.0f, 100.0f })
        {
            Lfo lfo;
            lfo.prepare (sr, 1u);
            const int n = (int) (sr * 20.0);
            int wraps = 0;
            double prev = lfo.getPhase();
            for (int i = 0; i < n; ++i)
            {
                lfo.process (Lfo::Shape::sawtooth, hz);
                if (lfo.getPhase() < prev) ++wraps;
                prev = lfo.getPhase();
            }
            const double measured = (wraps + lfo.getPhase()) / 20.0;
            INFO ("sr=" << sr << " rate=" << hz << " measured=" << measured);
            CHECK (measured == Catch::Approx (hz).epsilon (0.001));
        }
}

TEST_CASE ("LFO shapes have the documented polarity and form", "[lfo]")
{
    auto cycle = [] (Lfo::Shape s) {
        Lfo lfo;
        lfo.prepare (1000.0, 3u);
        std::vector<float> v;
        for (int i = 0; i < 1000; ++i) v.push_back (lfo.process (s, 1.0f)); // one cycle, 1000 samples
        return v;
    };
    const auto tri = cycle (Lfo::Shape::triangle), saw = cycle (Lfo::Shape::sawtooth),
               rev = cycle (Lfo::Shape::reverseSawtooth), sq = cycle (Lfo::Shape::square);
    auto mm = [] (const std::vector<float>& v) { return std::make_pair (*std::min_element (v.begin(), v.end()), *std::max_element (v.begin(), v.end())); };
    // Bipolar triangle, starting at 0 rising
    CHECK (mm (tri).first == Catch::Approx (-1.0f).margin (0.01));
    CHECK (mm (tri).second == Catch::Approx (1.0f).margin (0.01));
    CHECK (tri[0] == 0.0f);
    CHECK (tri[100] > tri[50]);
    // Unipolar positive ramps
    // Unipolar ramps, one per cycle: exact sample-by-sample form
    for (int i = 0; i < 1000; ++i)
    {
        CHECK (saw[(size_t) i] == Catch::Approx (i / 1000.0).margin (1e-3));
        CHECK (rev[(size_t) i] == Catch::Approx (1.0 - i / 1000.0).margin (1e-3));
    }
    // Unipolar square, 50 % duty
    int high = 0;
    for (float x : sq) { CHECK ((x == 0.0f || x == 1.0f)); high += x == 1.0f ? 1 : 0; }
    CHECK (high == 500);
    // Random: one held value per cycle, bipolar, changes between cycles
    Lfo lfo;
    lfo.prepare (1000.0, 5u);
    std::vector<float> held;
    double lo = 1, hi = -1;
    for (int c = 0; c < 200; ++c)
    {
        const float first = lfo.process (Lfo::Shape::random, 1.0f);
        for (int i = 1; i < 1000; ++i)
            REQUIRE (lfo.process (Lfo::Shape::random, 1.0f) == first);
        held.push_back (first);
        lo = std::min (lo, (double) first);
        hi = std::max (hi, (double) first);
    }
    int changes = 0;
    for (size_t i = 1; i < held.size(); ++i) changes += held[i] != held[i - 1] ? 1 : 0;
    CHECK (changes > 190);
    CHECK (lo < -0.8);
    CHECK (hi > 0.8);
}

namespace
{
// Engine render with the LFO set up by `setup`; note 57 played from silence
// (key reset => LFO phase 0 at the note). Returns mono output.
std::vector<float> renderLfo (const std::function<void (SynthParams&)>& setup, int n, float wheel = 0.0f)
{
    SynthEngine e;
    e.prepare (48000.0, 512);
    SynthParams p;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.05f };
    p.masterVolume = 1.0f;
    p.lfo.shape = 3; // square: first half of each cycle = 1, second = 0
    p.lfo.rateHz = 1.0f;
    setup (p);
    e.setParams (p);
    e.setModWheel (wheel);
    e.noteOn (57, 1.0f);
    std::vector<float> l ((size_t) n), r ((size_t) n);
    for (int pos = 0; pos < n; pos += 256)
        e.render (l.data() + pos, r.data() + pos, std::min (256, n - pos));
    return l;
}

std::vector<float> slice (const std::vector<float>& x, double t0, double t1)
{
    return std::vector<float> (x.begin() + (long) (t0 * 48000), x.begin() + (long) (t1 * 48000));
}
} // namespace

TEST_CASE ("LFO reaches each destination with the right effect", "[lfo][voice]")
{
    // Square LFO at 1 Hz: 0.05-0.45 s = LFO high (1 x depth), 0.55-0.95 s = low (0).
    auto ratioHighLow = [] (const std::vector<float>& y, auto measure) {
        return measure (slice (y, 0.05, 0.45)) / measure (slice (y, 0.55, 0.95));
    };
    auto freq = [] (const std::vector<float>& w) { return estimateFrequency (w, 48000.0); };
    auto rms = [] (const std::vector<float>& w) { return rmsOf (w, 0); };

    SECTION ("Freq 1 and Freq 2 independently (+1 octave at full depth)")
    {
        for (bool second : { false, true })
        {
            const auto routed = renderLfo ([second] (SynthParams& p) {
                p.lfo.initialAmount = 1.0f;
                p.osc1.level = second ? 0.0f : 1.0f;
                p.osc2.level = second ? 1.0f : 0.0f;
                (second ? p.lfo.toFreq2 : p.lfo.toFreq1) = true;
            }, 48000);
            const auto other = renderLfo ([second] (SynthParams& p) {
                p.lfo.initialAmount = 1.0f;
                p.osc1.level = second ? 0.0f : 1.0f;
                p.osc2.level = second ? 1.0f : 0.0f;
                (second ? p.lfo.toFreq1 : p.lfo.toFreq2) = true; // the other oscillator
            }, 48000);
            INFO ("osc" << (second ? 2 : 1) << " routed ratio=" << ratioHighLow (routed, freq) << " other=" << ratioHighLow (other, freq));
            CHECK (std::abs (cents (ratioHighLow (routed, freq), 2.0)) < 1.0);
            CHECK (std::abs (cents (ratioHighLow (other, freq), 1.0)) < 0.1);
        }
    }
    SECTION ("PW 1+2 moves both pulse widths")
    {
        auto asym = [] (const std::vector<float>& w) {
            return (double) *std::max_element (w.begin(), w.end()) + *std::min_element (w.begin(), w.end());
        };
        for (bool second : { false, true })
        {
            auto y = renderLfo ([second] (SynthParams& p) {
                p.lfo.initialAmount = 1.0f;
                p.lfo.toPw12 = true;
                p.osc1.shape = p.osc2.shape = 1.0f;
                p.osc1.level = second ? 0.0f : 1.0f;
                p.osc2.level = second ? 1.0f : 0.0f;
            }, 48000);
            const double hi = asym (slice (y, 0.05, 0.45)), lo = asym (slice (y, 0.55, 0.95));
            INFO ("osc" << (second ? 2 : 1) << " asym high=" << hi << " low=" << lo);
            // Thresholds relative to the voice level (engine output includes the bus gain).
            CHECK (std::abs (lo) < 0.02 * SynthEngine::kVoiceBusGain); // 50 % duty when LFO low
            CHECK (hi < -0.2 * SynthEngine::kVoiceBusGain);            // much wider pulse -> negative asymmetry
        }
    }
    SECTION ("Amp: gain 1 - depth when the unipolar LFO is low")
    {
        const auto y = renderLfo ([] (SynthParams& p) { p.lfo.initialAmount = 0.5f; p.lfo.toAmp = true; p.osc1.shape = 0.0f; p.osc2.level = 0.0f; }, 48000);
        INFO ("rms high/low=" << ratioHighLow (y, rms));
        CHECK (ratioHighLow (y, rms) == Catch::Approx (2.0).epsilon (0.01));
    }
    SECTION ("Amp with a bipolar shape: full depth swings the gain from 0 to 1")
    {
        // Triangle at 1 Hz: peak (+1) near 0.25 s, trough (-1) near 0.75 s.
        // Bipolar shapes are mapped to 0..1 for the VCA, so the trough is silence
        // and the peak is unity gain (no phase inversion, no gain above 1).
        const auto y = renderLfo ([] (SynthParams& p) {
            p.lfo.shape = 0; p.lfo.initialAmount = 1.0f; p.lfo.toAmp = true; p.osc1.shape = 0.0f; p.osc2.level = 0.0f;
        }, 48000);
        const auto ref = renderLfo ([] (SynthParams& p) { p.osc1.shape = 0.0f; p.osc2.level = 0.0f; }, 48000);
        // A narrow window at the peak: over +-20 ms the triangle's own slope
        // averages the gain down to ~0.98, so the old window passed the 0.02
        // margin by 0.0004 and any small change tipped it (the 2x LPF did,
        // NOC-DSP-LPF-002 part 2b). +-5 ms measures the peak itself (~0.995),
        // so the margin is tightened to 0.01.
        const double peak = rms (slice (y, 0.245, 0.255)) / rms (slice (ref, 0.245, 0.255));
        const double trough = rms (slice (y, 0.73, 0.77)) / rms (slice (ref, 0.73, 0.77));
        const double mid = rms (slice (y, 0.48, 0.52)) / rms (slice (ref, 0.48, 0.52));
        INFO ("gain peak=" << peak << " mid=" << mid << " trough=" << trough);
        CHECK (peak == Catch::Approx (1.0).margin (0.01));
        CHECK (mid == Catch::Approx (0.5).margin (0.03));
        CHECK (trough < 0.03);
    }
    SECTION ("LP filter opens by 4 octaves at full depth")
    {
        // Depth 0.25 -> +1 octave. Compare each half with a static render at the
        // equivalent cutoff (same voice, same noise sequence): this checks the
        // LFO mapping without assuming how ladder noise power scales with cutoff.
        auto noise = [] (float initial, float cutoff) {
            return [initial, cutoff] (SynthParams& p) {
                p.lfo.initialAmount = initial; p.lfo.toLpf = true;
                p.osc1.level = p.osc2.level = 0.0f; p.noiseLevel = 1.0f; p.lpfCutoffHz = cutoff;
            };
        };
        const auto y = renderLfo (noise (0.25f, 1000.0f), 48000);
        const auto at2k = renderLfo (noise (0.0f, 2000.0f), 48000), at1k = renderLfo (noise (0.0f, 1000.0f), 48000);
        const double high = rms (slice (y, 0.05, 0.45)) / rms (slice (at2k, 0.05, 0.45));
        const double low = rms (slice (y, 0.55, 0.95)) / rms (slice (at1k, 0.55, 0.95));
        INFO ("LFO-high vs static 2 kHz=" << high << " LFO-low vs static 1 kHz=" << low);
        CHECK (high == Catch::Approx (1.0).epsilon (0.02));
        CHECK (low == Catch::Approx (1.0).epsilon (0.02));
    }
    SECTION ("HP filter rises with the LFO")
    {
        const auto y = renderLfo ([] (SynthParams& p) {
            p.lfo.initialAmount = 0.25f; p.lfo.toHpf = true; // +1 octave
            p.osc1.shape = 0.0f; p.osc2.level = 0.0f; p.hpfCutoffHz = 110.0f;
        }, 48000);
        INFO ("rms high/low=" << ratioHighLow (y, rms));
        CHECK (ratioHighLow (y, rms) < 0.75); // fundamental (110 Hz) cut harder when HPF at 220 Hz
    }
}

TEST_CASE ("LFO depth: mod wheel adds to initial amount; no depth or no routing is bit-identical", "[lfo][voice]")
{
    auto routed = [] (float initial) {
        return [initial] (SynthParams& p) { p.lfo.initialAmount = initial; p.lfo.toFreq1 = true; p.osc2.level = 0.0f; };
    };
    const auto none = renderLfo ([] (SynthParams&) {}, 24000);
    CHECK (renderLfo (routed (0.0f), 24000) == none);                       // depth 0
    CHECK (renderLfo ([] (SynthParams& p) { p.lfo.initialAmount = 1.0f; }, 24000) == none); // no destination
    // Wheel alone gives the same modulation as the same initial amount.
    const auto byWheel = renderLfo (routed (0.0f), 48000, 0.5f), byInitial = renderLfo (routed (0.5f), 48000);
    auto f = [] (const std::vector<float>& w) { return estimateFrequency (w, 48000.0); };
    const double rw = f (slice (byWheel, 0.05, 0.45)) / f (slice (byWheel, 0.55, 0.95));
    const double ri = f (slice (byInitial, 0.05, 0.45)) / f (slice (byInitial, 0.55, 0.95));
    INFO ("wheel ratio=" << rw << " initial ratio=" << ri);
    CHECK (std::abs (cents (rw, std::sqrt (2.0))) < 1.0);
    CHECK (std::abs (cents (ri, std::sqrt (2.0))) < 1.0);
    // Sum, clamped at full depth: 0.75 + 0.75 behaves like 1.0
    const auto sum = renderLfo (routed (0.75f), 48000, 0.75f);
    CHECK (std::abs (cents (f (slice (sum, 0.05, 0.45)) / f (slice (sum, 0.55, 0.95)), 2.0)) < 1.0);
}

TEST_CASE ("LFO restarts on a key press only when no other note is held", "[lfo]")
{
    SynthEngine e;
    e.prepare (48000.0, 512);
    SynthParams p;
    p.lfo.rateHz = 0.7f;
    e.setParams (p);
    std::vector<float> l (1000), r (1000);
    e.render (l.data(), r.data(), 1000); // free-running before any note
    REQUIRE (e.getLfoPhase() > 0.0);
    e.noteOn (60, 1.0f);
    CHECK (e.getLfoPhase() == 0.0); // reset: nothing was held
    e.render (l.data(), r.data(), 1000);
    const double before = e.getLfoPhase();
    e.noteOn (64, 1.0f);
    CHECK (e.getLfoPhase() == before); // another note held: no reset
    e.noteOff (60);
    e.noteOff (64);
    e.render (l.data(), r.data(), 1000);
    e.noteOn (67, 1.0f);
    CHECK (e.getLfoPhase() == 0.0); // all released again: reset
}

TEST_CASE ("LFO random draws a fresh value on key reset", "[lfo]")
{
    Lfo lfo;
    lfo.prepare (1000.0, 9u);
    int changed = 0;
    for (int k = 0; k < 50; ++k)
    {
        const float before = lfo.process (Lfo::Shape::random, 0.1f); // well inside a cycle
        lfo.reset();
        changed += lfo.process (Lfo::Shape::random, 0.1f) != before ? 1 : 0;
    }
    CHECK (changed >= 49);
}

TEST_CASE ("LFO: a note held only by the sustain pedal blocks the key reset", "[lfo]")
{
    SynthEngine e;
    e.prepare (48000.0, 512);
    e.setParams (SynthParams {});
    std::vector<float> l (1000), r (1000);
    e.setSustain (true);
    e.noteOn (60, 1.0f);
    e.noteOff (60); // key up, pedal still down -> still held (INFERRED)
    e.render (l.data(), r.data(), 1000);
    const double before = e.getLfoPhase();
    REQUIRE (before > 0.0);
    e.noteOn (64, 1.0f);
    CHECK (e.getLfoPhase() == before);
    e.setSustain (false); // releases both
    e.noteOff (64);
    e.render (l.data(), r.data(), 1000);
    e.noteOn (67, 1.0f);
    CHECK (e.getLfoPhase() == 0.0);
}

TEST_CASE ("Engine with LFO depth 0 renders exactly like the voices without an LFO", "[lfo][voice]")
{
    // Reference: voice 0 rendered directly in the same block sizes, times the
    // voice-bus gain and the (constant, default) master volume. The note ends mid-block, so a chunked
    // render would stop the free-running oscillators at a different point; the
    // second note on the same voice makes that phase difference audible.
    SynthParams p;
    p.ampEnv = { 0.001f, 0.05f, 0.7f, 0.01f };
    p.lfo.toFreq1 = p.lfo.toAmp = true; // routed, but depth 0
    SynthEngine e;
    e.prepare (48000.0, 480);
    e.setParams (p);
    Voice ref;
    ref.prepare (48000.0, 0x1234u);
    e.noteOn (57, 1.0f);
    ref.start (57, 1.0f, 1);
    std::vector<float> l (480), r (480), y (480);
    bool same = true;
    for (int b = 0; b < 20; ++b)
    {
        if (b == 5)
        {
            e.noteOff (57);
            ref.release();
        }
        if (b == 10) // same (free) voice again: its oscillator phases carry the history
        {
            e.noteOn (57, 1.0f);
            ref.start (57, 1.0f, 2);
        }
        e.render (l.data(), r.data(), 480);
        std::fill (y.begin(), y.end(), 0.0f);
        ref.render (p, y.data(), 480);
        for (int i = 0; i < 480; ++i)
            same = same && l[(size_t) i] == sanitize (y[(size_t) i] * SynthEngine::kVoiceBusGain * p.masterVolume);
    }
    CHECK (same);
}

namespace
{
double osc2Frequency (int note, bool lowFreq, bool keyboard, float bend = 0.0f, double seconds = 0.5,
                      float semis = 0.0f, float fine = 0.0f)
{
    Voice voice;
    voice.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc1.level = 0.0f;
    p.osc2.level = 1.0f;
    p.osc2LowFreq = lowFreq;
    p.osc2Keyboard = keyboard;
    p.osc2.semitones = semis;
    p.osc2.fineCents = fine;
    p.pitchBendSemis = bend;
    p.lpfCutoffHz = 20000.0f;
    p.hpfCutoffHz = 0.1f; // minimum (the SVF clamps at 5 Hz)
    p.osc2.shape = 0.0f;  // triangle: survives the 5 Hz HPF with clean zero crossings
                          // (a saw at < 1 Hz is reduced to ramps near zero)
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    voice.start (note, 1.0f, 1);
    std::vector<float> y ((size_t) (48000 * seconds), 0.0f);
    voice.render (p, y.data(), (int) y.size());
    const std::vector<float> w (y.begin() + (long) y.size() / 10, y.end());
    return estimateFrequency (w, 48000.0);
}
} // namespace

TEST_CASE ("Osc 2 Low Freq drops Osc 2 to sub-audio rates, still tracking the keyboard", "[osc2]")
{
    for (int note : { 45, 57, 69 })
    {
        const double normal = osc2Frequency (note, false, true);
        const double low = osc2Frequency (note, true, true, 0.0f, 12.0);
        INFO ("note " << note << " normal=" << normal << " low=" << low);
        CHECK (std::abs (cents (normal, midiToHz (note))) < 1.0);
        CHECK (std::abs (cents (low, midiToHz (note) / 128.0)) < 2.0);
        CHECK (low < 20.0); // sub-audio
    }
}

TEST_CASE ("Osc 2 Keyboard off holds Osc 2 at its base pitch for every note", "[osc2]")
{
    const double base = midiToHz (60.0);
    for (int note : { 30, 57, 90 })
    {
        const double off = osc2Frequency (note, false, false);
        INFO ("note " << note << " key-off freq=" << off);
        CHECK (std::abs (cents (off, base)) < 1.0);
    }
    // Osc 2's own Freq / Fine set the fixed pitch: C4 + 7 st + 25 ct, for any note.
    for (int note : { 30, 90 })
    {
        const double f = osc2Frequency (note, false, false, 0.0f, 0.5, 7.0f, 25.0f);
        INFO ("note " << note << " key-off +7st +25ct freq=" << f);
        CHECK (std::abs (cents (f, midiToHz (67.25))) < 1.0);
    }
    // Low Freq combined with Osc 2 tuning: (A3 + 12 st) / 128
    CHECK (std::abs (cents (osc2Frequency (57, true, true, 0.0f, 12.0, 12.0f), midiToHz (69.0) / 128.0)) < 2.0);
    // Bend still applies (INFERRED), and keyboard on still tracks.
    CHECK (std::abs (cents (osc2Frequency (90, false, false, 2.0f), midiToHz (62.0))) < 1.0);
    CHECK (std::abs (cents (osc2Frequency (90, false, true), midiToHz (90.0))) < 1.0);
    // Osc 1 is unaffected by the Osc 2 switches.
    Voice voice;
    voice.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc2.level = 0.0f;
    p.osc1.level = 1.0f;
    p.osc2Keyboard = false;
    p.osc2LowFreq = true;
    p.lpfCutoffHz = 20000.0f;
    voice.start (69, 1.0f, 1);
    std::vector<float> y (24000, 0.0f);
    voice.render (p, y.data(), 24000);
    CHECK (std::abs (cents (estimateFrequency (std::vector<float> (y.begin() + 2400, y.end()), 48000.0), 440.0)) < 1.0);
}

TEST_CASE ("Low Freq Osc 2 as a Poly Mod source gives slow vibrato on Osc 1", "[osc2][polymod]")
{
    // Osc 2 at LFO rate -> Freq 1: Osc 1 pitch swings slowly (DOCUMENTED use case, OM p.19).
    Voice voice;
    voice.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc1.level = 1.0f;
    p.osc2.level = 0.0f;
    p.osc2.shape = 0.0f; // triangle
    p.osc2LowFreq = true;
    p.osc2Keyboard = false;
    p.osc2.semitones = -12.0f; // C3/128 ~= 1.02 Hz
    p.polyMod.osc2Amount = 0.05f; // +-0.2 octave
    p.polyMod.toFreq1 = true;
    p.lpfCutoffHz = 20000.0f;
    voice.start (69, 1.0f, 1);
    std::vector<float> y (96000, 0.0f);
    voice.render (p, y.data(), 96000);
    double lo = 1e9, hi = 0;
    for (int w = 0; w < 40; ++w) // 50 ms windows over 2 s
    {
        // The first window starts 64 samples in: before that the 2x LPF's
        // linear-phase half-band pre-rings (< 1e-3, near the Nyquist; pinned in
        // test_newton_lowpass.cpp) and the zero-crossing counter reads it as pitch.
        const std::vector<float> seg (y.begin() + (w == 0 ? 64 : w * 2400), y.begin() + (w + 1) * 2400);
        const double f = estimateFrequency (seg, 48000.0);
        lo = std::min (lo, f);
        hi = std::max (hi, f);
    }
    const double swing = cents (hi, lo);
    INFO ("pitch swing over 2 s = " << swing << " cents (expected ~ 2 x 0.2 oct = 480)");
    CHECK (swing > 350.0);
    CHECK (swing < 520.0);
}

TEST_CASE ("Engine reports the lowest held note (keys and sustain pedal), -1 when none", "[voice][fx][ring]")
{
    SynthEngine e;
    e.prepare (48000.0, 512);
    CHECK (e.lowestHeldNote() == -1);
    e.noteOn (64, 0.8f);
    e.noteOn (52, 0.8f);
    e.noteOn (71, 0.8f);
    CHECK (e.lowestHeldNote() == 52);
    e.noteOff (52);
    CHECK (e.lowestHeldNote() == 64); // released voices still sound but do not count
    e.setSustain (true);
    e.noteOff (64);
    CHECK (e.lowestHeldNote() == 64); // kept by the pedal
    e.setSustain (false);
    CHECK (e.lowestHeldNote() == 71);
    e.allNotesOff();
    CHECK (e.lowestHeldNote() == -1);
}
