# VCA, Amp Env Amount and velocity routing

Status: NOC-DSP-VCA-001 part 1 (refs #20). The panel controls are DOCUMENTED (OM p.23 for LPF Velocity, p.28 for Amp Env Amount and Amp Velocity). The curves below are INFERRED: nothing here is a hardware measurement.

## Signal path

Per voice, after the filters:

```
gain = ampEnv × ampEnvAmount × (Amp Velocity ? 0.3 + 0.7·velocity : 1) × LFO amp × Vintage gain
```

- **Amp Env Amount** (`aenv_amount`, 0–127) is the depth of the amp envelope into the VCA. It maps linearly to 0–1 (INFERRED). At 0 the VCA stays closed, because this model gives the VCA no base level of its own (INFERRED).
- **Amp Velocity** (`aenv_velocity`, on/off). When on, the gain is scaled by `0.3 + 0.7 × velocity`. This curve is the one every voice has used since the first baseline. Keeping it means existing sessions sound the same (INFERRED; velocity curves are NOC-MIDI and U-MIDI items). When off, velocity has no effect on level.
- **LPF Velocity** (`lpf_velocity`, on/off). When on, the LPF env amount is scaled by velocity (0–1) (INFERRED). It affects only the filter envelope's contribution to the cutoff. The Poly Mod filter-env route is left unscaled: this is a design choice (INFERRED), and whether velocity reaches that route on the hardware is UNVERIFIED. The panel's HPF Velocity waits for the HPF env amount, which is not implemented yet.

## Defaults and old sessions

All three IDs are appended to the schema (`src/state/ParameterSchema.h`, positions 60–62). Their defaults reproduce the sound before this change:
- Amp Env Amount 127;
- Amp Velocity on;
- LPF Velocity off.

A session saved before these IDs existed therefore loads unchanged. The tests check this: the state-format pin checks the defaults, and the engine-vs-voice reference test is still bit-exact, because `ae × 1.0f × velGain` equals `ae × velGain` exactly.

## Smoothing

- Amp Env Amount and both velocity factors run through the voice's 5 ms parameter smoothers, so moving the knob or flipping a switch mid-note glides instead of stepping.
- A new note's velocity is snapped at the note start. A retriggered or stolen voice therefore takes the new velocity at once, as the baseline did, instead of gliding from the previous note's. With LPF Velocity on, this also steps the env's share of the cutoff at a steal; that is intended.
- The VCA gain is still delayed by the LPF latency (47 samples, `LPF_MODELS.md` Part 2b). The first 47 samples after a steal are the old note's audio at the old gain.

## Tests (`tests/unit/test_vca.cpp`, plug-in wiring in `tests/integration/test_plugin_state.cpp`)

| Behaviour | Check |
|---|---|
| Amp Env Amount | amount 0.5 halves the peak (±1 %); amount 0 is silent |
| Amp Velocity on | at velocity 0.25 the peak ratio is 0.475 (±0.01) |
| Amp Velocity off | velocity leaves the level unchanged |
| LPF Velocity on | a velocity-0.25 note equals a velocity-1 note with env amount × 0.25 (max difference < 1e-4) |
| LPF Velocity off | velocity leaves the filter unchanged |
| Retrigger | the new velocity applies within 60 samples, with no glide from the old one |
| Steal with LPF Velocity on | the new factor applies at once: 1–3 ms after the steal the output is within 0.3 of a twin that already had it (0.17 measured; 0.75 with a glide) |
| Amp Env Amount change mid-note | glides: against a twin, the gain ratio is between 0.45 and 0.95 0.25 ms after the 47-sample delay (a step would be 0.3), and settles at 0.3 |
| Switch change mid-note | glides: against a twin voice that keeps the switch on, the gain ratio starts moving exactly at the 47-sample delay, is between 1.05 and 2.2 after 0.25 ms (a step would be 3.3), and settles at 1/0.3 |
| Mapping and plug-in | defaults and changed values reach `SynthParams` through `ParameterSnapshot` |

Mutants that drop each factor, ignore each switch, change the LPF curve, remove either velocity snap, make a switch or the amount change step instead of glide, or drop each plug-in wiring line all fail at least one test.

## Still open (#20)

- **Output stage.** Whether the VCA or the output amplifier saturates or limits, with a rationale and no blanket tanh, is still to be decided. This is the release blocker in `project/blockers.md` and `docs/architecture/HEADROOM.md`. This part changes no levels: at the default settings the output is identical.
- **VCA nonlinearity.** No gain-curve or level-dependent model has been added. MASTER_PLAN asks for one only if measurement justifies it (NOC-CAL-*).
- **HPF Velocity**, once the HPF env amount exists.
- **Poly Mod filter-env route and velocity**: unscaled here; UNVERIFIED on hardware.
