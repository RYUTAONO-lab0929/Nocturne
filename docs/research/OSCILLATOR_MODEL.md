# Oscillator Model

Tags/citations: see `REFERENCES.md`.

## 1. Documented behaviour

| Topic | Summary | Tag / source |
|---|---|---|
| Count | Two VCOs per voice, plus sub-octave and white noise; levels set in the mixer | DOCUMENTED [OM p.17]; "two discrete VCOs" [WEB] |
| Waveshape | Each osc morphs continuously triangle → sawtooth → variable-width pulse, with in-between shapes | DOCUMENTED [OM p.17-18] |
| Frequency | Semitone-stepped coarse control; overall 9-octave span, 16 Hz-8 kHz, when combined with keyboard transpose | DOCUMENTED [OM p.18] |
| Fine (Osc 2 only) | ±quarter-tone (±50 cents), centred at 12 o'clock, cent steps | DOCUMENTED [OM p.18] |
| Pulse width | Square at knob centre; narrows toward both extremes (bidirectional) | DOCUMENTED [OM p.18] |
| Hard sync | Osc 1 (slave) resets on each Osc 2 (master) cycle start | DOCUMENTED [OM p.19] |
| Osc 2 Low Freq | Turns Osc 2 into an LFO-rate source for Poly Mod; freq/fine/shape/PW still apply | DOCUMENTED [OM p.19] |
| Osc 2 Keyboard off | Osc 2 ignores keyboard and MIDI notes and stays at base frequency; still modulatable | DOCUMENTED [OM p.19] |
| Sub octave | Triangle one octave below Osc 1 | DOCUMENTED [OM p.21] |
| Noise | White noise generator | DOCUMENTED [OM p.21] |
| Stability | Oscillators described as very stable; drift is added deliberately via Slop | DOCUMENTED [OM p.17, p.20] |
| Master tune | Global ±50 cents fine, ±12 semitone transpose, affects all oscillators | DOCUMENTED [OM p.13] |
| Alt tunings | 16 built-in alternative tunings + normal; replaceable via SysEx | DOCUMENTED [OM p.16, p.68-71] |

## 2. Documented ranges (NRPN, OM p.79)

| Param | NRPN | Range | Notes |
|---|---|---|---|
| Osc 1 Freq | 0 | 0-60 | 61 semitone steps (INFERRED: 5 octaves on the knob; with ±2 oct keyboard transpose ≈ 9 octaves, matching OM p.18) |
| Osc 1 Sync | 1 | 0-1 | |
| Osc 1 Level | 2 | 0-127 | mixer |
| Osc 1 Shape | 3 | 0-254 | |
| Osc 1 Pulse Width | 4 | 0-255 | |
| Osc 2 Freq | 5 | 0-60 | |
| Osc 2 Freq Fine | 6 | 0-254 | INFERRED centre 127 → 0 cents; ≈0.39 cent/step if ±50 cents span |
| Osc 2 Level | 7 | 0-127 | |
| Osc 2 Shape | 8 | 0-254 | |
| Osc 2 Pulse Width | 9 | 0-255 | |
| Osc 2 Low Freq | 10 | 0-1 | |
| Osc 2 Key On/Off | 11 | 0-1 | |
| Sub Level | 27 | 0-127 | |
| Noise Level | 32 | 0-127 | |
| Slop | 33 | 0-127 | see VINTAGE_MODEL |

## 3. Inferred / unverified details

- **Shape breakpoints** — UNVERIFIED. INFERRED: 0 = triangle, ~127 = sawtooth, 254 = pulse (OM p.18). Whether the morph is a crossfade of waveforms or a waveshaper on a core ramp is unknown. Nocturne's model (NOC-DSP-OSC-005): the triangle's peak slides to the end of the cycle (a saw at ~127), then the saw fades into a pulse in phase with it; see `docs/architecture/OSC_MORPH.md`.
- **Pulse width at Shape = pulse only?** The manual says PW applies "when ... set to pulse/square" (OM p.18, p.35). INFERRED: PW has no audible effect at pure triangle/saw; in the saw→pulse transition region it partially affects the blend. UNVERIFIED.
- **PW limits** — INFERRED that extremes are very narrow but not silent (manual: "very narrow pulse"). Exact min duty cycle UNVERIFIED; Nocturne should clamp to avoid DC/silence (e.g. 2-98%).
- **Osc 2 Low Freq range** — rate span UNVERIFIED. INFERRED: base frequency scaled down by a large fixed ratio (several octaves) so the 0-60 control lands in sub-audio.
- **Sync character** — INFERRED: hard reset of Osc 1 phase; DSP should use band-limited reset (e.g. polyBLEP/minBLEP at the reset point).
- **Sub-octave derivation** — INFERRED: derived from Osc 1 by frequency division (flip-flop) then shaped to triangle, so it follows Osc 1 pitch modulation incl. FM. UNVERIFIED.
- **Noise colour** — documented "white"; spectral tilt of the analog source UNVERIFIED.
- **Pitch modulation scaling** — LFO/Poly Mod/aftertouch → freq depth in semitones at full amount: UNVERIFIED.
- **Osc FM type** — Poly Mod Osc 2 → Freq 1 is described as FM (OM p.37). INFERRED exponential (pitch-CV) FM, as in analog Poly Mod designs; linear-vs-exponential UNVERIFIED.

## 4. Nocturne DSP recommendations (INFERRED)

1. Phase-accumulator core per oscillator with polyBLEP/polyBLAMP anti-aliasing for saw, pulse, triangle corners; 2x oversampling when Poly Mod Osc2→Freq1 or sync is active.
2. Shape morph: a skewed triangle (Shape 0..0.5), then a crossfade from the saw to an in-phase pulse (0.5..1). A plain crossfade and an equal-power one were compared and rejected (they cancel and lose up to 14.5 dB); see `docs/architecture/OSC_MORPH.md`. No measurement available.
3. Exponential pitch path: `f = f0 * 2^((note + coarse + fine + mods + slop)/12)`.
4. Sub osc = Osc 1 phase / 2 → triangle.
5. Osc 2 Key-Off: ignore note pitch but keep pitch-bend? UNVERIFIED — the manual only says modulation still applies (OM p.19).

## Nocturne implementation notes (NOC-DSP-OSC-002/003)
- Hard sync uses a sub-sample reset with a two-sided PolyBLEP; every VCO output carries a constant 1-sample latency for the look-ahead.
- Known limitations (INFERRED impact small, tracked for NOC-DSP-OSC-006 oversampling work):
  - The slope discontinuity a reset introduces in the triangle component is not BLAMP-corrected.
  - If two discontinuities fall in the same sample (e.g. the slave is within one sample of its own wrap when the master resets it), the per-waveform BLEP and the sync BLEP overlap and the correction is inexact. Standard PolyBLEP limitation.
- The sub-octave divider is clocked by both natural Osc 1 wraps and sync resets (INFERRED: a flip-flop clocked by the VCO reset edge); its value step is band-limited the same way.

## Nocturne implementation notes (NOC-DSP-OSC-004)
- Osc 2 Low Freq: Osc 2 frequency × 1/128 (7 octaves down; A3 → 1.72 Hz). Ratio INFERRED; keyboard tracking, Freq/Fine/Shape/PW, Slop, Vintage and LFO still apply.
- Osc 2 Keyboard off: Osc 2 ignores the played note and uses C4 (MIDI 60) + its own Freq/Fine; pitch bend still applies. Base note and bend behaviour INFERRED (UNVERIFIED).
- Both switches are per-voice pitch changes only; Osc 1, sub and sync behaviour are unchanged.
