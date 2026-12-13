# Effects Model

Tags/citations: see `REFERENCES.md`.

## 1. Architecture (documented)

| Topic | Summary | Source |
|---|---|---|
| Slots | Two effects, A and B; one type per slot; either can be Off | DOCUMENTED [OM p.29] |
| Order | A then B, in series | DOCUMENTED [OM p.29] |
| Reverbs | Only in slot B (last in chain) | DOCUMENTED [OM p.29] |
| Format | 24-bit, 48 kHz digital | DOCUMENTED [OM p.28] |
| Insertion | Effects run in a separate digital chain, converted to analog and blended into the analog path with Mix | DOCUMENTED [OM p.28] |
| Mix | 0-127; full left dry, full right fully wet | DOCUMENTED [OM p.30-31] |
| Bypass | Single On/Off switch enables/disables both A and B with true bypass (pure analog path) | DOCUMENTED [OM p.28, p.31] |
| Storage | Effects settings saved per program | DOCUMENTED [OM p.28] |
| Controls | On/Off, Effect (A/B edit select), Type, Mix, Param 1, Param 2, Clock Sync | DOCUMENTED [OM p.29-32] |
| Clock sync | For delays, syncs delay time to arp/seq/MIDI clock | DOCUMENTED [OM p.31] |

NRPN [OM p.80]: FX1 Select 119 (0-5 as printed), FX1 Mix 120 (0-127), FX1 Param1 121 (0-255), FX1 Param2 122 (0-127), FX1 Sync 123 (0-1); FX2 Select 127 (0-9 as printed), Mix 128, Param1 129 (0-255), Param2 130 (0-127), Sync 131 (0-1); FX On/Off 135 (0-1). Select ranges conflict with the type lists; Nocturne uses the full lists in manual order and receives 0-9 / 0-13 (REFERENCES #1).

Mix: INFERRED per-slot (each slot has its own NRPN Mix). Whether Mix is a dry/wet crossfade within the slot or a send level into the analog path: manual describes both "added ... using the mix knob" and "full right completely wet" — INFERRED crossfade per slot.

## 2. Effect types and parameters

| Display | Type | Slot A | Slot B | Param 1 | Param 2 | Source |
|---|---|---|---|---|---|---|
| Off | — | ✔ | ✔ | — | — | OM p.29, p.31 |
| bbd | Bucket-brigade delay emulation (shorter times, treble loss, warmer) | ✔ | ✔ | Delay time | Feedback | OM p.29, p.32 |
| ddl | Digital delay (full bandwidth per WEB) | ✔ | ✔ | Delay time | Feedback | OM p.29, p.32; WEB |
| CHO | Vintage chorus | ✔ | ✔ | Rate | Depth | OM p.29, p.32 |
| PH1 | Vintage 6-stage phaser, high resonance | ✔ | ✔ | Rate | Depth | OM p.29, p.32 |
| PH2 | Vintage 6-stage phaser, lower resonance | ✔ | ✔ | Rate | Depth | OM p.29, p.33 |
| PH3 | Emulation of Tom Oberheim's original phaser | ✔ | ✔ | Rate | Depth | OM p.29, p.33 |
| rin | Ring modulator (Oberheim design emulation) | ✔ | ✔ | Modulation frequency | Low-note pitch tracking on/off | OM p.29, p.33 |
| FL1 | Vintage flanger, high resonance | ✔ | ✔ | UNVERIFIED (INFERRED rate) | UNVERIFIED (INFERRED depth) | OM p.29-30 |
| FL2 | Vintage flanger, low resonance | ✔ | ✔ | UNVERIFIED (INFERRED rate) | UNVERIFIED (INFERRED depth) | OM p.29-30 |
| HAL | Hall reverb (largest) | — | ✔ | Reverb time | Early reflections amount | OM p.30, p.32-33 |
| rOO | Room reverb (second largest) | — | ✔ | Reverb time | Early reflections amount | OM p.30, p.32-33 |
| PLA | Plate reverb | — | ✔ | Reverb time | Early reflections amount | OM p.30, p.32-33 |
| SPr | Guitar-amp style spring reverb | — | ✔ | Decay | Tone | OM p.30, p.32-33 |

Counts: slot A = Off + 9 types; slot B = Off + 13 types. DOCUMENTED [OM p.29-30].

Ring-mod "low note pitch tracking": INFERRED that the modulation frequency follows the lowest held note when on. Exact behaviour UNVERIFIED.

## 3. Delay sync

- Max delay time 1 s. When a synced time would exceed 1 s, it is halved repeatedly until ≤ 1 s (e.g. 60 BPM, half note → 1 s). DOCUMENTED [OM p.31].
- Sync value table as printed [OM p.31]:

| Value | Printed length |
|---|---|
| 1 | 4 beats |
| 2d | 3 beats |
| 2 | 2 beats |
| 4t | 1 beat as printed; Nocturne uses 2/3 beat (INFERRED typo, REFERENCES #9) |
| 4d | 1.5 beats |
| 4 | 1 beat |
| 8d | 3/4 beat |
| 8 | 1/2 beat |
| 8t | 1/2 beat as printed; Nocturne uses 1/3 beat (INFERRED typo, REFERENCES #9) |
| 16d | 3/8 beat |
| 16 | 1/4 beat |

- Mapping of the 0-255 Param 1 range onto these 11 values when sync is on: UNVERIFIED.
- Sync applies to "a delay effect" only [OM p.31]; INFERRED it has no effect on chorus/phaser/flanger rates. UNVERIFIED.
- BBD max time: UNVERIFIED (manual only says "relatively short"). INFERRED also ≤ 1 s.

## 4. Unknowns

Delay time ranges (ms), feedback max (self-oscillation?), BBD filtering/companding/clock noise, chorus voice count & stereo spread, phaser stage count for PH3, flanger delay range, reverb RT60 ranges and pre-delay, spring tone range, ring-mod frequency range, whether effects are stereo-in, behaviour/tails when switching type, behaviour when slot B is reverb and A is Off. All UNVERIFIED.

## 5. Nocturne implementation notes (INFERRED)

- Run FX at host rate (or 48 kHz internal to mimic) after the analog-model voice bus.
- "True bypass" → when FX On/Off is off, output must equal the dry path bit-exactly (no latency, no dither). Test requirement.
- Delay: fractional delay line ≤ 1 s + feedback with optional LPF (bbd: LPF + mild saturation + slight clock-noise/aliasing).
- Phasers: all-pass stages with LFO — 6 for PH1/PH2 (DOCUMENTED), PH3 count UNVERIFIED (Nocturne uses 4); PH1 vs PH2 differ in feedback.
- Reverbs: FDN or Dattorro plate variants; spring via dispersive all-pass chain.
