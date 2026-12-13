// Shared CPU-benchmark rig (NOC-PERF-001): builds a 6-voice scenario and
// times every audio block. Used by tools/benchmarking/nocturne_bench and by
// the ctest guard tests/performance/test_cpu_guard.cpp. JUCE-free.
//
// Scenarios:
//  - typical: two oscillators + sub + resonant LPF, engine only (as in 2026-12-12 reports).
//  - worst:   every per-voice path of the first report (sync, all Poly Mod
//             destinations, sub, noise, env->LPF, HPF), engine only. Kept unchanged so
//             numbers stay comparable with docs/validation/PERFORMANCE_REPORT.md.
//  - full:    worst + LFO and aftertouch to every destination, glide, Slop + Vintage,
//             pan spread, then the plug-in's whole output chain in processBlock order:
//             distortion -> effects A+B -> Master Volume -> output stage.
//  - unison:  full, with Unison on (one note stacked on 6 voices).
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include <stdlib.h>
#include <time.h>
#if defined(__x86_64__) || defined(_M_X64)
    #include <xmmintrin.h>
#endif
#if defined(__APPLE__)
    #include <pthread.h>
    #include <sys/qos.h>
#endif

#include "dsp/effects/Distortion.h"
#include "dsp/effects/Effects.h"
#include "dsp/output/MasterVolume.h"
#include "dsp/output/OutputStage.h"
#include "dsp/voices/SynthEngine.h"

namespace nocturne::bench
{
enum class Scenario { typical, worst, full, unison };

inline const char* scenarioName (Scenario s) noexcept
{
    switch (s)
    {
        case Scenario::typical: return "typical";
        case Scenario::worst: return "worst";
        case Scenario::full: return "full";
        case Scenario::unison: return "unison";
    }
    return "?";
}

inline bool parseScenario (const char* s, Scenario& out) noexcept
{
    for (auto c : { Scenario::typical, Scenario::worst, Scenario::full, Scenario::unison })
        if (! std::strcmp (s, scenarioName (c)))
        {
            out = c;
            return true;
        }
    return false;
}

inline const char* fxName (dsp::fx::Type t) noexcept
{
    static const char* names[] = { "off", "bbd", "ddl", "chorus", "phaser1", "phaser2", "phaser3", "ringmod",
                                   "flanger1", "flanger2", "hall", "room", "plate", "spring" };
    const int i = static_cast<int> (t);
    return i >= 0 && i < dsp::fx::kTypeCount ? names[i] : "?";
}

inline bool parseFx (const char* s, dsp::fx::Type& out) noexcept
{
    for (int i = 0; i < dsp::fx::kTypeCount; ++i)
        if (! std::strcmp (s, fxName (static_cast<dsp::fx::Type> (i))))
        {
            out = static_cast<dsp::fx::Type> (i);
            return true;
        }
    return false;
}

struct Config
{
    double sampleRate = 48000.0;
    int block = 128;
    Scenario scenario = Scenario::full;
    int quality = 0; // oscillator quality: 0 Eco, 1 Normal, 2 High
    // Effects and distortion only run in the full / unison scenarios.
    dsp::fx::Type fxA = dsp::fx::Type::chorus;
    dsp::fx::Type fxB = dsp::fx::Type::hall;
    double distortion = 0.6;
};

/** Statistics of one series of per-block times, in microseconds. */
struct Stats
{
    double mean = 0, p50 = 0, p99 = 0, max = 0;
};

struct Result
{
    Config config;
    int blocks = 0;
    int activeVoices = 0;
    double budgetUs = 0;  // real-time duration of one block
    Stats cpu, wall;      // thread CPU time and steady_clock wall time per block
    double energy = 0;    // sum of squares of sampled output; > 0 and finite = audio was rendered
    bool ok() const noexcept { return activeVoices == dsp::SynthEngine::kNumVoices && energy > 0.0 && std::isfinite (energy); }
};

/** Ask the scheduler to keep the calling thread on performance cores (macOS QoS
    user-interactive), as a host does for its audio thread. Without it a busy
    Apple-silicon machine moves the thread to efficiency cores mid-run and the
    per-block times become bimodal. Best effort: returns false if not applied. */
inline bool preferPerformanceCores() noexcept
{
#if defined(__APPLE__)
    return pthread_set_qos_class_self_np (QOS_CLASS_USER_INTERACTIVE, 0) == 0;
#else
    return false;
#endif
}

/** Flush denormals to zero for the scope, as the plug-in's processBlock does with
    juce::ScopedNoDenormals (arm64 FPCR.FZ, bit 24; x86 MXCSR FTZ + DAZ). Tool and
    test code only: src/dsp itself does not touch the FP environment. */
class ScopedFlushToZero
{
public:
    ScopedFlushToZero() noexcept
    {
#if defined(__aarch64__)
        asm volatile ("mrs %0, fpcr" : "=r"(saved));
        const uint64_t on = saved | (uint64_t (1) << 24);
        asm volatile ("msr fpcr, %0" : : "r"(on));
#elif defined(__x86_64__) || defined(_M_X64)
        saved = _mm_getcsr();
        _mm_setcsr ((unsigned) saved | 0x8040u);
#endif
    }
    ~ScopedFlushToZero()
    {
#if defined(__aarch64__)
        asm volatile ("msr fpcr, %0" : : "r"(saved));
#elif defined(__x86_64__) || defined(_M_X64)
        _mm_setcsr ((unsigned) saved);
#endif
    }
    ScopedFlushToZero (const ScopedFlushToZero&) = delete;
    ScopedFlushToZero& operator= (const ScopedFlushToZero&) = delete;

private:
    uint64_t saved = 0;
};

/** 1-minute load average, or -1 if unavailable (recorded with results: a busy
    machine inflates p99, see docs/perf/BENCHMARK.md). */
inline double loadAverage1m() noexcept
{
    double l[1] {};
    return getloadavg (l, 1) == 1 ? l[0] : -1.0;
}

inline double threadCpuUs() noexcept
{
    timespec ts {};
    clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts);
    return (double) ts.tv_sec * 1.0e6 + (double) ts.tv_nsec / 1.0e3;
}

inline Stats summarise (std::vector<double>& v)
{
    Stats s;
    if (v.empty())
        return s;
    std::sort (v.begin(), v.end());
    double sum = 0;
    for (double x : v)
        sum += x;
    auto pct = [&v] (double q) { return v[(size_t) std::min ((double) v.size() - 1.0, q * (double) v.size())]; };
    s.mean = sum / (double) v.size();
    s.p50 = pct (0.50);
    s.p99 = pct (0.99);
    s.max = v.back();
    return s;
}

/** The engine plus the plug-in's output chain, set up for one scenario. */
class Rig
{
public:
    explicit Rig (const Config& c) : cfg (c), left ((size_t) c.block), right ((size_t) c.block)
    {
        const bool chain = hasChain();
        engine.prepare (cfg.sampleRate, cfg.block);
        engine.setApplyMasterVolume (! chain); // with the chain, Master Volume sits at the outputs
        dsp::SynthParams p;
        p.osc2.level = 0.7f;
        p.subLevel = 0.5f;
        p.lpfCutoffHz = 2000.0f;
        p.lpfResonance = 0.5f;
        p.ampEnv = { 0.01f, 0.5f, 1.0f, 0.5f };
        p.oscQuality = cfg.quality;
        if (cfg.scenario != Scenario::typical)
        {
            p.noiseLevel = 0.2f;
            p.osc1Sync = true;
            p.polyMod = { 0.3f, 0.2f, true, true, true, true, true };
            p.lpfEnvAmount = 0.5f;
            p.hpfCutoffHz = 80.0f;
        }
        if (chain)
        {
            p.osc1.shape = 0.75f; // between saw and pulse: both shape paths stay live
            p.osc2.shape = 0.25f;
            p.lpfKeyTrack = 0.5f;
            p.hpfResonance = 0.3f;
            p.hpfEnvAmount = 0.2f;
            p.hpfKeyTrack = 0.5f;
            p.filterEnv = { 0.05f, 0.4f, 0.6f, 0.5f };
            p.lfo.shape = 0;
            p.lfo.rateHz = 5.0f;
            p.lfo.initialAmount = 0.3f;
            p.lfo.toFreq1 = p.lfo.toFreq2 = p.lfo.toPw12 = p.lfo.toAmp = p.lfo.toLpf = p.lfo.toHpf = true;
            p.aftertouch.amount = 0.3f;
            p.aftertouch.toFreq1 = p.aftertouch.toFreq2 = p.aftertouch.toLpf = p.aftertouch.toHpf =
                p.aftertouch.toAmp = p.aftertouch.toLfoAmt = true;
            p.glide.on = true;
            p.glide.seconds = 0.05f;
            p.slop = 1.0f;
            p.vintage = true;
            p.panSpread = 1.0f;
            p.unison.on = cfg.scenario == Scenario::unison;
            p.unison.voices = dsp::SynthEngine::kNumVoices;
        }
        engine.setParams (p);
        if (chain)
        {
            engine.setPressure (0.5f);
            engine.setModWheel (0.5f);
            distortion.setAmount (cfg.distortion);
            distortion.prepare (cfg.sampleRate);
            effects.setSlot (0, { cfg.fxA, 0.5f, 0.5f, 0.6f, false });
            effects.setSlot (1, { cfg.fxB, 0.5f, 0.8f, 0.6f, false });
            effects.prepare (cfg.sampleRate, cfg.block, dsp::fx::makeEffect);
            effects.setEnabled (cfg.fxA != dsp::fx::Type::off || cfg.fxB != dsp::fx::Type::off);
            masterVolume.prepare (cfg.sampleRate, p.masterVolume);
        }
        for (int n : { 48, 52, 55, 59, 62, 67 })
            engine.noteOn (n, 0.8f);
    }

    bool hasChain() const noexcept { return cfg.scenario == Scenario::full || cfg.scenario == Scenario::unison; }

    /** One audio block, in processBlock order. */
    void renderBlock() noexcept
    {
        float* l = left.data();
        float* r = right.data();
        const int n = cfg.block;
        engine.render (l, r, n);
        if (! hasChain())
            return;
        distortion.process (l, r, n);
        effects.process (l, r, n, { 120.0, 48 });
        masterVolume.process (l, r, n);
        dsp::OutputStage::process (l, n);
        dsp::OutputStage::process (r, n);
    }

    const float* outLeft() const noexcept { return left.data(); }
    int activeVoices() const noexcept { return engine.activeVoiceCount(); }

private:
    Config cfg;
    dsp::SynthEngine engine;
    dsp::fx::Distortion distortion;
    dsp::fx::EffectsChain effects;
    dsp::MasterVolume masterVolume;
    std::vector<float> left, right;
};

/** Renders warmUp blocks untimed (attack, caches), then times `blocks` blocks. */
inline Result measure (const Config& cfg, int blocks, int warmUp = 200)
{
    Result res;
    res.config = cfg;
    res.blocks = blocks;
    res.budgetUs = 1.0e6 * cfg.block / cfg.sampleRate;
    const ScopedFlushToZero ftz; // before the rig, so prepare() and every block see it
    Rig rig (cfg);
    std::vector<double> cpu, wall;
    cpu.reserve ((size_t) blocks);
    wall.reserve ((size_t) blocks);
    for (int i = 0; i < warmUp; ++i)
        rig.renderBlock();
    for (int i = 0; i < blocks; ++i)
    {
        const double c0 = threadCpuUs();
        const auto t0 = std::chrono::steady_clock::now();
        rig.renderBlock();
        const auto t1 = std::chrono::steady_clock::now();
        cpu.push_back (threadCpuUs() - c0);
        wall.push_back (std::chrono::duration<double, std::micro> (t1 - t0).count());
        const float s = rig.outLeft()[(size_t) (i % cfg.block)]; // consumed, so the render is not optimised away
        res.energy += (double) s * s;
    }
    res.activeVoices = rig.activeVoices();
    res.cpu = summarise (cpu);
    res.wall = summarise (wall);
    return res;
}
} // namespace nocturne::bench
