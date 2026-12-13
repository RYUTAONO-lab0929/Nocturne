// Stress / long-run soak rig (NOC-QA-003, #64). JUCE-free.
//
// Renders simulated time offline through the plug-in's whole audio path, in the
// order of NocturneProcessor::processBlock (src/plugin/PluginProcessor.cpp):
// parameter values (state::kParams, the same table the plug-in's APVTS is built
// from) -> hw::toSynthParams -> SynthEngine with sample-accurate MIDI -> Distortion
// -> EffectsChain (stereo, or the mono-bus fold) -> MasterVolume -> OutputStage.
// The workload is seeded and varied: note storms, chords past six voices (stealing),
// unison and key modes, pitch-bend / mod-wheel / aftertouch sweeps, automation of
// every parameter including both ends of its range, All Sound Off (CC 120), Reset
// All Controllers (CC 121), All Notes Off (CC 123), sustain pedal, host transport
// changes, sample-rate changes by re-prepare and block sizes from 1 sample up,
// including odd sizes.
//
// Checks (each one has a name; Checker::failure() reports the first that tripped):
//   nonfinite  any NaN / Inf after the engine, the distortion, the effects, Master
//              Volume or the output stage, or in a voice's envelope level
//   bound      |x| above kStageBound before the output stage, or >= 1 after it
//   subnormal  a subnormal sample at any stage while flush-to-zero is on (as in
//              processBlock); counted, not failed, with --no-ftz
//   dc         |mean| of the output over a 10 s window above kDcLimit
//   dropout    a probe chord on a known patch that does not sound
//   stuck      a voice still active long after its notes were released
//   alloff     a voice still active right after All Sound Off
//   silence    output not back below kSilencePeak within kSilenceSeconds once
//              every voice is idle (accumulating DC, self-oscillating tails)
// Probes: every probeEvery seconds the workload stops, loads a known patch (the
// parameter defaults, keeping the current effect types and oscillator quality),
// sends All Notes Off and checks the voices drain, plays a chord and checks it
// sounds, releases it and checks the voices drain, then waits for silence. Every
// second probe also checks All Sound Off.
//
// Per-block CPU time (thread CPU and wall clock vs the block's real-time duration)
// is recorded for information only: offline on a shared machine it is not a
// pass/fail criterion.
//
// Fault injection (Options::inject, test-only, never in src/dsp) proves the checks
// can fail: tests/performance/test_soak.cpp runs each fault and requires the
// matching check to trip.
#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <limits>
#include <memory>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "../benchmarking/BenchRig.h" // ScopedFlushToZero, threadCpuUs, loadAverage1m
#include "dsp/effects/Distortion.h"
#include "dsp/effects/Effects.h"
#include "dsp/output/MasterVolume.h"
#include "dsp/output/OutputStage.h"
#include "dsp/params/HardwareMapping.h"
#include "dsp/sequencing/HostClock.h"
#include "dsp/voices/SynthEngine.h"
#include "state/ParameterSchema.h"

namespace nocturne::soak
{
namespace hw = dsp::hw;

// ---------------------------------------------------------------- limits
/** Peak allowed before the output stage (engine, distortion, effects, Master
    Volume): +24 dBFS. Far above anything a patch reaches; a runaway crosses it. */
inline constexpr float kStageBound = 16.0f;
/** |mean| of the output over a 10 s window. A low-frequency or asymmetric patch can
    carry some DC through the distortion; a runaway offset goes far past this. */
inline constexpr double kDcLimit = 0.2;
inline constexpr double kDcWindowSeconds = 10.0;
/** Silence: peak below -80 dBFS over the last 50 ms ... */
inline constexpr float kSilencePeak = 1.0e-4f;
inline constexpr double kSilenceWindowSeconds = 0.05;
/** ... within this long after every voice went idle (effect tails at default settings). */
inline constexpr double kSilenceSeconds = 20.0;
/** Probe patch amp release (panel 0-127; about 0.25 s) and how long the voices may take to drain. */
inline constexpr float kProbeRelease = 60.0f;
inline constexpr double kProbeDrainSeconds = 1.5;
/** Before the probe patch's release applies, a voice may still be releasing with a
    20 s release (2 x 20 s to -80 dB). */
inline constexpr double kFirstDrainSeconds = 45.0;
/** The probe chord must reach this RMS (-60 dBFS) at the output. */
inline constexpr double kProbeMinRms = 1.0e-3;

inline constexpr std::array<double, 6> kRates { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 };
inline constexpr std::array<int, 12> kMaxBlocks { 1, 7, 32, 64, 128, 128, 256, 333, 512, 1024, 2048, 4096 };
inline constexpr std::array<int, 10> kOddBlocks { 1, 2, 3, 5, 17, 31, 63, 127, 129, 1001 };

enum class Inject { none, nan, stuck, dc, offset, blowup };

inline const char* injectName (Inject i) noexcept
{
    switch (i)
    {
        case Inject::none: return "none";
        case Inject::nan: return "nan";
        case Inject::stuck: return "stuck";
        case Inject::dc: return "dc";
        case Inject::offset: return "offset";
        case Inject::blowup: return "blowup";
    }
    return "?";
}

inline bool parseInject (const char* s, Inject& out) noexcept
{
    for (auto i : { Inject::none, Inject::nan, Inject::stuck, Inject::dc, Inject::offset, Inject::blowup })
        if (! std::strcmp (s, injectName (i)))
        {
            out = i;
            return true;
        }
    return false;
}

struct Options
{
    double seconds = 60.0;     // simulated audio time
    uint64_t seed = 1;
    bool ftz = true;           // flush-to-zero, as processBlock (juce::ScopedNoDenormals)
    double probeEvery = 15.0;  // seconds between probes
    Inject inject = Inject::none;
    double injectAt = 2.0;     // seconds; faults start here (stuck: from the first probe after it)
    bool progress = false;     // a line to stderr every simulated minute
};

// ---------------------------------------------------------------- random
/** splitmix64 + a uniform double from the top 53 bits: identical on every platform
    (std:: distributions are not), so a seed reproduces a run anywhere. */
class Rng
{
public:
    explicit Rng (uint64_t seed) noexcept : s (seed) {}
    uint64_t next() noexcept
    {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    double uniform() noexcept { return (double) (next() >> 11) * (1.0 / 9007199254740992.0); }
    double range (double lo, double hi) noexcept { return lo + (hi - lo) * uniform(); }
    int intIn (int lo, int hi) noexcept { return lo + (int) (next() % (uint64_t) (hi - lo + 1)); } // inclusive
    bool chance (double p) noexcept { return uniform() < p; }

private:
    uint64_t s;
};

// ---------------------------------------------------------------- chain
struct Event
{
    enum Kind { noteOn, noteOff, sustainOn, sustainOff, allSoundOff, resetControllers, allNotesOff, pitchWheel, modWheel, pressure };
    int pos = 0; // sample offset in the block
    Kind kind = noteOn;
    int note = 0;
    float value = 0.0f;
};

/** Where in the chain a block was checked. */
enum Stage { stEngine, stDistortion, stEffects, stMaster, stOutput, stCount };
inline const char* stageName (int s) noexcept
{
    static const char* n[] = { "engine", "distortion", "effects", "master volume", "output stage" };
    return s >= 0 && s < stCount ? n[s] : "?";
}

/** Called after every stage with the block's buffers (right == left on a mono bus). */
struct StageTap
{
    virtual ~StageTap() = default;
    virtual void stage (int stage, float* left, float* right, int n) noexcept = 0;
};

/** The plug-in's audio path without JUCE: NocturneProcessor::prepareToPlay,
    handleMidi and processBlock, step by step, on a ParamValues array standing in
    for the APVTS. Keep it in step with PluginProcessor.cpp. */
class Chain
{
public:
    state::ParamValues values = state::defaults();

    void prepare (double sampleRate, int maxBlock, bool monoBus)
    {
        sr = sampleRate;
        mono = monoBus;
        maxBlockSize = std::max (1, maxBlock);
        left.assign ((size_t) maxBlockSize, 0.0f);
        right.assign ((size_t) maxBlockSize, 0.0f);
        engine.prepare (sampleRate, maxBlockSize);
        engine.setApplyMasterVolume (false);
        engine.setParams (read());
        masterVolume.prepare (sampleRate, engine.getParams().masterVolume);
        clock.prepare (sampleRate);
        distortion.setAmount (distortionAmount());
        distortion.prepare (sampleRate);
        effects.prepare (sampleRate, maxBlockSize, dsp::fx::makeEffect);
        fxMonoScratch.assign ((size_t) maxBlockSize, 0.0f);
    }

    /** One processBlock. Events must be sorted by pos, 0 <= pos <= n. */
    void process (int n, const Event* events, int numEvents, const dsp::HostClock::Transport& transport, StageTap& tap) noexcept
    {
        float* l = left.data();
        float* r = mono ? l : right.data();
        clock.beginBlock (transport, n);
        pitchBendSemis = pitchWheel * pitchBendRange();
        engine.setParams (read());
        applyEffects();

        int blockLowest = engine.lowestHeldNote();
        auto noteLowest = [&blockLowest] (int note) {
            if (note >= 0 && (blockLowest < 0 || note < blockLowest))
                blockLowest = note;
        };
        int pos = 0;
        for (int e = 0; e < numEvents; ++e)
        {
            const int eventPos = std::clamp (events[e].pos, 0, n);
            if (eventPos > pos)
            {
                engine.setTransport (clock.ppqAt (pos), clock.ppqPerSample());
                engine.render (l + pos, r + pos, eventPos - pos);
                pos = eventPos;
            }
            handle (events[e]);
            noteLowest (engine.lowestHeldNote());
            engine.setParams (read());
        }
        if (pos < n)
        {
            engine.setTransport (clock.ppqAt (pos), clock.ppqPerSample());
            engine.render (l + pos, r + pos, n - pos);
        }
        tap.stage (stEngine, l, r, n);

        distortion.setAmount (distortionAmount());
        distortion.process (l, r, n);
        tap.stage (stDistortion, l, r, n);

        const dsp::fx::Clock fxClock { clock.getBpm(), blockLowest };
        if (r != l)
            effects.process (l, r, n, fxClock);
        else if (! effects.isBypassed())
        {
            const int chunk = (int) fxMonoScratch.size();
            for (int start = 0; start < n; start += chunk)
            {
                const int m = std::min (chunk, n - start);
                std::copy (l + start, l + start + m, fxMonoScratch.begin());
                effects.process (l + start, fxMonoScratch.data(), m, fxClock);
                for (int i = 0; i < m; ++i)
                    l[start + i] = 0.5f * (l[start + i] + fxMonoScratch[(size_t) i]);
            }
        }
        tap.stage (stEffects, l, r, n);

        masterVolume.setTarget (engine.getParams().masterVolume);
        masterVolume.process (l, r, n);
        tap.stage (stMaster, l, r, n);

        dsp::OutputStage::process (l, n);
        if (r != l)
            dsp::OutputStage::process (r, n);
        tap.stage (stOutput, l, r, n);
    }

    const dsp::SynthEngine& getEngine() const noexcept { return engine; }
    double sampleRate() const noexcept { return sr; }
    int maxBlock() const noexcept { return maxBlockSize; }
    bool isMono() const noexcept { return mono; }

private:
    dsp::SynthParams read() const noexcept { return hw::toSynthParams (state::toHardwareValues (values), pitchBendSemis); }
    float pitchBendRange() const noexcept { return hw::pitchBendRange (values[idx (pid::pbendRange)]); }
    float distortionAmount() const noexcept { return hw::distortionAmount (values[idx (pid::distortion)]); }
    static std::size_t idx (const char* id) noexcept { return *state::indexOf (id); }

    void applyEffects() noexcept
    {
        const auto h = state::toHardwareValues (values);
        effects.setSlot (0, hw::toFxSlot (h.fxA));
        effects.setSlot (1, hw::toFxSlot (h.fxB));
        effects.setEnabled (h.fxOn);
    }

    void handle (const Event& e) noexcept
    {
        switch (e.kind)
        {
            case Event::noteOn:
                if (e.value > 0.0f)
                    engine.noteOn (e.note, e.value);
                else
                    engine.noteOff (e.note); // MIDI note-on with velocity 0
                break;
            case Event::noteOff: engine.noteOff (e.note); break;
            case Event::sustainOn: engine.setSustain (true); break;
            case Event::sustainOff: engine.setSustain (false); break;
            case Event::allNotesOff: engine.allNotesOff(); break;
            case Event::allSoundOff: engine.allSoundOff(); break;
            case Event::pitchWheel:
                pitchWheel = e.value;
                pitchBendSemis = pitchWheel * pitchBendRange();
                break;
            case Event::resetControllers:
                engine.resetControllers();
                engine.setSustain (false);
                pitchWheel = 0.0f;
                pitchBendSemis = 0.0f;
                break;
            case Event::modWheel: engine.setModWheel (e.value); break;
            case Event::pressure: engine.setPressure (e.value); break;
        }
    }

    double sr = 48000.0;
    int maxBlockSize = 128;
    bool mono = false;
    float pitchWheel = 0.0f, pitchBendSemis = 0.0f;
    dsp::SynthEngine engine;
    dsp::fx::Distortion distortion;
    dsp::fx::EffectsChain effects;
    dsp::MasterVolume masterVolume;
    dsp::HostClock clock;
    std::vector<float> left, right, fxMonoScratch;
};

// ---------------------------------------------------------------- results
struct Timing
{
    std::vector<float> cpuRatio, wallRatio; // blocks of >= 32 samples, as hosts use
    double maxCpuRatioAll = 0, maxWallRatioAll = 0; // every block, 1-sample blocks included
    long overBudgetCpu = 0, overBudgetWall = 0;    // blocks >= 32 samples whose time exceeded their duration
    double activeCpuUs = 0, activeSamples = 0;     // workload
    double quietCpuUs = 0, quietSamples = 0;       // probe silence waits (tails decaying)
};

struct Summary
{
    bool failed = false;
    char check[16] = "";
    char message[256] = "";
    double failedAt = 0;
    double seconds = 0; // simulated time rendered
    long blocks = 0, events = 0, probes = 0, reprepares = 0, paramChanges = 0;
    long minBlockSeen = 1L << 30, maxBlockSeen = 0;
    std::array<long, kRates.size()> secondsPerRate {};
    long subnormals = 0;
    float peak[stCount] {};
    double maxAbsDcMean = 0;
    double maxSilenceWait = 0, maxDrain = 0;
    double minProbeRms = 1e9;
    double wallSeconds = 0;
    Timing timing;
};

inline double percentile (std::vector<float> v, double q)
{
    if (v.empty())
        return 0.0;
    const auto k = (size_t) std::min ((double) v.size() - 1.0, q * (double) v.size());
    std::nth_element (v.begin(), v.begin() + (long) k, v.end());
    return v[k];
}

// ---------------------------------------------------------------- soak
class Soak : private StageTap
{
public:
    explicit Soak (const Options& o) : opt (o), rng (o.seed) {}

    Summary run()
    {
        std::unique_ptr<bench::ScopedFlushToZero> ftz;
        if (opt.ftz)
            ftz = std::make_unique<bench::ScopedFlushToZero>();
        const auto wall0 = std::chrono::steady_clock::now();
        res.timing.cpuRatio.reserve (1u << 20);
        res.timing.wallRatio.reserve (1u << 20);
        prepare (48000.0, 128, false);
        nextProbe = std::min (opt.probeEvery, std::max (1.0, opt.seconds / 3.0));
        while (t < opt.seconds && ! res.failed)
        {
            if (t >= nextProbe)
            {
                probe();
                nextProbe = t + opt.probeEvery;
                continue;
            }
            if (t >= sceneEnd)
                newScene();
            workloadBlock();
            if (opt.progress && t >= nextReport)
            {
                std::fprintf (stderr, "  %6.1f min simulated, %ld blocks, %.0f s wall\n", t / 60.0, res.blocks,
                              std::chrono::duration<double> (std::chrono::steady_clock::now() - wall0).count());
                nextReport += 60.0;
            }
        }
        res.seconds = t;
        res.wallSeconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - wall0).count();
        return res;
    }

private:
    // ------------------------------------------------------------ rendering
    void prepare (double rate, int maxBlock, bool mono)
    {
        chain.prepare (rate, maxBlock, mono);
        held.clear();
        sustain = false;
        dcSum[0] = dcSum[1] = 0;
        dcCount = 0;
        rateIndex = 0;
        for (size_t i = 0; i < kRates.size(); ++i)
            if (kRates[i] == rate)
                rateIndex = (int) i;
        blockSize = std::min (blockSize, maxBlock);
        ++res.reprepares;
    }

    /** One processBlock of n samples with the queued events, then every block check. */
    void renderBlock (int n, bool quiet = false)
    {
        n = std::clamp (n, 1, chain.maxBlock());
        std::stable_sort (queue.begin(), queue.begin() + numQueued, [] (const Event& a, const Event& b) { return a.pos < b.pos; });
        for (int e = 0; e < numQueued; ++e)
            queue[(size_t) e].pos = std::min (queue[(size_t) e].pos, n);
        const double c0 = bench::threadCpuUs();
        const auto w0 = std::chrono::steady_clock::now();
        chain.process (n, queue.data(), numQueued, transport, *this);
        const double cpu = bench::threadCpuUs() - c0;
        const double wall = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - w0).count();
        // (the stage taps' scans are inside the timed region; they cost a few % of the block)
        const double budget = 1.0e6 * n / chain.sampleRate();
        auto& tm = res.timing;
        tm.maxCpuRatioAll = std::max (tm.maxCpuRatioAll, cpu / budget);
        tm.maxWallRatioAll = std::max (tm.maxWallRatioAll, wall / budget);
        if (n >= 32)
        {
            tm.cpuRatio.push_back ((float) (cpu / budget));
            tm.wallRatio.push_back ((float) (wall / budget));
            tm.overBudgetCpu += cpu > budget ? 1 : 0;
            tm.overBudgetWall += wall > budget ? 1 : 0;
        }
        (quiet ? tm.quietCpuUs : tm.activeCpuUs) += cpu;
        (quiet ? tm.quietSamples : tm.activeSamples) += n;

        res.events += numQueued;
        numQueued = 0;
        ++res.blocks;
        res.minBlockSeen = std::min (res.minBlockSeen, (long) n);
        res.maxBlockSeen = std::max (res.maxBlockSeen, (long) n);
        const double dt = n / chain.sampleRate();
        rateSamples[(size_t) rateIndex] += n;
        t += dt;
        advanceTransport (n);

        // Envelope levels: the engine sanitises its output, so a voice whose state
        // went non-finite would otherwise only show up as silence.
        const auto& engine = chain.getEngine();
        for (int v = 0; v < dsp::SynthEngine::kNumVoices; ++v)
        {
            const auto& voice = engine.getVoice (v);
            if (! std::isfinite (voice.getAmpLevel()) || ! std::isfinite (voice.getFilterEnvLevel()))
                fail ("nonfinite", "voice %d envelope level is not finite", v);
        }
        // Long-window DC at the output.
        dcCount += n;
        if (dcCount >= (long) (kDcWindowSeconds * chain.sampleRate()))
        {
            for (int c = 0; c < 2; ++c)
            {
                const double mean = dcSum[c] / (double) dcCount;
                res.maxAbsDcMean = std::max (res.maxAbsDcMean, std::abs (mean));
                if (std::abs (mean) > kDcLimit)
                    fail ("dc", "output channel %d mean %.4f over %.0f s (limit %.2f)", c, mean, kDcWindowSeconds, kDcLimit);
            }
            dcSum[0] = dcSum[1] = 0;
            dcCount = 0;
        }
        for (int s = 0; s < (int) kRates.size(); ++s)
            res.secondsPerRate[(size_t) s] = (long) (rateSamples[(size_t) s] / kRates[(size_t) s]);
    }

    void stage (int st, float* l, float* r, int n) noexcept override
    {
        if (st == stMaster)
            injectFault (l, r, n);
        float peak = 0.0f;
        for (int ch = 0; ch < (r == l ? 1 : 2); ++ch)
        {
            const float* x = ch == 0 ? l : r;
            for (int i = 0; i < n; ++i)
            {
                const float v = x[i];
                const float a = std::abs (v);
                if (! std::isfinite (v))
                {
                    fail ("nonfinite", "%s output: sample %d of channel %d is %f", stageName (st), i, ch, (double) v);
                    return;
                }
                if (a != 0.0f && a < FLT_MIN)
                {
                    ++res.subnormals;
                    if (opt.ftz)
                        fail ("subnormal", "%s output: subnormal %g with flush-to-zero on", stageName (st), (double) v);
                }
                peak = std::max (peak, a);
            }
        }
        res.peak[st] = std::max (res.peak[st], peak);
        const float limit = st == stOutput ? 1.0f : kStageBound;
        if (! (peak < limit))
            fail ("bound", "%s output peak %g (limit %g)", stageName (st), (double) peak, (double) limit);
        if (st == stOutput)
        {
            for (int i = 0; i < n; ++i)
            {
                dcSum[0] += l[i];
                dcSum[1] += r[i];
            }
            lastPeak = peak;
            for (int i = 0; i < n; ++i)
                lastSumSquares += (double) l[i] * l[i];
            lastSamples += n;
        }
        if (st == stMaster)
            lastPeakMaster = peak;
    }

    void injectFault (float* l, float* r, int n) noexcept
    {
        if (t < opt.injectAt)
            return;
        switch (opt.inject)
        {
            case Inject::nan:
                l[n / 2] = std::numeric_limits<float>::quiet_NaN();
                break;
            case Inject::dc: // an offset that grows by 1e-6 per block
                injDc += 1.0e-6f;
                for (int i = 0; i < n; ++i)
                {
                    l[i] += injDc;
                    if (r != l)
                        r[i] += injDc;
                }
                break;
            case Inject::offset: // a constant offset of 0.3 (a stuck DC servo, say)
                for (int i = 0; i < n; ++i)
                {
                    l[i] += 0.3f;
                    if (r != l)
                        r[i] += 0.3f;
                }
                break;
            case Inject::blowup: // gain growing as exp(3 t)
            {
                const float g = (float) std::exp (3.0 * (t - opt.injectAt));
                for (int i = 0; i < n; ++i)
                {
                    l[i] *= g;
                    if (r != l)
                        r[i] *= g;
                }
                break;
            }
            case Inject::none:
            case Inject::stuck: break;
        }
    }

    void fail (const char* check, const char* fmt, ...) noexcept __attribute__ ((format (printf, 3, 4)))
    {
        if (res.failed)
            return;
        res.failed = true;
        res.failedAt = t;
        std::snprintf (res.check, sizeof (res.check), "%s", check);
        va_list args;
        va_start (args, fmt);
        std::vsnprintf (res.message, sizeof (res.message), fmt, args);
        va_end (args);
    }

    void queueEvent (Event::Kind kind, int pos, int note = 0, float value = 0.0f) noexcept
    {
        if (numQueued >= (int) queue.size())
            return;
        queue[(size_t) numQueued++] = Event { pos, kind, note, value };
    }

    // ------------------------------------------------------------ transport
    void advanceTransport (int n) noexcept
    {
        if (transport.playing)
            transport.ppq += n / chain.sampleRate() * transport.bpm / 60.0;
    }

    void randomTransport() noexcept
    {
        transport.hasTempo = rng.chance (0.8);
        transport.bpm = rng.chance (0.1) ? (rng.chance (0.5) ? 5.0 : 1000.0) : rng.range (30.0, 250.0); // out of range: clamped
        transport.hasPosition = rng.chance (0.8);
        transport.playing = rng.chance (0.7);
        if (rng.chance (0.3))
            transport.ppq = rng.range (0.0, 1.0e4); // a loop or locate
    }

    // ------------------------------------------------------------ parameters
    float randomValue (std::size_t i) noexcept
    {
        const auto& p = state::kParams[i];
        if (p.kind == state::Kind::toggle)
            return rng.chance (0.5) ? 1.0f : 0.0f;
        if (p.kind != state::Kind::continuous)
            return (float) rng.intIn ((int) p.min, (int) p.max);
        const double u = rng.uniform();
        if (u < 0.15)
            return p.min;
        if (u < 0.30)
            return p.max;
        return (float) rng.range (p.min, p.max);
    }

    void setParam (std::size_t i, float v) noexcept
    {
        chain.values[i] = v;
        ++res.paramChanges;
    }

    void randomizeAll() noexcept
    {
        for (std::size_t i = 0; i < state::kParamCount; ++i)
            setParam (i, randomValue (i));
        // Keep some patches loud enough to matter: often switch an oscillator up.
        if (rng.chance (0.7))
            setParam (*state::indexOf (pid::osc1Level), (float) rng.range (60, 127));
        if (rng.chance (0.5))
            setParam (*state::indexOf (pid::masterVolume), (float) rng.range (0.5, 1.0));
    }

    void tweakParams (int count) noexcept
    {
        for (int k = 0; k < count; ++k)
        {
            const auto i = (std::size_t) rng.intIn (0, (int) state::kParamCount - 1);
            setParam (i, randomValue (i));
        }
    }

    // ------------------------------------------------------------ workload
    enum class Scene { storm, chords, unison, sweeps, chaos, preset, reprepare, tiny, controllers, count };

    void newScene()
    {
        scene = (Scene) rng.intIn (0, (int) Scene::count - 1);
        if (chain.maxBlock() < 32)
            scene = Scene::reprepare; // a host preparing for 1-31 samples: one short scene, then move on
        double len = rng.range (1.0, 6.0);
        blockMode = rng.intIn (0, 9); // 0-3 fixed max, 4-6 random, 7-8 odd list, 9 random small
        switch (scene)
        {
            case Scene::preset: randomizeAll(); break;
            case Scene::reprepare:
            {
                const double rate = kRates[(size_t) rng.intIn (0, (int) kRates.size() - 1)];
                int maxBlock = kMaxBlocks[(size_t) rng.intIn (0, (int) kMaxBlocks.size() - 1)];
                prepare (rate, maxBlock, rng.chance (0.1));
                blockSize = maxBlock;
                if (maxBlock < 32)
                    len = rng.range (0.05, 0.3); // per-sample blocks are slow offline: keep them short
                break;
            }
            case Scene::unison:
                setParam (*state::indexOf (pid::unisonOn), 1.0f);
                setParam (*state::indexOf (pid::unisonMode), (float) rng.intIn (0, 6));
                setParam (*state::indexOf (pid::keyMode), (float) rng.intIn (0, 5));
                break;
            case Scene::tiny:
                len = rng.range (0.02, 0.1);
                blockMode = 10; // 1-3 sample blocks
                break;
            case Scene::controllers: randomTransport(); break;
            default: break;
        }
        if (scene != Scene::unison && rng.chance (0.3))
            setParam (*state::indexOf (pid::unisonOn), 0.0f);
        sceneEnd = t + len;
        nextChord = t;
    }

    int nextBlockSize() noexcept
    {
        const int maxBlock = chain.maxBlock();
        switch (blockMode)
        {
            case 0: case 1: case 2: case 3: return maxBlock;
            case 4: case 5: case 6: return rng.intIn (1, maxBlock);
            case 7: case 8: return std::min (maxBlock, kOddBlocks[(size_t) rng.intIn (0, (int) kOddBlocks.size() - 1)]);
            case 9: return std::min (maxBlock, rng.intIn (1, 64));
            default: return std::min (maxBlock, rng.intIn (1, 3));
        }
    }

    int randomNote() noexcept { return rng.chance (0.8) ? rng.intIn (24, 96) : rng.intIn (0, 127); }
    float randomVelocity() noexcept { return rng.chance (0.05) ? 0.0f : (float) rng.range (0.01, 1.0); }

    void noteOn (int pos, int note, float vel) noexcept
    {
        queueEvent (Event::noteOn, pos, note, vel);
        if (vel > 0.0f && std::find (held.begin(), held.end(), note) == held.end() && held.size() < held.capacity())
            held.push_back (note);
    }

    void noteOff (int pos, int note) noexcept
    {
        queueEvent (Event::noteOff, pos, note);
        held.erase (std::remove (held.begin(), held.end(), note), held.end());
    }

    void releaseAll (int pos) noexcept
    {
        while (! held.empty())
            noteOff (pos, held.back());
    }

    void workloadBlock()
    {
        const int n = nextBlockSize();
        auto at = [this, n] { return rng.intIn (0, n); };
        // Background automation in every scene: hosts move knobs while notes play.
        if (rng.chance (scene == Scene::chaos ? 1.0 : 0.25))
            tweakParams (scene == Scene::chaos ? rng.intIn (1, 12) : rng.intIn (1, 3));
        if (rng.chance (0.002))
            randomTransport();

        switch (scene)
        {
            case Scene::storm:
            {
                const int count = rng.intIn (0, 8);
                for (int k = 0; k < count; ++k)
                {
                    if (! held.empty() && rng.chance (0.45))
                        noteOff (at(), held[(size_t) rng.intIn (0, (int) held.size() - 1)]);
                    else
                        noteOn (at(), randomNote(), randomVelocity());
                }
                break;
            }
            case Scene::chords:
            case Scene::chaos:
            case Scene::preset:
            case Scene::reprepare:
                if (t >= nextChord)
                {
                    const int pos = at();
                    releaseAll (pos);
                    const int root = rng.intIn (30, 80), notes = rng.intIn (1, 10); // up to 10: steals voices
                    for (int k = 0; k < notes; ++k)
                        noteOn (pos, std::min (127, root + rng.intIn (0, 24)), randomVelocity());
                    if (rng.chance (0.3))
                    {
                        sustain = ! sustain;
                        queueEvent (sustain ? Event::sustainOn : Event::sustainOff, at());
                    }
                    nextChord = t + rng.range (0.05, 1.5);
                }
                break;
            case Scene::unison:
                if (t >= nextChord) // overlapping legato line
                {
                    const int pos = at();
                    const int prev = held.empty() ? -1 : held.back();
                    noteOn (pos, randomNote(), randomVelocity());
                    if (prev >= 0 && rng.chance (0.8))
                        noteOff (std::min (n, pos + 1), prev);
                    nextChord = t + rng.range (0.02, 0.6);
                }
                break;
            case Scene::sweeps:
            {
                if (held.empty())
                    for (int k = 0; k < 4; ++k)
                        noteOn (0, rng.intIn (36, 84), 0.8f);
                const double ph = t * rng.range (0.2, 8.0);
                const int count = rng.intIn (1, 4);
                for (int k = 0; k < count; ++k)
                {
                    const int pos = at();
                    const double u = rng.uniform();
                    if (u < 0.4)
                        queueEvent (Event::pitchWheel, pos, 0, rng.chance (0.1) ? (rng.chance (0.5) ? -1.0f : 8191.0f / 8192.0f) : (float) std::sin (ph));
                    else if (u < 0.7)
                        queueEvent (Event::modWheel, pos, 0, (float) (0.5 + 0.5 * std::sin (ph * 1.3)));
                    else
                        queueEvent (Event::pressure, pos, 0, (float) rng.uniform());
                }
                break;
            }
            case Scene::tiny:
                if (rng.chance (0.05))
                    noteOn (0, randomNote(), randomVelocity());
                if (rng.chance (0.05) && ! held.empty())
                    noteOff (0, held.front());
                break;
            case Scene::controllers:
                if (rng.chance (0.02))
                {
                    const double u = rng.uniform();
                    const int pos = at();
                    if (u < 0.33)
                    {
                        queueEvent (Event::allSoundOff, pos);
                        held.clear();
                        sustain = false;
                    }
                    else if (u < 0.66)
                    {
                        queueEvent (Event::resetControllers, pos);
                        sustain = false;
                    }
                    else
                    {
                        queueEvent (Event::allNotesOff, pos);
                        held.clear();
                        sustain = false;
                    }
                }
                else if (rng.chance (0.1))
                    noteOn (at(), randomNote(), randomVelocity());
                else if (rng.chance (0.1) && ! held.empty())
                    noteOff (at(), held.front());
                break;
            case Scene::count: break;
        }
        renderBlock (n);
    }

    // ------------------------------------------------------------ probe
    /** Renders until pred() holds or `seconds` pass; returns the time taken, or -1. */
    template <typename Pred>
    double renderUntil (double seconds, Pred pred, bool quiet)
    {
        const double start = t;
        while (! res.failed)
        {
            if (pred())
                return t - start;
            if (t - start > seconds)
                return -1.0;
            renderBlock (std::min (chain.maxBlock(), std::max (1, (int) (0.0029 * chain.sampleRate()))), quiet);
        }
        return -1.0;
    }

    bool silentNow() const noexcept { return lastPeak < kSilencePeak && lastPeakMaster < kSilencePeak; }

    void waitForSilence (const char* after)
    {
        // Silent for the last kSilenceWindowSeconds, judged block by block.
        double silentFor = 0.0, start = t;
        while (! res.failed)
        {
            if (silentFor >= kSilenceWindowSeconds)
            {
                res.maxSilenceWait = std::max (res.maxSilenceWait, t - start);
                return;
            }
            if (t - start > kSilenceSeconds)
            {
                fail ("silence", "output peak %g (master %g) still above %g %.0f s after %s with every voice idle",
                      (double) lastPeak, (double) lastPeakMaster, (double) kSilencePeak, kSilenceSeconds, after);
                return;
            }
            const double before = t;
            renderBlock (std::min (chain.maxBlock(), std::max (1, (int) (0.0029 * chain.sampleRate()))), true);
            silentFor = silentNow() ? silentFor + (t - before) : 0.0;
            if (chain.getEngine().activeVoiceCount() != 0)
            {
                fail ("stuck", "a voice became active during the silence wait after %s", after);
                return;
            }
        }
    }

    void probe()
    {
        ++res.probes;
        const auto& engine = chain.getEngine();
        // Known patch: the defaults, keeping the effect types, fx on/off and quality in use.
        auto v = state::defaults();
        for (const char* keep : { pid::fxOn, pid::fxAType, pid::fxBType, pid::oscQuality, pid::stereoMono })
            v[*state::indexOf (keep)] = chain.values[*state::indexOf (keep)];
        v[*state::indexOf (pid::aenvR)] = kProbeRelease;
        chain.values = v;
        sustain = false;
        held.clear();
        queueEvent (Event::resetControllers, 0);
        queueEvent (Event::allNotesOff, 0);

        // 1. Every voice drains after All Notes Off.
        double d = renderUntil (kFirstDrainSeconds, [&] { return engine.activeVoiceCount() == 0; }, true);
        if (d < 0)
            return fail ("stuck", "%d voice(s) still active %.0f s after All Notes Off", engine.activeVoiceCount(), kFirstDrainSeconds);
        waitForSilence ("All Notes Off");

        // 2. A chord on the known patch sounds.
        static constexpr int chord[] = { 48, 55, 60, 64, 67 };
        for (int note : chord)
            queueEvent (Event::noteOn, 0, note, 0.8f);
        renderUntil (0.1, [] { return false; }, false);
        lastSumSquares = 0;
        lastSamples = 0;
        renderUntil (0.2, [] { return false; }, false);
        const double rms = std::sqrt (lastSumSquares / std::max (1L, lastSamples));
        res.minProbeRms = std::min (res.minProbeRms, rms);
        if (! res.failed && (rms < kProbeMinRms || engine.activeVoiceCount() != 5))
            return fail ("dropout", "probe chord: output RMS %g (min %g), %d voices active (want 5)", rms, kProbeMinRms,
                         engine.activeVoiceCount());

        // 3. Released, the voices drain within the probe release.
        const bool stuckFault = opt.inject == Inject::stuck && t >= opt.injectAt;
        for (int note : chord)
            if (! (stuckFault && note == 60)) // fault: the note-off for one key is lost
                queueEvent (Event::noteOff, 0, note);
        d = renderUntil (kProbeDrainSeconds, [&] { return engine.activeVoiceCount() == 0; }, false);
        if (d < 0)
            return fail ("stuck", "%d voice(s) still active %.1f s after their notes were released (release about 0.25 s)",
                         engine.activeVoiceCount(), kProbeDrainSeconds);
        res.maxDrain = std::max (res.maxDrain, d);
        waitForSilence ("the probe chord's release");

        // 4. Every second probe: All Sound Off silences the voices at once.
        if (res.probes % 2 == 0 && ! res.failed)
        {
            for (int note : chord)
                queueEvent (Event::noteOn, 0, note, 0.8f);
            renderUntil (0.05, [] { return false; }, false);
            queueEvent (Event::allSoundOff, 0);
            renderBlock (1);
            if (engine.activeVoiceCount() != 0)
                return fail ("alloff", "%d voice(s) active right after All Sound Off", engine.activeVoiceCount());
            waitForSilence ("All Sound Off");
        }
    }

    Options opt;
    Rng rng;
    Summary res;
    Chain chain;
    double t = 0, nextProbe = 0, nextReport = 60.0, sceneEnd = 0, nextChord = 0;
    Scene scene = Scene::chords;
    int blockMode = 0, blockSize = 128, rateIndex = 1;
    std::array<double, kRates.size()> rateSamples {};
    std::array<Event, 256> queue {};
    int numQueued = 0;
    dsp::HostClock::Transport transport { true, 120.0, true, 0.0, true };
    std::vector<int> held = [] { std::vector<int> h; h.reserve (128); return h; }();
    bool sustain = false;
    double dcSum[2] {};
    long dcCount = 0;
    float lastPeak = 0, lastPeakMaster = 0;
    double lastSumSquares = 0;
    long lastSamples = 0;
    float injDc = 0;
};
} // namespace nocturne::soak
