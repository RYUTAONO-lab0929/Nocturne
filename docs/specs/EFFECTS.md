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
- **Type index order** = manual order (the NRPN select ranges conflict with the printed lists).
- **Sync table**: the manual prints "4t" as 1 beat and "8t" as 1/2 beat; read as typos for 2/3 and 1/3 beat. Param 1 (0-255) maps to the 11 divisions in equal ranges (UNVERIFIED).
- Memory is allocated in `prepare()` only; `process()` splits long blocks.

## Plug-in wiring
- Parameters `fx_on`, `fx_a_*`, `fx_b_*` (appended to the schema; mapping in docs/specs/PARAMETER_MAPPING.md). Slot A's type list stops at Flanger 2, so a reverb in A cannot be selected.
- The processor pushes them into the chain at the start of every block (audio thread) and runs the chain after the voices with the host-clock tempo.
- Mono output bus: when the chain is not bypassed it runs on a copy of the mono signal and the two outputs are averaged; when bypassed the buffer is untouched.
- Tests (`tests/integration/test_plugin_fx.cpp`): parameters reach the chain; with Effects Off the plug-in output is bit-identical to the engine rendered alone (stereo and mono); host blocks longer than prepared.

## Algorithms
Shipped algorithms come from `fx::makeEffect` (`src/dsp/effects/DigitalDelay.h` for now), the processor's default factory; tests can swap in stand-ins with `NocturneProcessor::setEffectFactory`.

### Digital delay (`ddl`, NOC-FX-DDL)
- DOCUMENTED (OM p.29, p.31-32): Param 1 = time, Param 2 = feedback, Clock Sync picks a note length; synced times above 1 s are halved; maximum 1 s.
- INFERRED: full bandwidth (no filter in the feedback loop — that is what sets it apart from the BBD); free time 5 ms · 200^p1 (5 ms … 1 s); feedback = 0.95 · p2 (always dies away, flushed to exact 0 below −300 dB so no denormals linger; peak at most 1/(1 − 0.95) = 20× the input); hardware ranges UNVERIFIED (EFFECTS_MODEL.md §4), these are Nocturne's choices; stereo in, left and right lines independent with the same time; time changes glide over ~50 ms (pitch bends, no clicks; a big jump reads the line up to ~20× fast or backwards and can alias, accepted); the first block after a reset starts at the target time.
- Tests (`tests/unit/test_digital_delay.cpp`): time/feedback curves; impulse response = single-sample echoes at T, 2T, 3T with gains 1, fb, fb²; channel independence; sync at 120 and 60 BPM incl. halving; full-scale noise at max feedback for 10 s stays finite and ≤ 20; NaN/inf settings; glide without clicks; reset silences repeats; factory types.
- `getTailLengthSeconds()` = 2 s (INFERRED compromise; at 1 s and maximum feedback the repeats need ~135 s to fall 60 dB).
- Acceptance "distinct from siblings": the IR is single-sample echoes; the comparison test against the BBD comes with NOC-FX-BBD, the first sibling.

## Not yet
The other algorithms (NOC-FX-BBD, CHO, PH, FL, RING, HALL, ROOM, PLATE, SPRING).

## Tests
`tests/unit/test_effects_chain.cpp`: slot type rules, bit-exact bypass (incl. after a fade, −0.0, NaN effect), pass-through of Off/unimplemented while On, mix law at 0/0.25/0.5/1, series order, ramped mix/On/type changes, resets on enable and type change, block splitting, sanitised panel values, exact ramp length, delay sync divisions and halving.
