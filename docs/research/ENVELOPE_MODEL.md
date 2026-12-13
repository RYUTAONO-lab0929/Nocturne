# Envelope Model

Tags/citations: see `REFERENCES.md`.

## 1. Documented behaviour

| Topic | Summary | Tag / source |
|---|---|---|
| Count | Two 4-stage ADSR per voice: Filter Envelope, Amplifier Envelope | DOCUMENTED [OM p.24, p.26] |
| Filter Env target | Shared by LPF and HPF; each filter has its own bipolar Env Amount | DOCUMENTED [OM p.23-24] |
| Filter Env as Poly Mod source | Filter Env → Osc1 freq/shape/PW, LP, HP with bipolar amount | DOCUMENTED [OM p.36-37] |
| Stage semantics | Attack: rise time; Decay: time to fall to sustain; Sustain: level held while key down; Release: time after key up | DOCUMENTED [OM p.25, p.27-28] |
| Amp Env Amount | Sets depth of amp env to the VCA; normally fully clockwise | DOCUMENTED [OM p.28] |
| Gated-VCA trick | With amp env amount = 0, LFO square → Amp at full initial amt gives a gated effect. INFERRED: env amount 0 leaves the VCA closed unless other modulation opens it | DOCUMENTED trick [OM p.28] |
| Amp velocity | Button lets velocity modulate VCA env amount | DOCUMENTED [OM p.28] |
| Filter velocity | Per-filter velocity on/off (see FILTER_MODEL) | DOCUMENTED [OM p.23] |
| Gate sources | Keys, MIDI, Hold, sustain pedal (CC64 holds envelopes in sustain), Seq jack Gate / T-G modes gate envelopes from audio | DOCUMENTED [OM p.15, p.49, p.74] |
| Retrigger | Key modes LOr / Hir / LAr retrigger envelopes in unison; LO/Hi/LAS do not (INFERRED legato) | DOCUMENTED [OM p.52] |
| Retrigger timing (implementation) | The r modes retrigger when the sounding note changes, or when the sounding key is pressed again; a key that does not change the sounding note retriggers nothing (NOC-VOICE-004) | INFERRED (U-UNI-1) |

### Filter-envelope "response" hidden feature

The manual has a section on changing the Filter Envelope's response curve [OM p.25-26]. It describes it as a hidden feature reached through the Poly Mod section that makes the ADSR controls feel different. The documented procedure is: make LP filter the only Poly Mod destination, turn the Poly Mod Filter Env amount slightly negative (~11 o'clock), then adjust the LPF Env Amount (~1-3 o'clock) and the ADSR controls while comparing.

- **DOCUMENTED**: the procedure and the fact that the interplay changes the perceived responsiveness [OM p.25-26].
- **UNVERIFIED**: the underlying mechanism. The manual does not say a curve parameter exists; the NRPN table has no envelope-curve parameter [OM p.79-80].
- **INFERRED (hypothesis E1)**: the effect comes from the same filter envelope reaching the LPF through two paths (direct env amount, and Poly Mod Filter Env → LP) with independent bipolar depths. If the two paths had identical scaling they would merely sum; a perceptible change of "curve" implies the paths differ (e.g., Poly Mod path through a different scaling/exponential converter, or different response timing). Nocturne should implement both paths independently so the trick reproduces naturally. Do NOT add a dedicated curve knob for parity.
- **Status (NOC-DSP-ENV-002, #25)**: both paths exist, but with identical scaling and shape, so the procedure reduces to a smaller env amount (tested). The mechanism that would make the paths differ is not modelled until U-ENV-3 is measured: docs/architecture/ENVELOPES.md §3.

## 2. Documented ranges (NRPN, OM p.79)

| Param | NRPN | Range |
|---|---|---|
| VCA Env Amt | 66 | 0-127 |
| VCA Env Attack / Decay / Sustain / Release | 67 / 68 / 69 / 70 | 0-127 each |
| VCA Env Vel On/Off | 71 | 0-1 |
| Filter Env Attack / Decay / Sustain / Release | 78 / 79 / 80 / 81 | 0-127 each |

## 3. Unknown

- Time ranges (ms) for A/D/R at 0 and 127 — UNVERIFIED.
- Time-curve mapping (knob→time; exponential likely) — INFERRED.
- Segment shapes (linear attack vs RC-style exponential attack; exponential decay/release) — UNVERIFIED. INFERRED: analog-style RC curves with attack targeting an overshoot level, as in many analog polys.
- Retrigger behaviour in polyphonic voice stealing (restart from current level vs zero) — UNVERIFIED. Baseline (NOC-VOICE-004): a steal by a different note fades the old note out over 3 ms and restarts the amp envelope from zero (VCA.md, Steal fade); a same-note retrigger and unison moves restart from the current level (INFERRED).
- Velocity depth on VCA — UNVERIFIED.
- Envelope variation per voice in Vintage mode — documented to exist [ADD p.5], magnitudes UNVERIFIED.
- Sustain pedal effect on release — CC64 ≥ 64 holds envelopes in sustain [OM p.74].

## 4. Nocturne DSP recommendation (INFERRED)

- Analog-style one-pole exponential segments, attack toward ~1.2-1.5 overshoot target then clamp at 1.0, decay/release exponential toward target.
- Knob → time exponential mapping (suggest ~1 ms to ~10-30 s), tuned by ear.
- Per-voice Vintage scaling multiplies stage times by `(1 + v_i * k)` with static per-voice offsets `v_i` (see VINTAGE_MODEL).
