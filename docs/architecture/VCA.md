# VCA, Amp Env Amount and velocity routing

Status: NOC-DSP-VCA-001 parts 1 and 3 (refs #20). The panel controls are DOCUMENTED (OM p.23 for the LPF and HPF env amount, key amount and velocity; p.28 for Amp Env Amount and Amp Velocity). The curves below are INFERRED: nothing here is a hardware measurement.

## Signal path

Per voice, after the filters:

```
gain = ampEnv × ampEnvAmount × (Amp Velocity ? 0.3 + 0.7·velocity : 1) × LFO amp × Vintage gain
```

- **Amp Env Amount** (`aenv_amount`, 0–127) is the depth of the amp envelope into the VCA. It maps linearly to 0–1 (INFERRED). At 0 the VCA stays closed, because this model gives the VCA no base level of its own (INFERRED).
- **Amp Velocity** (`aenv_velocity`, on/off). When on, the gain is scaled by `0.3 + 0.7 × velocity`. This curve is the one every voice has used since the first baseline. Keeping it means existing sessions sound the same (INFERRED; velocity curves are NOC-MIDI and U-MIDI items). When off, velocity has no effect on level.
- **LPF Velocity** (`lpf_velocity`, on/off). When on, the LPF env amount is scaled by velocity (0–1) (INFERRED). It affects only the filter envelope's contribution to the cutoff. The Poly Mod filter-env route is left unscaled: this is a design choice (INFERRED), and whether velocity reaches that route on the hardware is UNVERIFIED.
- **HPF Env Amount, HPF Key Amount, HPF Velocity** (`hpf_env_amount`, `hpf_key_track`, `hpf_velocity`; part 3). The HPF follows the same filter envelope as the LPF with its own bipolar amount (OM p.23-24), and has its own key amount and velocity switch. All three work exactly like the LPF's:
  - env range ±`kEnvOctaves`, linear in the knob, centre 127 = 0;
  - key amount Off / Half / Full = 0 / 0.5 / 1 octave per octave, pivot on middle C;
  - velocity scales only the HPF's env amount.

  That the two filters share these ranges and curves is INFERRED. A positive amount raises the HPF cutoff (thinner), a negative one lowers it. The Poly Mod filter-env route to the HPF stays unscaled by velocity, as for the LPF.

## Defaults and old sessions

All six IDs are appended to the schema (`src/state/ParameterSchema.h`): the part 1 IDs at positions 60–62, the HPF ones at 64–66. Their defaults reproduce the sound before each change:
- Amp Env Amount 127;
- Amp Velocity on;
- LPF Velocity off;
- HPF Env Amount 127 (centre, no env);
- HPF Key Amount Off;
- HPF Velocity off.

A session saved before these IDs existed therefore loads unchanged. The tests check this: the state-format pin checks the defaults, and the engine-vs-voice reference test is still bit-exact, because `ae × 1.0f × velGain` equals `ae × velGain` exactly.

## Smoothing

- Amp Env Amount and both velocity factors run through the voice's 5 ms parameter smoothers, so moving the knob or flipping a switch mid-note glides instead of stepping.
- A new note's velocity is snapped at the note start. A retriggered or stolen voice therefore takes the new velocity at once, as the baseline did, instead of gliding from the previous note's. With LPF or HPF Velocity on, this also steps the env's share of that cutoff at a steal; that is intended.
- The VCA gain is still delayed by the LPF latency (47 samples, `LPF_MODELS.md` Part 2b). The first 47 samples after a steal are the old note's audio at the old gain.

## Steal fade (NOC-VOICE-004, #34)

Snapping the velocity is what made a polyphonic steal click: on a dark patch, a sounding voice stolen at velocity 0.1 after velocity 1 gave, in simulation, about −41 dB re the signal peak on a 6 kHz, 4th-order high-pass detector. A pitch change alone did not click (about −85 dB).

When the engine gives a sounding voice to a different note (allocation steps 3 and 4: the oldest released voice, then the oldest held voice), the voice works in two steps:
1. **Fade out.** The old note fades out over 3 ms (raised cosine), keeping its pitch and key tracking. The fade is applied to the VCA gain before its latency delay, so it stays aligned with the audio.
2. **Start the new note.** When the fade ends, the new note starts with its amp envelope from zero and its velocity applied at that moment.

The voice reports the new note, gate and active state during the fade (so the allocator never takes it as free), a start that arrives during the fade replaces the pending one without cutting the fade short, and a note-off sent within the fade releases the new note right after it starts. The fade splits a block where it ends, so the result does not depend on the block size.

Simulated (unit tests, not a hardware measurement) on the same detector after the change: −82 dB for the velocity steal, about −73 dB for steals with a pitch change (the new note's attack), under the −60 dB acceptance.

What does not fade:
- a same-note retrigger;
- a start on an idle voice;
- unison and key-mode moves.

A start that arrives while a steal is still fading (for example a unison key right after unison is switched on) waits for the fade and then starts from zero as a retrigger, even in a legato key mode; the voice is silent at that point anyway.

These keep the current-level retrigger (U-ENV-4). The fade length and shape are INFERRED; the cost is that a stolen note starts 3 ms late.

## Tests (`tests/unit/test_vca.cpp`, plug-in wiring in `tests/integration/test_plugin_state.cpp`)

| Behaviour | Check |
|---|---|
| Amp Env Amount | amount 0.5 halves the peak (±1 %); amount 0 is silent |
| Amp Velocity on | at velocity 0.25 the peak ratio is 0.475 (±0.01) |
| Amp Velocity off | velocity leaves the level unchanged |
| LPF Velocity on | a velocity-0.25 note equals a velocity-1 note with env amount × 0.25 (max difference < 1e-4) |
| LPF Velocity off | velocity leaves the filter unchanged |
| Retrigger | the new velocity applies within 60 samples, with no glide from the old one |
| Steal with LPF Velocity on | the new factor applies at once: 1–3 ms after the steal the output is within 0.3 of a twin that already had it (0.17 simulated; 0.75 with a glide) |
| HPF Env Amount | +0.6 on a 20 Hz HPF thins a 220 Hz saw (RMS × 0.52); −0.6 on a 3 kHz HPF opens it (× 5.6); 0 is bit-identical to no HPF env |
| HPF env follows the filter envelope | with a filter envelope that decays to 0 (amp envelope held), +0.6 differs from 0 at the start (0.38) and not at all once it has decayed (< 1e-3): neither a static offset nor the amp envelope passes |
| HPF Env Amount change mid-note | glides: just after the control delay the voice is still near a twin held at the old amount (0.023 vs 0.39 from the new one; a step reads 0.32 vs 0.32), and settles on the new one |
| HPF Velocity on / off | as for the LPF: equals env amount × velocity (< 1e-4); off leaves the filter unchanged; the HPF switch does not touch the LPF |
| HPF Key Amount | Half / Full at note 72 equal the cutoff raised by 1/2 / 1 octave (< 1e-4); no shift at note 60 |
| Steal with HPF Velocity on | 1–5 ms after the steal within 0.3 of the twin (0.08 simulated; 0.54 with a glide) |
| Amp Env Amount change mid-note | glides: against a twin, the gain ratio is between 0.45 and 0.95 0.25 ms after the 47-sample delay (a step would be 0.3), and settles at 0.3 |
| Switch change mid-note | glides: against a twin voice that keeps the switch on, the gain ratio starts moving exactly at the 47-sample delay, is between 1.05 and 2.2 after 0.25 ms (a step would be 3.3), and settles at 1/0.3 |
| Mapping and plug-in | defaults and changed values reach `SynthParams` through `ParameterSnapshot` |

Mutants that drop each factor, ignore each switch, change the LPF curve, remove any velocity snap, make a switch or the amount change step instead of glide, or drop each plug-in wiring line all fail at least one test. So do the HPF mutants: no HPF env, key or velocity; the HPF reading the LPF's env amount, key amount or velocity; and a unipolar HPF env mapping.

## Still open (#20)

- **Output stage:** done in part 2: `HEADROOM.md` Part 2 (identity below −1 dBFS, soft knee to full scale above).
- **VCA nonlinearity.** No gain-curve or level-dependent model has been added. MASTER_PLAN asks for one only if measurement justifies it (NOC-CAL-*).
- **Poly Mod filter-env route and velocity**: unscaled here; UNVERIFIED on hardware.
