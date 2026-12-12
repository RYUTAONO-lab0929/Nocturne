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

Equal knob steps give equal time ratios: ×2.30 per 10 steps, ×10 per 27.6 steps.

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
- Sustain moves are followed with a per-sample factor that is not scaled by the sample rate: τ ≈ 5.2 ms at 48 kHz, 5.7 ms at 44.1 kHz and 2.6 ms at 96 kHz. This predates this change.
- A retrigger continues from the current level.
- Vintage scales each stage per voice (`VINTAGE_MODEL.md`).

**Test.** The first `[env002]` case in `tests/unit/test_envelope_curves.cpp` checks the chain from panel value to stage times: `hw::toSynthParams` gives the filter and the amp envelopes' parameters, which drive `AdsrEnvelope`.
- **Expected values.** The test computes 0.5 ms × 40000^(v/127) itself and checks spot values of the table, so it does not trust `hw::envSeconds`.
- **Coverage.** At 7 knob values from 0 to 127, both envelopes, at 44.1, 48 and 96 kHz.
- **Result.** Attack, decay-99 % and release-to-1 % are within 1 % + 2 samples. At knob 0 the 2-sample slack is about 8–9 % at 44.1/48 kHz, so one-sample errors in the shortest stages are not resolved.
- **Mutants caught by this case alone:**
  - the mapping's range end (19.5 s or 10 s instead of 20 s), its minimum (1 ms), an exponent over 128, and a linear mapping;
  - decay and release swapped in `toSynthParams`;
  - each stage's time constants (down to about −2 %), the overshoot target, the attack end, and the 0.5 ms floor (raised to 0.55 ms).

## 3. The filter-envelope "response" procedure (OM p.25-26)

The manual describes a procedure, summarised here; see the manual for the text. Make the LPF the only Poly Mod destination, set the Poly Mod Filter Env amount slightly negative, raise the LPF Env Amount, and the ADSR controls feel different.

**In this model it is only a smaller env amount.** The filter envelope `fe` reaches the LPF cutoff (in octaves) through two paths:

```
direct:    kEnvOctaves × lpfEnvAmount × (LPF Velocity ? velocity : 1) × fe
Poly Mod:  kPolyModFilterOctaves × polyModFilterEnvAmount × fe        (when Poly Mod → LPF)
```

Both are linear in the same `fe`, and `kEnvOctaves == kPolyModFilterOctaves == 7`. So the procedure gives `(A − B) × fe`: the same curve with a smaller depth.
- **Test.** The second `[env002]` case renders LPF Env 0.6 with Poly Mod −0.2 against LPF Env 0.4 with no Poly Mod. They differ by rounding only (1.5e-7 at 48 kHz Eco), while Poly Mod is audibly live (0.63 against Env 0.6 alone). It is checked in Eco, Normal and High at 48 kHz, Normal at 96 kHz and High at 44.1 kHz. The review measured ≤ 3.1e-6 in every mode at 44.1–192 kHz, with resonance 0.9.
- **Pinned on purpose.** A `STATIC_CHECK` holds the two scales equal. A mechanism added later must change both on purpose.
- **Velocity is the one difference.** With LPF Velocity on, the direct path is scaled by velocity and the Poly Mod path is not.
- The depth becomes 7·fe·(A·v + B): an offset, not a depth proportional to velocity. With A = 0.6 and B = −0.2, notes below velocity ≈ 0.33 get an inverted filter envelope.
- The shape is still the same `fe`. But this is the one setting where the procedure cannot be reproduced by any single LPF Env amount.
- Tested: at v = 0.5 it equals a fixed LPF Env 0.1 with velocity off, and not 0.4 × v.
- Whether the hardware's Poly Mod path ignores velocity is part of U-ENV-3.

**Why it is not modelled yet.** Hypothesis E1 (`docs/research/ENVELOPE_MODEL.md`) says the two paths must differ for the procedure to change the feel. Any of these would make it emerge (all INFERRED):
- different time response (a lag or a control-rate update on one path);
- different scaling (e.g. one path in Hz rather than octaves);
- different source shaping.

None is documented, and each would also change other Poly Mod sounds (Osc 2 → LPF FM). Picking one without data would invent behaviour. So the mechanism waits for the hardware measurement U-ENV-3 (`docs/research/UNKNOWN_PARAMETERS.md`). The two knobs' depth scales are themselves unknown, so each path is calibrated on its own first:
1. **Set up.** Self-oscillating LPF, key tracking off, Poly Mod → LPF as the only destination, velocity off and fixed.
2. **Each path alone.** Record the cutoff (self-oscillation pitch) trace over a filter envelope:
   - with LPF Env only, at several amounts;
   - with Poly Mod Filter Env only (LPF Env at centre), at several amounts.

   This gives each path's depth per knob value and its normalised shape and timing.
3. **Both together.** Record combined settings and compare them with the sum of the two single-path traces. If they add up and the two normalised shapes match, the paths are the same, as in this model. A shape or timing difference between the paths, or a combination that does not add, is the mechanism to model.
4. **Velocity.** Repeat a combined setting with LPF Velocity on at two velocities, to see whether the Poly Mod path follows velocity.
