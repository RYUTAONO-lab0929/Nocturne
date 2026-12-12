# Output headroom and gain staging

Status: NOC-DSP-MIX-001 part 1 (refs #19). Gain staging is INFERRED. Levels below are simulated engine output (48 kHz, velocity 1, peak over 2 s after a 0.2 s onset), not hardware measurements.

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
| Osc 2 → LPF Poly Mod at full, fc 300 Hz, res 1 | 1.20 | 4.08 (+12.2 dBFS) |

## Part 1: a voice-bus gain

`SynthEngine::kVoiceBusGain` is −11 dB (0.2818). It scales the six-voice sum before Master Volume.

**Why this value.** It is the largest round dB value for which the loudest non-resonant patch stays at about full scale. That patch has all four sources at full level with the filter open, played as a 6-note chord at Master Volume 1. So a non-resonant patch cannot clip the output however it is mixed. The value is a gain-staging choice (INFERRED); it is not calibrated against hardware (NOC-CAL-*).

**Results, all tested in `tests/unit/test_headroom.cpp`:**

| Case | Peak | Bound in the test |
|---|---|---|
| all sources, filter open, 6-note chord, Master 1 | 0.998 | (0.85, 1.1) |
| init patch, 6-note chord, Master 1 | 0.36 (−8.8 dBFS) | < 0.5 |
| init patch, 1 voice, Master 1 | 0.087 (−21 dBFS) | > 0.05 |
| resonant Poly Mod chord, default Master (0.7) | 0.85 | < 1.0 |
| resonant Poly Mod chord, Master 1 | 1.22 (+1.7 dBFS) | < 1.3 |

**What it does not change:**
- Voice-level behaviour. The single-voice level pin in `tests/unit/test_newton_lowpass.cpp` measures `Voice` directly, so it stays meaningful.
- The filter's drive. The gain comes after the voices, so the mixer → LPF levels, and with them the filter's saturation character, are unchanged.
- The effects' gains. They follow the engine and now see an input 11 dB quieter. All of them are linear except the BBD delay, whose line input saturates (`tanh` in `BbdDelay.h`, INFERRED). The BBD therefore saturates less for the same patch. Its tests drive it directly and still pass.

## Still open

- **Resonant extremes at Master 1** still reach about +1.7 dBFS (the loudest case found). Whether the output stage should saturate softly (a VCA or output-amplifier model with a rationale) is a decision for NOC-DSP-VCA-001 (#20). It must not be a blanket tanh.
- **Mixer model** (NOC-DSP-MIX-001 part 2): this covers the fixed `0.5` mixer gain inside `Voice`, level-dependent harmonics into the filter, and per-voice gain spread. A THD-vs-level curve is required.
