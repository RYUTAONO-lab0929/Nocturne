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
// Checks (each has a name; Summary::check holds the first that tripped):
//   nonfinite  any NaN / Inf after the engine, the distortion, the effects, Master
//              Volume or the output stage, or in a voice's envelope level
//   bound      |x| above kStageBound before the output stage, or >= 1 after it
//   subnormal  a subnormal sample at any stage while flush-to-zero is on (as in
//              processBlock); counted, not failed, with --no-ftz
//   dc         |mean| of the output over a 10 s window above kDcLimit
//   dropout    a probe note (on each voice alone) or the probe chord does not sound
//   stuck      a voice still active long after its notes were released
//   alloff     a voice still active right after All Sound Off
//   headroom   the hot probe patch does not reach above full scale at Master Volume
//              (so the output stage's limit was not exercised)
//   silence    output not back below kSilencePeak within kSilenceSeconds once
//              every voice is idle (accumulating DC, self-oscillating tails)
// Probes: every probeEvery seconds the workload stops and loads a known patch (the
// parameter defaults, keeping the current effect types, fx on/off, oscillator
// quality and stereo/mono). Then: All Notes Off, the voices must drain and the
// output fall silent; six single notes, each held at amp sustain 0 so the next one
// takes the next voice, must each sound alone (every voice checked); a six-note
// chord must sound and drain when released; the same chord must stop at once on
// All Sound Off; a hot patch must drive Master Volume's output above 1 while the
// output stage keeps it below 1 (check `headroom`).
//
// Per-block CPU time (thread CPU and wall clock vs the block's real-time duration)
// is recorded for information only: offline on a shared machine it is not a
// pass/fail criterion.
//
// Fault injection (Options::inject, test-only, never in src/dsp) proves the checks
// can fail: the ctest stress.soak_detects_* tests (CMakeLists.txt) run each fault
// with --expect and require the matching check to trip.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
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
#include "dsp/sequencing/Arpeggiator.h"
#include "dsp/sequencing/HostClock.h"
#include "dsp/sequencing/SequenceExchange.h"
#include "dsp/sequencing/Sequencer.h"
#include "dsp/voices/SynthEngine.h"
#include "midi/LiveParams.h"
#include "midi/ParamMailbox.h"
#include "midi/ParamReceiver.h"
#include "midi/SeqTransport.h"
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
/** How long the hot probe patch's Master Volume peak is measured (after 50 ms). */
inline constexpr double kHotSeconds = 1.0;
/** Before the probe patch's release applies, a voice may still be releasing with a
    20 s release (2 x 20 s to -80 dB). */
inline constexpr double kFirstDrainSeconds = 45.0;
/** Probe amp decay with sustain 0 (panel 0-127; about 0.15 s) for the one-voice-at-a-time check. */
inline constexpr float kProbeVoiceDecay = 68.0f;
/** Probe notes and the chord must reach this RMS (-60 dBFS) at the output. */
inline constexpr double kProbeMinRms = 1.0e-3;

inline constexpr std::array<double, 6> kRates { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 };
inline constexpr std::array<int, 12> kMaxBlocks { 1, 7, 32, 64, 128, 128, 256, 333, 512, 1024, 2048, 4096 };
inline constexpr std::array<int, 10> kOddBlocks { 1, 2, 3, 5, 17, 31, 63, 127, 129, 1001 };

enum class Inject { none, nan, stuck, dc, offset, blowup, subnormal, alloff, dropout, cold, warm };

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
        case Inject::subnormal: return "subnormal";
        case Inject::alloff: return "alloff";
        case Inject::dropout: return "dropout";
        case Inject::cold: return "cold";
        case Inject::warm: return "warm";
    }
    return "?";
}

inline bool parseInject (const char* s, Inject& out) noexcept
{
    for (auto i : { Inject::none, Inject::nan, Inject::stuck, Inject::dc, Inject::offset, Inject::blowup, Inject::subnormal, Inject::alloff, Inject::dropout, Inject::cold, Inject::warm })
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

// ---------------------------------------------------------------- stream domain
/** The parameters the soak's main random streams draw from (#261): the
    parameter count when the equivalence test's per-path floors were last
    measured (docs/perf/SOAK.md). Parameters appended after them get their
    random values, host writes and MIDI from a separate, independently seeded
    stream, so appending one consumes nothing from the main stream and leaves
    every per-seed count as it was. Raising this moves every count: the floors
    must then be re-measured, which is the owner's call. */
inline constexpr std::size_t kStreamParamCount = 104;
static_assert (state::kParamCount >= kStreamParamCount,
               "a parameter was removed: the soak streams change, re-measure the floors (#261)");

/** Indices a random stream picks from, in order. */
template <std::size_t N>
struct IndexSet
{
    std::array<std::uint16_t, N> items {};
    int size = 0;

    bool empty() const noexcept { return size == 0; }
    /** One of them, drawn from r (one intIn over 0..size-1). Not when empty. */
    std::size_t draw (Rng& r) const noexcept { return items[(std::size_t) r.intIn (0, size - 1)]; }
};

/** The parameters, parameter CC rows (midi::kCcMap) and NRPN rows (kNrpnMap)
    of one stream: those whose parameter index `in` accepts, in schema / map
    order. For every parameter this is 0..N-1 throughout, so a draw is the same
    intIn over the whole schema or map as before #261. */
struct StreamDomain
{
    IndexSet<state::kParamCount> params;
    IndexSet<std::size (midi::kCcMap)> cc;
    IndexSet<std::size (midi::kNrpnMap)> nrpn;
};

template <typename In>
StreamDomain streamDomain (In in) noexcept
{
    StreamDomain s;
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        if (in (i))
            s.params.items[(std::size_t) s.params.size++] = (std::uint16_t) i;
    auto rows = [&] (const auto& map, auto& set) {
        for (std::size_t r = 0; r < std::size (map); ++r)
            if (in ((std::size_t) midi::paramIndex (map[r].paramId)))
                set.items[(std::size_t) set.size++] = (std::uint16_t) r;
    };
    rows (midi::kCcMap, s.cc);
    rows (midi::kNrpnMap, s.nrpn);
    return s;
}

// ---------------------------------------------------------------- chain
struct Event
{
    // controller: a CC the processor passes to the CC / NRPN receiver (not 1,
    // 64, 120, 121, 123), or CC 7 / 74, which it gives the engine (#193);
    // note = controller number, value = 7-bit data.
    // midiStart / midiContinue / midiStop: system real-time messages (#205).
    enum Kind { noteOn, noteOff, sustainOn, sustainOff, allSoundOff, resetControllers, allNotesOff, pitchWheel, modWheel, pressure, controller,
                midiStart, midiContinue, midiStop };
    int pos = 0; // sample offset in the block
    Kind kind = noteOn;
    int note = 0;
    float value = 0.0f;
    int channel = 1; // MIDI channel (controller, resetControllers)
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
    for the APVTS (Chord Learn capture is message-thread bookkeeping and is left out).
    Received CC / NRPN values (NOC-MIDI-001) go through the plug-in's own
    src/midi pieces: ParamReceiver -> LiveParams (what the engine plays) ->
    ParamMailbox. `values` is the host side; deliverMidi() stands in for the
    message timer that writes received values to the host, loadState() for a
    state restore.
    tests/integration/test_soak_equivalence.cpp requires its output to be
    bit-identical to the processor's; keep it in step with PluginProcessor.cpp. */
class Chain
{
public:
    state::ParamValues values = state::defaults(); // the host parameters (APVTS)

    Chain() noexcept
    {
        for (std::size_t i = 0; i < state::kParamCount; ++i)
        {
            host[i].store (values[i]);
            live.bind (i, &host[i]);
        }
    }

    /** The message timer's job (NocturneProcessor::applyMidiParameterChanges):
        received values become host values, as the APVTS stores them
        (hostValueAfterWrite). Returns how many. */
    int deliverMidi() noexcept
    {
        return mailbox.take ([this] (std::size_t i, float v) { values[i] = hostValueAfterWrite (i, v, values[i]); });
    }

    /** The APVTS raw value of parameter i after applyMidiParameterChanges writes
        v over `old`: prm->setValueNotifyingHost (prm->convertTo0to1 (v)), step by
        step as JUCE 9 does it, in float (RangedAudioParameter::convertTo0to1 /
        convertFrom0to1 on the parameter's NormalisableRange, see Parameters.cpp):
        - AudioParameterFloat / Choice: setValue denormalises, then the APVTS
          ParameterAdapter re-reads getValue() (normalised again) and denormalises
          that, so the value takes the round trip twice. For a continuous range
          this can move it an ulp or so from v (an exact copy would not be
          bit-identical); stepped and choice values snap back to the integer.
          (With today's ranges, all starting at 0, the second trip changes
          nothing: checked over every float in each range. It is kept so the
          copy stays literal if a range ever changes.)
        - AudioParameterBool: setValue keeps the normalised value; one round trip.
        - The adapter keeps `old` when the new value is approximatelyEqual to it.
          Exception: JUCE's ParameterAdapter::listenersNeedCalling starts true, so
          the first change it sees after construction skips this rule and always
          stores the new value. Not modelled: both test cases write every
          parameter before the first write they compare, so they never reach it.
          In the plug-in it only matters when a parameter's first change after
          the processor is constructed is a received value within FLT_EPSILON
          (relative) of the default.
        Mirrors JUCE 9.0.7 (external/JUCE): juce_RangedAudioParameter,
        juce_NormalisableRange and the ParameterAdapter in
        juce_AudioProcessorValueTreeState.cpp.
        Not modelled: NormalisableRange skew and symmetricSkew (the round trip
        above is the linear one; every range in Parameters.cpp is linear today),
        nor custom convertFrom0To1 / convertTo0To1 / snapToLegalValue functions.
        The guard is the test case "Soak rig host write equals the APVTS after
        applyMidiParameterChanges", which compares this function with the real
        parameters for every parameter: a skewed range, or a JUCE update that
        changes any of the above, fails it until this copy follows.
        test_soak_equivalence compares the result with the processor's APVTS bit
        for bit after every delivery. */
    static float hostValueAfterWrite (std::size_t i, float v, float old) noexcept
    {
        const auto& p = state::kParams[i];
        const auto kind = p.kind;
        const bool choice = kind == state::Kind::choice, toggle = kind == state::Kind::toggle;
        const float s = choice || toggle ? 0.0f : p.min, e = toggle ? 1.0f : p.max;
        const float interval = kind == state::Kind::continuous ? 0.0f : 1.0f; // Bool: { 0, 1, 1 }
        auto limit = [] (float lo, float hi, float x) { return x < lo ? lo : (hi < x ? hi : x); }; // jlimit
        auto snap = [&] (float x) {                                                                // snapToLegalValue
            if (choice)
                return std::nearbyint (limit (s, e, x)); // roundToInt (round half to even)
            if (interval > 0.0f)
                x = s + interval * std::floor ((x - s) / interval + 0.5f);
            return (x <= s || e <= s) ? s : (x >= e ? e : x);
        };
        auto to01 = [&] (float x) {
            x = snap (x);
            return choice ? limit (0.0f, 1.0f, limit (0.0f, 1.0f, x / e)) : limit (0.0f, 1.0f, (x - s) / (e - s));
        };
        auto from01 = [&] (float x) {
            x = limit (0.0f, 1.0f, limit (0.0f, 1.0f, x));
            return snap (choice ? limit (0.0f, e, x * e) : s + (e - s) * x);
        };
        const float h = toggle ? from01 (to01 (v)) : from01 (to01 (from01 (to01 (v))));
        // approximatelyEqual (old, h): absolute FLT_MIN, relative FLT_EPSILON.
        if (! (std::isfinite (old) && std::isfinite (h)))
            return old == h ? old : h;
        const float diff = std::abs (old - h);
        const bool same = diff <= std::numeric_limits<float>::min()
                          || diff <= std::numeric_limits<float>::epsilon() * std::max (std::abs (old), std::abs (h));
        return same ? old : h;
    }

    /** NocturneProcessor::setStateInformation: new host values that win over
        any received value, pending or not. */
    void loadState (const state::ParamValues& v, const dsp::SeqPattern& sequence = {}) noexcept
    {
        loadSequence (sequence); // a state restore carries its sequence (empty before version 3)
        mailbox.clear();
        values = v;
        live.requestFullSync();
    }

    float liveValue (std::size_t i) const noexcept { return live.value (i); }
    /** True while a received value of parameter i waits for deliverMidi(). */
    bool pending (std::size_t i) const noexcept { return mailbox.isPending (i); }

    /** NocturneProcessor::setSequence: handed to the audio path at the next block start. */
    void loadSequence (const dsp::SeqPattern& p) noexcept { seqStore.set (p); }
    /** NocturneProcessor::getSequence: the loaded sequence, or what recording made of it. */
    const dsp::SeqPattern& sequence() noexcept { return seqStore.get(); }
    const dsp::Sequencer& sequencer() const noexcept { return seq; }

    void prepare (double sampleRate, int maxBlock, bool monoBus)
    {
        sr = sampleRate;
        mono = monoBus;
        maxBlockSize = std::max (1, maxBlock);
        left.assign ((size_t) maxBlockSize, 0.0f);
        right.assign ((size_t) maxBlockSize, 0.0f);
        engine.prepare (sampleRate, maxBlockSize);
        engine.setApplyMasterVolume (false);
        syncHost();
        engine.setParams (read());
        masterVolume.prepare (sampleRate, engine.outputVolume());
        clock.prepare (sampleRate);
        seq.reset();
        arp.reset();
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
        syncHost(); // host changes since the last block reach the live values
        // The BPM parameter is the tempo while the host reports none (#202), as processBlock.
        clock.setInternalBpm (live.value (idx (pid::bpm)));
        clock.beginBlock (transport, n);
        pitchBendSemis = pitchWheel * pitchBendRange();
        engine.setParams (read());

        int blockLowest = engine.lowestHeldNote();
        auto noteLowest = [&blockLowest] (int note) {
            if (note >= 0 && (blockLowest < 0 || note < blockLowest))
                blockLowest = note;
        };
        // The sequencer and the arpeggiator in front of the engine, their ticks
        // between the events (NOC-SEQ-001, NOC-SEQ-002).
        Sink sink { engine };
        if (const auto* loaded = seqStore.receive())
            seq.setPattern (loaded->pattern, sink);
        auto ss = seqSettings();
        seq.beginBlock (clock, ss, sink);
        arp.beginBlock (clock, dsp::arpWithSequencer (arpSettings(), ss), sink);
        int pos = 0;
        auto nextTick = [&] { return std::min (seq.nextTickOffset(), arp.nextTickOffset()); };
        auto renderTo = [&] (int target) {
            for (int t = nextTick(); t < target; t = nextTick())
            {
                if (t > pos)
                {
                    engine.setTransport (clock.ppqAt (pos), clock.ppqPerSample());
                    engine.render (l + pos, r + pos, t - pos);
                    pos = t;
                }
                if (seq.nextTickOffset() == t)
                    seq.processTick (sink);
                else
                    arp.processTick (sink);
                noteLowest (engine.lowestHeldNote());
            }
            if (target > pos)
            {
                engine.setTransport (clock.ppqAt (pos), clock.ppqPerSample());
                engine.render (l + pos, r + pos, target - pos);
                pos = target;
            }
        };
        for (int e = 0; e < numEvents; ++e)
        {
            renderTo (std::clamp (events[e].pos, 0, n));
            handle (events[e], pos, sink);
            noteLowest (engine.lowestHeldNote());
            engine.setParams (read());
            ss = seqSettings();
            seq.setSettings (ss, pos, sink);
            arp.setSettings (dsp::arpWithSequencer (arpSettings(), ss), pos, sink);
        }
        renderTo (n);
        if (seq.takeRecordedChange())
            seqStore.publish (seq.pattern());
        tap.stage (stEngine, l, r, n);

        distortion.setAmount (distortionAmount());
        distortion.process (l, r, n);
        tap.stage (stDistortion, l, r, n);
        applyEffects(); // after the events: the values standing at the block's end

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

        masterVolume.setTarget (engine.outputVolume()); // Master Volume x CC 7 (#193)
        masterVolume.process (l, r, n);
        tap.stage (stMaster, l, r, n);

        dsp::OutputStage::process (l, n);
        if (r != l)
            dsp::OutputStage::process (r, n);
        tap.stage (stOutput, l, r, n);
    }

    /** The last block's output (right == left on a mono bus). */
    const float* outLeft() const noexcept { return left.data(); }
    const float* outRight() const noexcept { return mono ? left.data() : right.data(); }
    const dsp::SynthEngine& getEngine() const noexcept { return engine; }
    /** The clock's tempo in the last block (host tempo, or the bpm parameter without one, #202). */
    double clockBpm() const noexcept { return clock.getBpm(); }
    double sampleRate() const noexcept { return sr; }
    int maxBlock() const noexcept { return maxBlockSize; }
    bool isMono() const noexcept { return mono; }

private:
    state::ParamValues liveValues() const noexcept
    {
        state::ParamValues v {};
        for (std::size_t i = 0; i < state::kParamCount; ++i)
            v[i] = live.value (i);
        return v;
    }
    dsp::SynthParams read() const noexcept { return hw::toSynthParams (state::toHardwareValues (liveValues()), pitchBendSemis); }
    float pitchBendRange() const noexcept { return hw::pitchBendRange (live.value (idx (pid::pbendRange))); }
    float distortionAmount() const noexcept { return hw::distortionAmount (live.value (idx (pid::distortion))); }

    void syncHost() noexcept
    {
        for (std::size_t i = 0; i < state::kParamCount; ++i)
            host[i].store (values[i], std::memory_order_relaxed);
        live.sync ([this] (std::size_t i) { return mailbox.isPending (i); });
    }
    static std::size_t idx (const char* id) noexcept { return *state::indexOf (id); }

    void applyEffects() noexcept
    {
        const auto h = state::toHardwareValues (liveValues());
        effects.setSlot (0, hw::toFxSlot (h.fxA));
        effects.setSlot (1, hw::toFxSlot (h.fxB));
        effects.setEnabled (h.fxOn);
    }

    /** NocturneProcessor::EngineSink: the arpeggiator's notes take the engine's own note path. */
    struct Sink
    {
        dsp::SynthEngine& engine;
        void noteOn (int note, float velocity) noexcept { engine.noteOn (note, velocity); }
        void noteOff (int note) noexcept { engine.noteOff (note); }
        void sustain (bool down) noexcept { engine.setSustain (down); }
    };
    dsp::ArpSettings arpSettings() const noexcept { return hw::toArpSettings (state::toHardwareValues (liveValues())); }
    dsp::SeqSettings seqSettings() const noexcept { return hw::toSeqSettings (state::toHardwareValues (liveValues())); }

    void handle (const Event& e, int pos, Sink& sink) noexcept
    {
        switch (e.kind)
        {
            case Event::noteOn:
                if (e.value > 0.0f)
                {
                    if (! seq.keyOn (e.note, e.value))
                        arp.keyOn (e.note, e.value, pos, sink);
                }
                else if (! seq.keyOff (e.note))
                    arp.keyOff (e.note, sink); // MIDI note-on with velocity 0
                break;
            case Event::noteOff:
                if (! seq.keyOff (e.note))
                    arp.keyOff (e.note, sink);
                break;
            case Event::sustainOn: arp.setPedal (true, sink); break;
            case Event::sustainOff: arp.setPedal (false, sink); break;
            case Event::allNotesOff:
                seq.allNotesOff (sink);
                arp.clearKeys (sink);
                engine.allNotesOff();
                break;
            case Event::allSoundOff:
                seq.allNotesOff (sink);
                arp.clearKeys (sink);
                engine.allSoundOff();
                arp.setPedal (false, sink); // the panic message lifts the pedal (#200); CC 123 does not (#250)
                break;
            case Event::pitchWheel:
                pitchWheel = e.value;
                pitchBendSemis = pitchWheel * pitchBendRange();
                break;
            case Event::resetControllers:
                engine.resetControllers();
                arp.setPedal (false, sink);
                pitchWheel = 0.0f;
                pitchBendSemis = 0.0f;
                receiver.resetChannel (e.channel); // NRPN selection to null
                break;
            case Event::controller:
            {
                midi::ParamChange change;
                auto current = [this] (int i) { return live.value ((std::size_t) i); };
                // CC 7 volume and CC 74 brightness to the engine, as handleMidi (#193).
                if (e.note == midi::kVolumeCc || e.note == midi::kBrightnessCc)
                {
                    if (e.note == midi::kVolumeCc)
                        engine.setMidiVolume (e.value / 127.0f);
                    else
                        engine.setBrightness (e.value);
                    break;
                }
                // Sequence data (169, 256-1023) to the sequencer, as handleMidi
                // (#205); BPM (167) is a parameter since #202.
                auto dataNrpn = [this] (int number, int value) noexcept { midi::applyDataNrpn (seq, number, value); };
                if (receiver.controller (e.channel, e.note, (int) e.value, current, change, dataNrpn))
                {
                    live.set ((std::size_t) change.index, change.value);
                    mailbox.post ((std::size_t) change.index, change.value);
                    pitchBendSemis = pitchWheel * pitchBendRange();
                }
                break;
            }
            case Event::midiStart:
            case Event::midiContinue:
            case Event::midiStop:
            {
                // MIDI Start / Continue / Stop press Play (#205), as handleMidi.
                const auto r = e.kind == Event::midiStart      ? midi::Realtime::start
                               : e.kind == Event::midiContinue ? midi::Realtime::continuePlay
                                                               : midi::Realtime::stop;
                midi::ParamChange change;
                if (midi::applyRealtime (r, live.value ((std::size_t) midi::kSeqOnParam) >= 0.5f, seq, pos, sink, change))
                {
                    live.set ((std::size_t) change.index, change.value);
                    mailbox.post ((std::size_t) change.index, change.value);
                }
                break;
            }
            case Event::modWheel: engine.setModWheel (e.value); break;
            case Event::pressure: engine.setPressure (e.value); break;
        }
    }

    double sr = 48000.0;
    int maxBlockSize = 128;
    bool mono = false;
    float pitchWheel = 0.0f, pitchBendSemis = 0.0f;
    std::array<std::atomic<float>, state::kParamCount> host {}; // `values` as the APVTS raw atomics
    midi::LiveParams<state::kParamCount> live;
    midi::ParamMailbox<state::kParamCount> mailbox;
    midi::ParamReceiver receiver;
    dsp::SynthEngine engine;
    dsp::fx::Distortion distortion;
    dsp::fx::EffectsChain effects;
    dsp::MasterVolume masterVolume;
    dsp::HostClock clock;
    dsp::Sequencer seq;
    dsp::Arpeggiator arp;
    dsp::SequenceStore seqStore;
    std::vector<float> left, right, fxMonoScratch;
};

// ---------------------------------------------------------------- results
/** Fixed-size histogram of per-block time / real time (no allocation while running):
    bins of 0.002 up to 16; anything above counts in the top bin (max is kept separately). */
class RatioHistogram
{
public:
    static constexpr double kStep = 0.002;
    static constexpr int kBins = 8000;
    void add (double r) noexcept
    {
        const int b = r <= 0.0 ? 0 : (int) std::min ((double) kBins - 1, r / kStep);
        ++bins[(size_t) b];
        ++count;
        maxSeen = std::max (maxSeen, r);
    }
    /** Upper edge of the bin holding the q-quantile (q = 1: the exact maximum). */
    double percentile (double q) const noexcept
    {
        if (count == 0)
            return 0.0;
        if (q >= 1.0)
            return maxSeen;
        const auto want = (long long) std::ceil (q * (double) count);
        long long seen = 0;
        for (int b = 0; b < kBins; ++b)
            if ((seen += bins[(size_t) b]) >= want)
                return std::min (maxSeen, (b + 1) * kStep);
        return maxSeen;
    }

private:
    std::array<long long, kBins> bins {};
    long long count = 0;
    double maxSeen = 0.0;
};

struct Timing
{
    RatioHistogram cpuRatio, wallRatio; // blocks of >= 32 samples, as hosts use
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
    double minHotPeak = 1e9; // Master Volume peak of the hot probe patch
    double wallSeconds = 0;
    Timing timing;
};


// ---------------------------------------------------------------- soak
class Soak : private StageTap
{
public:
    explicit Soak (const Options& o) : opt (o), rng (o.seed), sideRng (o.seed ^ 0x261a99e4d3ull) {}

    Summary run()
    {
        std::unique_ptr<bench::ScopedFlushToZero> ftz;
        if (opt.ftz)
            ftz = std::make_unique<bench::ScopedFlushToZero>();
        const auto wall0 = std::chrono::steady_clock::now();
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
        for (int i = 1; i < numQueued; ++i) // stable insertion sort by position (a handful of events)
            for (int j = i; j > 0 && queue[(size_t) j - 1].pos > queue[(size_t) j].pos; --j)
                std::swap (queue[(size_t) j - 1], queue[(size_t) j]);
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
            tm.cpuRatio.add (cpu / budget);
            tm.wallRatio.add (wall / budget);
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
        if (t >= nextDelivery) // the plug-in's message timer, about 30 times a second
        {
            chain.deliverMidi();
            nextDelivery = t + 1.0 / 30.0;
        }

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
        if (st == stEngine && opt.inject == Inject::dropout && t >= opt.injectAt) // a dead engine
            for (int i = 0; i < n; ++i)
                l[i] = r[i] = 0.0f;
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
                // By bit pattern: with flush-to-zero on, a float compare would read a
                // subnormal as 0.
                uint32_t bits;
                std::memcpy (&bits, &v, sizeof bits);
                if ((bits & 0x7F800000u) == 0 && (bits & 0x007FFFFFu) != 0)
                {
                    ++res.subnormals;
                    if (opt.ftz)
                        fail ("subnormal", "%s output: subnormal sample (bits 0x%08x) with flush-to-zero on", stageName (st),
                              (unsigned) bits);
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
        {
            lastPeakMaster = peak;
            hotPeak = std::max (hotPeak, peak);
        }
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
            case Inject::subnormal: // one subnormal sample, written by bit pattern (no FP arithmetic)
            {
                const uint32_t bits = 0x00000123u;
                std::memcpy (&l[n / 2], &bits, sizeof bits);
                break;
            }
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
            case Inject::stuck:
            case Inject::alloff:
            case Inject::dropout:
            case Inject::cold:
            case Inject::warm: break;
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

    /** Received parameter MIDI (NOC-MIDI-001): a documented parameter CC, a
        full 14-bit NRPN (99, 98, 6, 38; values up to past the range, so the
        clamp runs), a data step (96 / 97), or a stray data byte. */
    void parameterMidi (int pos) noexcept
    {
        auto cc = [&] (int number, int v) { queueEvent (Event::controller, pos, number, (float) std::clamp (v, 0, 127)); };
        const double u = rng.uniform();
        if (u < 0.4)
        {
            const auto& m = midi::kCcMap[mainDomain.cc.draw (rng)];
            cc (m.cc, rng.intIn (0, 127));
        }
        else if (u < 0.8)
        {
            const auto& m = midi::kNrpnMap[mainDomain.nrpn.draw (rng)];
            const int max = (int) state::kParams[(size_t) midi::paramIndex (m.paramId)].max;
            const int v = rng.chance (0.1) ? rng.intIn (0, 16383) : rng.intIn (0, max);
            cc (99, m.number >> 7);
            cc (98, m.number & 127);
            cc (6, v >> 7);
            cc (38, v & 127);
        }
        else if (u < 0.95)
            cc (rng.chance (0.5) ? 96 : 97, 0);
        else
            cc (38, rng.intIn (0, 127)); // data entry on whatever is (or is not) selected
        // Appended parameters' CCs and NRPNs (#261), from the side stream, on
        // channels 2-16: the main stream's messages are all on channel 1, and
        // each channel keeps its own NRPN selection, so its data steps and
        // stray data bytes act as before. Only while the queue has room to
        // spare, so no main-stream event is dropped for them.
        if ((! sideDomain.cc.empty() || ! sideDomain.nrpn.empty()) && sideRng.chance (0.2)
            && numQueued + 4 <= (int) queue.size() / 2)
        {
            const int ch = sideRng.intIn (2, 16);
            auto sideCc = [&] (int number, int v) {
                queue[(size_t) numQueued++] = Event { pos, Event::controller, number, (float) std::clamp (v, 0, 127), ch };
            };
            if (sideDomain.nrpn.empty() || (! sideDomain.cc.empty() && sideRng.chance (0.4)))
                sideCc (midi::kCcMap[sideDomain.cc.draw (sideRng)].cc, sideRng.intIn (0, 127));
            else
            {
                const auto& m = midi::kNrpnMap[sideDomain.nrpn.draw (sideRng)];
                const int max = (int) state::kParams[(size_t) midi::paramIndex (m.paramId)].max;
                const int v = sideRng.chance (0.2) ? sideRng.intIn (0, 16383) : sideRng.intIn (0, max); // past the range: the clamp
                sideCc (99, m.number >> 7);
                sideCc (98, m.number & 127);
                sideCc (6, v >> 7);
                sideCc (38, v & 127);
            }
        }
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
    float randomValue (std::size_t i, Rng& r) noexcept
    {
        const auto& p = state::kParams[i];
        if (p.kind == state::Kind::toggle)
            return r.chance (0.5) ? 1.0f : 0.0f;
        if (p.kind != state::Kind::continuous)
            return (float) r.intIn ((int) p.min, (int) p.max);
        const double u = r.uniform();
        if (u < 0.15)
            return p.min;
        if (u < 0.30)
            return p.max;
        return (float) r.range (p.min, p.max);
    }

    void setParam (std::size_t i, float v) noexcept
    {
        chain.values[i] = v;
        ++res.paramChanges;
    }

    void randomizeAll() noexcept
    {
        for (std::size_t i = 0; i < state::kParamCount; ++i) // appended ones from the side stream (#261)
            setParam (i, randomValue (i, i < kStreamParamCount ? rng : sideRng));
        // Keep some patches loud enough to matter: often switch an oscillator up.
        if (rng.chance (0.7))
            setParam (*state::indexOf (pid::osc1Level), (float) rng.range (60, 127));
        if (rng.chance (0.5))
            setParam (*state::indexOf (pid::masterVolume), (float) rng.range (0.5, 1.0));
    }

    /** A random step sequence: 1-64 steps of 1-6 notes, rests and ties. */
    dsp::SeqPattern randomSequence() noexcept
    {
        dsp::SeqPattern p;
        p.length = rng.intIn (1, dsp::kSeqMaxSteps);
        for (int i = 0; i < p.length; ++i)
        {
            const int k = rng.intIn (0, 9);
            if (k < 2)
                p.steps[(size_t) i] = dsp::SeqStep::makeTie();
            else if (k < 4)
                p.steps[(size_t) i] = dsp::SeqStep::makeRest();
            else
                for (int n = rng.intIn (1, dsp::kSeqMaxNotes); n > 0; --n)
                    p.steps[(size_t) i].addNote (rng.intIn (24, 96), rng.intIn (1, 127));
        }
        return p;
    }

    void tweakParams (int count) noexcept
    {
        for (int k = 0; k < count; ++k)
        {
            const auto i = mainDomain.params.draw (rng);
            if (state::kParams[i].automatable) // hosts cannot automate the others; presets still set them
                setParam (i, randomValue (i, rng));
        }
        // Appended parameters (#261) from the side stream, so the draws above stay as measured.
        if (! sideDomain.params.empty() && sideRng.chance (0.25))
        {
            const auto i = sideDomain.params.draw (sideRng);
            if (state::kParams[i].automatable)
                setParam (i, randomValue (i, sideRng));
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
            case Scene::preset:
                randomizeAll();
                if (rng.chance (0.5))
                    chain.loadSequence (randomSequence()); // a program with a sequence (#49)
                break;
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
                else if (rng.chance (0.1))
                    parameterMidi (at());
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

    static std::size_t idx (const char* id) noexcept { return *state::indexOf (id); }

    /** Renders `seconds` and returns the RMS of the output's left channel over it. */
    double measureRms (double seconds)
    {
        lastSumSquares = 0;
        lastSamples = 0;
        renderUntil (seconds, [] { return false; }, false);
        return std::sqrt (lastSumSquares / (double) std::max (1L, lastSamples));
    }

    /** Releases the notes, then requires every voice to drain and the output to fall silent. */
    void releaseAndDrain (std::initializer_list<int> notes, int skipNote, const char* what)
    {
        const auto& engine = chain.getEngine();
        for (int note : notes)
            if (note != skipNote)
                queueEvent (Event::noteOff, 0, note);
        const double d = renderUntil (kProbeDrainSeconds, [&] { return engine.activeVoiceCount() == 0; }, false);
        if (d < 0)
            return fail ("stuck", "%d voice(s) still active %.1f s after %s was released (release about 0.25 s)",
                         engine.activeVoiceCount(), kProbeDrainSeconds, what);
        res.maxDrain = std::max (res.maxDrain, d);
        waitForSilence (what);
    }

    void probe()
    {
        ++res.probes;
        const auto& engine = chain.getEngine();
        // Known patch: the defaults, keeping the effect types, fx on/off and quality in use.
        auto v = state::defaults();
        for (const char* keep : { pid::fxOn, pid::fxAType, pid::fxBType, pid::oscQuality, pid::stereoMono })
            v[idx (keep)] = chain.values[idx (keep)];
        v[idx (pid::aenvR)] = kProbeRelease;
        chain.loadState (v); // like a state restore: wins over received CC / NRPN values
        sustain = false;
        held.clear();
        queueEvent (Event::resetControllers, 0);
        queueEvent (Event::allNotesOff, 0);

        // 1. Every voice drains after All Notes Off.
        double d = renderUntil (kFirstDrainSeconds, [&] { return engine.activeVoiceCount() == 0; }, true);
        if (d < 0)
            return fail ("stuck", "%d voice(s) still active %.0f s after All Notes Off", engine.activeVoiceCount(), kFirstDrainSeconds);
        waitForSilence ("All Notes Off");

        // 2. Every voice sounds on its own. Amp sustain 0: a held note decays to level 0
        //    and keeps its voice busy but silent, so the next note takes the next free
        //    voice and is heard alone. A dead voice (silent, or stuck at 0) fails here.
        chain.values[idx (pid::aenvS)] = 0.0f;
        chain.values[idx (pid::aenvD)] = kProbeVoiceDecay;
        chain.values[idx (pid::fxOn)] = 0.0f; // no effect tail of the previous note in the measurement
        static constexpr int single[] = { 50, 53, 57, 62, 65, 69 };
        unsigned covered = 0;
        for (int note : single)
        {
            queueEvent (Event::noteOn, 0, note, 0.8f);
            renderBlock (1);
            int voice = -1;
            for (int k = 0; k < dsp::SynthEngine::kNumVoices; ++k)
                if (engine.getVoice (k).isGateOn() && engine.getVoice (k).getNote() == note)
                    voice = k;
            renderUntil (0.01, [] { return false; }, false); // attack
            const double rms = measureRms (0.03);
            res.minProbeRms = std::min (res.minProbeRms, rms);
            if (res.failed)
                return;
            if (voice < 0 || rms < kProbeMinRms)
                return fail ("dropout", "probe note %d alone on voice %d: output RMS %g (min %g)", note, voice, rms, kProbeMinRms);
            covered |= 1u << voice;
            const auto& vc = engine.getVoice (voice);
            if (renderUntil (2.0, [&] { return vc.getAmpLevel() == 0.0f; }, false) < 0)
                return fail ("stuck", "voice %d did not decay to its sustain level 0 within 2 s", voice);
        }
        if (covered != (1u << dsp::SynthEngine::kNumVoices) - 1)
            return fail ("dropout", "single probe notes reached only voices 0x%x of 0x3f", covered);
        queueEvent (Event::allNotesOff, 0);
        if (renderUntil (kProbeDrainSeconds, [&] { return engine.activeVoiceCount() == 0; }, false) < 0)
            return fail ("stuck", "%d voice(s) still active after the single probe notes", engine.activeVoiceCount());
        chain.values[idx (pid::aenvS)] = v[idx (pid::aenvS)];
        chain.values[idx (pid::aenvD)] = v[idx (pid::aenvD)];
        chain.values[idx (pid::fxOn)] = v[idx (pid::fxOn)];
        waitForSilence ("the single probe notes");

        // 3. A six-note chord sounds on all six voices, then drains when released.
        static constexpr int chord[] = { 48, 55, 60, 64, 67, 71 };
        for (int note : chord)
            queueEvent (Event::noteOn, 0, note, 0.8f);
        renderUntil (0.1, [] { return false; }, false);
        const double rms = measureRms (0.2);
        res.minProbeRms = std::min (res.minProbeRms, rms);
        if (! res.failed && (rms < kProbeMinRms || engine.activeVoiceCount() != 6))
            return fail ("dropout", "probe chord: output RMS %g (min %g), %d voices active (want 6)", rms, kProbeMinRms,
                         engine.activeVoiceCount());
        const bool stuckFault = opt.inject == Inject::stuck && t >= opt.injectAt;
        releaseAndDrain ({ 48, 55, 60, 64, 67, 71 }, stuckFault ? 60 : -1, "the probe chord"); // fault: one note-off lost
        if (res.failed)
            return;

        // 4. All Sound Off silences all six voices at once.
        for (int note : chord)
            queueEvent (Event::noteOn, 0, note, 0.8f);
        renderUntil (0.05, [] { return false; }, false);
        if (! (opt.inject == Inject::alloff && t >= opt.injectAt)) // fault: the CC 120 is lost
            queueEvent (Event::allSoundOff, 0);
        renderBlock (1);
        if (engine.activeVoiceCount() != 0)
            return fail ("alloff", "%d voice(s) active right after All Sound Off", engine.activeVoiceCount());
        waitForSilence ("All Sound Off");
        if (res.failed)
            return;

        // 5. Headroom: a hot patch drives Master Volume's output past full scale, and
        //    the output stage must still keep it below 1 (the bound check). The level
        //    above 1 is the noise ringing the filters at full resonance (the
        //    oscillators alone peak near 0.76), so the peak is random and lowest at
        //    176.4 / 192 kHz. The filter envelope at full positive amount and sustain,
        //    the HPF's resonance at full and a 1 s window (was 0.2 s) raised the
        //    lowest peak per 150 s run from 1.15-1.37 to 1.37-1.99 (six seeds); the
        //    lowest in a 10 minute run (seed 64) stayed 1.38 (#192, docs/perf/SOAK.md).
        const bool coldFault = opt.inject == Inject::cold && t >= opt.injectAt; // fault: the hot patch is lost
        if (! coldFault)
        {
            chain.values[idx (pid::osc1Level)] = 127.0f;
            chain.values[idx (pid::osc2Level)] = 127.0f;
            chain.values[idx (pid::subLevel)] = 127.0f;
            chain.values[idx (pid::noiseLevel)] = 127.0f;
            chain.values[idx (pid::lpfRes)] = 255.0f;
            chain.values[idx (pid::unisonOn)] = 1.0f;
            chain.values[idx (pid::unisonMode)] = 5.0f; // 6 voices
            chain.values[idx (pid::masterVolume)] = 1.0f;
            chain.values[idx (pid::lpfEnvAmt)] = 254.0f;
            chain.values[idx (pid::fenvS)] = 127.0f;
            chain.values[idx (pid::hpfRes)] = 255.0f;
        }
        if (opt.inject == Inject::warm && t >= opt.injectAt)
        {
            // Fault: a patch just below full scale, so a `headroom` limit set below 1
            // is caught, not only a missing patch. One voice, Osc 1 and its sub (phase
            // locked, so the peak does not depend on phases), no noise or resonance,
            // full distortion: Master Volume peaks 0.917-0.956 (107 probes, 13 seeds).
            chain.values[idx (pid::unisonOn)] = 0.0f;
            chain.values[idx (pid::osc2Level)] = 0.0f;
            chain.values[idx (pid::noiseLevel)] = 0.0f;
            chain.values[idx (pid::lpfRes)] = 0.0f;
            chain.values[idx (pid::hpfRes)] = 0.0f;
            chain.values[idx (pid::distortion)] = 127.0f;
        }
        chain.values[idx (pid::fxOn)] = 0.0f;
        queueEvent (Event::noteOn, 0, 48, 1.0f);
        renderUntil (0.05, [] { return false; }, false);
        hotPeak = 0.0f;
        renderUntil (kHotSeconds, [] { return false; }, false);
        res.minHotPeak = std::min (res.minHotPeak, (double) hotPeak);
        if (! res.failed && ! (hotPeak > 1.0f))
            return fail ("headroom", "hot probe patch: Master Volume output peak %g, expected above 1", (double) hotPeak);
        releaseAndDrain ({ 48 }, -1, "the hot probe note");
    }

    Options opt;
    Rng rng;
    Rng sideRng; // appended parameters only (#261): kStreamParamCount and later
    const StreamDomain mainDomain = streamDomain ([] (std::size_t i) { return i < kStreamParamCount; });
    const StreamDomain sideDomain = streamDomain ([] (std::size_t i) { return i >= kStreamParamCount; });
    Summary res;
    Chain chain;
    double t = 0, nextProbe = 0, nextReport = 60.0, sceneEnd = 0, nextChord = 0, nextDelivery = 0;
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
    float hotPeak = 0;
};
} // namespace nocturne::soak
