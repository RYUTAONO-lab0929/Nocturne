# Filter Model

Tags/citations: see `REFERENCES.md`.

## 1. Documented behaviour

| Topic | Summary | Tag / source |
|---|---|---|
| LPF topology | 4-pole, 24 dB/oct, resonant | DOCUMENTED [OM p.22] |
| LPF lineage | "inspired by the original Prophet 5 filter" | DOCUMENTED [WEB] |
| LPF self-oscillation | High resonance makes LPF self-oscillate and produce a pitch; can be used as a sine source with mixer at zero | DOCUMENTED [OM p.21-22]; [WEB] |
| HPF topology | 2-pole, 12 dB/oct, resonant | DOCUMENTED [OM p.22] |
| HPF self-osc | Not stated for HPF (only LPF mentioned) | UNVERIFIED |
| Combined use | Both together behave like a band-pass between the two cutoffs | DOCUMENTED [OM p.22] |
| Env Amount | Each filter has its own bipolar env amount from the shared Filter Envelope; negative inverts | DOCUMENTED [OM p.23, p.24] |
| Velocity | On/off per filter; velocity scales envelope effect (positive amt → brighter when harder; negative → darker) | DOCUMENTED [OM p.23] |
| Key tracking | Off / Half / Full per filter. On LPF, Full tracks self-oscillation in semitones, Half in quarter tones | DOCUMENTED [OM p.23] |
| Cutoff ceiling | If LPF cutoff is at max, positive env has no effect (already fully open) | DOCUMENTED [OM p.25] |
| Clipping | High resonance + high mixer levels can clip the outputs | DOCUMENTED [OM p.23] |
| Mod sources | LFO (LP/HP dest), Poly Mod (Filter Env / Osc 2 → LP/HP), Aftertouch (LP/HP), Velocity, Key track, LP expression pedal, CC74 Brightness (added to LPF cutoff) | DOCUMENTED [OM p.11, p.35, p.37, p.61, p.74] |
| Calibration | Oscillators and filters are calibrated by an auto routine; temperature-sensitive | DOCUMENTED [OM p.63] (hardware only) |

## 2. Documented ranges (NRPN, OM p.79)

| Param | NRPN | Range |
|---|---|---|
| Low-pass Freq | 45 | 0-164 |
| Low-pass Res | 46 | 0-255 (OM p.15 Pot Mode example says 0-127; Nocturne uses 0-255, REFERENCES #4) |
| Low-pass Key Amt | 47 | 0-2 (off/half/full) |
| Low-pass Vel On | 48 | 0-1 |
| High-pass Freq | 49 | 0-164 |
| High-pass Res | 50 | 0-255 |
| High-pass Key Amt | 51 | 0-2 |
| High-pass Vel On | 52 | 0-1 |
| Low-pass Env Amt | 77 | 0-254 (bipolar) |
| High-pass Env Amt | 82 | 0-254 (bipolar) |

## 3. Inferred / unverified

- **Cutoff scale** — INFERRED: 0-164 are semitone steps (164 semitones ≈ 13.7 octaves) on an exponential scale, consistent with the "Half = quarter-tone, Full = semitone" tracking statement. Absolute Hz at 0 and 164 UNVERIFIED. Nocturne mapping (NOC-RES-002, see docs/specs/PARAMETER_MAPPING.md): 1 semitone per step with 164 = 20 kHz, so 0 ≈ 1.5 Hz; the engine clamps at 10 Hz (LPF) / 5 Hz (HPF). An earlier note suggested ~8 Hz → ~20 kHz, which cannot hold with semitone steps over 164 steps.
- **Env amount centre** — INFERRED 127 = zero on 0-254. Max envelope sweep in octaves UNVERIFIED.
- **Key tracking reference note** — UNVERIFIED (INFERRED middle C / MIDI 60 as pivot).
- **Velocity depth** — size of velocity effect on cutoff UNVERIFIED; INFERRED that it scales the env amount (manual ties the polarity to env amount sign, OM p.23).
- **LPF topology** — INFERRED: classic 4-pole cascade with global negative feedback (the Prophet-5 Rev3/4 used an IC 4-pole ladder-style cascade). Model: ZDF/TPT 4-pole with tanh-style stage nonlinearity and feedback compensation. Passband loss at high resonance (bass thinning) typical of such filters: UNVERIFIED for P-6.
- **HPF topology** — INFERRED: 2-pole state-variable or Sallen-Key; resonance peak only, likely no self-oscillation. UNVERIFIED.
- **Filter order (HPF→LPF or LPF→HPF)** — UNVERIFIED. See SIGNAL_FLOW.md hypothesis H1. Both series orders are implemented, switchable internally, with H1 as the default (docs/architecture/FILTER_ORDER.md).
- **Shared envelope** — DOCUMENTED that both filters share one Filter Envelope [OM p.24]; per-filter env amount + per-filter velocity switch.
- **Drive into filter** — mixer levels drive filter input; the overload character UNVERIFIED (INFERRED soft saturation).
- **Vintage mode** — per-voice filter cutoff/response variation when enabled [ADD p.5]; magnitudes UNVERIFIED (see VINTAGE_MODEL).

## 4. Nocturne DSP recommendation (INFERRED)

- LPF: 4-pole TPT cascade, per-stage `tanh` (or cheaper ADAA'd soft clip) and feedback `k ∈ [0, ~4.2]` mapped from resonance so self-oscillation begins near the top ~10% of travel. 2x oversampling minimum.
- HPF: 2-pole TPT SVF high-pass output, resonance capped below self-oscillation (pending evidence).
- Cutoff modulation summed in the semitone/pitch domain: `cut_st = base + env*amt*(vel?) + key*track + lfo + polymod + at + pedal + cc74`.
