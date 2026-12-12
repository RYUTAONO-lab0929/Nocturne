# Envelopes: knob → time, segment shapes, and the "response" procedure

Status: NOC-DSP-ENV-002 (#25).
- Part 1 (mapping documented and tested) is done.
- Part 2 (the filter-envelope response procedure, OM p.25-26) is analysed but not reproduced: it is blocked on the hardware measurement U-ENV-3.

The A/D/R/S controls and the procedure itself are DOCUMENTED (OM p.24-28). Everything below about ranges, curves and mechanism is INFERRED: nothing is a hardware measurement.

## 1. Knob → time

The panel's 0–127 A/D/R values map exponentially to 0.5 ms … 20 s (`hw::envSeconds`, `src/dsp/params/HardwareMapping.h`):

```
seconds = 0.0005 × 40000^(v / 127)
```

Equal knob steps give equal time ratios: ×2.31 per 10 steps, ×10 per 27.5 steps.

| knob | 0 | 16 | 32 | 48 | 64 | 80 | 96 | 112 | 127 |
|---|---|---|---|---|---|---|---|---|---|
| time | 0.5 ms | 1.9 ms | 7.2 ms | 27 ms | 104 ms | 396 ms | 1.51 s | 5.72 s | 20 s |

Sustain maps linearly, v/127. The range (0.5 ms … 20 s) is UNVERIFIED (U-ENV-1).

## 2. What "time" means per stage

Each stage is a one-pole RC approach toward a target (`src/dsp/envelopes/AdsrEnvelope.h`; segment shapes UNVERIFIED, U-ENV-2):

| Stage | Target | The mapped time is… |
|---|---|---|
| Attack | 1.3 (overshoot), clamped at 1.0 | the time from 0 to 1.0: a concave "capacitor charge" that ends in finite time |
| Decay | the sustain level | the time to cover 99 % of the distance from 1.0 to sustain |
| Release | 0 | the time to fall to 1 % of the level at note-off |

- The time constants are fixed per stage: ln(1.3/0.3) for the attack, ln(100) for decay and release. So the mapped time holds at any sample rate.
- A 0.5 ms floor prevents clicks; the knob's minimum is the same 0.5 ms.
- Times change in the stage in progress when the knob moves.
- Sustain moves are followed over about 5 ms.
- A retrigger continues from the current level.
- Vintage scales each stage per voice (`VINTAGE_MODEL.md`).

**Test.** The `[env002]` case in `tests/unit/test_envelope_curves.cpp` checks the whole chain from panel value through `envSeconds` to `AdsrEnvelope`. At 7 knob values from 0 to 127 and at 44.1, 48 and 96 kHz, the measured attack, decay-99 % and release-to-1 % times are within 1 % + 2 samples of the table. Mutants all fail it:
- each stage's time constants;
- the overshoot target;
- the floor;
- the range end;
- a linear mapping.

## 3. The filter-envelope "response" procedure (OM p.25-26)

The manual describes a procedure, summarised here; see the manual for the text. Make the LPF the only Poly Mod destination, set the Poly Mod Filter Env amount slightly negative, raise the LPF Env Amount, and the ADSR controls feel different.

**In this model it is only a smaller env amount.** The filter envelope `fe` reaches the LPF cutoff (in octaves) through two paths:

```
direct:    kEnvOctaves × lpfEnvAmount × (LPF Velocity ? velocity : 1) × fe
Poly Mod:  kPolyModFilterOctaves × polyModFilterEnvAmount × fe        (when Poly Mod → LPF)
```

Both are linear in the same `fe`, and `kEnvOctaves == kPolyModFilterOctaves == 7`. So the procedure gives `(A − B) × fe`: the same curve with a smaller depth.
- **Test.** The second `[env002]` case renders LPF Env 0.6 with Poly Mod −0.2 against LPF Env 0.4 with no Poly Mod. They differ by rounding only (1.5e-7), while Poly Mod is audibly live (0.63 against Env 0.6 alone).
- **Pinned on purpose.** A `STATIC_CHECK` holds the two scales equal. A mechanism added later must change both on purpose.
- **Velocity is the one difference.** With LPF Velocity on, the direct path is scaled by velocity and the Poly Mod path is not. That changes the depth per note, not the shape.

**Why it is not modelled yet.** Hypothesis E1 (`docs/research/ENVELOPE_MODEL.md`) says the two paths must differ for the procedure to change the feel. Any of these would make it emerge (all INFERRED):
- different time response (a lag or a control-rate update on one path);
- different scaling (e.g. one path in Hz rather than octaves);
- different source shaping.

None is documented, and each would also change other Poly Mod sounds (Osc 2 → LPF FM). Picking one without data would invent behaviour. So the mechanism waits for the hardware measurement U-ENV-3 (`docs/research/UNKNOWN_PARAMETERS.md`):
- self-oscillating LPF, Poly Mod → LPF only;
- record the cutoff pitch trace over an envelope at several (LPF Env, Poly Mod Env) pairs with the same A − B;
- if the traces differ only in depth, the paths are the same (no mechanism, as here); if their shapes or timing differ, the difference is the mechanism to model.
