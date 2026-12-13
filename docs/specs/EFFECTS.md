# Effects framework (NOC-FX-001)

Code: `src/dsp/effects/EffectsChain.h` (JUCE-free, header-only). Research: `docs/research/EFFECTS_MODEL.md`.

## Documented behaviour it follows
- Two slots in series, A then B; one type per slot or Off (OM p.29).
- Slot A: Off + 9 types; slot B: the same plus Hall, Room, Plate, Spring — reverbs only in B (OM p.29-30).
- Per slot: Type, Mix, Param 1, Param 2, Clock Sync; one On/Off switch for both slots with true bypass (OM p.28-31).
- Synced delay times: the 11 divisions printed in the manual; a synced time above 1 s is halved until it fits (OM p.31).

## Nocturne choices (INFERRED, not verified on hardware)
- **Mix** is a linear dry/wet crossfade inside each slot: `out = dry + (wet − dry) · mix` (the manual says full left is dry, full right fully wet).
- **True bypass**: once the chain is Off and its 10 ms fade-out has finished, `process()` returns without reading or writing the buffers — bit-identical to the dry path, including −0.0, and a faulty effect cannot leak NaN *while bypassed* (while On, effects are responsible for finite output).
- **Ramps** (10 ms, linear, ending exactly on the target): On/Off, Mix, and type changes (the slot's wet part dips to the dry signal, the type switches, then fades back in).
- **Fresh start**: turning the chain on from fully off starts every slot from silence with its current type (a type chosen while off plays at once); switching a slot's type resets the new effect. Turning back on during the fade-out keeps the running state (no click).
- **Threading**: `setSlot()` / `setEnabled()` must be called on the audio thread (not lock-free against `process()`).
- **Unimplemented types and Off** pass the signal through unchanged; each effect algorithm arrives in its own task (NOC-FX-BBD … NOC-FX-SPRING).
- **Type index order** = manual order (the NRPN select ranges conflict with the printed lists; decision in docs/research/REFERENCES.md #1).
- **Sync table**: the manual prints "4t" as 1 beat and "8t" as 1/2 beat; read as typos for 2/3 and 1/3 beat (REFERENCES #9). Param 1 (0-255) maps to the 11 divisions in equal ranges (UNVERIFIED).
- Memory is allocated in `prepare()` only; `process()` splits long blocks.

## Plug-in wiring
- Parameters `fx_on`, `fx_a_*`, `fx_b_*` (appended to the schema; mapping in docs/specs/PARAMETER_MAPPING.md). Slot A's type list stops at Flanger 2, so a reverb in A cannot be selected.
- The processor pushes them into the chain at the start of every block (audio thread) and runs the chain after the voices with the host-clock tempo.
- Mono output bus: when the chain is not bypassed it runs on a copy of the mono signal and the two outputs are averaged; when bypassed the buffer is untouched.
- Tests (`tests/integration/test_plugin_fx.cpp`): parameters reach the chain; with Effects Off the plug-in output is bit-identical to the engine rendered alone (stereo and mono); host blocks longer than prepared.

## Algorithms
Shipped algorithms come from `fx::makeEffect` (`src/dsp/effects/Effects.h`; shared delay line and time glide in `DelayLine.h`), the processor's default factory; tests can swap in stand-ins with `NocturneProcessor::setEffectFactory`.

### Digital delay (`ddl`, NOC-FX-DDL)
- DOCUMENTED (OM p.29, p.31-32): Param 1 = time, Param 2 = feedback, Clock Sync picks a note length; synced times above 1 s are halved; maximum 1 s.
- INFERRED: full bandwidth (no filter in the feedback loop — that is what sets it apart from the BBD); free time 5 ms · 200^p1 (5 ms … 1 s); feedback = 0.95 · p2 (always dies away, flushed to exact 0 below −300 dB so no denormals linger; peak at most 1/(1 − 0.95) = 20× the input); hardware ranges UNVERIFIED (EFFECTS_MODEL.md §4), these are Nocturne's choices; stereo in, left and right lines independent with the same time; time changes glide over ~50 ms (pitch bends, no clicks; a big jump reads the line up to ~20× fast or backwards and can alias, accepted); the first block after a reset starts at the target time.
- Tests (`tests/unit/test_digital_delay.cpp`): time/feedback curves; impulse response = single-sample echoes at T, 2T, 3T with gains 1, fb, fb²; channel independence; sync at 120 and 60 BPM incl. halving; full-scale noise at max feedback for 10 s stays finite and ≤ 20; NaN/inf settings; glide without clicks; reset silences repeats; factory types.
- `getTailLengthSeconds()` = 8 s, the longest hall reverb time (INFERRED compromise; at 1 s and maximum feedback the delay repeats need ~135 s to fall 60 dB).
- Acceptance "distinct from siblings": the IR is single-sample echoes; compared with the BBD in `tests/unit/test_bbd_delay.cpp`.

### Bucket-brigade delay (`bbd`, NOC-FX-BBD)
- DOCUMENTED (OM p.29, p.32): emulates a bucket-brigade delay — shorter times, treble loss, warmer; Param 1 time, Param 2 feedback, Clock Sync note lengths (≤ 1 s by halving).
- INFERRED (ranges UNVERIFIED): free time 10 ms · 50^p1 (10 … 500 ms; synced lengths may reach 1 s); treble loss tied to the delay time like a BBD clock — cutoff 6 kHz · √(20 ms / time), limited to 1–9 kHz, one one-pole filter before the line and one after it, so every repeat is darker; tanh saturation of the line input (signal + feedback), so feedback up to 0.98 never exceeds full scale and loud repeats compress — unity gain holds for small signals only (full-scale input ≈ −2.4 dB); the exp-mapped one-pole filters are slightly brighter near Nyquist at 44.1 kHz than at 192 kHz; 50 ms glide (the cutoff follows the target time, not the gliding one). Clock noise and companding hiss are not modelled.
- Tests (`tests/unit/test_bbd_delay.cpp`): curves; echo at the delay time with unity DC gain and a smooth two-stage rise; second echo scaled by the feedback and darker; **same synced time as the digital delay but a much darker, lower echo** (acceptance "distinct from siblings" for both delays); longer delay darker; 10 s of ±4 noise at max feedback stays finite, ≤ 1, no denormals; exact silence after ~17 s at the shortest time; channel independence; resets (mid-echo and right after input); factory.

### Chorus (`CHO`, NOC-FX-CHO)
- DOCUMENTED (OM p.29, p.32): vintage chorus; Param 1 = rate, Param 2 = depth.
- INFERRED (values UNVERIFIED): one modulated delay per channel around 7 ms, swing up to ±5 ms (linear in Param 2, smoothed over 20 ms, full depth at once after a reset); triangle LFO 0.1–10 Hz (exponential in Param 1); right channel a quarter cycle behind the left; no feedback, no filtering; output fully wet (Mix blends). Clock Sync is ignored (sync is for delays, research §3). At 10 Hz and full depth the pitch swings about ±20 % (≈ ±3 semitones) and turns sharply at the triangle's corners — an extreme setting, kept.
- Tests (`tests/unit/test_chorus.cpp`, delay read back exactly from a ramp input): curves; swing ±5 ms around 7 ms, half depth = half swing; one cycle per 1/rate; quarter-cycle stereo offset; zero depth = single 7 ms echo; **distinct from the delays**: a steady 1 kHz tone keeps < 0.01 % non-sine energy through the fixed delays but > 10 % through the chorus (sidebands); sync ignored; extremes finite and within the input peak; depth smoothing; start depth; reset.

### Phasers 1/2/3 (`PH1`, `PH2`, `PH3`, NOC-FX-PH)
- DOCUMENTED (OM p.29, p.32-33): PH1 vintage 6-stage, high resonance; PH2 vintage 6-stage, lower resonance; PH3 emulates an original Oberheim phaser. Param 1 = rate, Param 2 = depth.
- INFERRED (values UNVERIFIED): first-order all-pass chain sharing one break frequency; output (1 − fb)/2 · (v + chain(v)) with v = input + fb · chain(v), the loop solved without a unit delay (the chain is affine in its input) — response (1 − fb)(1 + A)/(2(1 − fb·A)) at every sample rate: notches exact at chain phase −180° whatever the feedback, peaks (A = 1, including DC) at gain exactly 1, so resonance narrows the peaks instead of raising the level.
  - PH1: 6 stages, feedback 0.7, sweep 150 Hz–5 kHz, right LFO a quarter cycle behind.
  - PH2: as PH1 with feedback 0.3.
  - PH3: 4 stages (two notches; stage count UNVERIFIED), no feedback, sweep 100 Hz–2.5 kHz, both channels in step.
  - Sine LFO 0.05–10 Hz (exponential in Param 1); the break frequency moves exponentially about the sweep's geometric centre, full range at depth 1 (linear in Param 2, 20 ms smoothing, full depth at once after reset). Clock Sync ignored.
- Measured: full-scale noise peaks at about 2.1 (all-pass chains keep energy, not peaks); PH1's resonant tail at low break frequencies lasts up to ~1 s.
- Tests (`tests/unit/test_phaser.cpp`): curves; voicing table; **static response from the impulse response** — notches below −60 dB exactly where theory puts them (3 for PH1/PH2, 2 for PH3), DC gain 1, gain at chain phase −90° matches (1 − fb)√2/(2√(1 + fb²)): PH3 0.707, PH2 0.474, PH1 0.174; **distinct**: PH3 passes at PH1's notches, the delays and still chorus are flat there; sweep range, rate and stereo offset by model; a steady tone swells and dips; sync ignored; extremes; peaks at gain 1 at 44.1/48/96 kHz; right channel's actual sound lags ¼ cycle (PH1/PH2) or equals the left (PH3); exact silence of output and filter state; tiny signals pass; depth smoothing within a block; reset; channel independence for all three.

### Flangers 1/2 (`FL1`, `FL2`, NOC-FX-FL)
- DOCUMENTED (OM p.29-30): FL1 vintage flanger, high resonance; FL2 vintage flanger, low resonance. Param 1 / Param 2 meaning UNVERIFIED (U-FX-2); Nocturne uses rate / depth (INFERRED).
- INFERRED (values UNVERIFIED): one short modulated delay per channel with feedback, w = x + fb·w(t−D), output (1 − fb)/2·(w + w(t−D)). For a whole-sample, still delay the response is (1 − fb)(1 + z^−D)/(2(1 − fb·z^−D)): a comb of notches exactly at odd multiples of 1/(2D), peaks (DC included) at gain exactly 1. Fractional delays use linear interpolation, a gentle low-pass in the loop: high notches shallower and high peaks lower (MEASURED by review, 48 kHz, D = 22.25: FL1 19th notch −22 dB, 10th peak 0.165; FL2 0.589); DC gain stays 1.
  - FL1 feedback 0.85, FL2 feedback 0.3.
  - Delay sweeps exponentially around 2 ms, 0.5–8 ms at full depth (linear in Param 2, 20 ms smoothing, full depth at once after reset); triangle LFO 0.05–10 Hz (exponential in Param 1); right channel a quarter cycle behind. Clock Sync ignored.
- Tests (`tests/unit/test_flanger.cpp`): curves; **static comb from the impulse response** — 20 notches below −60 dB at odd multiples of 250 Hz (2 ms), peaks at gain 1, quarter-spacing gain matching the formula (FL1 0.081, FL2 0.474); at 44.1 kHz (88.2 samples) the response matches the interpolated-comb formula to 2e-3; **distinct**: FL1 rings > 100× longer than FL2; PH1 is a notch at ≤ 3 of the flanger's 20 notches; the delays and still chorus are flat there; sweep range/rate/stereo offset (also 22.05 and 192 kHz, finite and bounded); triangle shape; right channel's sound lags ¼ cycle; sync ignored; extremes; exact silence and tiny signals; depth smoothing; reset; block-size invariance; channel independence.

### Ring modulator (`rin`, NOC-FX-RING)
- DOCUMENTED (OM p.29, p.33): ring modulator emulating an Oberheim design; Param 1 = modulation frequency, Param 2 = low-note pitch tracking on/off.
- INFERRED (behaviour and ranges UNVERIFIED, research §2): balanced modulation, out = in · sin(carrier) — a sine at f becomes f − fc and f + fc only.
  - Tracking off (Param 2 < 0.5): carrier 10 Hz–5 kHz, exponential in Param 1.
  - Tracking on: carrier = lowest held note (A4 = 440 Hz, equal temperament) shifted by Param 1 over ±2 octaves (0.5 = unison), capped at 5 kHz (no oversampling); notes held by the sustain pedal count; with no note held the last held note stays (remembered with tracking off too); before any note, the free frequency. The note is updated once per block: the lowest held at any moment of the block, so a note shorter than a block still counts.
  - Carrier glides in log-frequency over ~10 ms (starts at its target after reset), clamped to 0.45 × sample rate; one carrier for both channels. Clock Sync ignored.
- Wiring: `fx::Clock::lowestNote` carries the lowest `SynthEngine::lowestHeldNote()` (gate-on voices) seen at the block start and after each MIDI event; `NocturneProcessor::getLastFxClock()` exposes it for tests only (not synchronised).
- Tests (`tests/unit/test_ring_mod.cpp`, engine and plug-in tests): curves; **spectrum** — 1 kHz with a 300 Hz carrier gives 0.25 at 700 and 1300 Hz and < 1e-3 at 1000 and 300 Hz; **distinct**: every other shipped effect keeps > 0.01 at the input frequency; tracking (unison, octave up, off, no note, out-of-range note, 5 kHz cap, hold after release, remembered while off, reset forgets); glide value and the output waveform sample by sample; shared carrier; channel independence; block-size invariance; sync ignored; extremes never louder than the input; silence; engine lowest held note incl. sustain; plug-in passes it to the effects, including notes shorter than a block.

### Hall (`HAL`, NOC-FX-HALL) and room (`rOO`, NOC-FX-ROOM) reverbs
- DOCUMENTED (OM p.30, p.32-33): slot B only; the hall is the largest space, the room the second largest; Param 1 = reverb time, Param 2 = early reflections amount.
- INFERRED (structure and ranges UNVERIFIED: EFFECTS_MODEL.md §5, UNKNOWN_PARAMETERS.md U-FX-3) — `src/dsp/effects/Reverb.h`, one class `FdnReverb` with two voicings:
  - Mono input (L+R)/2 → pre-delay (hall 20 ms, room 4 ms) → four series all-pass diffusers (g = 0.6) → 8-line feedback delay network, 8×8 Hadamard matrix / √8 (orthogonal; every line feeds every other — a Householder matrix would leave the alternating-sign input unmixed).
  - Each line: gain 10^(−3·D/(RT60·fs)) so the low band falls 60 dB in RT60, then a one-pole low-pass with DC gain 1 (hall 6 kHz, room 4 kHz): treble dies sooner.
  - Line lengths: hall 29.7–79.3 ms, room 7.3–23.3 ms. Left and right read the lines with different sign patterns (decorrelated tails).
  - Reverb time exponential in Param 1: hall 1–8 s, room 0.3–2.5 s. This is the low band's time (measured +1 to −6 %); around 1 kHz the damping makes it ~20 % shorter (hall 8 s → ~6.6 s), so a UI should label it as the low-frequency reverb time.
  - Early reflections: eight fixed taps on the un-delayed input (hall 19–80 ms, room 3.1–26.9 ms), different gains per side, scaled by Param 2 and added to the late reverb.
  - Reverb time and reflection level glide (~50 ms one-pole, primed after reset). Clock Sync ignored.
- `getTailLengthSeconds()` reports 8 s (the longest hall).
- Tests (`tests/unit/test_reverb.cpp`, impulse-response analysis): measured RT60 (Schroeder, low band) within 10 % of the target at hall 1 s / 2.8 s / 8 s and room 0.3 s / 2.5 s; Hadamard matrix exact (every entry ±1/√8, keeps energy, is its own inverse); tail periodicity bounded (largest autocorrelation at 1–100 ms lags: hall < 0.30, room < 0.42, measured 0.21 / 0.37 — an FDN tail always keeps some); treble decays faster than bass; first output sample exactly at pre-delay + shortest line; Param 2 adds exactly the tap pattern (difference IR < 1e-6); **distinct**: room's first reflection 3.1 ms vs hall's 19 ms, hall's last-quarter-second energy > 10× the room's, dense tail (every sample at 150–200 ms non-zero) where every delay/modulator has < 200; L/R correlation < 0.3; mono input; glide values; block-size invariance; sync ignored; reset right after an impulse leaves silence; full-scale noise at extreme/NaN/inf settings stays finite and below 8; the room decays to exact zeros. Plug-in: audible in slot B, bit-exact when Off.

### Plate reverb (`PLA`, NOC-FX-PLATE)
- DOCUMENTED (OM p.30, p.32-33): slot B only; plate reverb; Param 1 = reverb time, Param 2 = early reflections amount.
- INFERRED (UNVERIFIED, U-FX-3): a third voicing of `FdnReverb` — a plate has no room, so:
  - almost no pre-delay (1 ms), short lines (4.1–14.9 ms), stronger diffusion (all-pass g = 0.75 instead of 0.6);
  - damping 18 kHz (the short lines pass the filter ~5× as often per second as the hall's); nominal — below 36 kHz sample rate it is at or above Nyquist, barely filters, and the plate gets brighter (2.5× the hall at 22.05 kHz);
  - eight reflections clustered at 1.3–9.7 ms;
  - reverb time 0.5–5 s, exponential in Param 1.
- Tests: measured RT60 within 10 % at 0.5 s and 5 s; exact onset (first reflection at 1.3 ms, late reverb at 1 ms + 4.1 ms, its first sample 0.35·0.5·0.75⁴, pinning the diffusion); tail periodicity < 0.42 (measured 0.37; integer-ratio lines 0.48, all-equal lines 0.91 — a guard against gross cases only, since most line sets land near 0.35); the reference model matches the impulse response; **distinct** at equal reverb time (1.5 s): earliest onset, dense already at 10–30 ms (918 of 960 samples non-zero vs room 467, hall 0), tail brightness ~20× the room's and ≥ the hall's (measured ~1.1×); extremes and silence as for the others. Plug-in: audible in slot B, bit-exact when Off.

### Spring reverb (`SPr`, NOC-FX-SPRING)
- DOCUMENTED (OM p.30, p.32-33): slot B only; guitar-amp style spring reverb; Param 1 = decay, Param 2 = tone.
- INFERRED (structure and ranges UNVERIFIED: EFFECTS_MODEL.md §5 "spring via dispersive all-pass chain", U-FX-3) — `src/dsp/effects/SpringReverb.h`, its own structure (not the FDN):
  - two springs, left 33.1 ms and right 41.7 ms, both fed with the mono input (L+R)/2;
  - each is a delay loop holding a chain of 40 first-order all-pass filters (corner 3743 Hz, coefficient −0.6 at 48 kHz, bilinear map at other rates). Low frequencies are delayed longer, so each round trip smears into a chirp: 250 Hz is ~1.7 ms behind 4 kHz per pass;
  - a 5 kHz one-pole low-pass inside the loop;
  - decay: the loop gain makes the low band fall 60 dB in 0.5–4 s (exponential), counting the chain's DC delay in the loop length;
  - tone: an output one-pole low-pass, 1–8 kHz (exponential);
  - 50 ms glides, primed after reset. Clock Sync ignored.
- Tests (`tests/unit/test_spring_reverb.cpp`): curves; per-stage group delay and its sample-rate behaviour (DC delay within 2 % in seconds at 44.1/96/192 kHz); **chirp**: the first echo's measured group delay at 250 Hz and 4 kHz matches the theory within 0.5 samples, spread 1.4–2 ms, about the same at 96 kHz (+6 %); the second echo matches two passes within 1 sample, so the smear doubles; **distinct**: per-side onsets (33.1 / 41.7 ms) where hall/room/plate answer both sides together, plus the dispersion (the FDN reverbs have no single echo to window: overlapping paths give erratic group-delay values, so they are not compared that way); low-band RT60 within 5 % at 0.5 / 1.4 / 4 s (measured within 1.3 %, Schroeder −5..−45 dB: the spring decays in steps of one echo); tone brightness rises with Param 2; an independent reference model matches sample by sample; mono input; glide values; block-size invariance; sync ignored; reset right after an impulse and in the middle of an echo leaves silence; full-scale noise at 22.05/48/192 kHz at extreme/NaN/inf settings finite and < 8; decays to exact zeros. Plug-in: audible in slot B, bit-exact when Off.

With this every type of both slots has an algorithm; the plug-in pass-through test now runs with both slots Off.

## Tests
`tests/unit/test_effects_chain.cpp`: slot type rules, bit-exact bypass (incl. after a fade, −0.0, NaN effect), pass-through of Off/unimplemented while On, mix law at 0/0.25/0.5/1, series order, ramped mix/On/type changes, resets on enable and type change, block splitting, sanitised panel values, exact ramp length, delay sync divisions and halving.
