# Slop / Vintage Model

Tags/citations: see `REFERENCES.md`.

## 1. What the documents say

### Slop knob (always present)
- Adds randomized detuning to the oscillators to emulate vintage tuning instability; adjustable from barely perceptible to wildly out of tune. DOCUMENTED [OM p.20].
- Oscillators are otherwise very stable; Slop is the intended way to add drift. DOCUMENTED [OM p.17, p.20].
- In Unison, the Slop knob is the detune control for stacked voices. DOCUMENTED [OM p.51, p.53].
- Stored per program: NRPN 33, range 0-127. DOCUMENTED [OM p.79].

### Vintage mode (OS 1.6.7)
- **It is a global on/off mode, not a separate knob.** Enabled on Globals Page 3 (hold Bank + press Globals once), program button 4, set on/off. Turning it off returns to "standard Slop mode". DOCUMENTED [ADD p.5].
- Described as Prophet-5 Rev 4-style: emulates voice-to-voice differences in oscillators, filters, envelopes and amplifiers. DOCUMENTED [ADD p.1, p.5].
- With vintage mode on, higher slop ("vintage slop") progressively increases variation of the **response times and frequencies** of each voice's oscillators, filters, envelopes and amplifiers. DOCUMENTED [ADD p.5]. INFERRED: in vintage mode the existing Slop knob is the amount control.
- No NRPN or program-storage information is given for vintage mode. INFERRED: global setting (lives on the Globals page). UNVERIFIED whether it is stored or transmitted.

### Difference summary

| Aspect | Standard Slop | Vintage mode on |
|---|---|---|
| Scope | Oscillator pitch only | Osc frequency + filter + envelope + amplifier, per voice |
| Character | Random pitch drift | Voice-to-voice variation of times and frequencies |
| Control | Slop knob (program) | Global toggle; amount via Slop ("vintage slop") |
| Docs | OM p.20 | ADD p.1, p.5 |

## 2. Unknown (requires hardware)

- Drift spectrum/rate (Hz) and maximum detune (cents) at Slop = 127 — UNVERIFIED.
- Whether standard Slop is time-varying drift, static per-voice offset, or both — UNVERIFIED (manual says "randomized detuning" and "drift", OM p.17, p.20; INFERRED time-varying).
- Whether Osc 1 and Osc 2 drift independently — UNVERIFIED (INFERRED yes).
- Vintage: which quantities are static per voice vs slowly varying; magnitude per quantity (cents, cutoff %, envelope time %, VCA gain dB) — UNVERIFIED.
- Re-randomisation events (power-on, note-on, program change) — UNVERIFIED.
- Unison detune law (spread pattern across stacked voices) — UNVERIFIED.

## 3. Candidate DSP models (all INFERRED)

### M1 — Ornstein-Uhlenbeck (OU) pitch drift (standard Slop)
Per oscillator, per voice: `dx = -θ x dt + σ dW`, output in cents, `σ` scaled by slop².
- Basis: mean-reverting random drift matches "randomized detuning" that doesn't wander unboundedly; OU stationary std = `σ/√(2θ)` gives direct control over the RMS detune.
- Suggested: θ ≈ 0.5-3 s⁻¹ (correlation time 0.3-2 s), RMS 0-~25 cents mapped from Slop with a squared curve so the low end is subtle. Update at control rate (e.g. every 32-64 samples) with smoothing.

### M2 — Band-limited random walk
White noise → 1- or 2-pole low-pass (fc ≈ 0.1-2 Hz) → gain. Equivalent to OU for a 1-pole filter; the 2-pole variant gives smoother, less jittery motion. Cheapest option; deterministic seeds per voice for reproducible tests.

### M3 — Per-voice static offsets (Vintage mode core)
At instantiation (and optionally on program load), draw per-voice constants `v_i,q ~ N(0,1)` for each quantity `q` ∈ {osc1 tune, osc2 tune, cutoff, resonance, env times (A,D,R) for each env, VCA gain}. Apply `q_eff = q * (1 + k_q * slop_norm * v_i,q)` (times, gain) or `+ k_q * slop_norm * v_i,q` (pitch/cutoff in semitones). Basis: "behavior ... often varied from voice to voice" [ADD p.5] describes inter-voice spread, which is primarily static in real hardware.

### M4 — Combined (recommended)
- Vintage off: M1/M2 pitch drift only.
- Vintage on: M1/M2 drift **plus** M3 static offsets across all four domains, both scaled by Slop.
- Unison: add deterministic symmetric spread `±slop * d_max` per stacked voice plus M1 drift.

### Test hooks
- Seedable RNG per voice; `vintage_seed` exposed for reproducible golden-file tests.
- Slop = 0 must produce bit-identical voices (except pan).

## Nocturne implementation notes (NOC-VINT-001)
- Standard Slop = candidate M1: one OU process per oscillator per voice (Osc 1 and Osc 2 independent, INFERRED), advanced every 32 samples with exact discretisation and linearly interpolated.
- INFERRED constants: RMS detune = 25 cents × slop², correlation time 1 s. Starts from the stationary distribution. Seeds are derived from the voice index, so renders are reproducible.
- slop = 0 gives exactly 0 cents (pitch path bypassed). Unison detune and Vintage mode (M3 static offsets) are NOC-VOICE-002 / NOC-VINT-002.

## Nocturne implementation notes (NOC-VINT-002)
- Vintage mode = candidate M3 on top of M1: each voice draws fixed N(0,1) deviates once (seeded by voice index) for Osc 1 / Osc 2 pitch, LPF cutoff, filter-env A/D/R, amp-env A/D/R and VCA gain. Effective deviation = deviate × k × slop (linear in Slop).
- INFERRED full-slop standard deviations: pitch 8 cents per oscillator, cutoff 0.15 octave, envelope times ×e^(0.15 z) (≈ ±16 %), VCA 0.75 dB. Static, not drifting (component tolerances).
- Vintage on with Slop 0 is bit-identical to Vintage off. Not modelled yet: resonance spread, HPF spread, sustain-level spread, re-randomisation events.
- Stored with the plug-in state (`vintage_mode`); the hardware keeps it as a global (storage UNVERIFIED).
- The toggle is not smoothed: switching it while notes sound jumps pitch/cutoff/VCA by the voice's spread (VCA up to ~2 dB at full Slop). Accepted for a global setting, like changing it on the hardware; revisit if users report clicks.
- Fixed while implementing: envelope time changes now apply to the stage in progress (previously latched at noteOn, so a fresh voice's first note used default times).
