# Output headroom and gain staging

Status: NOC-DSP-MIX-001 part 1 (refs #19). Gain staging is INFERRED. Levels below are simulated engine output (48 kHz, velocity 1, peak after a 0.2 s onset, over 2 s for the "before" table and over 10 s for the tested table), not hardware measurements.

## The problem

After the Newton LPF (#22) the six-voice sum regularly went past full scale, and nothing after the voices limited it. `sanitize` only removes non-finite values. Even the init patch did this: a 6-note chord at Master Volume 1 peaked at +2.2 dBFS.

Engine output before this change (Master Volume 1, no bus gain):

| Patch | 1 voice peak | 6-note chord peak |
|---|---|---|
| init patch | 0.31 | 1.29 (+2.2 dBFS) |
| saw, filter open | 0.41 | 1.70 (+4.6 dBFS) |
| all four sources at full level, filter open | 1.07 | 3.54 (+11.0 dBFS) |
| saw, fc 1 kHz, res 1 | 0.53 | 3.11 (+9.8 dBFS) |
| all sources, fc 500 Hz, res 1 | 0.74 | 3.09 (+9.8 dBFS) |
| Osc 2 → LPF Poly Mod at full, fc 300 Hz, res 1 | 1.20 | 4.08–4.32 (+12.2 to +12.7 dBFS; depends on voice seeds) |

## Part 1: a voice-bus gain

`SynthEngine::kVoiceBusGain` is −11 dB (0.2818). It scales the six-voice sum before Master Volume.

**Why this value.** It is a nominal gain-staging choice (INFERRED, not calibrated: NOC-CAL-*, U-OUT-2 in `docs/research/UNKNOWN_PARAMETERS.md`).

- The reference is a 6-note chord (48-52-55-60-64-67) with all four sources at full level, saw waves and the filter open. At Master Volume 1 it peaks at full scale within ±1 dB: 1.06 over 10 s.
- The cost is a quiet single note: the init patch plays one note at about −21 dBFS at Master 1, and about −24 dBFS at the default 0.7.
- The gain does **not** keep every patch below full scale. The theoretical per-voice ceiling is 0.5 × (1+1+1+1) = 2, which gives about +10.6 dBFS for six voices. The PR #124 review found the real cases below. A smaller gain would make every patch quieter and still not bound resonance or effects, so that remainder goes to an output-stage decision instead (#20).

**Tested** (`tests/unit/test_headroom.cpp`, 10 s windows):

| Case (Master Volume 1) | Peak | Test |
|---|---|---|
| reference chord: all sources, saw, filter open | 1.06 | within ±1 dB of 1.0 |
| init patch, 6 voices | 0.37 (−8.6 dBFS) | < 0.5 |
| init patch, 1 voice | 0.087 (−21 dBFS) | > 0.05 |
| **above full scale:** both oscillators pulse PW 0.2, Osc 2 +7 st, sub + noise, low voicing 24…55 | 1.71 (+4.6 dBFS) | pinned in (1.4, 2.0) |
| **above full scale:** HPF 100 Hz at resonance 1, pulse, all sources, cluster 40–45 | 5.12 (+14.2 dBFS) | pinned in (4.0, 6.5) |

The last two rows record a known problem; they are not acceptance criteria. A fix must update this table and the test together.

**Also above full scale.** These are simulated in the PR #124 review and are not tests:
- **LPF resonance 1 with Osc 2 → LPF Poly Mod** (pulse, amount −1, fc 1 kHz, cluster 40–45): 1.89 (+5.5 dBFS). The Poly Mod grid in `LPF_MODELS.md` (6.3–6.7 before the bus gain) agrees.
- **Effects at full mix** add level after the engine. Starting from the reference chord (1.06):

  | Effect | Peak after it |
  |---|---|
  | digital delay with feedback | 2.75 (+8.8 dBFS) |
  | spring | 2.32 (+7.3) |
  | room | 1.91 (+5.6) |
  | plate | 1.71 (+4.7) |
  | hall | 1.57 (+3.9) |

  Chorus adds no level.

**What the gain does not change:**
- Voice-level behaviour. The single-voice level pin in `tests/unit/test_newton_lowpass.cpp` measures `Voice` directly.
- The filter's drive. The gain is after the voices, so the mixer → LPF levels and the filter's saturation character are unchanged.
- The effects' gains. All effects are linear except the BBD delay, whose line input saturates (`tanh` in `BbdDelay.h`, INFERRED). Its input is now 11 dB quieter, so **the default BBD sound saturates less**: a behaviour change. Its tests drive it directly and still pass.
- **Existing tests** whose absolute amplitude thresholds were written for engine output now scale them by `kVoiceBusGain`, so their strength relative to the signal is unchanged:
  - `test_dsp_core.cpp`: the level-step ratio gate, the extreme-Poly-Mod blow-up bound, the PW asymmetry checks, and the LFO PW checks;
  - `test_lfo_noise.cpp`: the gain gate;
  - `test_plugin_latency.cpp`: the onset and pre-ringing thresholds.

## Still open (release blocker, project/blockers.md)

- **Output stage (NOC-DSP-VCA-001, #20).** Resonant patches reach about +14 dBFS (HPF) and +5.5 dBFS (LPF with Poly Mod). Non-resonant pulse voicings reach about +4.6 dBFS, and effects add up to about +9 dB more. Decide whether the output stage saturates or limits, with a rationale. It must not be a blanket tanh.
- **Mixer model** (NOC-DSP-MIX-001 part 2): the fixed `0.5` mixer gain inside `Voice`, level-dependent harmonics into the filter, per-voice gain spread, and a THD-vs-level curve.
