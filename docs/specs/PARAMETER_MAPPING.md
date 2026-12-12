# Parameter mapping — hardware units → engine units (NOC-RES-002)

Plug-in parameters use the **Prophet-6 program value ranges** (DOCUMENTED, OM p.79-80) so that NRPN (NOC-MIDI-001), presets (NOC-STATE-001) and the GUI share one value space. Conversion to engine units is done in one place, [`src/dsp/params/HardwareMapping.h`](../../src/dsp/params/HardwareMapping.h), tested by `tests/unit/test_hardware_mapping.cpp`.

**Every curve is INFERRED.** The hardware's internal scaling is UNVERIFIED and is to be calibrated against measurements (M10, NOC-CAL-*). The ranges themselves are DOCUMENTED.

## Mapping table

| Matrix ID | Plug-in ID | Hardware range | Default | Engine value | Curve (INFERRED unless noted) |
|---|---|---|---|---|---|
| osc1_freq / osc2_freq | osc1_freq / osc2_freq | 0–60, stepped | 24 | semitones = v − 24 | 1 step = 1 semitone; 24 = played note |
| osc2_fine | osc2_fine | 0–254 | 127 | cents = (v − 127)/127 × 50 | ±50 cents span DOCUMENTED (OM p.18); centre and linearity INFERRED |
| — (Nocturne extension) | osc1_fine | 0–254 | 127 | same as osc2_fine | the hardware has Fine on Osc 2 only |
| osc1_shape / osc2_shape | osc1_shape / osc2_shape | 0–254 | 127 | shape = v/254 (0 tri, 0.5 saw, 1 pulse) | linear morph; breakpoints UNVERIFIED |
| osc1_pw / osc2_pw | osc1_pw / osc2_pw | 0–255 | 127.5 | duty = 0.05 + 0.9 × v/255 | centre = square, narrow at both ends (DOCUMENTED); linear |
| mix_osc1 / mix_osc2 | osc1_level / osc2_level | 0–127 | 102 / 0 | level = v/127 | linear |
| mix_sub | sub_level | 0–127 | 0 | level = v/127 | linear |
| mix_noise | noise_level | 0–127 | 0 | level = v/127 | linear |
| lpf_cutoff / hpf_cutoff | lpf_cutoff / hpf_cutoff | 0–164 | 164 / 0 | Hz = 20000 × 2^((v − 164)/12) | 1 step = 1 semitone (consistent with key tracking, OM p.23); top = 20 kHz; 0 ≈ 1.5 Hz. The engine clamps the LPF at 10 Hz and the HPF at 5 Hz, so LPF 0–≈32 and HPF 0–≈20 sound the same until modulation lifts them |
| lpf_resonance / hpf_resonance | lpf_resonance / hpf_resonance | 0–255 | 0 | res = v/255 | linear. OM p.15 mentions 0–127 internally (conflict, NOC-RES-003) |
| lpf_env_amt | lpf_env_amount | 0–254 | 127 | amount = (v − 127)/127 | bipolar, centre 127 = 0 |
| lpf_key_amt | lpf_key_track | 0/1/2 | 0 (Off) | 0 / 0.5 / 1 octave per octave | Off / Half / Full (DOCUMENTED); was a 0–1 float before this change |
| fenv_* / aenv_* attack, decay, release | same IDs | 0–127 | A 17, D 80, R 77 | s = 0.0005 × 40000^(v/127) | exponential 0.5 ms … 20 s; range UNVERIFIED |
| fenv_sustain / aenv_sustain | same IDs | 0–127 | 0 / 127 | level = v/127 | linear |
| polymod_fenv_amt / polymod_osc2_amt | same IDs | 0–254 | 127 | amount = (v − 127)/127 | bipolar, centre 127 = 0 |
| slop | slop | 0–127 | 0 | slop = v/127 | linear (drift RMS itself is ∝ slop², VINTAGE_MODEL.md) |
| lfo_freq | lfo_freq | 0–254 | 102 (≈ 2.0 Hz) | Hz = 0.05 × 10000^(v/254) | exponential 0.05 … 500 Hz; with LFO Sync on, selects a clock division instead (table in MODULATION_MODEL.md §1.1, INFERRED) |
| lfo_initial_amt | lfo_initial_amt | 0–255 | 0 | depth = v/255 | linear |
| lfo_shape | lfo_shape | 0–4 | 0 | Lfo::Shape | order INFERRED (manual order) |
| — (global knob) | master_volume | 0–1 | 0.7 | gain | not a program parameter on the hardware; kept 0–1 |
| lfo_sync | lfo_sync | 0/1 | 0 | bool | appended after the 48 original IDs (hint 1, no release yet) |
| toggles | osc1_sync, osc2_low_freq, osc2_keyboard, vintage_mode, polymod_dest_*, lfo_dest_* | 0/1 | see Parameters.cpp | bool | — |

Defaults were chosen to keep the previous engine defaults (e.g. attack 17 → 2.07 ms, decay 80 → 0.40 s, release 77 → 0.31 s, osc 1 level 102 → 0.80), except the LPF, which now defaults to fully open (164) and the HPF, which defaults to fully closed (0, clamped to 5 Hz in the SVF).

## ID differences (permanent IDs are kept)

The plug-in IDs were fixed before the parameter matrix names settled. IDs are permanent, so the differences are recorded here rather than renamed: `osc1_level`↔`mix_osc1`, `osc2_level`↔`mix_osc2`, `sub_level`↔`mix_sub`, `noise_level`↔`mix_noise`, `lpf_env_amount`↔`lpf_env_amt`, `lpf_key_track`↔`lpf_key_amt`.

## Compatibility

No tagged release exists, so changing ranges under version hint 1 is allowed (CLAUDE.md). States saved by development builds before this change load with wrong values; NOC-STATE-001 adds versioned migration for anything after the first release.

## Not yet mapped
HPF env amount / key amount, velocity switches, amp env amount, glide, unison, arp/sequencer, effects, distortion, aftertouch and pedal parameters — added with their features.
