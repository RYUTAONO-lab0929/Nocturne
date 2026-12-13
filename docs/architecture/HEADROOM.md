# Output headroom and gain staging

Status: NOC-DSP-MIX-001 part 1 (refs #19) and NOC-DSP-VCA-001 part 2 (the output stage, refs #20). Gain staging and the output stage are INFERRED. Levels below are simulated engine output (48 kHz, velocity 1, peak after a 0.2 s onset, over 2 s for the "before" table and over 10 s for the tested table), not hardware measurements.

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

`SynthEngine::kVoiceBusGain` is −11 dB (0.2818). It scales the six-voice sum. In the plug-in, Master Volume comes later, after the distortion and effects (#150).

**Why this value.** It is a nominal gain-staging choice (INFERRED, not calibrated: NOC-CAL-*, U-OUT-2 in `docs/research/UNKNOWN_PARAMETERS.md`).

- The reference is a 6-note chord (48-52-55-60-64-67) with all four sources at full level, saw waves and the filter open. At Master Volume 1 it peaks at full scale within ±1 dB: 1.06 over 10 s.
- The cost is a quiet single note: the init patch plays one note at about −21 dBFS at Master 1, and about −24 dBFS at the default 0.7.
- The gain does **not** keep every patch below full scale. The theoretical per-voice ceiling is 0.5 × (1+1+1+1) = 2, which gives about +10.6 dBFS for six voices. The PR #124 review found the real cases below. A smaller gain would make every patch quieter and still not bound resonance or effects, so that remainder goes to an output-stage decision instead (#20).

**Tested** (`tests/unit/test_headroom.cpp`, 10 s windows):

| Case (Master Volume 1) | Peak | Test |
|---|---|---|
| reference chord: all sources, saw, filter open | 0.92 (1.06 before the mixer model) | within ±1 dB of 1.0 |
| init patch, 6 voices | 0.37 (−8.6 dBFS) | < 0.5 |
| init patch, 1 voice | 0.087 (−21 dBFS) | > 0.05 |
| **above full scale:** both oscillators pulse PW 0.2, Osc 2 +7 st, sub + noise, low voicing 24…55 | 1.27 (+2.1 dBFS; 1.15 after the mixer model, 1.71 before it; see below) | pinned in (1.15, 1.40) |
| **above full scale:** HPF 100 Hz at resonance 1, pulse, all sources, cluster 40–45 | 4.28 (+12.6 dBFS; 5.12 before the mixer model) | pinned in (3.8, 4.8) |

The last two rows record a known problem; they are not acceptance criteria. A fix must update this table and the test together. The mixer's summing stage (NOC-DSP-MIX-001 part 2, `MIXER_MODEL.md`) changed the three rows above; the other figures in this document were simulated before it and are not re-measured.

**Pulse voicing record (NOC-DSP-MIX-002, #145).** The recorded 1.15 went stale. Bisecting the DSP commits with the same patch and notes gives (simulated; the peak of the test's window, 0.2–10 s after note-on):

| Commit | Peak |
|---|---|
| #136 (mixer model) | 1.146 |
| #138 | 1.146 |
| **#140** (Shape morph) | **1.270** |
| #142 | 1.270 |
| #144 | 1.270 |
| #149 | 1.270 |
| #166 (main) | 1.270 |

#140 alone moved it. It changed the pulse so that the high part falls at the end of the cycle, its rising edge where the saw resets (`OSC_MORPH.md`). That changes where the pulse's edges fall against the sub oscillator and the other voices. That this is why the low voicing's peaks add higher is INFERRED: the mechanism was not isolated further.

The single 1.146 → 1.270 step is one phase realisation. The free-running oscillators realign, so the peak depends on the window. Over twelve consecutive windows (review of #167; the first is the test window, the others are 10 s each):

| Build | Peak per 10 s window | Range |
|---|---|---|
| before #140 (698266f) | 1.146, 1.192, 1.084, 1.180, 1.142, 1.160, 1.189, 1.149, 1.158, 1.061, 1.151, 1.160 | 1.06–1.19 |
| from #140 (29a9e0e; main agrees to 0.001) | 1.270, 1.140, 1.286, 1.269, 1.206, 1.311, 1.189, 1.235, 1.206, 1.293, 1.194, 1.276 | 1.14–1.31 |

So #140 raises the level by about +0.09 on average (window means 1.148 → 1.240), and the highest window reaches 1.31 (+2.35 dBFS). 1.27 is the test window's peak, not the maximum. The test range was re-centred on the record, ±10 %: it went from (1.0, 1.3) to (1.15, 1.40). The pre-#140 value in the test window (1.146) is just below the new lower bound, but other windows of that waveform pass it, so the range is not a reliable revert detector. A real guard would need a statistic over several windows, which is out of scope here.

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

## Part 2: the output stage (NOC-DSP-VCA-001, #20)

`dsp::OutputStage` (`src/dsp/output/OutputStage.h`) is the plug-in's last block, after the effects and Master Volume, on each channel.

- **At or below the knee (−1 dBFS, 0.891)** the output is the input, bit for bit. Every patch that stays under it is unchanged by this stage, for example the init patch: 0.37 for a 6-note chord at Master 1, 0.087 for one note.
- **Above the knee** it rounds peaks off (narrowly, see below): `y = knee + w·tanh((|x| − knee)/w)` with `w = 1 − knee`. The slope is 1 at the knee (no corner), the curve is monotonic and odd, and it approaches full scale without reaching it. 0 dBFS in gives 0.974 out; anything louder stays below 1.0, also infinity. NaN becomes 0.
- **Where it acts:** the reference chord at Master 1 (0.92 with the mixer model; 1.06 before it) is just above the knee and is slightly rounded. At the default Master 0.7 it stays below it (0.74). Other voicings are louder: all four sources open on the init oscillator shape already reach the knee at Master 0.7 (0.996 in the plug-in test below). The loud cases in the tables above are clipped hard: the HPF-resonance cluster (4.28 at the engine; 5.12 before the mixer model) comes out at the ceiling.

**How soft it is.** The soft region is narrow: `w` is only 0.109. The output is 0.999 at +1.6 dBFS in and reaches the float ceiling (0.99999994) at +4.6 dBFS in. So above about +2 dBFS it is a clipper with flat tops: LPF resonance with Poly Mod (+5.5, before the mixer model), the HPF-resonance cluster (+12.6) and every effects case in the table above are clipped at the host rate, not just rounded. The pulse voicings are at the edge of that region. At +2.1 dBFS (since the in-phase pulse, #140) the stage outputs about 0.9998, so the tops are effectively flat. At +1.2 (the mixer model before #140) they were rounded. At +4.6 (before the mixer model) they were clipped.

**Why this design** (INFERRED, U-OUT-2; nothing here is a hardware measurement):
- **What it is for.** It bounds the plug-in's *sample* peaks, like an analog output amplifier that passes its signal unchanged until it runs into its supply rails and then flattens the peaks. That protects the Standalone app's audio output (no host mixer behind it) and keeps the plug-in's own bus inside full scale. It is not a true-peak limiter: flat tops at 0.99999994 can still give inter-sample peaks above 0 dBTP.
- **The user stays in control.** Master Volume comes right before the stage, so lowering it always keeps a patch under the knee, bit-exact.

- **Not "no stage" (float output, the DAW copes).** Many soft synths do that, and in a DAW the float mix would survive. But the Standalone app has no float mixer after it, and a patch at +14 dBFS would also be +14 dBFS in every user's bounce. The analog instrument has an output that clips; float output past 0 dBFS has no analog counterpart.
- **Not a blanket tanh:** a tanh on every sample would colour every patch, also quiet ones, and change their level.
- **Not a gain-riding limiter:** it would pump whole chords, need lookahead (more latency on top of the LPF's 47 samples), and is not how an analog output behaves.
- **Not oversampled (yet):** a 2x clipper would cut the aliasing of overs, at the cost of another half-band pair and more latency. Overs are the exception at sane Master levels; if they turn out to matter, this is the first upgrade (#19 / #24).
- **Not per-voice VCA saturation:** MASTER_PLAN asks for a VCA nonlinearity only if measurement justifies it (NOC-CAL-*).
- **No user switch:** none was added, so no permanent parameter ID was spent.

**Costs, knowingly accepted:**
- It runs at the host rate, so overs alias. It does nothing below the knee; only overs are affected.
- Per-channel processing: when one side is clipped and the other is not, the stereo image of the peaks shifts a little.
- It is always on: there is no parameter to switch it off.
- **Frozen at the first tagged release.** After that, changing `kKnee` or the curve changes how saved projects render: it is then a documented sound change (release notes) or needs versioning.

**Tests:**
- `tests/unit/test_output_stage.cpp`: identity at every 1e-5 step up to the knee and for the 1000 floats just below it, in both signs; the curve values at 0 dBFS and +3.5 dBFS; slope at the knee; monotonic, odd and bounded up to +30 dBFS and at ±infinity; NaN gives 0.
- `tests/integration/test_plugin_output.cpp`, stereo and mono buses:
  - the HPF-resonance cluster through the real plug-in stays below 1.0 on every channel, and above 0.98, so the stage was really engaged;
  - **after the effects:** all sources open on the init patch, six notes, Master 0.5 (0.79 dry, under the knee), through a test effect that lifts the left channel ×3 ends just under full scale (mono: the ×1.75 fold too), while the right channel (×0.5) stays equal to half the dry signal within 1e-6.
- Mutants that remove the stage, apply it to the left channel only, apply it on stereo buses only, move it before the effects, move the knee to 0.5, or replace the curve with a hard clip each fail.

`tests/unit/test_headroom.cpp` still measures the engine output before this stage. Its characterisation rows above full scale stay, because they describe what the stage receives.

## Master Volume at the outputs (NOC-DSP-VOL-001, #150)

Order in the plug-in: voices → bus gain → distortion → effects → **Master Volume** → output stage. Master Volume at the L/R outputs is DOCUMENTED (OM p.15); its exact place relative to the output stage, and the stage itself, are INFERRED (U-OUT-2).

- **Before or after the output stage?** Before it. The stage's knee then stays a fixed level at the outputs. Turning Master Volume down always brings a patch below the knee, where the stage is the identity. After the stage, a loud patch would stay rounded off at any volume.
- **Headroom effect.** The distortion and the effects now always see the voices at full Master Volume. With the voice bus gain, the reference chord reaches about full scale into them; effect feedback can still exceed it, but the effects are float and the output stage catches what reaches the outputs. Lowering Master Volume no longer lowers the level into the effects or the distortion's drive.
- **Sound change for saved projects (intended).** Before #150 the distortion and the effects saw the bus × Master Volume; now they see the bus alone. At the default Master 0.7 that is 3.1 dB more drive into them (1 / 0.7). Patches therefore render differently when:
  - the distortion is above 0 at any Master Volume below 1 (more harmonics);
  - a nonlinear effect is on: the BBD delay saturates (`BbdDelay.h`);
  - any effect is on, to a smaller degree: v · effect(x) and effect(v · x) round differently in float (a few ulp when v is not a power of two), and the delays' flush threshold (`flushTiny`, 1e-15) now acts on the full-level signal;
  - Master Volume moves while a delay or reverb tail rings: the tail now follows the knob at once (an output level), where it used to keep the level it was captured at.
- **What does not change (bit for bit).** With distortion 0 and the effects off, the output is as before when Master Volume is constant within a block. With linear effects on it matches only up to float rounding (see above). The volume is applied as (sum × bus gain) × volume with the same 20 ms smoother, in the engine or at the outputs. Small exceptions:
  - **First prepare with a restored Master other than 0.7.** The old build glided from 0.7 to the restored value over the first 20 ms; the new one starts at it.
  - **Very quiet tails.** The engine's `sanitize` (flush below 1e-20) now runs before the volume, so a sample between 1e-20 and 1e-20 / volume is kept, where it was flushed to 0. This is far below audibility and is not a denormal.
  - **A Master Volume change inside a block** (host automation read at a later MIDI event) starts its glide at the block start rather than at that event.
  - **Engine-only stereo with Pan Spread.** The engine now rounds as (x × bus) × volume there too, so this output can differ from the previous build by 1 ulp.
- **Tests:**
  - `tests/unit/test_master_volume.cpp`: the engine with its volume off, plus `MasterVolume`, equals the engine with its volume on, bit for bit, on the mono and Pan Spread paths, with knob moves;
  - `test_plugin_output.cpp`: with the distortion at full, half the volume gives exactly half the output, so the distortion's harmonic content does not change; the same through a saturating test effect;
  - `test_plugin_fx.cpp`: the distortion reference model, bit for bit, in the new order.

## Pan Spread (NOC-STEREO-001, #35)

Pan Spread uses a balance law: a voice stays at unity on its own side and is scaled by 1 − w on the other. A channel therefore never carries more than the sum of the voices' magnitudes, the same worst-case bound as the centred mono sum, so the knee and limits above still hold. Within one sample a panned channel can be louder than the mono sum when voices cancel in the sum (for example two detuned voices in anti-phase); it cannot exceed the bound.

## Still open

- **Levels that the stage now clips hard.** The HPF-resonance cluster (+12.6 dBFS into the stage), LPF resonance with Poly Mod (+5.5 dBFS, simulated before the mixer model) and effects with feedback (up to +9 dB) are audibly saturated at Master 1. The pulse voicings dropped from +4.6 to +1.2 dBFS with the mixer model (NOC-DSP-MIX-001 part 2, `MIXER_MODEL.md`) and rose to +2.1 dBFS (about +2.35 at worst) with the in-phase pulse (#140). Whether the resonant levels are right is a question for the filter models and for calibration (NOC-CAL-*), not for the output stage.
- **Mixer model** (NOC-DSP-MIX-001 part 2): done for the summing stage and its THD-vs-level curve (`MIXER_MODEL.md`). Still open: a per-voice spread of the mixer gain, and the levels of the resonant cases above, which belong to the filter models.
