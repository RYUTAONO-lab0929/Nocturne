# DSP architecture

How Nocturne's sound engine is built, as of the code on `main`. It is an overview:
each block links to its detailed design note. Nothing here is a hardware
measurement; models are INFERRED unless a note says otherwise (evidence vocabulary in
[MASTER_PLAN.md](../MASTER_PLAN.md) §3). For what each control does, see the
[user manual](../manual/USER_MANUAL.md).

## 1. Layers

```
host (DAW) ──▶ src/plugin   NocturneProcessor: APVTS parameters, MIDI, host clock, state
                  │          ParameterSnapshot: atomics → hw::HardwareValues → SynthParams
                  ▼
              src/dsp       JUCE-free, allocation-free engine (header-only)
                  │            voices/   SynthEngine, Voice, ChordMemory, SynthParams
                  │            oscillators/ filters/ envelopes/ mixer/ modulation/ vintage/
                  │            effects/  Distortion, EffectsChain + 13 algorithms
                  │            output/   MasterVolume, OutputStage
                  │            params/   HardwareMapping (panel units → engine units)
                  │            sequencing/ HostClock      core/ DspMath (smoother, PRNG)
              src/state     ParameterSchema (one table of every parameter), StateFormat
              src/gui       editor, LookAndFeel, GoldKnob, PanelSections
```

`src/dsp` includes no JUCE header. The same engine is used by the plug-in, the unit
and regression tests, the offline renderer (`tools/rendering/nocturne_render`) and the
benchmark (`tools/benchmarking/nocturne_bench`).

## 2. Audio path

`NocturneProcessor::processBlock` (`src/plugin/PluginProcessor.cpp`), per host block:

1. Read the host play head into `HostClock` (tempo, PPQ position, playing).
2. `LiveParams::sync`: host, editor and automation changes since the last block
   reach the values the audio thread plays (skipped for a parameter whose received
   MIDI value is still pending, see §3).
3. Read the parameter snapshot into `SynthParams` and hand it to the engine.
4. **Sample-accurate MIDI**: render the engine up to each event's sample position,
   apply the event, re-read the snapshot, continue. A parameter CC or NRPN
   (`midi::ParamReceiver`) is written into `LiveParams` at once and posted to
   `ParamMailbox`, and the pitch-bend amount is recomputed; CC 121 also clears
   the channel's NRPN selection.
5. `SynthEngine::render` → the six voices, mixed to stereo (Pan Spread) and scaled by
   the voice-bus gain (−11 dB, `kVoiceBusGain`, [HEADROOM.md](HEADROOM.md)).
6. `fx::Distortion` on the summed stereo bus (order before the effects is hypothesis
   U-OUT-3, [DISTORTION.md](DISTORTION.md)); then the effects settings are pushed into
   the chain, so both take the values standing at the block's end.
7. `fx::EffectsChain`: slot A then slot B ([EFFECTS.md](../specs/EFFECTS.md)). A mono
   output bus runs the stereo chain on a copy and averages the two sides.
8. `dsp::MasterVolume` (20 ms smoothing; after the effects so it sets level, not drive).
9. `dsp::OutputStage`: identity below −1 dBFS, soft knee toward full scale above.

### 2.1 Engine (`voices/SynthEngine.h`)

- **Six voices** (`kNumVoices`), each a fully independent `Voice` (own oscillator
  phases, filter states, envelopes, noise generator, drift and smoothers).
- **Allocation** (`pickVoice`): same note → free voice → released voice that started
  earliest → held voice that started earliest. A voice given to a different note while sounding fades its old note out over
  3 ms first (steal fade, `Voice::kStealFadeSeconds`).
- **Sustain pedal**, All Notes Off, All Sound Off, Reset All Controllers.
- **Unison** (`startUnison`, held-key stack of 16, key modes low / high / last with or
  without retrigger) and **chord memory** (`ChordMemory.h`; `ChordCapture` collects
  keys on the audio thread and publishes them through one lock-free 64-bit atomic for
  the message thread to write into the parameters).
- **Glide** (polyphonic, each voice from its own last pitch; set up in
  `Voice::startNow`).
- **Global LFO** (`modulation/Lfo.h`): one for all voices, free-running or phase-locked
  to the host PPQ (`setTransport`). Depth = Initial Amount + mod wheel (+ aftertouch to
  LFO Amt), smoothed. The LFO is evaluated per sample and handed to the voices in
  64-sample chunks; when its depth, aftertouch and Pan Spread are all off, the voices
  render the whole block in one call (the exact path without modulation).
- **Aftertouch** (channel pressure through `ResponseCurve.h`, glide ~5 ms) and the
  **velocity curve** (applied once at note-on).
- **Pan Spread**: each new note on an idle voice takes the next side; far channel ×
  (1 − width), near channel × 1, so the L + R sum equals the mono render. Global Mono
  sets the width target to 0.

### 2.2 Voice (`voices/Voice.h`)

Per sample, for each voice:

```
 pitch: note + bend + glide + Slop drift + Vintage offset (+ LFO / aftertouch / Poly Mod)
   │
   ├─ Osc 2 (master) ──────────────┐ Poly Mod source
   ├─ Osc 1 (slave, hard sync) ◀───┘   pm = FilterEnvAmt × fenv + Osc2Amt × osc2
   ├─ Sub (triangle, phase-divided from Osc 1)       → Freq 1 / Shape 1 / PW 1 per osc step
   └─ Noise (per-voice seeded PRNG)                  → LPF / HPF per base sample (mean)
          │ mixer levels × 0.5
          ▼
   [LPF core rate: 2× below 176.4 kHz]
   mixer::shape (summing-stage knee) → SVF HPF (H1 order) → Newton 4-pole LPF
          │ half-band decimation (47-sample latency at 2×)
          ▼
   × VCA gain (amp env × Amount (+AT) × velocity gain × LFO tremolo × Vintage gain
              × steal fade), delayed to line up with the filter latency
```

- **Oscillators** (`oscillators/VcoOscillator.h`, [OSC_MORPH.md](OSC_MORPH.md)): shape
  0–0.5 is a skewed triangle whose peak slides to the cycle end (triangle → saw);
  0.5–1 crossfades the saw into an in-phase pulse. Band-limiting: PolyBLEP steps for
  the pulse edges, two-sided PolyBLAMP for the triangle/saw corners, a two-sided
  PolyBLEP for sync resets and for moving pulse edges (PWM), so every oscillator output
  is one sample late (the same for all, so relative phase holds). Phases are free
  running. `SubOscillator` divides Osc 1's phase with a flip-flop.
- **Osc 2 options**: Low Freq = ×1/128; Keyboard off = fixed C4 base (+ bend).
- **Mixer** (`mixer/MixerStage.h`, [MIXER_MODEL.md](MIXER_MODEL.md)): exactly linear up
  to a knee (0.60 / −0.55), then a smooth C2 bend toward unequal rails (1.20 / −1.10),
  run inside the LPF's oversampled path.
- **Filters**: LPF `NewtonLowpass` (`filters/LpfModels.h`, [LPF_MODELS.md](LPF_MODELS.md)):
  four OTA-style stages `dy/dt = wc·tanh(x − y)` with global feedback k = 4.2 × res,
  trapezoidal equations solved with bounded Newton iterations, falling back to the
  linearised TPT answer when they do not converge. HPF `SvfHighpass`
  (`filters/LadderLowpass.h`): 2-pole TPT state-variable, damping 2 − 1.9 × res,
  cutoff clamped to ≥ 5 Hz (LPF ≥ 10 Hz). Series order HPF → LPF by default
  (`Voice::setFilterOrder`, internal only; [FILTER_ORDER.md](FILTER_ORDER.md)).
- **Control alignment**: because the LPF core sees its input 23.5 samples late and
  its output is 47 samples late at 2×, cutoff/resonance, HPF and VCA controls go
  through matching `ControlDelay`s, so modulation acts on the audio it was computed for.
- **Envelopes** (`envelopes/AdsrEnvelope.h`, [ENVELOPES.md](ENVELOPES.md)): one-pole RC
  segments; attack aims at 1.3 (concave, finishes in finite time); knob 0–127 →
  0.5 ms … 20 s exponential (`hw::envSeconds`); retrigger continues from the current
  level.
- **Modulation depths** (constants in `Voice`, all INFERRED): filter envelope ±7 oct;
  Poly Mod Freq 1 ±4 oct, Shape 1 ±1, PW 1 ±0.45, filters ±7 oct; LFO and aftertouch
  Freq ±1 oct, filters ±4 oct, LFO PW ±0.45. Key tracking pivots on C4.
- **VCA** ([VCA.md](VCA.md)): gain = amp env × Amp Env Amount (+ aftertouch, clamped)
  × (0.3 + 0.7 v if Amp Velocity) × LFO tremolo.
- **Slop / Vintage** (`vintage/SlopDrift.h`, `vintage/VintageSpread.h`,
  [VINTAGE_MODEL.md](../research/VINTAGE_MODEL.md)): per-oscillator Ornstein-Uhlenbeck
  drift in cents (RMS 25 × slop², 1 s correlation, advanced every 32 samples and
  interpolated); Vintage adds fixed per-voice deviates for pitch, cutoff, envelope
  times and VCA gain, scaled by Slop. Slop 0 gives bit-identical pitch.
- **Smoothing**: levels, shape, PW, cutoff (in log2 Hz), resonance, amounts and
  velocity gains pass through one-pole `Smoother`s (5 ms). Note velocity applies at
  once at note-on.

### 2.3 Oversampling

| Block | Rate | How |
|---|---|---|
| Oscillators | Eco: host rate; Normal: 2× at 44.1/48 kHz; High: 4× at 44.1/48, 2× at 88.2/96 kHz; 1× from 176.4 kHz | `Voice::oscFactorFor`; 4× is band-limited to 2× by `BandLimit4to2` (189 taps) before the LPF core ([OSC_ALIASING.md](../validation/OSC_ALIASING.md)) |
| Mixer stage, HPF (H1), LPF core | 2× below 176.4 kHz, 1× from it | `NewtonLowpass` with `Oversampler2x` (95-tap Kaiser half-band, linear phase); latency 47 base samples, reported to the host (`setLatencySamples`) |
| Distortion | 4× (two polyphase IIR half-band stages) + first-order ADAA | low latency, not reported ([DISTORTION.md](DISTORTION.md)) |
| Effects | host rate | — |

A quality change reaches a voice only while it is idle (no click in a sounding note).

### 2.4 Effects (`effects/`)

`EffectsChain` holds both slots; every type's processor is created in `prepare()` from
the factory `fx::makeEffect` (`Effects.h`). Mix is a linear dry/wet crossfade; on/off,
type and mix changes ramp over 10 ms; Off (after its fade) returns without touching the
buffer (true bypass). Algorithms, each a separate design: `BbdDelay`, `DigitalDelay`
(sharing `DelayLine.h`), `Chorus`, `Phaser` (PH1/PH2/PH3 voicings), `RingModulator`
(tracks the lowest held note, passed per block in `fx::Clock`), `Flanger` (FL1/FL2),
`FdnReverb` (8-line Hadamard FDN: hall, room, plate) and `SpringReverb` (dispersive
all-pass loops). Delay sync uses an 11-entry beat table with the 1-second halving rule.
Details and tests: [EFFECTS.md](../specs/EFFECTS.md).

### 2.5 Output stage (`output/`)

`MasterVolume` (linear gain, 20 ms smoother) then `OutputStage` (stateless: identity
for |x| ≤ −1 dBFS, a tanh knee toward 1.0 above). See [HEADROOM.md](HEADROOM.md).

## 3. Parameter flow

```
ParameterSchema.h kParams ──▶ createParameterLayout() ──▶ APVTS (host automation, GUI)
   (id, name, range, kind,                                   │ std::atomic<float> per parameter
    choices, automatable,                                    ▼
    HardwareValues field)           ParameterSnapshot::read()  (audio thread, lock-free loads)
                                                             ▼
                                    hw::HardwareValues  (panel units: 0–164, 0–254, …)
                                                             ▼  hw::toSynthParams()  (HardwareMapping.h)
                                    dsp::SynthParams    (engine units: Hz, s, semitones, −1..1)
                                                             ▼
                                    SynthEngine::setParams() → Voice smoother targets
```

- **One schema.** `src/state/ParameterSchema.h` lists every parameter once; the APVTS
  layout, session state, preset files and defaults (`HardwareValues {}`) all come from
  it ([STATE_FORMAT.md](../specs/STATE_FORMAT.md)). IDs are permanent and only appended.
- **Panel units** follow the hardware's documented NRPN ranges, so presets, the
  NRPN receiver (`src/midi`) and the GUI share one value space. Every curve from panel to engine
  units is in `dsp/params/HardwareMapping.h` and is INFERRED
  ([PARAMETER_MAPPING.md](../specs/PARAMETER_MAPPING.md)).
- **Display text** (units, note names) comes from `src/plugin/ParameterText.cpp`,
  which inverts the same mapping.
- **Received CC / NRPN** (`src/midi`, NOC-MIDI-001): the snapshot reads
  `midi::LiveParams`, a lock-free mirror of the APVTS values that received MIDI
  writes directly on the audio thread. `ParamMailbox` (one atomic slot per
  parameter) carries the newest received value to the message thread, where the
  30 Hz timer writes it to the APVTS with `setValueNotifyingHost` (no gesture). While
  a value is pending, a host change to that parameter is skipped; a state restore
  clears the mailbox and resyncs every value.
- The snapshot is read once per block and again after every MIDI event; effects
  settings go to the chain through `ParameterSnapshot::applyEffects` and
  `hw::toFxSlot`; distortion, pitch-bend range and Chord Learn have their own readers.
- `HardwareValues` is the boundary between the plug-in and the engine: non-finite
  values are sanitised in `toSynthParams`, and session loading clamps and rounds
  every value before it reaches APVTS.

## 4. Real-time rules

From [MASTER_PLAN.md](../MASTER_PLAN.md) §7 and CLAUDE.md, and how the code keeps them:

- **JUCE-free DSP**: nothing under `src/dsp` includes JUCE; it builds alone in the
  `dsp-only` preset.
- **No allocation on the audio thread**: voices are a fixed `std::array`; delay lines,
  effect processors and the mono scratch buffer are allocated in `prepare()` /
  `prepareToPlay()`; `EffectsChain::process` splits blocks longer than prepared instead
  of growing buffers. The ASan/UBSan CI build runs the same tests.
- **No locks, I/O, logging or GUI calls** in `processBlock`; parameters are read with
  atomic loads; the chord capture crosses threads through one lock-free atomic, and
  received CC / NRPN values through the per-parameter atomics of `ParamMailbox`.
- **Bounded work**: the Newton LPF solve has an iteration cap and a fallback; LFO and
  effects work per chunk with fixed sizes.
- **Numerical safety**: `sanitize()` replaces NaN/Inf and flushes denormals in the
  voice output; filters reset a non-finite state; `processBlock` uses
  `ScopedNoDenormals`; delay lines flush values below −300 dB to 0.
- **Smoothing**: control changes are de-zippered (5 ms per-voice smoothers, 10 ms
  effect ramps, 20 ms Master Volume), so automation does not click.
- **Determinism**: every random source is seeded from fixed constants per voice, so a
  render is bit-identical across runs and block sizes (tested).
- **Block-size independence**: the host clock derives positions from the block-start
  PPQ, never accumulating per block ([CLOCK.md](../specs/CLOCK.md)).

## 5. Testing layers

| Layer | Where | Runs in CI |
|---|---|---|
| Unit tests (Catch2, JUCE-free) | `tests/unit/` → `nocturne_unit_tests` | `scripts/test.sh --asan`: dsp-only (Release) and ASan/UBSan |
| Audio regression (feature-based, non-circular, seeded) | `tests/regression/` → `nocturne_regression_tests` ([README](../../tests/regression/README.md)) | same job, ctest prefix `regression:` |
| CPU guard (relative cost vs a reference workload) | `tests/performance/test_cpu_guard.cpp` → `perf.cpu_guard_48k_128_6voices` ([BENCHMARK.md](../perf/BENCHMARK.md#cpu-guard-ctest)) | same job, plus a direct run that logs the relative cost |
| Plug-in integration (real processor, state, effects, GUI snapshots) | `tests/integration/` → `nocturne_plugin_tests` | plug-in job |
| pluginval strictness 10 | `scripts/validate.sh` | plug-in job, with the editor opened (pluginval's GUI tests; #181) |
| Install / update / packaging scripts | `tests/scripts/` | plug-in job (temporary HOME, no network) |
| Python toolkit and doc checks (pytest) | `tools/analysis/tests/` (incl. `test_user_manual.py`, `test_reference_decisions.py`) | analysis-toolkit job |
| Stress and long-run soak (offline copy of the processor's audio path, held bit-identical to it) | `tools/stress/nocturne_soak`, ctest label `stress` ([SOAK.md](../perf/SOAK.md)); equivalence test `tests/integration/test_soak_equivalence.cpp` | short runs in the DSP job (dsp-only and ASan); long soaks manual |
| Benchmark (not a test) | `tools/benchmarking/nocturne_bench` | manual |

None of these tests compare with hardware: they check Nocturne's own design.
