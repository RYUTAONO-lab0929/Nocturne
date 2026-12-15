# Stress and long-run soak (NOC-QA-003, #64)

Checks that Nocturne's audio path stays correct over a long, hostile session: no NaN/Inf, no
runaway level, no DC build-up, no voice that never stops, no engine that goes silent, no
denormal stall. It renders offline, so it judges **correctness over time**; CPU time is
recorded for information only (for speed see [`BENCHMARK.md`](BENCHMARK.md)).

- Tool: `tools/stress/nocturne_soak` (JUCE-free, built by every preset).
- Rig, workload and checks: `tools/stress/SoakRig.h`.
- ctest: label `stress` (`ctest --preset dsp-only -L stress`), also run by the `asan` preset.

## What runs

`soak::Chain` is a JUCE-free copy of the plug-in's audio path (`NocturneProcessor::prepareToPlay`
/ `handleMidi` / `processBlock`): the host parameter values live in a `state::ParamValues` array (the
table the plug-in's APVTS is built from, so every parameter and its full range is covered). At
the start of each block they reach the values the engine plays (`midi::LiveParams`, the plug-in's
own class), which are converted with `hw::toSynthParams` then and after every MIDI event; MIDI is
sample-accurate, then distortion -> effects A + B (stereo, or the mono-bus fold; the effect
settings are taken after the events, as the plug-in does) -> Master Volume -> output stage.
Received parameter CCs and NRPNs (NOC-MIDI-001) run through the plug-in's `midi::ParamReceiver`,
`midi::LiveParams` and `midi::ParamMailbox`, so they play at the event; `Chain::deliverMidi()`
stands in for the plug-in's message timer (the soak calls it every 1/30 s of simulated time) and
`Chain::loadState()` for a state restore (the probes load their known patch this way, so a
received value cannot override it). The copy is held to the processor by
`tests/integration/test_soak_equivalence.cpp` (in `nocturne_plugin_tests`): the same seeded
parameters, automation and MIDI (notes, wheels, aftertouch and sustain on channel 1; CC 120 / 121 /
123, parameter CCs, 14-bit NRPNs, CC 96 / 97 steps and stray data bytes on random channels 1-16) fed to
both for 400 blocks of random sizes, at 48 kHz and 96 kHz in stereo and at 44.1 kHz on a mono bus,
must give **bit-identical** output. No message loop runs there, so the test does the message
timer's job itself at random block boundaries (`applyMidiParameterChanges()` and `deliverMidi()`,
before or after that block's host writes) and requires the host values (APVTS raw values / rig
values) to match bit for bit after each delivery; between deliveries received values stay pending
on both sides, and later host writes to delivered parameters (often back to the value before the
delivery) must reach the sound again (#194). A host play head feeds both sides the same transport
(#192): tempo (out-of-range values included), PPQ position, play / stop, locates, a missing tempo or
position, a head with no position and no head at all. The arpeggiator, sequencer and LFO sync follow
the host clock; only the effects read its tempo (`fx::Clock`, and of them only the delays), so in two
of the three sections effect A is held as a tempo-synced digital delay. Each path's blocks at a host
tempo other than 120 BPM are counted, and each has a floor (arpeggiator 10, sequencer 50, LFO sync with
a non-zero amount 10, synced delay 15; measured at least 20 / 127 / 35 / 157 since #202, 20 / 107 / 24 / 32
before). The floors were measured with 104 parameters (deliveries at least 86 against 80: 112 / 114 /
86 for seeds 11 / 12 / 13); since #261 appending a parameter no longer moves them (see "Stream
domain" below). At block 200 both sides are prepared again at a new sample rate and maximum block (48 -> 44.1 kHz, 96 -> 192 kHz, and
44.1 -> 176.4 kHz on the mono bus); in blocks 120-199 the sequencer plays a 16-step pattern at
250 BPM, so the prepare must reset its state on both sides. `Chain::hostValueAfterWrite()` mirrors what the APVTS
stores for such a write (JUCE's normalise / denormalise round trip, which can move a continuous
value an ulp, and its "approximately equal: keep the old value" rule); a second test case compares
it with the real parameters, near-equal old values included. Only that second case exercises the
keep-old rule: the bit-identity sections never reach it with their seeds, and the soak itself is
never compared with the APVTS. A change to the processor fails
these tests until the rig is updated. Chord Learn's capture is message-thread bookkeeping with no effect on a block's audio
and is not copied. The global MIDI settings (#193: MIDI Channel, Param Rcv; session state, not
parameters) are not copied either: the rig runs the defaults, All channels and CC + NRPN, the
processor's behaviour before the settings existed, so its streams and counts are unchanged; the
settings' own tests are in `tests/integration/test_plugin_midi_settings.cpp`.

The workload is seeded (splitmix64, the same on every platform: a seed reproduces a run) and is
a random sequence of 1-6 s scenes:

| scene | what it does |
|---|---|
| storm | up to 8 note on/offs per block at random offsets, notes 0-127, velocity 0 included |
| chords | chords of 1-10 notes (more than 6 steal voices), sustain pedal toggles |
| unison | Unison on, random voice count / Chord mode and key mode, overlapping legato lines |
| sweeps | pitch wheel (full range, both ends), mod wheel and aftertouch, several events per block |
| chaos | 1-12 random parameters changed every block |
| preset | every parameter set at once (a preset change) |
| reprepare | new sample rate (44.1 / 48 / 88.2 / 96 / 176.4 / 192 kHz), new maximum block (1, 7, 32 ... 4096), 10 % on a mono bus |
| tiny | 1-3 sample blocks |
| controllers | All Sound Off (CC 120), Reset All Controllers (CC 121), All Notes Off (CC 123), host transport changes; parameter CCs, full NRPN messages (values past the range included), CC 96 / 97 steps and stray CC 38 data bytes (NOC-MIDI-001), all on channel 1 (channels 2-16 are covered by the equivalence test's stream) |

In every scene 25 % of blocks also move 1-3 random automatable parameters (hosts automate while
notes play; the non-automatable chord memory is only set by preset changes). Random parameter values hit the minimum or the maximum 15 % of the time each. Block
sizes per scene: the prepared maximum, random 1..max, odd sizes (1, 2, 3, 5, 17, 31, 63, 127,
129, 1001) or random 1-64. The host transport changes tempo (including out-of-range values,
which the clock clamps), play state and position. Flush-to-zero is on, as
`juce::ScopedNoDenormals` in `processBlock` (`--no-ftz` turns it off).

### Stream domain (#261)

Until #261 the main random stream drew parameter indices, initial values and parameter CC / NRPN
rows over the whole schema, so each appended parameter shifted the stream and every per-seed count
(#260 took the deliveries minimum from 101 to 86 against a floor of 80, and the BPM parameter of
#202 would have taken seed 12's LFO-sync count to 2 against 10). Now `soak::kStreamParamCount`
(`tools/stress/SoakRig.h`, 104: the parameter count when the floors were last measured) freezes the
main stream's domain: it draws only parameters below it, and only `midi::kCcMap` / `kNrpnMap` rows
whose parameter is below it (`soak::streamDomain`; for those the draw is the same `intIn` as before).
Parameters appended after it get their initial value, host writes (to both sides, so they are still
compared bit for bit), parameter CCs / NRPNs (values past the range included) and host writes
after a delivery (#194) from a separate, independently seeded side stream. In the equivalence test
an appended parameter's NRPN puts the channel's selection back, as the sequence-data NRPNs do; the
standalone soak, whose main stream sends all its parameter MIDI on channel 1, sends them on channels
2-16 (each channel keeps its own selection) and only while its event queue is less than half full.
Their received values are not counted in `deliveredValues` or pending blocks and take their own
resync list, so the per-path counts stay as measured: pending blocks, deliveries, delivered values,
resyncs, arpeggiator / sequencer / LFO sync / synced delay blocks, transport changes, headless blocks
and sequence-data NRPNs. The sound is a different matter: an appended parameter that is written
changes the output, so the checks on it can still move when one is appended: audible blocks (at
least 20) and energy, the sweep's requirement that each variant's output hash differs from its plain
run, the Clock Value fallbacks (at most 3) and the sweep's per-half audible floors (#264). With no
parameter appended the side stream writes nothing: on main c3450b4 every per-seed count, the
energy (to the bit) and the output hash of the three committed sections, of the MIDI Start / Stop
case (seeds 41-43) and of all 72 sweep runs were identical before and after #261, as were the
standalone soak's JSON results (seeds 1, 2 and 64, 10 s; timing fields aside), which uses the same
split. A `static_assert` requires `kParamCount >= kStreamParamCount`.

"Soak main stream does not move when a parameter is appended (#261)" checks the independence:
Velocity Curve is taken out of the main stream and runs once with no stream writing it (as before an
append; it must stay at its default) and once written by the side stream (at least 20 host writes,
10 NRPNs and 5 resyncs per run, checked). Every per-path count must match, the output must differ and
both runs must stay bit-identical. It also pins `kStreamParamCount` to 104, so once a parameter is appended the constant
cannot quietly follow `kParamCount`. Applied to `feature/202-bpm-tap-tempo` (adds `bpm` at index
104) on c3450b4, every count of the committed sections and of the 72 sweep runs equals main's, and
the per-half audible minima stay 9 / 9; the old stream failed seed 12 (LFO sync 2) and the sweep (a
first half audible in 0 blocks against 4; 4 Clock Value fallbacks against 3 before #264).

Raising `kStreamParamCount` (or removing a parameter) moves every count: re-measure the floors, which
is the owner's call. Changing the CC / NRPN rows of existing parameters, or the loop's random
consumption, moves them too.

## Checks (all hard)

| check | fails when |
|---|---|
| `nonfinite` | any NaN / Inf after the engine, distortion, effects, Master Volume or output stage, or in any voice's envelope level |
| `bound` | a peak of 16 (+24 dBFS) or more before the output stage, or 1.0 or more after it |
| `subnormal` | a subnormal sample at any stage while flush-to-zero is on |
| `dc` | the output's mean over a 10 s window above 0.2 |
| `dropout` | a probe note played alone, on any of the six voices, or the 6-note probe chord is below -60 dBFS RMS (or the chord is not on 6 voices) |
| `stuck` | voices still active 1.5 s after a probe release (about 0.25 s), or 45 s after All Notes Off |
| `alloff` | a voice still active right after All Sound Off (all six voices playing) |
| `headroom` | the hot probe patch does not drive Master Volume's output above 1.0 within 1 s, so the output stage's limit would go untested |
| `silence` | output and Master Volume output not below -80 dBFS for 50 ms within 20 s once every voice is idle |

**Probes.** Because the engine sanitises its output (a non-finite voice sum becomes 0) and the
output stage maps NaN to 0, a voice whose state went bad would only show up as silence. So every
15 s (`--probe-every`; the first one at a third of the run if that is sooner) the workload stops
and the parameters go to their defaults (keeping the effect types, effects on/off, oscillator
quality and stereo/mono in use) with a short amp release. Then, in order:

1. Reset All Controllers + All Notes Off: the voices must drain and the output fall silent
   (this catches DC building up anywhere and tails that never end).
2. Six single notes with amp sustain 0 and effects off: each note is measured alone, then held
   until it has decayed to level 0, so it keeps its voice busy but silent and the next note takes
   the next voice. Every one of the six voices must sound on its own.
3. A 6-note chord must sound on six voices; released, it must drain within 1.5 s and fall silent.
4. The same chord, then All Sound Off: no voice may be active one sample later, then silence.
5. A hot patch (both oscillators, sub and noise at full, LPF and HPF resonance at maximum, filter
   envelope at full positive amount with sustain at full, 6-voice unison, Master Volume 1, effects
   off) must drive Master Volume's output above 1.0 within 1 s, while the `bound` check holds the
   output stage below 1.0. Released, it must drain. See "Hot probe patch" below for its margin.

**Informational, never a gate.** Per block: thread-CPU and wall-clock time / the block's real
duration, p50 / p99 / p99.9 / max for blocks of 32 samples or more (1-sample blocks are
dominated by per-block overhead and listed separately as "any block max"), and how many of them
went over budget. CPU per sample in the workload vs during the probes' decaying tails: a
denormal stall would make the tails far more expensive per sample than the workload. Offline on
a shared machine none of this is a real-time measurement.

## Run

```bash
cmake --preset dsp-only && cmake --build --preset dsp-only --target nocturne_soak
./build/dsp-only/nocturne_soak --minutes 60 --seed 64 --json soak.json   # the 1 h soak
./build/dsp-only/nocturne_soak --seconds 10 --probe-every 3 --seed 1 --quiet   # what ctest runs
```

Options: `--minutes M | --seconds S` (simulated time), `--seed N`, `--probe-every S`, `--no-ftz`,
`--inject none|nan|stuck|dc|offset|blowup|subnormal|alloff|dropout|cold|warm`, `--inject-at S`, `--expect CHECK`, `--json FILE`,
`--quiet`. Exit code 0 = no check tripped (with `--expect`: exactly that check tripped).
A failure prints the check, the simulated time and the seed; the same seed replays the run.

## ctest

| test | what |
|---|---|
| `stress.soak_short_seed1`, `stress.soak_short_seed2` | 10 s simulated each, probes every 3 s (at least two full probes, All Sound Off and headroom included), every check hard |
| `stress.soak_detects_nan` | `--inject nan` must trip `nonfinite` |
| `stress.soak_detects_stuck_voice` | `--inject stuck` (one probe note-off lost) must trip `stuck` |
| `stress.soak_detects_growing_dc` | `--inject dc` (offset growing 1e-6 per block) must trip `silence` |
| `stress.soak_detects_dc_offset` | `--inject offset` (constant 0.3 from the start) must trip `dc` at the 10 s window |
| `stress.soak_detects_runaway` | `--inject blowup` (gain growing as e^3t) must trip `bound` |
| `stress.soak_detects_subnormal` | `--inject subnormal` (one subnormal written by bit pattern) must trip `subnormal` |
| `stress.soak_detects_all_sound_off` | `--inject alloff` (the probe's CC 120 is lost) must trip `alloff` |
| `stress.soak_detects_dead_engine` | `--inject dropout` (engine output zeroed) must trip `dropout` |
| `stress.soak_detects_cold_headroom` | `--inject cold` (the probe does not load the hot patch) must trip `headroom` |
| `stress.soak_detects_warm_headroom` | `--inject warm` (a patch just below full scale: Master Volume peak 0.917-0.956) must trip `headroom`, so a limit set below 1 is caught |
| `stress.soak_equivalence_sweep` | the `[soak-sweep]` test in `nocturne_plugin_tests` (plug-in builds only): the equivalence test over 72 seeded runs (#250), about 15 s in Release |

Faults are injected by the rig (after Master Volume; `dropout` after the engine; `stuck` and
`alloff` by dropping a probe event, `cold` by skipping the hot patch, `warm` by replacing it with a
patch just below full scale), never in `src/dsp`. The tests run in the `asan` preset too
(Debug + ASan/UBSan, `UBSAN_OPTIONS=halt_on_error=1`): up to about 40 s per short soak there on a
loaded machine, a few seconds for all twelve in `dsp-only`. The subnormal check reads the bit
pattern: with flush-to-zero on, a float compare reads a subnormal as 0.

The DC window: both short soaks complete a 10 s window with no re-prepare, so the `dc` check runs in
them (largest |DC|, seed 1 / seed 2: 0.000335 / 8.96e-06 on main f4cbd19, 0.000324 / 0.00013 with the
#192 probe; the values move with the probe). The check itself is proven by
`stress.soak_detects_dc_offset` (#192 item 4: nothing to change).

## Hot probe patch (#192)

The level above 1.0 comes from the noise ringing the filters at full resonance: with the noise off,
the same patch peaks at about 0.76 (oscillators only), and lowering the resonance or adding
distortion (whose curve maps full scale to full scale) lowers the peak. So the peak is random, and
lowest at 176.4 / 192 kHz. The first version (0.2 s window, LPF resonance only) gave lowest peaks of
1.15-1.37 per run in six local 150 s runs (seeds 11-16, probes every 3 s, about 130 probes); the
current patch (filter envelope at full, HPF resonance at full, 1 s window) gave 1.37-1.99 in the same
runs, and 1.38 in a 10-minute run with seed 64 (the first version also 1.38 there). Local engineering
runs, not MEASURED data. The extra 0.8 s per probe adds about a third to the stress tests' run time
(the ten stress tests ran in about 2.4 s one after another; the twelve now run in about 3.6 s).

## Floating-point contraction (#192)

The bit-exact compare above needs the plug-in and the rig to round the same way. `nocturne_dsp`
carries `-ffp-contract=on` (Clang and GCC) to every target that links it: `a * b + c` within one
expression may become one fused multiply-add, two statements never do. It is Apple clang's default
for C++, so it changes nothing on the current builds: the text sections of the 45 unit-test objects,
the DSP tools and the VST3 / AU / Standalone binaries are byte-identical with and without it. It stops
a compiler whose default is `fast` (GCC) from fusing across statements after inlining, which can
differ between the plug-in's LTO build and the tests. `build.fp_contract_pinned` checks every compile
command of `src/`, `tests/` and `tools/` (the last `-ffp-contract` must be `on`; no fast math), and
`build.fp_contract_check_detects_unpinned` feeds that check broken commands. The unit test
`tests/unit/test_fp_contract.cpp` checks what the compiler does: no fusion across statements, and
fusion within one expression with clang on FMA hardware. Removing the flag is caught only by
`build.fp_contract_pinned` on this platform (Apple clang's default is the same). MSVC does not
contract by default and gets no flag (INFERRED from its documentation; no Windows build exists).

## Mutation check (2026-12-13, after the #187 review)

Temporary edits in `src/dsp`, each built and run for 60 s simulated with seeds 1, 2 and 3 and
as the ctest short soak (10 s, probes every 3 s, seeds 1 and 2), then reverted with
`git checkout -- src`. Times are simulated seconds at which the run failed.

| mutant | 60 s, seeds 1 / 2 / 3 | ctest short soak, seeds 1 / 2 |
|---|---|---|
| `Voice::release()` ignores note 60 | `stuck` 18.7 / 18.7 / 18.8 | `stuck` 6.7 / 6.7 |
| `AdsrEnvelope` release never reaches idle (`level < 0`) | `stuck` 60.0 / 18.3 / 60.0 | `stuck` 48.0 / 48.0 (the probe finishes past the run's end) |
| `MasterVolume` adds a DC growing 1e-9 per sample | `silence` 35.1 / 35.0 / 35.1 | `silence` 23.1 / 23.0 |
| `Distortion` writes NaN when the amount is at its maximum | `nonfinite` 5.5 / 0.0 / 0.3 | passes / `nonfinite` 0.0 (seed 1 never sets the maximum in 10 s) |
| `OutputStage` no longer limits | `bound` 20.0 / 17.6 / 17.6 (the hot probe patch) | `bound` 5.6 / 5.6 |
| `SynthEngine::allSoundOff()` skips voice 0 | `alloff` 18.7 / 17.5 / 17.5 | `alloff` 5.5 / 5.4 |
| `SynthEngine::allSoundOff()` skips voice 5 | `alloff` 18.7 / 17.4 / 17.5 | `alloff` 5.5 / 5.4 |
| voice 3 renders but outputs nothing | `dropout` 16.0 / 16.0 / 16.1 | `dropout` 4.0 / 4.0 |
| `sanitize()` lets NaN / Inf through | passes 3/3 | passes |

The last one cannot show in the soak: the plug-in's parameter mapping clamps every value, so no
NaN reaches `sanitize()`. It is caught by the unit test `tests/unit/test_nonfinite_guard.cpp`
(non-finite `SynthParams` fed straight to a `SynthEngine`; 3 of its 7 checks fail on the
mutant, with 10240 non-finite samples for `ampEnvAmount = +inf`). The output stage's limiting is
also covered by `tests/unit/test_output_stage.cpp`.

The equivalence test fails as it should when the rig stops calling `setParams` after a MIDI event
(mismatch within 6-11 blocks) and when the processor scales one sample by 1.0000001 before the
output stage (mismatch at block 2).

After #192 (temporary edits, each reverted):

| mutant | result |
|---|---|
| processor ignores the play head | equivalence test: mismatch at blocks 26 / 26 / 20 (the test before #192 passes) |
| rig ignores the transport | mismatch at blocks 26 / 26 / 20 |
| rig's effects clock fixed at 120 BPM | mismatch at block 184 in the first section (the test before #192 passes) |
| rig's clock prepared at no more than 96 kHz | mismatch at blocks 263 / 238 after the re-prepare (the test before #192 passes) |
| `headroom` check weakened to a peak above 0 | `stress.soak_detects_cold_headroom` fails |
| `headroom` limit lowered to 0.7 or to 0.9 | `stress.soak_detects_warm_headroom` fails (peak 0.93) |
| rig's prepare skips `seq.reset()` | equivalence test: mismatch at block 202 (first section) |
| rig's prepare skips `arp.reset()` | mismatch at block 212 (first section) |
| `OutputStage` no longer limits (`src/dsp`) | `bound` in both short soaks (6.8 s / 5.5 s) |
| `-ffp-contract=fast` | `build.fp_contract_pinned` and the unit test (fusion across statements) fail |
| `-ffp-contract=off` | `build.fp_contract_pinned` and the unit test (no fusion within an expression) fail |
| flag removed | `build.fp_contract_pinned` fails; the unit test passes (Apple clang's default is `on`) |

#250: the rig did not lift the sustain pedal at All Sound Off (CC 120), which the processor has
done since #200 (`arp.setPedal (false, sink)`). With the pedal down at a CC 120, the rig's engine
kept sustaining, and the next released note (often the sequencer's) sounded on in the rig only. The
committed seeds never reached that; holding LFO sync off (which only shifts the random stream) or
Clock Value at 32nd notes in the sequencer window did. The rig now lifts the pedal. Two tests keep
it in step: "Soak rig follows the processor through CC 120 / 121 / 123 with the sustain pedal down"
(default run, each message with the sequencer off and playing) and the hidden `[soak-sweep]` test,
`stress.soak_equivalence_sweep` (seeds 1-24, each in one of the three section setups, plain, with
LFO sync held off and with Clock Value at 32nd notes in the sequencer window: 72 runs, about 15 s
in Release). The sweep checks output, live and host values and sequences; the per-path floors are
measured for the committed seeds only. (Rows below were measured before #256's second sequencer
window; see the #256 section for the `seq.reset()` row now.)

| mutant (rig) | committed sections | CC 120 / 121 / 123 test | sweep (runs failing of 72) |
|---|---|---|---|
| #250 fix reverted (pedal kept at CC 120) | pass | CC 120 fails (both) | 26 (13 seeds) |
| CC 123 lifts the pedal | pass | CC 123 fails (both) | 16 (7 seeds) |
| CC 121 keeps the pedal | fail | CC 121 fails (both) | 37 (17 seeds) |
| prepare skips `seq.reset()` | fail (block 202) | pass | 13 (10 seeds) |

#253 (follow-ups from the #252 review) tightened the sweep without touching the committed sections
(their RNG stream and counts are unchanged):

- **Liveness.** Summed energy rests on a few loud notes (quietest run 0.027, against the old floor
  of 0.01). Each run must now also be audible (block peak above 1e-4, -80 dBFS) in at least 20 of
  its 400 blocks; the fewest over the 72 runs is 69 (seed 23, plain), so the margin is 3.45x. The
  energy floor stays as a backstop, lowered to 0.001 (27x below 0.027). For reference, the fewest
  non-zero output samples in a run is 15 058 (seed 11 with Clock Value pinned; the count depends on
  block sizes and tails, so it is not used as the floor). Local engineering numbers, Release, not
  MEASURED data.
- **Invariant.** The sweep keeps `resyncs <= deliveredValues`, which holds for every seed.
- **Clock Value variant.** Seed 10 plays 32nd notes in the sequencer window anyway, so pinning
  32nd notes played exactly its plain run. The sweep now requires each variant's output (an FNV-1a
  hash of every sample's bits) to differ from the plain run's for the same seed, compared only when
  both runs matched the processor throughout. The Clock Value variant still pins 32nd notes; only
  when that output equals the plain run's is it run again with 16th notes, and that run counts. Of
  the 24 seeds only seed 10 fell back (none since #260 shifted the stream; the rerun stays as a
  guard), so 23 seeds kept 32nd-note coverage (#252's mutant A,
  CC 120 keeping the pedal in the rig, still fails 26 of the 72 runs); the sweep fails if more than
  3 seeds fall back. Holding the value draws no random numbers. Seed 7 was not affected: its output
  changes, with little change in energy. (A first version pinned 16th notes wherever Clock Value
  was already 32nd at the window's start: seeds 3, 9, 10, 13, 15 and 21, which lost one of mutant
  A's 26 kills. The #255 review replaced it.)
- **Known limit (fixed by #256, below).** 4 of the 72 runs had no audible block after the
  re-prepare at block 200, so a mutant that silences blocks 200 and later on both sides failed only
  1 of the 72 runs. The floor counted blocks over the whole run. Found in the #255 review.
- **CI.** The sweep step has `timeout-minutes: 5` (about 26 s in CI), as the pluginval step has a
  timeout of its own.

| mutant (test, #253) | sweep result |
|---|---|
| output zeroed on both sides (equal, silent) | 72 of 72 runs fail the audible-block floor (0 >= 20); committed sections fail too |
| output kept in one block of 25 only, both sides | 72 of 72 runs fail the audible-block floor (2-14 blocks) |
| `resyncs <= deliveredValues` flipped | 72 of 72 runs fail |
| resyncs over-counted (4 per resync) | 72 of 72 runs fail the invariant |
| 16th-note rerun removed (32nd always) | seed 10's Clock Value variant fails (output equals the plain run). Since #260 no seed falls back, so this mutant is no longer caught |
| #252 mutant A (rig keeps the pedal at CC 120) | 26 of 72 runs fail, the same as before #253; no hash-comparison failures on top |

The step timeout cannot be tested locally; `actionlint` accepts the workflow.

#256 (from the #255 review) makes the half after the re-prepare audible on purpose, in the sweep
only (`Variant::postWindow`; the committed sections do not use it, and their per-seed counts were
checked unchanged against main with temporary logging). Numbers below are on main after #260
(`arp_beat_sync`), which shifted the random stream.

- **Second forced window, blocks 200-279.** As in blocks 120-199, the head is attached and playing
  at 250 BPM. At block 200 it is located to the next whole beat (`ceil` of its PPQ), so the first
  step sounds at once: in the 192 kHz / 64 setup the whole second half lasts about 50 ms, less than
  two 32nd notes at 250 BPM. The window also holds the patch audible, because MIDI and host writes
  often leave it silent (a received sustain of 0, an HPF at 164, a slow amp attack): OSC 1 level,
  LPF cutoff, amp sustain and amount and master volume as at the start, amp attack 0 and HPF cutoff
  0. A value MIDI moved and that is still pending wins until the next delivery. None of it draws
  random numbers. What plays depends on the variant:
  - **plain and Clock Value variants: the sequencer.** Sequencer on, Record off, random sequence
    loads skipped. The pattern is **not** loaded again, since a load resets the step position and
    would hide a prepare that skips `seq.reset()`; the sequencer plays on from whatever state the
    prepare left. Clock Value is not held here: holding it in every variant made seed 9's 32nd-note
    run equal to its plain run (measured before #260).
  - **LFO-sync-off variant: the arpeggiator.** Arp on, Sequencer off, and key 60 (velocity 100)
    pressed at the first sample of block 200, before the block's random events, so the arpeggiator
    has a note at once and runs on from the state the prepare left.
- **Why the split (review of the first version).** A sequencer window in every variant leaves the
  arpeggiator off after the re-prepare, as the sequencer excludes it. Since #260, a rig whose
  prepare skips `arp.reset()` fails none of the committed sections and only 1 of the 72 sweep runs
  with no second window or with the sequencer in every variant; with the arpeggiator in the LFO-off
  variant it fails 7. The cost is in `seq.reset()` kills: 29 runs, against 43 with the sequencer in
  every variant and 10 with no second window (the committed sections fail at block 205). A split
  suggested in the review (the LFO-off variant holding the patch with no forced window) caught
  `arp.reset()` in 1 run and `seq.reset()` in 33 on this base.
- **Per-half floor.** Each sweep run must be audible (block peak above 1e-4) in at least 4 blocks
  before block 200 and at least 4 from it on, on top of the unchanged whole-run floor of 20. Fewest
  over the 72 runs: 9 before (seed 24, LFO sync held off; the first half is untouched by #256) and
  9 after (seed 19, plain; 0 in 3 runs with no second window), so a margin of 2.25x each. A first
  version used 5, with fewest 16 / 31 before #260; #260's stream shift brought both to 9, so 5 kept
  only 1.8x. A floor of 4 still fails a silent half by a wide distance (0 against 4). The whole-run
  fewest is now 80 (seed 20, Clock Value pinned; 71 with no second window) and the quietest energy
  1.63 (seed 11, Clock Value pinned; 0.14); 79 and 1.64 before #202 appended `bpm`, whose side
  stream moves the output while the per-half minima (9 / 9) and the per-path counts stay put. No seed falls back to 16th notes since #260 (seed 10 did
  before); `clockFallbacks <= 3` remains an upper bound. An appended parameter no longer shifts the
  stream (#261, "Stream domain" above), but it can still move the output: re-measure the audible
  minima if the output changes. Local engineering numbers,
  Release, not MEASURED data.
- **Known limit.** Blocks 280-399 are random again, so a mutant that silences only blocks 280 and
  later on both sides fails 3 of the 72 runs.
- **Run time.** About 15 s locally in Release, under the step's `timeout-minutes: 5`.

| mutant (#256), on main after #260 | sweep (runs failing of 72) |
|---|---|
| output zeroed from block 200 on, both sides (equal, silent) | 72 (all fail the after floor; 5 with no second window) |
| the same from block 201 on | 72 |
| output zeroed before block 200, both sides | 72 (the before floor) |
| silent from block 200, and the after count starting at block 199 (floor boundary off by one) | 72 |
| prepare skips `seq.reset()` in the rig | 29 (17 seeds), all mismatches at blocks 200-209; 10 with no second window. Committed sections: fail at block 205 |
| prepare skips `arp.reset()` in the rig | 7 (7 seeds, all the LFO-off variant, at block 200); 1 with no second window or the sequencer in every variant. Committed sections: pass |
| second window without the held patch | 4 (the after floor) |
| second window without the locate at block 200 | 1 |
| arpeggiator window without the key at block 200 | 0: not caught. The key is a margin device (fewest after without it: 6, seed 4, LFO off) |
| silent from block 280 on, both sides | 3 (the known limit above) |

Reverting the hot patch to the first version is not caught by a test: it still passes `headroom`,
with less margin (see "Hot probe patch").

## Result: 60-minute local run

**PASS: no check tripped in 60 simulated minutes.** This is a local engineering run of the
software, not hardware MEASURED data and not a real-time measurement. It was run on the rig as
revised after the #187 review (per-voice probes, All Sound Off on six voices and the hot patch in
every probe); an earlier run of the first version, same seed, also passed.

- Machine: Apple M2 (4P + 4E), 16 GB, macOS 26.6, Apple clang 21.0.0, arm64, `dsp-only` preset
  (Release `-O3`), flush-to-zero on. Code: branch `feature/64-stress-tests` on main f57a4bb.
- Machine state: shared. 1-minute load average 6 at the start and 4.5 at the end; a sanitizer
  build and test run of this branch ran alongside for part of it.
- Command: `nocturne_soak --minutes 60 --seed 64 --json ...`; 658 s wall (5.5x faster than real time).
- Raw JSON: [`docs/validation/soak/2026-12-13-apple-m2-60min-seed64.json`](../validation/soak/2026-12-13-apple-m2-60min-seed64.json).

| | |
|---|---|
| simulated time | 3600 s: 44.1 kHz 504 s, 48 kHz 831 s, 88.2 kHz 884 s, 96 kHz 281 s, 176.4 kHz 719 s, 192 kHz 378 s |
| blocks | 5 184 317, sizes 1-4096; 140 prepares (sample-rate / block-size / mono-bus changes) |
| workload | 3 194 777 MIDI events, 5 087 641 parameter changes |
| probes | 192, each with All Notes Off drain, six single-voice notes, chord, release drain, All Sound Off and the hot patch |
| NaN / Inf | 0 at every stage and in every envelope |
| subnormal samples | 0 |
| peaks | engine 4.88, distortion 4.63, effects 3.78, Master Volume 3.78 (limit 16); output stage 0.99999994 (limit < 1) |
| hot probe patch | Master Volume peak at least 1.16 in every probe (must exceed 1.0) |
| largest \|DC\| over 10 s | 0.033 (limit 0.2) |
| quietest probe note or chord | RMS 0.018 (-35 dBFS; limit -60 dBFS) |
| slowest drain after release | 0.153 s (limit 1.5 s) |
| slowest return to silence | 2.74 s (limit 20 s) |
| CPU per sample, workload vs tails | 1.65 µs vs 0.23 µs: no denormal stall |
| thread CPU / real time, blocks >= 32 | p50 0.078, p99 0.74, p99.9 1.01, max 3.44; 2874 blocks over budget |
| wall / real time, blocks >= 32 | p50 0.078, p99 0.81, p99.9 3.0, max 137; 11 660 blocks over budget |

Reading the timing rows: they are informational, from a shared machine, and the percentiles
come from a histogram with 0.002 bins. The tool does not break the over-budget blocks down by
rate or patch (INFERRED: most are high-rate blocks on the heaviest random patches, Oscillator
Quality High with every modulation path on, where `BENCHMARK.md` already shows about half the
budget used on a quieter machine). The huge wall-clock maxima are the thread being descheduled
(thread CPU max 3.4 vs wall max 137). Nothing here describes a host on a quiet machine; use
`nocturne_bench` for that.

Notes from the run:
- The engine output reached 4.88 (+13.8 dBFS) before the output stage on extreme random patches
  (7.67 in the first version's run). It stays finite and bounded, and the output stage brings
  it under full scale, but it is far above the -1 dBFS knee.
- With `--no-ftz` (5 min, seed 64, informational) the stages produced 29 916 subnormal samples,
  yet CPU per sample in the tails stayed below the workload's (0.20 vs 1.29 µs), and no check
  tripped. The plug-in always runs with flush-to-zero (`juce::ScopedNoDenormals`).
