# Nocturne user manual

This manual describes what **Nocturne** does today, control by control. Nocturne is
an original six-voice, analog-style software synthesizer for macOS on Apple silicon
(VST3, AU and Standalone). It was designed through a clean-room study of the
Sequential Prophet-6's architecture. It is not affiliated with or endorsed by
Sequential LLC, and "Prophet-6" is used only to name the instrument that was studied.
Sequential, Prophet-6 and related names are trademarks of their owners.

Everything here is written about Nocturne's own behaviour. Where the manual compares
with the hardware it gives a page reference to the hardware's documentation
(`[OM p.N]` = Prophet-6 Operation Manual, `[ADD p.N]` = the OS 1.6.7 addendum) and an
evidence tag:

- **DOCUMENTED**: the hardware's documentation says so.
- **INFERRED**: Nocturne's own choice, reasoned from the documentation; the hardware
  may differ.
- **UNVERIFIED**: unknown on the hardware; Nocturne uses a placeholder.
- **UNSUPPORTED**: not a hardware feature (a Nocturne-only setting).

No hardware measurements exist yet. Nocturne does **not** claim to sound like a
Prophet-6. Ranges, curves and timings that the manual gives in seconds, hertz,
octaves or decibels are Nocturne's choices (INFERRED) unless it says otherwise. The
open questions are listed in [UNKNOWN_PARAMETERS.md](../research/UNKNOWN_PARAMETERS.md).

Contents: [Quick start](#quick-start) · [Signal flow](#signal-flow) ·
[Using the panel](#using-the-panel) · [Controls](#controls) ·
[Voices, unison and chord memory](#voices-unison-and-chord-memory) ·
[Effects](#effects) · [Global settings](#global-settings) · [MIDI](#midi) ·
[Presets and state](#presets-and-state) ·
[Known differences from the hardware](#known-differences-from-the-hardware) ·
[Troubleshooting](#troubleshooting)

## Quick start

1. Install Nocturne (see the [README](../../README.md#install-update-uninstall)) and
   load it on a MIDI (instrument) track in your DAW, or open `Nocturne.app`.
2. Play. The initial patch is a single sawtooth (Osc 1) through an open low-pass
   filter with a short amp envelope.
3. Turn **Filter > Cutoff** down and **Resonance** up, then raise **Env Amt** to let
   the filter envelope open the filter on every note.
4. Bring in **Mixer > Osc 2**, detune it with **Oscillator 2 > Fine**, and add
   **Vintage > Slop** for slow analog-style drift.
5. Switch **Effects > FX On** on and pick an effect for **Effect A** and **Effect B**.

## Signal flow

Each of the six voices has its own copy of everything up to the VCA:

```
            Osc 2 (master) ──sync──▶ Osc 1 (slave) ──▶ Sub (triangle, 1 octave below Osc 1)
               │                        │                  │
               │      white noise       │                  │
               ▼          ▼             ▼                  ▼
          ┌──────────────── Mixer (4 levels, soft overdrive above a knee) ────────────────┐
                                         ▼
                      HP filter (2-pole) ──▶ LP filter (4-pole, self-oscillating)
                                         ▼
                      VCA (amp envelope × Amount × velocity, LFO, aftertouch)
                                         ▼
                      Pan Spread (voices alternate left / right)
   all six voices ──▶ sum ──▶ Distortion ──▶ Effect A ──▶ Effect B ──▶ Master Volume ──▶ output stage ──▶ L / R
```

Modulation inside each voice: the filter envelope (to both filters and to Poly Mod),
the amp envelope (to the VCA), Poly Mod (the voice's own filter envelope and Osc 2,
to Osc 1's pitch, shape and pulse width and to both filter cutoffs), key tracking
and velocity. Shared by all voices: one LFO, the mod wheel, aftertouch (channel
pressure) and the pitch wheel.

Evidence: the order of the two filters is a hypothesis (HPF first, INFERRED; the
hardware order is UNVERIFIED, U-FLT-5, [FILTER_ORDER.md](../architecture/FILTER_ORDER.md)),
and so is the place of the distortion before the effects (U-OUT-3). The full
diagram with page references is in [SIGNAL_FLOW.md](../specs/SIGNAL_FLOW.md); the
engine itself is described in [DSP_ARCHITECTURE.md](../architecture/DSP_ARCHITECTURE.md).

**Latency.** Below a 176.4 kHz sample rate the LP filter runs at twice the sample
rate, which delays the whole output by 47 samples (about 1 ms at 48 kHz). Nocturne
reports this to the host, so DAWs compensate for it. From 176.4 kHz up the latency
is 0.

## Using the panel

The editor shows every control, grouped into the sections listed below, on a
piano-black panel in a walnut frame. From the top:

| Row | Sections |
|---|---|
| 1 | Poly Mod · Oscillator 1 · Oscillator 2 |
| 2 | Mixer · Filter · HP Filter · Velocity |
| 3 | LFO · Env (Filter) · Env (Amplifier) |
| 4 | Clock · Arpeggiator · Sequencer (with the step editor) |
| 5 | Aftertouch · Chord · Vintage |
| 6 | Effects · Globals · Master |
| under the gold rule | Glide · Voice, the value display, the preset displays (BANK, PROGRAM, name) and the logo |

The first three rows follow the hardware-style layout of Nocturne's design concept;
rows 4 to 6 hold the sections that concept does not show (row 4 in the order of the
hardware's clock, arpeggiator and sequencer). The display at the bottom
shows the value of the control you moved last, with its name. Captions are printed
in capitals on the panel.

- **Knobs**: drag up or down (hold Shift or Cmd for fine moves), use the mouse wheel,
  or focus the knob and use the arrow keys (Shift = fine), Page Up / Page Down (big
  steps) and Home / End (minimum / maximum). Double-click resets the knob to its
  default. While a knob is hovered or dragged its value is shown under it, with units.
- **Switches** (on / off) toggle with a click.
- **Menus** (choice controls) open with a click.
- **LED columns** (the filters' Keyboard and the LFO Shape): click a row to select
  it; its LED lights. With the column focused, the arrow keys step through the
  choices and Home / End select the first / last.
- **Right-click** (or Ctrl-click on macOS) a control for its MIDI-learn menu (below); this never
  moves the control. Right-click an empty part of the panel for **Undo**, **Redo**,
  **Size** and **MPE**; **Shift+F10** opens the same menu from the keyboard, next to the
  focused control or at the panel's centre (arrow keys and Return choose; some hosts
  keep the key for themselves; it does nothing while the preset browser is open).

**Undo and redo.** Each edit you make on the panel is one step: a whole knob drag, a
wheel notch, a key press, a switch click, a menu choice. **Cmd+Z** undoes the last
step and **Cmd+Shift+Z** redoes it (Ctrl+Z / Ctrl+Shift+Z on Windows and Linux), or use
the background menu. The last 100 steps are kept. Host automation and received MIDI
are not panel edits and are not undone; loading a session or preset clears the
history. When there is nothing to undo or redo, and for every other key, the key goes
on to your DAW, so its own shortcuts keep working. While you hold a control (in the
middle of a drag), Cmd+Z and Cmd+Shift+Z are ignored (not passed to your DAW either);
press them again after you let go. (Some hosts keep keyboard focus
for themselves; then use the menu, or the host's own undo.)

**Size.** Right-click the background and pick **Size**: 75 %, 100 %, 125 %, 150 % or
200 % of the standard 1360 × 1016 px. In hosts that let you resize plug-in windows you
can also drag the window edge to any size in between; the panel keeps its
proportions. The size is saved with your project. On a Retina display the panel is
drawn at the display's full resolution at every size.

**MIDI learn.** Right-click a control and choose **MIDI Learn**: the control glows red.
Move a knob or fader on your MIDI controller; its CC is assigned to the control and
the glow goes out. **Forget MIDI Mapping** (it shows the CC) removes the assignment,
**Cancel MIDI Learn** stops waiting. Rules:

- One CC per control: learning a control again moves it to the new CC, and learning a
  CC that another control has takes it over.
- A learned CC **overrides the fixed CC map** for that CC only (e.g. if you learn CC 102
  for Resonance, CC 102 no longer moves the Cutoff). The fixed CCs of other numbers
  and all NRPNs keep working.
- CC 0, 1, 6, 32, 38, 64, 96–101 and 120–127 cannot be learned (bank select, mod
  wheel, sustain, NRPN and channel-mode messages); learning ignores them and waits for
  the next CC.
  Actions (Chord Learn, the sequencer's Record and step buttons) cannot be learned.
- Learned CCs are received on every channel, scaled like the fixed CCs (see MIDI),
  played at once, and saved with your project. They are 7-bit (0–127): a CC's 14-bit
  partner (CC n + 32) is not combined with it.

Opening or closing the editor does not change the sound.

## Controls

How to read the tables:

- **Control**: the caption on the panel. The host shows the longer parameter name
  (for example "LPF Cutoff"), which the descriptions also give.
- **ID**: the permanent parameter ID. Sessions, preset files and automation use it.
- **Range**: the parameter's own range, then what the panel and the host display.
  Choice controls list their choices in index order (index 0 first).
- **Default**: the value of the initial patch (and of a double-click reset).
- **Auto**: whether the host can automate the control.
- **HW CC / NRPN**: the controller and NRPN numbers the *hardware* documents for the
  same function, from [PARAMETER_MATRIX.csv](../specs/PARAMETER_MATRIX.csv) (OM
  p.76, p.79-80). Nocturne **receives** every number listed here and moves the
  control (see [MIDI](#midi) for the value rules and timing); it does not send them.
  "—" = no documented number: use your DAW's automation or its own MIDI mapping.

Bipolar controls (0–254) have their zero at the centre, 127. Bipolar percentages run
from −100 % (full negative) through 0 % to +100 %.

<!-- controls:begin -->

### Poly Mod

Poly Mod lets two sources in each voice modulate parts of the same voice: that
voice's own **filter envelope** and its own **Osc 2** output (at audio rate, so it
can do FM). The two amounts are added and sent to every destination that is
switched on. [OM p.36-37] DOCUMENTED for the sources, amounts and destinations; the
full-scale depths are INFERRED (U-PM-1).

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Filter Env | `polymod_fenv_amt` | 0–254, shown −100 % … +100 % | 127 (0 %) | Yes | NRPN 143 |
| Osc 2 | `polymod_osc2_amt` | 0–254, shown −100 % … +100 % | 127 (0 %) | Yes | NRPN 144 |
| Freq 1 | `polymod_dest_freq1` | Off / On | Off | Yes | NRPN 145 |
| Shape 1 | `polymod_dest_shape1` | Off / On | Off | Yes | NRPN 146 |
| PW 1 | `polymod_dest_pw1` | Off / On | Off | Yes | NRPN 147 |
| LP Filter | `polymod_dest_lpf` | Off / On | Off | Yes | NRPN 148 |
| HP Filter | `polymod_dest_hpf` | Off / On | Off | Yes | NRPN 149 |

- **Filter Env** (`polymod_fenv_amt`) — "Poly Mod Filter Env". How much of the
  voice's filter envelope goes into Poly Mod, positive or negative. Combined with the
  filter's own Env Amt it can reshape the filter sweep (the hardware's "response"
  technique, [OM p.25-26]); in Nocturne both paths currently scale the same way, so
  the combination only changes the depth (INFERRED, U-ENV-3, [#25](https://github.com/RYUTAONO-lab0929/Nocturne/issues/25)).
- **Osc 2** (`polymod_osc2_amt`) — "Poly Mod Osc 2". How much of Osc 2's waveform
  goes into Poly Mod. With **Freq 1** on this is frequency modulation of Osc 1 by
  Osc 2; with Osc 2's **Low Freq** on, Osc 2 acts as a second, per-voice LFO.
- **Freq 1** (`polymod_dest_freq1`) — "Poly Mod Dest Freq 1". Sends Poly Mod to
  Osc 1's pitch, exponentially, ±4 octaves at full amount (INFERRED). The sub
  oscillator follows Osc 1.
- **Shape 1** (`polymod_dest_shape1`) — "Poly Mod Dest Shape 1". Moves Osc 1's
  shape by up to its whole range (clamped at the ends, INFERRED).
- **PW 1** (`polymod_dest_pw1`) — "Poly Mod Dest PW 1". Moves Osc 1's pulse width by
  up to ±45 % of the cycle, kept within 2–98 % (INFERRED). Only heard when Osc 1's
  shape contains the pulse.
- **LP Filter** (`polymod_dest_lpf`) — "Poly Mod Dest LP Filter". Moves the LP
  filter cutoff by up to ±7 octaves (INFERRED).
- **HP Filter** (`polymod_dest_hpf`) — "Poly Mod Dest HP Filter". Moves the HP
  filter cutoff by up to ±7 octaves (INFERRED).

### Oscillator 1

Each voice has two band-limited oscillators whose shape morphs continuously from
triangle through sawtooth to pulse [OM p.17-18]. The phase runs freely (it is not
reset on a new note). The morph model is described in
[OSC_MORPH.md](../architecture/OSC_MORPH.md) (INFERRED; the hardware's morph curve is
UNVERIFIED, U-OSC-1).

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Frequency | `osc1_freq` | 0–60 in semitone steps, shown −24 st … +36 st | 24 (0 st) | Yes | CC 67 · NRPN 0 |
| Fine | `osc1_fine` | 0–254, shown −50 ct … +50 ct | 127 (0 ct) | Yes | — |
| Shape | `osc1_shape` | 0–254, shown as the raw value | 127 (sawtooth) | Yes | CC 70 · NRPN 3 |
| Pulse Width | `osc1_pw` | 0–255, shown as the raw value | 127.5 (square) | Yes | CC 71 · NRPN 4 |
| Sync | `osc1_sync` | Off / On | Off | Yes | NRPN 1 |

- **Frequency** (`osc1_freq`) — "Osc 1 Frequency". Coarse tuning in semitones.
  24 plays the note you press; each step is one semitone, so the range is two
  octaves down to three octaves up. The 0–60 range is DOCUMENTED [OM p.18, p.79];
  which value is "in tune" is INFERRED (U-OSC-3).
- **Fine** (`osc1_fine`) — "Osc 1 Fine". Fine tuning, ±50 cents, linear. A Nocturne
  addition: the hardware has a fine control on Osc 2 only, so there is no hardware
  number for it.
- **Shape** (`osc1_shape`) — "Osc 1 Shape". 0 = triangle, 127 = sawtooth,
  254 = pulse. From 0 to 127 the triangle's peak slides to the end of the cycle until
  it becomes a sawtooth (the level stays even); from 127 to 254 the sawtooth
  crossfades into the pulse.
- **Pulse Width** (`osc1_pw`) — "Osc 1 Pulse Width". The pulse's duty cycle. The
  centre is a square wave; it narrows toward both ends (5 % … 95 % of the cycle,
  linear, INFERRED; U-OSC-2). Only audible where the shape contains the pulse
  (above 127).
- **Sync** (`osc1_sync`) — "Osc 1 Sync". Hard sync: Osc 1 restarts its cycle
  whenever Osc 2 starts a new one, so Osc 2 sets the pitch and Osc 1's Frequency
  changes the timbre [OM p.19]. The reset is band-limited.

### Oscillator 2

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Frequency | `osc2_freq` | 0–60 in semitone steps, shown −24 st … +36 st | 24 (0 st) | Yes | CC 75 · NRPN 5 |
| Fine | `osc2_fine` | 0–254, shown −50 ct … +50 ct | 127 (0 ct) | Yes | CC 76 · NRPN 6 |
| Shape | `osc2_shape` | 0–254, shown as the raw value | 127 (sawtooth) | Yes | CC 78 · NRPN 8 |
| Pulse Width | `osc2_pw` | 0–255, shown as the raw value | 127.5 (square) | Yes | CC 79 · NRPN 9 |
| Low Freq | `osc2_low_freq` | Off / On | Off | Yes | NRPN 10 |
| Keyboard | `osc2_keyboard` | Off / On | On | Yes | NRPN 11 |

- **Frequency** (`osc2_freq`) — "Osc 2 Frequency". As Osc 1's Frequency.
- **Fine** (`osc2_fine`) — "Osc 2 Fine". ±50 cents (span DOCUMENTED [OM p.18];
  centre at 127 and linear law INFERRED). Detune Osc 2 slightly against Osc 1 for a
  thicker sound.
- **Shape** (`osc2_shape`) — "Osc 2 Shape". As Osc 1's Shape.
- **Pulse Width** (`osc2_pw`) — "Osc 2 Pulse Width". As Osc 1's Pulse Width.
- **Low Freq** (`osc2_low_freq`) — "Osc 2 Low Freq". Drops Osc 2 seven octaves
  (1/128 of its pitch, e.g. A3 → 1.7 Hz), so it can serve as a slow per-voice
  modulation source through Poly Mod [OM p.19]. The ratio is INFERRED (U-OSC-4).
- **Keyboard** (`osc2_keyboard`) — "Osc 2 Keyboard". On: Osc 2 follows the notes.
  Off: Osc 2 ignores them and stays at C4 (plus its Frequency and Fine and the pitch
  wheel), which is useful for drones and fixed-pitch modulation [OM p.19]. The C4
  base note is INFERRED. Glide moves Osc 2 only when Keyboard is on.

### Mixer

The four sources are summed before the filters. One source at full level passes
cleanly; several sources near full level drive the summing stage into a soft,
slightly asymmetric overdrive, as the hardware's mixer can be overdriven [OM p.21].
The curve is INFERRED (U-FLT-3, [MIXER_MODEL.md](../architecture/MIXER_MODEL.md)).

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Osc 1 | `osc1_level` | 0–127, shown as the raw value | 102 | Yes | CC 69 · NRPN 2 |
| Osc 2 | `osc2_level` | 0–127, shown as the raw value | 0 | Yes | CC 77 · NRPN 7 |
| Sub | `sub_level` | 0–127, shown as the raw value | 0 | Yes | CC 8 · NRPN 27 |
| Noise | `noise_level` | 0–127, shown as the raw value | 0 | Yes | NRPN 32 |

- **Osc 1** (`osc1_level`) — "Osc 1 Level". Level of Osc 1, linear.
- **Osc 2** (`osc2_level`) — "Osc 2 Level". Level of Osc 2, linear. Off in the
  initial patch.
- **Sub** (`sub_level`) — "Sub Level". A triangle wave one octave below Osc 1
  [OM p.21]. It is derived from Osc 1, so it follows Osc 1's pitch, modulation and
  sync (derivation INFERRED, U-OSC-5).
- **Noise** (`noise_level`) — "Noise Level". White noise, one independent generator
  per voice [OM p.21].

### Filter

The low-pass filter: four poles (24 dB per octave), resonant, and able to
self-oscillate [OM p.22]. Nocturne's model is a generic nonlinear four-stage
cascade solved at twice the sample rate. It is **not** a model of the hardware
circuit and is not calibrated (INFERRED, [LPF_MODELS.md](../architecture/LPF_MODELS.md)).

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Cutoff | `lpf_cutoff` | 0–164 in semitone steps, shown 1.54 Hz … 20.0 kHz | 164 (20.0 kHz) | Yes | CC 102 · NRPN 45 |
| Resonance | `lpf_resonance` | 0–255, shown as the raw value | 0 | Yes | CC 103 · NRPN 46 |
| Env Amt | `lpf_env_amount` | 0–254, shown −100 % … +100 % | 127 (0 %) | Yes | CC 47 · NRPN 77 |
| Keyboard | `lpf_key_track` | Choices: Off / Half / Full | Off | Yes | CC 104 · NRPN 47 |

- **Cutoff** (`lpf_cutoff`) — "LPF Cutoff". Each step is one semitone; the top
  (164) is 20 kHz (scale INFERRED, U-FLT-1). The engine does not go below 10 Hz, so
  values under about 32 sound the same until modulation raises the cutoff.
- **Resonance** (`lpf_resonance`) — "LPF Resonance". Emphasis at the cutoff. Near
  the top of the range the filter oscillates by itself and produces a sine-like tone
  that follows Cutoff and key tracking. The hardware's resonance range (0–127 vs
  0–255) is discussed in [REFERENCES.md](../research/REFERENCES.md) #4.
- **Env Amt** (`lpf_env_amount`) — "LPF Env Amount". How far the filter envelope
  moves the cutoff, up (positive) or down (negative); ±7 octaves at full amount
  (INFERRED, U-FLT-6).
- **Keyboard** (`lpf_key_track`) — "LPF Key Amount". How the cutoff follows the
  note: Off; Half (half an octave per octave); Full (one octave per octave), pivoting
  on middle C (C4). The three settings are DOCUMENTED [OM p.23]; the pivot is
  INFERRED.

### HP Filter

A two-pole (12 dB per octave) resonant high-pass filter in each voice [OM p.22], a
state-variable design. Used together with the low-pass filter it gives a band-pass.

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Cutoff | `hpf_cutoff` | 0–164 in semitone steps, shown 1.54 Hz … 20.0 kHz | 0 (1.54 Hz, open) | Yes | CC 106 · NRPN 49 |
| Resonance | `hpf_resonance` | 0–255, shown as the raw value | 0 | Yes | CC 107 · NRPN 50 |
| Env Amt | `hpf_env_amount` | 0–254, shown −100 % … +100 % | 127 (0 %) | Yes | CC 54 · NRPN 82 |
| Keyboard | `hpf_key_track` | Choices: Off / Half / Full | Off | Yes | CC 108 · NRPN 51 |

- **Cutoff** (`hpf_cutoff`) — "HPF Cutoff". Same scale as the LP filter. The engine
  does not go below 5 Hz, so the bottom of the range (under about 20) is fully open.
- **Resonance** (`hpf_resonance`) — "HPF Resonance". From no emphasis (Q 0.5) up to
  a sharp peak (Q 10). In Nocturne's model the HP filter does not self-oscillate;
  whether the hardware's does is UNVERIFIED (U-FLT-4).
- **Env Amt** (`hpf_env_amount`) — "HPF Env Amount". The same filter envelope moves
  the HP cutoff, with its own bipolar amount and the same ±7-octave range as the LP
  filter (INFERRED).
- **Keyboard** (`hpf_key_track`) — "HPF Key Amount". Off / Half / Full, as the LP
  filter's.

### Velocity

The panel's VEL section, as in the approved concept: where key velocity acts, and how
velocity is curved before it is used. The three switches are per program [OM p.23, p.28];
the curve is global on the hardware [OM p.16] and saved with the session here.

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Filter | `lpf_velocity` | Off / On | Off | Yes | CC 105 · NRPN 48 |
| HP Filter | `hpf_velocity` | Off / On | Off | Yes | CC 109 · NRPN 52 |
| Amp | `aenv_velocity` | Off / On | On | Yes | CC 41 · NRPN 71 |
| Curve | `vel_curve` | Choices: Curve 1 / Curve 2 / Curve 3 / Curve 4 / Curve 5 / Curve 6 / Curve 7 / Curve 8 | Curve 4 | Yes | NRPN 1041 |

- **Filter** (`lpf_velocity`) — "LPF Velocity". When on, the note's velocity
  (after the velocity curve) scales Env Amt, so harder notes open the filter further
  [OM p.23]. Linear law INFERRED.
- **HP Filter** (`hpf_velocity`) — "HPF Velocity". Velocity scales the HP filter's
  Env Amt, as for the LP filter.
- **Amp** (`aenv_velocity`) — "Amp Velocity". When on, velocity sets the
  voice's loudness: gain = 0.3 + 0.7 × velocity, so the softest note is about
  −10 dB (law INFERRED). Off: every note plays at full level.
- **Curve** (`vel_curve`) — "Velocity Curve". How key velocity maps to the
  velocity Nocturne uses everywhere (VCA, filter velocity, unison). Curve 4 is
  linear; Curves 1–3 respond more to soft playing, Curves 5–8 need harder playing
  (power curves from about x^0.35 to x^4). The hardware has eight curves [OM p.16]
  whose shapes are not documented: Nocturne's shapes are INFERRED (U-VEL-1); the
  hardware's NRPN range 0–3 is discussed in [REFERENCES.md](../research/REFERENCES.md) #11.

### LFO

One LFO shared by all six voices (INFERRED, U-LFO-2) with five shapes and six
destinations [OM p.34-35]. Its depth is **Initial Amt** plus the mod wheel (MIDI
CC 1) [OM p.35, p.58], plus aftertouch when **Aftertouch > LFO Amt** is on; the sum is
limited to full depth (law INFERRED, U-LFO-3). When you press a key while no other
key (or sustained note) is held, the LFO starts its cycle again (key reset; not while
synced, INFERRED).

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Frequency | `lfo_freq` | 0–254, shown as the raw value | 102 (≈ 2.0 Hz) | Yes | NRPN 88 |
| Initial Amt | `lfo_initial_amt` | 0–255, shown as the raw value | 0 | Yes | NRPN 89 |
| Shape | `lfo_shape` | Choices: Triangle / Sawtooth / Reverse Sawtooth / Square / Random | Triangle | Yes | NRPN 90 |
| Sync | `lfo_sync` | Off / On | Off | Yes | NRPN 91 |
| Freq 1 | `lfo_dest_freq1` | Off / On | Off | Yes | NRPN 93 |
| Freq 2 | `lfo_dest_freq2` | Off / On | Off | Yes | NRPN 94 |
| PW 1+2 | `lfo_dest_pw12` | Off / On | Off | Yes | NRPN 95 |
| Amp | `lfo_dest_amp` | Off / On | Off | Yes | NRPN 96 |
| LP Filter | `lfo_dest_lpf` | Off / On | Off | Yes | NRPN 97 |
| HP Filter | `lfo_dest_hpf` | Off / On | Off | Yes | NRPN 98 |

- **Frequency** (`lfo_freq`) — "LFO Frequency". The panel shows the raw value.
  Free-running, 0 … 254 spans 0.05 Hz … 500 Hz exponentially (102 ≈ 2 Hz; range
  INFERRED, U-LFO-1). With **Sync** on it chooses one of 19 note lengths instead,
  from 8 bars (slowest) down to a 64th note (fastest), in equal steps of the knob
  (table INFERRED, [MODULATION_MODEL.md](../research/MODULATION_MODEL.md) §1.1). With the
  Random shape, Sync off and Frequency at 254, the LFO puts out white noise instead
  [OM p.34-35].
- **Initial Amt** (`lfo_initial_amt`) — "LFO Initial Amount". The LFO depth with
  the mod wheel down, linear.
- **Shape** (`lfo_shape`) — "LFO Shape". Triangle and Random swing both ways around
  zero; Sawtooth, Reverse Sawtooth and Square only go upward from zero [OM p.34-35].
  Random holds a new random value for each cycle (sample and hold). The index order
  is INFERRED (U-LFO-1).
- **Sync** (`lfo_sync`) — "LFO Sync". Locks the LFO's phase to the host's tempo and
  bar position, so it stays on the grid when you loop or jump [OM p.35]. Without a
  host tempo the LFO follows Clock > BPM (120 by default).
- **Freq 1** (`lfo_dest_freq1`) — "LFO Dest Freq 1". Vibrato on Osc 1 (and the
  sub), ±1 octave at full depth (INFERRED).
- **Freq 2** (`lfo_dest_freq2`) — "LFO Dest Freq 2". Vibrato on Osc 2, the same
  depth.
- **PW 1+2** (`lfo_dest_pw12`) — "LFO Dest PW 1+2". Pulse-width modulation of both
  oscillators, ±45 % of the cycle at full depth (INFERRED).
- **Amp** (`lfo_dest_amp`) — "LFO Dest Amp". Tremolo: the LFO lowers the VCA gain
  from full by up to the depth.
- **LP Filter** (`lfo_dest_lpf`) — "LFO Dest LP Filter". Moves the LP cutoff, ±4
  octaves at full depth (INFERRED).
- **HP Filter** (`lfo_dest_hpf`) — "LFO Dest HP Filter". Moves the HP cutoff, ±4
  octaves at full depth (INFERRED).

### Env (Filter)

The filter envelope is an ADSR shared by both filters and by Poly Mod's Filter Env
source [OM p.24]. Each voice runs its own copy. Its segments are exponential like a
capacitor charging and discharging; the attack aims past full level so it has the
familiar concave shape. A new note on a sounding voice continues from the current
level, so there are no clicks. Curves and the 0.5 ms … 20 s time range are INFERRED
(U-ENV-1, U-ENV-2, [ENVELOPES.md](../architecture/ENVELOPES.md)).

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Attack | `fenv_attack` | 0–127, shown 0.50 ms … 20.0 s | 17 (2.07 ms) | Yes | CC 50 · NRPN 78 |
| Decay | `fenv_decay` | 0–127, shown 0.50 ms … 20.0 s | 80 (396 ms) | Yes | CC 51 · NRPN 79 |
| Sustain | `fenv_sustain` | 0–127, shown as the raw value | 0 | Yes | CC 52 · NRPN 80 |
| Release | `fenv_release` | 0–127, shown 0.50 ms … 20.0 s | 77 (308 ms) | Yes | CC 53 · NRPN 81 |

- **Attack** (`fenv_attack`) — "Filter Env Attack". Time to rise to full level.
  The knob is exponential: equal turns multiply the time.
- **Decay** (`fenv_decay`) — "Filter Env Decay". Time to fall from full level to
  the sustain level (to within about 1 %).
- **Sustain** (`fenv_sustain`) — "Filter Env Sustain". Level held while the key is
  down, 0 = none, 127 = full.
- **Release** (`fenv_release`) — "Filter Env Release". Time to fall to zero after
  the key (or the sustain pedal) is released.

### Env (Amplifier)

The amp envelope opens the VCA of each voice [OM p.26-28]. Same envelope shape and
time range as the filter envelope.

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Attack | `aenv_attack` | 0–127, shown 0.50 ms … 20.0 s | 17 (2.07 ms) | Yes | CC 43 · NRPN 67 |
| Decay | `aenv_decay` | 0–127, shown 0.50 ms … 20.0 s | 80 (396 ms) | Yes | CC 44 · NRPN 68 |
| Sustain | `aenv_sustain` | 0–127, shown as the raw value | 127 | Yes | CC 45 · NRPN 69 |
| Release | `aenv_release` | 0–127, shown 0.50 ms … 20.0 s | 77 (308 ms) | Yes | CC 46 · NRPN 70 |
| Amount | `aenv_amount` | 0–127, shown as the raw value | 127 | Yes | CC 40 · NRPN 66 |

- **Attack** (`aenv_attack`) — "Amp Env Attack". As the filter envelope's.
- **Decay** (`aenv_decay`) — "Amp Env Decay". As the filter envelope's.
- **Sustain** (`aenv_sustain`) — "Amp Env Sustain". As the filter envelope's; full
  in the initial patch.
- **Release** (`aenv_release`) — "Amp Env Release". As the filter envelope's.
- **Amount** (`aenv_amount`) — "Amp Env Amount". How far the envelope opens the
  VCA, linear (INFERRED). At 0 the voice is silent unless aftertouch to Amp adds to
  it.

A note that takes over a voice still sounding a different note first fades the old
note out over 3 ms, so voice stealing does not click (INFERRED, U-ENV-4).

### Clock

The internal clock: its tempo, for the arpeggiator, the sequencer, LFO Sync and the
synced delays whenever the host reports no tempo (Standalone, or a host without a
tempo) [OM p.39-40, p.45], the step length the arpeggiator and the sequencer share,
and Tap Tempo. Clock, Arpeggiator and Sequencer share one row, in the order of the
hardware's panel [OM p.38]. A tempo the host reports always wins, playing or stopped, like
external MIDI clock on the hardware (INFERRED).

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| BPM | `bpm` | 30–250 BPM, whole numbers | 120 | Yes | NRPN 167 (CC 3 is not received) |
| Value | `clock_value` | Choices: Half / Quarter / 8th / 8th Dotted / 8th Swing / 8th Triplet / 16th / 16th Swing / 16th Triplet / 32nd | 16th | Yes | CC 62 · NRPN 163 |

- **BPM** (`bpm`) — "BPM". The tempo in beats per minute when the host gives none.
  Nocturne treats it as part of the program and saves it with the session and the
  preset (INFERRED: the hardware's documents do not say whether BPM is stored per
  program; its NRPN 167 sits among the arpeggiator and sequencer program settings,
  next to Seq On/Off 168, which is saved the same way; U-CLK-1); the factory
  presets use 120. A change takes effect at the next audio block. NRPN 167 sets it
  like any other NRPN control (CC 96 / 97 step it); CC 3, BPM in the hardware's CC
  list, is not received, because 0–127 cannot hold 30–250.
- **Value** (`clock_value`) — "Clock Value". The note length of each step of the
  arpeggiator and the sequencer, which share it [OM p.46], as a share of the beat
  (Quarter = one beat). Swing values play each pair of
  steps long-short; each note sounds for half its step. Swing amount and note length
  are INFERRED (U-ARP-1). When the host plays, the steps sit on its bar grid; when it
  is stopped, the arpeggiator keeps running at the host's tempo (BPM if the
  host reports none) and starts with the first key (with Arpeggiator > Beat Sync on, it waits for the next step instead).

**Tap** (after Value) is Tap Tempo: tap it at least four times at the tempo you
want [OM p.39] and BPM is set to it. Nocturne averages the last four taps, rounds to a
whole BPM and keeps it within 30–250; a pause of more than 2 seconds starts counting
again (INFERRED). Tap is a button, not a parameter: it is not saved or automatable,
and its light does not flash at the tempo as on the hardware.

### Arpeggiator

Plays the held keys one at a time, in time with the host's tempo [OM p.38-41]. The
rules Nocturne uses where the hardware's documents are silent are INFERRED and listed
in [ARPEGGIATOR.md](../specs/ARPEGGIATOR.md).

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| On | `arp_on` | Off / On | Off | Yes | CC 58 · NRPN 160 |
| Mode | `arp_mode` | Choices: Up / Down / Up+Down / Random / Assign | Up | Yes | CC 59 · NRPN 161 |
| Octaves | `arp_octaves` | Choices: 1 Octave / 2 Octaves / 3 Octaves | 1 Octave | Yes | CC 60 · NRPN 162 |
| Hold | `hold` | Off / On | Off | Yes | — |
| Beat Sync | `arp_beat_sync` | Off / On | Off | Yes | — |

- **On** (`arp_on`) — "Arpeggiator". Switches the arpeggiator on. Keys you hold are
  then played as a pattern instead of together. Switching it off stops the pattern
  at once; keys still held stay silent until you play them again.
- **Mode** (`arp_mode`) — "Arp Mode". The order of the notes: lowest to highest,
  highest to lowest, up and back down (the top and bottom notes are not played
  twice), a random pick each step, or Assign: the order you pressed the keys. The
  five modes are DOCUMENTED [OM p.41]; the index order and the details are INFERRED
  (U-ARP-2).
- **Octaves** (`arp_octaves`) — "Arp Octaves". The pattern is played in 1, 2 or 3
  octaves, one octave after the other, going up from the keys you hold.
- **Hold** (`hold`) — "Hold". With the arpeggiator on, the pattern keeps playing
  after you let go of the keys; the next chord you play after letting go of all keys
  replaces it, and keys added while one is still held join it [OM p.38-41]. With the
  arpeggiator off, Hold keeps notes sounding like a held sustain pedal until you
  switch it off [OM p.49]; the keys it keeps (up to 16) are what the arpeggiator
  plays if you then switch it on. Behaviour details INFERRED (U-ARP-3).
- **Beat Sync** (`arp_beat_sync`) — "Arp Beat Sync". A global setting on the hardware
  [OM p.39], placed here with the arpeggiator it affects. With it on, notes you play
  into a running arpeggio start only on the beat of the clock Value, however early
  or late you play them [OM p.39]. In Nocturne this matters when the host is
  stopped: off, a new chord (or a relatch with Hold) starts the arpeggio's beat on
  your key; on, it waits for the next step of the running clock, and after a host
  stop the arpeggio carries on on the host's beat. While the host plays, the
  arpeggio is always on its bar grid, so the setting changes nothing there. The
  details are INFERRED (U-ARP-4). Like Stereo/Mono it is saved with the session and
  the preset, so loading a factory preset, or a session or preset saved before it
  existed, sets it back to off.

### Sequencer

A 64-step polyphonic step sequencer [OM p.41-46]: each step holds up to six notes
with their velocities, a rest or a tie. The sequence is part of the program: it is
saved with your session and with preset files. It plays at the arpeggiator's tempo
and Value. Rules Nocturne uses where the hardware's documents are silent are INFERRED
and listed in [SEQUENCER.md](../specs/SEQUENCER.md).

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Play | `seq_on` | Off / On | Off | Yes | NRPN 168 |
| Record | `seq_record` | Off / On | Off | No | — |
| Rest/Tie | `seq_rest_tie` | Off / On | Off | No | — |
| Back | `seq_step_back` | Off / On | Off | No | — |

- **Play** (`seq_on`) — "Sequencer Play". Plays the sequence in a loop, one step per
  Value (Quarter = one beat); each step sounds for half its length unless the next
  step is a tie. When the host plays, the steps sit on its bar grid; when it is
  stopped, the sequence starts with step 1 at once and keeps running at the last
  tempo. While Play or Record is on, the arpeggiator and Hold are off and keys play
  normally (a latched arpeggio stops); the sustain pedal still holds the sequence's notes.
  MIDI Start and Continue switch Play on and MIDI Stop switches it off [OM p.43]; so
  does NRPN 1088 (1 = on, 0 = off) [OM p.81]. They never move your DAW's position: while
  the DAW plays, the steps stay on its grid; while it is stopped, Play starts with step 1
  at the message, and a Start while the sequence plays starts it again from step 1.
  How Nocturne handles them is INFERRED (see [SEQUENCER.md](../specs/SEQUENCER.md)).
  The VST3 version never receives MIDI Start / Continue / Stop (VST3 has no way to
  pass them to a plug-in); use the AU or Standalone version, or NRPN 1088, which
  reaches the VST3 as controllers (see the VST3 note under [MIDI](#midi)).
- **Record** (`seq_record`) — "Sequencer Record". With Play off, step entry: hold one
  or more keys (up to six) and let go of all of them to enter them as the next step.
  The first entry replaces the old sequence; the sequence ends at the last step
  entered. With Play on, a key transposes the playing sequence relative to middle C
  (C4) from its next step, and is not itself played [OM p.43]. With **Unison** on,
  keys transpose a playing sequence without Record. Details INFERRED (U-SEQ-2, U-SEQ-3).
- **Rest/Tie** (`seq_rest_tie`) — "Sequencer Rest/Tie". Each click is one press:
  with no key held it enters a rest; with keys held it enters them and then a tie,
  which holds them over one more step [OM p.42]. Every click counts, on or off, so its
  light only shows whether the number of presses is odd. Not saved: it always loads off.
- **Back** (`seq_step_back`) — "Sequencer Step Back". Each click erases the last step
  entered; the sequence then ends there [OM p.44]. As Rest/Tie, every click counts.
  Not saved: it always loads off.
- **Sequence over NRPN.** The sequence itself can be sent as NRPNs [OM p.80]: NRPN 169
  sets the length (0–63 for 1–64 steps) and NRPN 256–1023 set each step's six notes
  (12–108) and six velocities (0–127). A note with velocity 0 is left out; a step with
  no note left is a rest. Values outside those ranges are clamped. They are ignored
  while Record is on. A received change plays from the next step and marks the project
  as changed. How the hardware encodes rests and ties is not documented, so these rules
  are INFERRED (U-SEQ-6, see [SEQUENCER.md](../specs/SEQUENCER.md)).

**Steps** (right of the switches) shows the sequence and lets you edit it. Its 64
cells are the 64 steps, four rows of 16: a step of the sequence shows the name of its
first note (with a small dot for each further note of a chord), a dim dot for a rest
or a line from the step before for a tie; the cells past the end of the sequence are
dark, and the step playing is lit red. The caption gives the length. Edit it with the
mouse or, with the steps focused (click a cell, or Tab to it), the keyboard:

- **Click** selects a step. **Double-click** turns a note step into a rest, and any
  other step into a note step (the first note of the nearest note step before it,
  or C4). The **mouse wheel** over a step selects it and moves its notes a
  semitone per notch (a trackpad: a semitone per short swipe; its coasting after a
  swipe is ignored).
- **Right-click** a step for its menu: **Note** (the step plays that note alone),
  **Add / Remove Note** (build a chord of up to six notes), **Rest**, **Tie** and
  **End Sequence Here**.
- **Left / Right** select a step, **Home / End** the first / last step; **Up / Down**
  move its notes a semitone (with **Shift**, an octave); **Return** makes it a note
  step; **Delete** or **Backspace** a rest; **T** a tie; **L** ends the sequence
  at the selected step.

Editing a step past the end makes the sequence longer, with rests in between. A note
entered here has velocity 100 (or the velocity of the step's first note). An edit
is merged into the sequence playing at the next audio block: the sequence goes on
from the same step, notes still sounding run to their end, a transposition stays,
and an edited step sounds from its next turn (a note change arriving over MIDI
meanwhile is kept). It is saved with your project and marks it as
changed. While Record is on and Play off (step entry), the steps cannot be edited.
Edits are not panel undo steps. The hardware has no on-screen editor, so all of this
is Nocturne's own (INFERRED, U-SEQ-7, see [SEQUENCER.md](../specs/SEQUENCER.md)).

### Aftertouch

Channel pressure (aftertouch) with one bipolar amount and six destinations
[OM p.60-61]. The effect is amount × pressure (after its **Curve**)
and glides over about 5 ms. The full-scale depths are INFERRED (U-AT-1). Polyphonic
(per-key) pressure is not used.

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Amount | `at_amount` | 0–254, shown −100 % … +100 % | 127 (0 %) | Yes | NRPN 109 |
| Freq 1 | `at_dest_freq1` | Off / On | Off | Yes | NRPN 110 |
| Freq 2 | `at_dest_freq2` | Off / On | Off | Yes | NRPN 111 |
| LP Filter | `at_dest_lpf` | Off / On | Off | Yes | NRPN 112 |
| HP Filter | `at_dest_hpf` | Off / On | Off | Yes | NRPN 113 |
| Amp | `at_dest_amp` | Off / On | Off | Yes | NRPN 114 |
| LFO Amt | `at_dest_lfo_amt` | Off / On | Off | Yes | NRPN 115 |
| Curve | `at_curve` | Choices: Curve 1 / Curve 2 / Curve 3 / Curve 4 / Curve 5 / Curve 6 / Curve 7 / Curve 8 | Curve 4 | Yes | NRPN 1042 |

- **Amount** (`at_amount`) — "Aftertouch Amount". How strongly pressure acts,
  positive or negative.
- **Freq 1** (`at_dest_freq1`) — "Aftertouch Freq 1". Bends Osc 1, ±1 octave at
  full amount and pressure.
- **Freq 2** (`at_dest_freq2`) — "Aftertouch Freq 2". Bends Osc 2, the same range.
- **LP Filter** (`at_dest_lpf`) — "Aftertouch LPF". Moves the LP cutoff, ±4 octaves.
- **HP Filter** (`at_dest_hpf`) — "Aftertouch HPF". Moves the HP cutoff, ±4 octaves.
- **Amp** (`at_dest_amp`) — "Aftertouch Amp". Adds to the amp envelope's Amount,
  limited to full. So with Amount at 127, positive pressure cannot make the note
  louder: lower Amount first [OM p.61; additive law INFERRED].
- **LFO Amt** (`at_dest_lfo_amt`) — "Aftertouch LFO Amt". Adds to the LFO depth; a
  negative amount adds depth of the inverted LFO wave.
- **Curve** (`at_curve`) — "Aftertouch Curve". The same family of curves applied
  to channel pressure [ADD p.5]. INFERRED (U-AT-1; REFERENCES #5).

### Chord

Chord memory for the unison Chord mode [OM p.51-52]. Nocturne stores the chord as
plain parameters, saved with your session and preset. How a chord is captured on
the hardware is UNVERIFIED (U-UNI-3); Nocturne uses a Learn switch instead.

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Learn | `chord_learn` | Off / On | Off | No | — |
| Size | `unison_chord_size` | 0–6 notes, shown as the number | 0 (no chord) | No | — |
| Note 1 | `unison_chord_note1` | 0–127, shown as a note name (C-1 … G9, C4 = 60) | 60 (C4) | No | — |
| Note 2 | `unison_chord_note2` | 0–127, shown as a note name (C-1 … G9, C4 = 60) | 60 (C4) | No | — |
| Note 3 | `unison_chord_note3` | 0–127, shown as a note name (C-1 … G9, C4 = 60) | 60 (C4) | No | — |
| Note 4 | `unison_chord_note4` | 0–127, shown as a note name (C-1 … G9, C4 = 60) | 60 (C4) | No | — |
| Note 5 | `unison_chord_note5` | 0–127, shown as a note name (C-1 … G9, C4 = 60) | 60 (C4) | No | — |
| Note 6 | `unison_chord_note6` | 0–127, shown as a note name (C-1 … G9, C4 = 60) | 60 (C4) | No | — |

- **Learn** (`chord_learn`) — "Chord Learn". Turn it on, play the chord (the first
  six different keys you press are kept, in the order pressed; letting go of a key
  does not remove it), then turn it off: the keys are stored in Size and Note 1–6.
  Turning it off with no key pressed keeps the chord you had. An action rather than a
  sound setting (UNSUPPORTED: a Nocturne-only stand-in for the hardware gesture), so
  it is not automatable and always loads switched off.
- **Size** (`unison_chord_size`) — "Unison Chord Size". How many notes the stored
  chord has. 0 = no chord: Chord mode then plays six voices on the key.
- **Note 1** (`unison_chord_note1`) — "Unison Chord Note 1". First stored note. The
  notes can also be set by hand, with the knob or from the host (which accepts note
  names such as C4 or note numbers).
- **Note 2** (`unison_chord_note2`) — "Unison Chord Note 2". Second stored note.
- **Note 3** (`unison_chord_note3`) — "Unison Chord Note 3". Third stored note.
- **Note 4** (`unison_chord_note4`) — "Unison Chord Note 4". Fourth stored note.
- **Note 5** (`unison_chord_note5`) — "Unison Chord Note 5". Fifth stored note.
- **Note 6** (`unison_chord_note6`) — "Unison Chord Note 6". Sixth stored note.
  Notes past Size are ignored.

Size and the notes are not automatable: they are stored program data, and every
change releases the chord that is sounding.

### Vintage

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Slop | `slop` | 0–127, shown as the raw value | 0 | Yes | NRPN 33 |
| Vintage | `vintage_mode` | Off / On | Off | Yes | — |

- **Slop** (`slop`) — "Slop". Slow, random pitch drift of every oscillator, each on
  its own, like an analog synthesizer that never quite holds its tuning [OM p.20].
  0 = perfectly stable. The drift grows with the square of the knob (subtle at low
  settings, about 25 cents RMS at full) and wanders on a time scale of about a second;
  it is never sample-by-sample noise. Model and numbers INFERRED (U-SLOP-1,
  [VINTAGE_MODEL.md](../research/VINTAGE_MODEL.md)). In unison, Slop is what detunes the
  stacked voices.
- **Vintage** (`vintage_mode`) — "Vintage Mode". When on, Slop also gives every
  voice fixed differences of its own: oscillator tuning, filter cutoff, envelope
  times and VCA level, growing with Slop (at full Slop roughly 8 cents, 0.15 octave,
  ±16 % and 0.75 dB as typical deviations) [ADD p.5]. Model and sizes INFERRED
  (U-VINT-1). On the hardware this is a global setting; Nocturne saves it with the
  session and preset.

### Effects

A stereo distortion followed by two effect slots in series [OM p.28-33, p.48]. See
[Effects](#effects) below for what each type does and what Param 1 and Param 2 mean.

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Distortion | `distortion` | 0–127, shown as the raw value | 0 | Yes | CC 9 · NRPN 64 |
| FX On | `fx_on` | Off / On | Off | Yes | NRPN 135 |
| Effect A | `fx_a_type` | Choices: Off / BBD Delay / Digital Delay / Chorus / Phaser 1 / Phaser 2 / Phaser 3 / Ring Mod / Flanger 1 / Flanger 2 | Off | Yes | NRPN 119 |
| A Mix | `fx_a_mix` | 0–127, shown as the raw value | 64 | Yes | NRPN 120 |
| A Param 1 | `fx_a_param1` | 0–255, shown as the raw value | 128 | Yes | NRPN 121 |
| A Param 2 | `fx_a_param2` | 0–127, shown as the raw value | 64 | Yes | NRPN 122 |
| A Sync | `fx_a_sync` | Off / On | Off | Yes | NRPN 123 |
| Effect B | `fx_b_type` | Choices: Off / BBD Delay / Digital Delay / Chorus / Phaser 1 / Phaser 2 / Phaser 3 / Ring Mod / Flanger 1 / Flanger 2 / Hall / Room / Plate / Spring | Off | Yes | NRPN 127 |
| B Mix | `fx_b_mix` | 0–127, shown as the raw value | 64 | Yes | NRPN 128 |
| B Param 1 | `fx_b_param1` | 0–255, shown as the raw value | 128 | Yes | NRPN 129 |
| B Param 2 | `fx_b_param2` | 0–127, shown as the raw value | 64 | Yes | NRPN 130 |
| B Sync | `fx_b_sync` | Off / On | Off | Yes | NRPN 131 |

- **Distortion** (`distortion`) — "Distortion". Stereo overdrive on the sum of the
  voices, before the effect slots. Turning it up raises the drive to about 5× (+14 dB
  for small signals) on a smooth, symmetrical curve, so it adds odd harmonics. At 0
  the signal passes untouched. Curve and range INFERRED (U-DIST-1,
  [DISTORTION.md](../architecture/DISTORTION.md)); its place before the effects is a
  hypothesis (U-OUT-3). It works whether FX On is on or off.
- **FX On** (`fx_on`) — "Effects On". Switches both effect slots on or off. When
  off (and after a 10 ms fade) the effects are bypassed completely: the output is
  bit-identical to the dry signal [OM p.28].
- **Effect A** (`fx_a_type`) — "Effect A Type". The effect in the first slot.
  Reverbs are not available in slot A [OM p.29]. Changing the type fades the slot
  briefly and starts the new effect from silence.
- **A Mix** (`fx_a_mix`) — "Effect A Mix". Dry/wet balance of slot A: 0 = dry,
  127 = only the effect (linear crossfade, INFERRED, U-FX-5).
- **A Param 1** (`fx_a_param1`) — "Effect A Param 1". First setting of the effect
  in slot A; its meaning depends on the type (table in [Effects](#effects)).
- **A Param 2** (`fx_a_param2`) — "Effect A Param 2". Second setting of the effect
  in slot A.
- **A Sync** (`fx_a_sync`) — "Effect A Clock Sync". For the two delays: Param 1
  picks a note length at the host tempo instead of a free time. Other types ignore it.
- **Effect B** (`fx_b_type`) — "Effect B Type". The effect in the second slot, after
  slot A. Slot B adds four reverbs [OM p.30].
- **B Mix** (`fx_b_mix`) — "Effect B Mix". As A Mix, for slot B.
- **B Param 1** (`fx_b_param1`) — "Effect B Param 1". As A Param 1, for slot B.
- **B Param 2** (`fx_b_param2`) — "Effect B Param 2". As A Param 2, for slot B.
- **B Sync** (`fx_b_sync`) — "Effect B Clock Sync". As A Sync, for slot B.

### Globals

Settings that are global on the hardware [OM p.13-17, p.59; ADD p.5]. In Nocturne
they are ordinary parameters saved with the session and with presets. The velocity
and aftertouch curves, also global on the hardware, are in the Velocity and
Aftertouch sections, next to what they shape, and Arp Beat Sync is in the
Arpeggiator section.

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Bend Range | `pbend_range` | 0–12 in semitone steps, shown 0 st … 12 st | 2 (2 st) | Yes | NRPN 31 |
| Output | `stereo_mono` | Choices: Stereo / Mono | Stereo | Yes | NRPN 1043 |
| Osc Quality | `osc_quality` | Choices: Eco / Normal / High | Normal | Yes | — |

- **Bend Range** (`pbend_range`) — "Pitch Wheel Range". How far the pitch wheel
  bends at full deflection, in semitones; 0 switches the wheel off [OM p.59]. A
  change also applies to a wheel that is being held. (The hardware's NRPN table
  prints 0–24; see [REFERENCES.md](../research/REFERENCES.md) #3.)
- **Output** (`stereo_mono`) — "Stereo/Mono". Mono centres every voice (Pan Spread
  has no effect), so both outputs carry the same voice mix [OM p.17]. The distortion
  and effects stay stereo (INFERRED, U-OUT-4,
  [#170](https://github.com/RYUTAONO-lab0929/Nocturne/issues/170)). Switching glides
  over 5 ms.
- **Osc Quality** (`osc_quality`) — "Oscillator Quality". How much the oscillators
  are oversampled to reduce aliasing (a Nocturne setting, UNSUPPORTED on the
  hardware). Eco: at the host sample rate. Normal: about 96 kHz (2× at 44.1/48 kHz).
  High: about 192 kHz (4× at 44.1/48 kHz, 2× at 88.2/96 kHz). At 176.4 kHz and above
  all three run at 1×. Higher settings cost more CPU. A change reaches each voice
  the next time it starts from silence. See
  [OSC_ALIASING.md](../validation/OSC_ALIASING.md).
### Master

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Volume | `master_volume` | 0–1, shown 0 % … 100 % | 0.7 (70 %) | Yes | — |

- **Volume** (`master_volume`) — "Master Volume". Output level, linear, smoothed over
  20 ms. It sits after the distortion and the effects, so it changes the level only,
  not how hard they are driven [OM p.15]. On the hardware this is a global knob that
  is not stored in programs; Nocturne saves it with the session and preset files.

### Glide

Portamento [OM p.49-50]. Glide is polyphonic: each voice slides from the pitch it
played last to its new note, in a straight line in pitch. Osc 2 glides only when its
Keyboard switch is on.

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Glide | `glide_on` | Off / On | Off | Yes | CC 65 · NRPN 29 |
| Rate | `glide_rate` | 0–127, shown Off, then 1.07 ms … 5.00 s | 64 (73.1 ms) | Yes | NRPN 30 |
| Mode | `glide_mode` | Choices: Fixed Rate / Fixed Rate Auto / Fixed Time / Fixed Time Auto | Fixed Rate | Yes | CC 5 · NRPN 28 |

- **Glide** (`glide_on`) — "Glide". Switches glide on or off. Switching it off ends
  a glide in progress at once.
- **Rate** (`glide_rate`) — "Glide Rate". 0 = no glide; otherwise 1 ms … 5 s,
  exponential (INFERRED, U-GLD-1). In the Fixed Rate modes the time is per octave
  (wider leaps take longer); in the Fixed Time modes every glide takes this time. The
  rate is read when a note starts.
- **Mode** (`glide_mode`) — "Glide Mode". Fixed Rate and Fixed Time glide on every
  note. The Auto modes glide only when a key is already held when the new note
  starts (legato playing); a note kept by the sustain pedal counts as held
  (INFERRED, U-GLD-2). The four modes are DOCUMENTED [OM p.49-50]; their index order
  is INFERRED.

### Voice

| Control | ID | Range | Default | Auto | HW CC / NRPN |
|---|---|---|---|---|---|
| Unison | `unison_on` | Off / On | Off | Yes | NRPN 156 |
| Unison Mode | `unison_mode` | Choices: 1 Voice / 2 Voices / 3 Voices / 4 Voices / 5 Voices / 6 Voices / Chord | 6 Voices | Yes | NRPN 157 |
| Key Mode | `key_mode` | Choices: Low / Low Retrig / High / High Retrig / Last / Last Retrig | Last Retrig | Yes | NRPN 158 |
| Pan Spread | `pan_spread` | 0–127, shown as the raw value | 0 | Yes | NRPN 63 |

- **Unison** (`unison_on`) — "Unison". Stacks voices on a single note (a monophonic
  mode) [OM p.50-53]. See [Voices, unison and chord memory](#voices-unison-and-chord-memory).
- **Unison Mode** (`unison_mode`) — "Unison Mode". How many voices sound per note
  in unison (1 … 6), or Chord: each key plays the stored chord (see Chord). The index
  meaning is INFERRED (U-MIDI-1, [REFERENCES.md](../research/REFERENCES.md) #8).
- **Key Mode** (`key_mode`) — "Key Mode". Which held key the unison stack plays:
  the lowest, the highest or the last pressed. The "Retrig" modes restart the
  envelopes whenever the sounding note changes; the others glide over legato (only
  the pitch changes) [OM p.52, p.59]. Applies in unison only. Index order INFERRED
  (U-MIDI-1, U-UNI-1).
- **Pan Spread** (`pan_spread`) — "Pan Spread". Spreads the voices across the
  stereo field: successive notes alternate left and right, and the far side is
  turned down by the spread. At 0 the output is mono (both channels identical);
  at 127 each voice is fully on its side [OM p.59]. Law and side order INFERRED
  (U-OUT-1). Global **Output = Mono** overrides it.

<!-- controls:end -->

## Voices, unison and chord memory

**Polyphony.** Nocturne has six voices. A new note takes, in this order: a voice
already playing the same note, a free voice, the released voice whose note started
earliest, or the held voice whose note started earliest. A voice taken over by a different note fades its old note out
over 3 ms first (allocation order and fade INFERRED, U-ENV-4). The sustain pedal
(CC 64) holds released notes until the pedal comes up.

**Unison** (Voice > Unison, Unison Mode, Key Mode). With Unison on, Nocturne plays
one note at a time on a stack of 1–6 voices. Each voice keeps its own Slop drift, so
Slop sets how detuned the stack is. Nocturne remembers up to 16 held keys; the key
mode chooses which one sounds (lowest, highest or last) and whether moving to another
key restarts the envelopes (Retrig) or only changes the pitch (legato). The first key
after all keys are up always restarts the envelopes. With Pan Spread up, even-numbered
voices of the stack sit left and odd ones right. Switching Unison on or off, or
changing the voice count, releases the notes that are sounding. Priority details are
INFERRED (U-UNI-1).

**Chord memory** (Voice > Unison Mode = Chord, and the Chord section). With Unison on
and Unison Mode set to Chord, every key plays the stored chord, one voice per chord
note, moved so that the chord's lowest note lands on the key you press. Notes that
would leave the MIDI range fold back by octaves. Key modes, retrigger, glide and the
sustain pedal work as for a unison stack. With no chord stored (Size 0), Chord mode
plays six voices on the key. To store a chord:

1. Switch **Chord > Learn** on.
2. Play up to six different keys (together or one after another).
3. Switch **Learn** off. Size and Note 1–6 now hold the chord in the order you
   pressed the keys; its lowest note is the one that lands on the key you play.

The stored chord is written to the parameters by the plug-in's user-interface thread
(about 30 times a second), so the host must be running normally; each changed value
can appear as its own step in the host's undo history. Which note lands on the key
and the other playing rules are INFERRED (U-UNI-2, U-UNI-3).

**Hold / latch** and the **arpeggiator** are in the [Arpeggiator](#arpeggiator)
section. The arpeggiator sends its notes into the same voices as your playing, so
Unison stacks every arpeggiated note and Chord mode plays the stored chord on each
step. With the arpeggiator on, the sustain pedal keeps released keys in the pattern
until it comes up (INFERRED, U-ARP-3).

## Effects

**Order.** Voices → Distortion → slot A → slot B → Master Volume. **FX On** switches
both slots; Distortion has its own amount and is not affected by FX On. With FX On
off the slots are bypassed bit-exactly. Turning the effects on starts every slot from
silence, so no old echo tails come back. Mix, type and on/off changes ramp over 10 ms.

**Types and parameters.** The algorithms are Nocturne's own designs. What Param 1 and
Param 2 control follows the hardware's description of each type [OM p.29-33]; all
the ranges below are Nocturne's choices (INFERRED, U-FX-1 … U-FX-6; details in
[EFFECTS.md](../specs/EFFECTS.md)).

| Type | Slots | Param 1 (0–255) | Param 2 (0–127) | Nocturne model |
|---|---|---|---|---|
| Off | A, B | — | — | passes the signal through |
| BBD Delay | A, B | time, 10 ms … 500 ms | feedback | darker, warmer repeats; treble loss grows with the delay time; soft saturation in the loop |
| Digital Delay | A, B | time, 5 ms … 1 s | feedback, up to 0.95 | clean full-bandwidth repeats |
| Chorus | A, B | rate, 0.1 … 10 Hz | depth | one modulated delay per side, right side a quarter cycle behind |
| Phaser 1 | A, B | rate, 0.05 … 10 Hz | depth | 6 stages, strong resonance |
| Phaser 2 | A, B | rate, 0.05 … 10 Hz | depth | 6 stages, gentler resonance |
| Phaser 3 | A, B | rate, 0.05 … 10 Hz | depth | 4 stages, no feedback, both sides in step |
| Ring Mod | A, B | frequency, 10 Hz … 5 kHz (or ±2 octaves around the lowest held note when tracking) | below the middle: tracking off; above: follows the lowest held note | balanced ring modulation |
| Flanger 1 | A, B | rate, 0.05 … 10 Hz | depth | strong feedback (resonant) |
| Flanger 2 | A, B | rate, 0.05 … 10 Hz | depth | light feedback |
| Hall | B | reverb time, 1 … 8 s | early reflections | largest space |
| Room | B | reverb time, 0.3 … 2.5 s | early reflections | smaller, darker space |
| Plate | B | reverb time, 0.5 … 5 s | early reflections | dense, bright, almost no pre-delay |
| Spring | B | decay, 0.5 … 4 s | tone (dark … bright) | two springs with the typical chirp |

The flangers' parameter meanings are not documented for the hardware (U-FX-2);
Nocturne uses rate and depth. The reverb times are the low-frequency decay; treble
dies away sooner.

**Clock sync.** With a slot's Sync on and a delay selected, Param 1 picks one of 11
note lengths (from 4 beats down to a sixteenth, including dotted and triplet values)
at the host tempo, in equal steps of the knob. A synced time longer than 1 s is halved
until it fits [OM p.31]. Without a host tempo it uses Clock > BPM. Sync does
nothing for the other types.

**Tail.** Nocturne reports an 8-second tail to the host (the longest hall), so
offline renders and freeze keep reverb tails.

## Global settings

On the hardware these live in a separate globals menu; in Nocturne they are panel
parameters (in the Globals, Vintage and Master sections, or next to what they
affect), saved with the session and the preset:

| Setting | Where | Notes |
|---|---|---|
| Pitch wheel range | Globals > Bend Range | per program on the hardware too |
| Velocity curve, aftertouch curve | Velocity > Curve, Aftertouch > Curve | 8 curves each, shapes INFERRED |
| Stereo / Mono | Globals > Output | Mono defeats Pan Spread |
| Oscillator quality | Globals > Osc Quality | Nocturne only |
| Arp Beat Sync | Arpeggiator > Beat Sync | global on the hardware [OM p.39] |
| Vintage mode | Vintage > Vintage | global on the hardware [ADD p.5] |
| Master volume | Master > Volume | not part of a program on the hardware |

Not implemented yet (planned, no issue yet; see [FEATURE_PARITY.md](../specs/FEATURE_PARITY.md)):
master tune and transpose, the 16 alternative tunings and program volume. (The internal
BPM and Tap Tempo are in the Clock section, [#202](https://github.com/RYUTAONO-lab0929/Nocturne/issues/202).)
The MIDI Channel and Param Rcv globals are in the panel background menu (see
[MIDI settings](#midi-settings)). Local control, pot modes, pedal settings, calibration
and other hardware-only globals are out of scope for a plug-in; the host handles MIDI
routing.

## MIDI

**Received today** (on every MIDI channel the host passes to Nocturne, unless you set
one in [MIDI settings](#midi-settings)):

| Message | What Nocturne does |
|---|---|
| Note On / Note Off | plays and releases notes; velocity through the velocity curve (Velocity > Curve); Note On with velocity 0 = Note Off |
| Pitch Bend | bends all oscillators by up to Bend Range semitones |
| CC 1 (mod wheel) | adds LFO depth on top of Initial Amt [OM p.58] |
| Channel pressure | aftertouch, through the Aftertouch section and its Curve |
| CC 64 (sustain) | holds released notes while down (≥ 64); with the arpeggiator on, keeps released keys in the pattern. CC 120, CC 121 and re-activating the plug-in lift it; CC 123 and loading a project into the running plug-in do not (I) |
| CC 120 (All Sound Off) | silences every voice at once, clears held pressure, lifts the sustain pedal (Hold stays on) and stops the arpeggiator (held and latched keys are cleared); the sequencer's notes end, playback goes on (what it resets is INFERRED) |
| CC 123 (All Notes Off) | releases every note, also those the sustain pedal holds (release stages play out), and stops the arpeggiator (held and latched keys are cleared); the sequencer's notes end, playback goes on. Ending the notes the pedal holds departs from MIDI 1.0, which leaves them sounding until the pedal comes up: a Nocturne choice, so a host stop leaves no drone (INFERRED). Only the pedal state follows the specification: it stays down, so a note played while it is still down is held until the pedal comes up (INFERRED) |
| CC 121 (Reset All Controllers) | mod wheel and pressure to 0 (5 ms glide), pitch bend centred, sustain released, and the channel's NRPN selection cleared (what it resets is INFERRED) |
| Parameter CCs (37 numbers between CC 5 and CC 109) | move the control listed with that CC in the "HW CC / NRPN" column |
| Learned CCs | move the control you assigned them to with MIDI learn ([Using the panel](#using-the-panel)); a learned CC replaces the fixed one of the same number |
| NRPN (CC 99 / 98 number, CC 6 / 38 value) | move the control listed with that NRPN number |
| CC 96 / 97 (data increment / decrement) | step the selected NRPN's control by one |
| CC 7 (volume) | multiplies Master Volume: 127 = as the knob, 64 about half, 0 silent (linear, INFERRED); not a control, so nothing on the panel moves ([#193](https://github.com/RYUTAONO-lab0929/Nocturne/issues/193)) |
| CC 74 (brightness) | added to the low-pass cutoff of every voice, one semitone per step (0 = no change, 127 = more than ten octaves; INFERRED scale); not a control, nothing on the panel moves |
| NRPN 167 (BPM) | sets Clock > BPM, 30–250: the tempo while the host reports none (Standalone, or a host without tempo); a host tempo always wins (INFERRED) |

Tempo and bar position come from the host transport (the hardware uses MIDI clock); the arpeggiator and the sequencer follow them, and Clock > BPM is the tempo when the host gives none.

**Parameter CCs and NRPNs** ([#57](https://github.com/RYUTAONO-lab0929/Nocturne/issues/57);
the full table is in `src/midi/MidiParamMap.h`):

- **Channels.** Every channel is received by default (the hardware's "All"); each
  channel keeps its own NRPN selection. MIDI settings below choose one channel, and
  whether CCs, NRPNs, both or neither move the controls.
- **CC values.** The 0–127 value is spread over the control's range: 0–127 controls
  take it as is; wider continuous ranges are scaled and rounded (e.g. LPF cutoff
  64 → 83); switches turn on at 64; choices and stepped controls get equal shares of
  the 0–127 travel. The scaling is a Nocturne choice (INFERRED).
- **NRPN values.** Send CC 99 and CC 98 to pick the number, then CC 6 (value MSB) and
  CC 38 (value LSB); the value is applied when CC 38 arrives, so 14-bit values
  (above 127) work. The number stays selected for further CC 6 / 38 pairs and for
  CC 96 / 97. A CC 6 on its own does nothing. The value is the hardware value of the
  control, clamped to its range: Bend Range takes 0–24 but stops at 12, the effect
  types take the full lists (0–9 and 0–13), the velocity and aftertouch curves take 0–7, Unison Mode 0–6
  (6 = Chord). NRPN 127/127, an RPN, or CC 121 clears the selection. NRPNs for
  features Nocturne does not have (Seq Mode / Play Mode, whose meaning the hardware's
  documents do not give; MIDI clock and port settings; tunings) are ignored. BPM
  (NRPN 167) moves Clock > BPM (30–250). Some value orders are not documented by the
  hardware (LFO shape, effect type, Stereo/Mono: UNVERIFIED).
- **Timing.** The sound follows a received value at once, at the MIDI event's sample
  position, also in offline renders. Distortion and effects are set once per audio
  block, from the value standing at the block's end. The control on screen, the host and the saved project catch up within
  about 1/30 s.
- **MIDI and automation.** While a received value is waiting to reach the host, it
  wins over a host or panel change to the same control; then it becomes the host's
  value. After that the newest change wins, and host automation in Read mode moves
  the control again at its next change. Received values are written to the host
  without a "touch", so a knob you are dragging is not released and Touch automation
  does not record them; Write mode (and Latch in some hosts) may still record them
  (INFERRED / UNVERIFIED, host-dependent).
- **VST3.** Hosts deliver CCs to a VST3 plug-in as separate parameter streams, so
  NRPN messages sent at the very same instant can arrive out of order (INFERRED).
  Space the four messages out, or use the AU or Standalone version.

**CC 7, CC 74 and BPM** ([#193](https://github.com/RYUTAONO-lab0929/Nocturne/issues/193)):
the manual lists CC 7 (combined with the master volume) and CC 74 (added to the low-pass
cutoff) as received [OM p.74] (D); how much they do is a Nocturne choice (I). They work
on every channel (with MPE on: the master channel; CC 74 on a member channel stays that
note's Y axis), are not saved, and stay through CC 121, All Notes / Sound Off and an
audio restart, like the mod wheel (CC 121 leaves them, as MIDI RP-015 has it). A new
instance starts at full volume and no brightness. Volume moves at the audio block
with a 20 ms glide, as the Master Volume knob; brightness glides like the cutoff knob.
A CC 7 or 74 you assign with MIDI learn moves that control instead. CC 74 counts up
from 0 (no change): gear or files that send 64 as the neutral value (GM2-style files,
an MPE controller such as a Seaboard or LinnStrument with MPE off) add 64 semitones
here, so the filter opens far (I). NRPN 167 was a separate received tempo here in
#193; since [#202](https://github.com/RYUTAONO-lab0929/Nocturne/issues/202) it moves the
Clock > BPM control instead, so it is saved with the session and CC 96 / 97 step it.

Not received, by design: CC 39 (volume LSB; CC 7 alone sets the volume, I) and CC 3
(BPM in the hardware's CC list: a 0–127 value cannot hold 30–250 and the scaling is
not documented; use NRPN 167).

**Not received yet (planned):**

- MIDI output of parameter changes (Param Xmit): deferred, it needs a plug-in MIDI
  output, the same one the arpeggiator / sequencer note output needs. If it comes, it
  will send what you move on the panel, not the host's automation playback or the
  MIDI Nocturne receives (I).
- Program Change and bank select (MIDI): not yet; presets are chosen in the editor
  (see Presets). CC 0 / 32 stay reserved for it.
- MIDI output (arpeggiator / sequencer notes): [#48](https://github.com/RYUTAONO-lab0929/Nocturne/issues/48),
  [#49](https://github.com/RYUTAONO-lab0929/Nocturne/issues/49).

Polyphonic key pressure is ignored. SysEx (program and global dumps) is out of scope.

### MIDI settings

Right-click the panel background (or press Shift+F10) → **MIDI**. These are the
hardware's MIDI Channel and Param Rcv globals [OM p.13-14] (D). Like MPE they are a
plug-in setting saved with your project, not parameters: they cannot be automated, and
loading a preset leaves them as they are (I).

| Setting (MIDI menu) | Choices, default | What it does |
|---|---|---|
| Channel | All channels, Channel 1 … 16; All channels | With a channel set, Nocturne ignores every message on the other channels: notes, pitch bend, pressure, the sustain pedal, all CCs (learned CCs and CC 7 / 74 too), All Notes Off and All Sound Off. MIDI Start / Stop have no channel and always work (I) |
| Param Rcv | Off, CC, NRPN, CC + NRPN; CC + NRPN | Which messages move the controls listed in the "HW CC / NRPN" columns: the parameter CCs, the NRPNs, both, or none. NRPN covers every NRPN, so with CC or Off the sequence data (NRPN 169, 256–1023), BPM (167) and Seq Play/Stop (1088) are not received either. The mod wheel, pitch bend, pressure, the pedal, CC 7 / 74 and your learned CCs work in every setting (I) |

- **Why All by default.** A host sends each track's MIDI on whatever channel the clip
  or controller uses; with a fixed channel, notes on any other channel would be silently
  ignored. The hardware's factory default is not documented (U).
- **Changing the channel** (or switching MPE on or off) ends the notes sounding, also
  the arpeggiator's latched notes, lifts the sustain pedal and centres the wheels (as All
  Notes Off plus Reset All Controllers): a note-off or pedal-up on a channel that is no
  longer listened to could never arrive (I).
- **With MPE on** the MPE zone decides which channels play and the Channel setting does
  not apply (on the hardware "mpe" is the last value of the same setting) (I); the menu
  says so.
- The hardware's NRPNs for these globals (1026 MIDI Channel, 1029 / 1030 Param Send /
  Receive) are ignored, so a stray message cannot switch receive off (I).
- **Param Xmit** (sending your panel moves as CC / NRPN) is not available: Nocturne has
  no MIDI output yet ([#193](https://github.com/RYUTAONO-lab0929/Nocturne/issues/193)).

### MPE (MIDI Polyphonic Expression)

MPE gives every note its own MIDI channel, so each finger on an MPE controller
(LinnStrument, Osmose, Seaboard, ...) or each note in a DAW's MPE clip can bend,
brighten and swell on its own. Nocturne follows the Prophet-6's OS 1.6.7 MPE
([#58](https://github.com/RYUTAONO-lab0929/Nocturne/issues/58)). Evidence: `D`
DOCUMENTED [ADD p.2-4], `I` INFERRED (a Nocturne choice), `U` UNVERIFIED.

**Switching it on.** Right-click the panel background (or press Shift+F10) → **MPE** →
**MPE On**. On the
hardware this is the last value of the global MIDI Channel setting, "mpe" [ADD p.2] (D).
In Nocturne it is a plug-in setting saved with your project, not a parameter: it
cannot be automated, and loading a preset leaves it as it is (it is global on the
hardware) (I). Switching it on or off ends the notes sounding, lifts the sustain pedal
and centres the wheels (I).

| Setting (MPE menu) | Range, default | What it does |
|---|---|---|
| MPE On | off | Lower zone: channel 1 is the master channel, 2–16 the note channels (I; the hardware uses 2–7 [ADD p.2], D). The menu item shows the note channels in use |
| Master Bend Range | 1–96 semitones, 2 | Pitch wheel on channel 1; replaces the program's Bend Range while MPE is on [ADD p.3] (D) |
| Per-Note Bend Range | 1–96 semitones, 48 | Pitch bend on each note channel, for that note only [ADD p.3] (D) |
| Y Axis (CC 74) Destination | LPF Cutoff, Pulse Width 1, Pulse Width 2, Pulse Width 1+2; LPF Cutoff | Where each note's CC 74 goes [ADD p.4] (D; the default is I) |
| Y Axis Mode | Unipolar, Bipolar; Unipolar | Unipolar adds 0–127 to the destination, bipolar adds −63…+63 with 64 as no change [ADD p.4] (D; the default is I) |

The menu lists common bend ranges; a project can hold any value 1–96.

**What each channel does**

- **Note channels (2–16 by default):** each note plays on any free voice, which follows its
  channel: that channel's pitch bend (× Per-Note Bend Range), CC 74 and channel
  pressure reach that voice only (D for bend and CC 74). The same note number on two
  channels plays two voices; a note-off ends only the note of its own channel (I).
  CC 74 adds in panel steps: LPF Cutoff by semitones (127 = more than ten octaves,
  so a uni CC 74 of 64 already opens the filter far), pulse width by steps of the
  0–255 knob, clamped to its travel (unit sizes I). Other controllers on note
  channels are ignored — the mod wheel, sustain pedal and parameter CCs belong on
  channel 1; CC 121 resets that channel's bend, CC 74 and pressure;
  All Notes Off / All Sound Off work on any channel (I).
- **After a note ends (I, as the MPE specification and JUCE's MPE classes do):** a
  channel's last bend and CC 74 stay and apply to its next note until new values
  arrive (MPE senders send them before each note-on). All Notes Off clears every
  channel's pressure but keeps bend and CC 74; All Sound Off, CC 121 on channel 1,
  switching MPE on or off and a zone change while MPE is on clear all three.
- **Pressure (Z):** the addendum does not say where per-note pressure goes (U).
  Nocturne sends it through the Aftertouch section — the Aftertouch Curve, Amount
  and the Freq 1, Freq 2, LPF, HPF and Amp destinations — to that note's voice only (I).
  The LFO Amt destination is shared by all voices, so per-note pressure does not
  reach it; channel pressure on channel 1 still works as global aftertouch (I).
- **Master channel (1):** pitch wheel (× Master Bend Range) bends every voice, on top
  of the per-note bends; mod wheel, sustain pedal, channel pressure, parameter CCs and
  NRPNs act on everything, as without MPE. Notes on channel 1 play without per-note
  expression (I).
- **Zone size — differs from the hardware.** The Prophet-6 listens to note channels
  2–7 only [ADD p.2] (D). Nocturne listens to 2–16 by default, because many senders
  (LinnStrument and Seaboard defaults, Logic, most DAWs) use all 15 note channels and
  would otherwise lose notes; since any voice takes any channel, the wider zone costs
  nothing (I). A controller or DAW can narrow it with the MPE Configuration Message
  (RPN 6 on channel 1): N = 1–15 note channels, channels 2 to N + 1; channels above
  are then ignored, except All Notes / Sound Off. The message counts whether MPE is on
  or off, and switching MPE on keeps it; it is not saved with the project, so a
  reloaded project starts from 2–16 until the sender announces its zone again, also
  when you open another project in the same running instance. A
  message that would turn the zone off, or one for an upper zone (channel 16), is
  ignored. A zone change while MPE is on ends the notes sounding, as All Notes Off
  does: the sequencer's notes end (it keeps playing) and the arpeggiator forgets its
  keys, latched ones too, so they do not start again at its next step; the sustain
  pedal and Hold stay as they are. It clears every channel's pressure, as All
  Notes Off does, and unlike All Notes Off it also resets every channel's bend and
  CC 74 (I). The addendum does not mention this message (I).

**Voices, glide, unison, arpeggiator.** Six voices are shared by the note channels;
with more than six notes the usual voice stealing applies. On the hardware voice 1–6
belongs to channel 2–7 [ADD p.2-3] (D); in Nocturne any voice takes any channel's
note, which only changes which voice's Vintage spread a note gets (I). Glide works
per voice as without MPE, with the note's bend on top. In Unison the stack plays the
bend, CC 74 and pressure of the channel of the key it sounds (I). The arpeggiator and
the sequencer only take notes from channel 1: notes on the note channels play straight
through (I).

**Sustain and Hold with MPE (I).** With the arpeggiator off, the sustain pedal (on
channel 1) and the arpeggiator's Hold switch hold note-channel notes like any other.
With the arpeggiator on, the pedal and Hold keep keys in the arpeggio instead, so they
do not hold note-channel notes: those end at their note-off.

**MIDI learn with MPE (I).** While MPE is on, controllers on the note channels never
reach [MIDI learn](#using-the-panel) or the fixed CC map: send the CCs you learn on
channel 1, or switch MPE off while learning.

**Using MPE in a DAW.** Switch MPE on in Nocturne first, then in the host. These host
steps follow each host's documentation and have not been checked with Nocturne yet
(U); docs/validation/ABLETON.md, M23 is the manual check for Live.

- **Ableton Live (11.1 or later)** (U). Live sends MPE to a plug-in when the plug-in's
  MPE mode is on (right-click the device title bar); the same menu's **MPE Settings**
  set the zone: Lower Zone, any number of note channels (Nocturne takes 2–16).
  Per-note pitch, slide and pressure drawn in the clip's MPE editor should arrive as
  per-note bend, CC 74 and pressure. Set the per-note range to 48 in Live's MPE data
  and in Nocturne (the default), or match them. For the VST3 version, JUCE passes the
  per-channel data through its MIDI controller mapping (I).
- **Bitwig Studio** (U). In the instrument's Inspector, turn **MPE** on and set the
  **Pitch Bend Range** to Nocturne's Per-Note Bend Range (48 by default). Bitwig sends a
  lower zone, which Nocturne's default 2–16 covers.
- **Logic Pro** (U). In the Nocturne track's MIDI settings, set **MIDI Mono Mode** to
  **On (Base: 1)** and **Mono Mode Pitch Range** to the Per-Note Bend Range (48). Logic
  passes a controller's MPE output to the AU as it is.
- **Standalone** (I). Select the MPE controller as the MIDI input and set it to a lower
  zone (master channel 1); any number of note channels works.

Nocturne does not tell hosts that it supports MPE: the AU (and AUv3 / VST2) "supports
MPE" flag stays off, so a host never switches it to MPE behind your back (VST3 has no
such flag; hosts send per-channel data to the VST3 either way). It plays MPE only
after you switch it on (I). RPN 0 (pitch bend sensitivity) sent by a host is ignored;
set the ranges in the MPE menu.
The hardware's complete MIDI implementation is summarised in
[MIDI_IMPLEMENTATION.md](../research/MIDI_IMPLEMENTATION.md).

## Presets and state

- **Sessions.** Your DAW saves every Nocturne parameter with the project, including
  the globals, the chord and Master Volume. Sessions carry a format version and are
  migrated when the format changes; a damaged or unexpected value falls back to its
  default or is clamped, so a project always opens
  ([STATE_FORMAT.md](../specs/STATE_FORMAT.md)). Chord Learn and the sequencer's Record,
  Rest/Tie and Back are always loaded off. The step sequence is saved too; projects saved
  before it existed open with the sequencer off and empty. Your MIDI-learn assignments
  and the editor size are saved with the project as well (older projects open with no
  assignments and keep the current size).
- **Host programs.** The host's program list shows a single program, "Init"; use the
  preset displays and browser below.
- **Preset files.** One preset is one text file, `<name>.nocturnepreset`, in a strict,
  versioned format (`NOCTURNE-PRESET 3`, the name, one `id value` line per parameter,
  then the step sequence), validated before anything is applied
  ([STATE_FORMAT.md](../specs/STATE_FORMAT.md)). Your presets live in
  `~/Library/Application Support/Nocturne/Presets` (created when you first save);
  every folder in it is a **bank** ("User", "User/Bass", ... up to four folders deep),
  so you can sort presets into folders in the Finder. Factory presets are read-only
  and ship inside the plug-in (see "Factory banks" below). Nocturne does not ship or
  import any factory content of the hardware.
- **Your files are safe.** Installing, updating or uninstalling never touches presets
  or settings ([PACKAGING.md](../release/PACKAGING.md)).

### Factory banks

Nocturne comes with 100 original presets in eight read-only banks, listed in the
browser as `Factory/<bank>` before your own banks. They lean toward the instrument's
night-time character: slow, misty, warm, with tape-like drift.

| Bank | Presets | What they are for |
|---|---|---|
| Ambient and Drone | 25 | long-held beds, drones and textures; hold a key or a chord and let them evolve |
| Pads and Strings | 20 | chord pads and string-like ensembles for backing |
| Cinematic | 15 | swells, pulses, tension and big held moments for picture |
| Bass | 10 | mono basslines (most play one voice with last-note priority) |
| Lead | 10 | melodies and solos (several glide; aftertouch adds vibrato on some) |
| Brass | 5 | brass sections, stabs and swells |
| Keys and Organ | 5 | plucked and organ-like keys |
| Experimental | 10 | cross-modulation, sync, noise and self-oscillation sounds |

Each preset's intended use is listed in `assets/presets/MANIFEST.csv` in the source.
**None has been auditioned by a person yet** (UNVERIFIED): every one is only checked by an
automatic offline render (it loads, stays in range, and plays a short phrase without
silence, clipping or invalid values). Levels and characters may change once they are
listened to. Like every preset file, a factory preset also sets the global settings (Master
Volume, Stereo/Mono, Vintage, velocity and aftertouch curves, oscillator quality); the
factory presets all set them to their defaults (Master Volume 0.7, Stereo, Vintage off,
linear curves, Normal quality).

### Preset displays and browser

In the footer, between the value display and the logo:

- **BANK** and **PROGRAM** show the number of the current preset's bank (in the
  browser's order) and its number in that bank; `--` / `---` when no preset is loaded.
- **◀ ▶** load the previous / next preset, through all banks, wrapping around at the
  ends.
- The preset's **name** is under the displays. When you change the sound after
  loading or saving, the PROGRAM display's last point lights and the name gets a `*`;
  undoing back to the saved sound clears it again. If a preset file cannot be read
  (it was changed or damaged on disk), the reason shows in red in place of the name
  for a few seconds and nothing changes.
- **Click the name** to open the browser over the panel: **BANKS** on the left,
  the bank's **PRESETS** on the right (the current one has a red LED), a status line,
  a **NAME** field and the buttons:
  - **Load** (or double-click, or Return) loads the selected preset.
  - **Save** writes the sound over the current preset if it is one of yours. With a
    factory preset loaded it saves a new preset of the factory preset's name in
    "User"; with no preset, one named "Init". If "User" already has a preset of that
    name, nothing is saved and the status line says so: use Save As with another name.
  - **Save As** saves the sound as a new preset named as in the NAME field, in the
    selected user bank (in "User" when a factory bank is selected). A name that
    already exists in the bank (in any mix of upper and lower case) is refused. Names
    are up to 64 bytes: 64 plain letters, fewer for accented letters or other
    scripts; the field stops at the limit and says so.
  - **Rename** renames the selected user preset (its file too) to the NAME field.
  - **Delete** deletes the selected user preset: press it, then **Confirm Delete**.
    The file is deleted for good (not moved to the Trash).
  - **Close** (or Escape, or a click outside the browser) closes it.
  Factory presets cannot be renamed, deleted or overwritten. Files that could not be
  read (damaged, too large, or from a newer Nocturne) are not listed; the status line
  says how many and why. Hidden files and folders (names starting with a dot) and
  aliases / symbolic links are not listed either.
- **Keyboard:** Tab moves between the lists, the field and the buttons; the arrow keys
  move in a list; Return loads; Delete / Backspace asks to delete; Escape closes.
- Loading a preset sets every parameter and the step sequence; your MIDI-learn
  assignments and the editor size stay. It clears the undo history (like loading a
  project), and your DAW sees the parameter changes. The current preset's name and
  numbers (and whether it was changed) are saved with your project; projects saved
  before the preset browser open with no preset shown.

## Known differences from the hardware

- **Sound.** No hardware measurements exist. Every model (oscillator morph, filters,
  envelopes, mixer overdrive, distortion, effects) and every curve is INFERRED and
  uncalibrated; calibration against a real instrument is planned (#70-#72). The
  questions only a measurement can answer are listed in
  [UNKNOWN_PARAMETERS.md](../research/UNKNOWN_PARAMETERS.md).
- **Filter order.** Nocturne puts the HP filter before the LP filter (hypothesis H1);
  the hardware order is UNVERIFIED (U-FLT-5).
- **Arpeggiator and sequencer.** They follow the host's tempo and transport (Clock >
  BPM without a host tempo); the Tap Tempo light does not flash, and their notes are
  not sent to MIDI out. The sequencer has no per-step gate, swing amount or Seq Mode / Play Mode
  settings (U-SEQ-1, U-SEQ-5). MIDI clock is not followed: the host transport is the
  clock, and MIDI Start / Stop only switch Play.
- **Not implemented yet:** Program Change / bank select over MIDI,
  CC/NRPN transmit (receive is done, [#57](https://github.com/RYUTAONO-lab0929/Nocturne/issues/57)),
  program volume,
  master tune and transpose, alternative tunings, and the
  filter-envelope "response" technique as a distinct mechanism
  ([#25](https://github.com/RYUTAONO-lab0929/Nocturne/issues/25)). The parity status
  of every feature is in [FEATURE_PARITY.md](../specs/FEATURE_PARITY.md).
- **Nocturne additions:** Osc 1 Fine, Osc Quality, the Chord Learn switch (stands in
  for the hardware's capture gesture), Master Volume and the global settings saved per
  session and preset.
- **Choices with more values than the hardware's NRPN tables print:** velocity and
  aftertouch curves (8 each), effect types, pitch-bend range; the decisions are in
  [REFERENCES.md](../research/REFERENCES.md).
- **Out of scope** (hardware-only): poly chain, MIDI ports and USB settings, local
  control, pot modes, pedal jacks, calibration routines, OS updates, SysEx dumps and
  the 1000-program bank layout.

## Troubleshooting

**Nocturne does not appear in my DAW.** Nocturne is arm64 only: run the DAW natively,
not under Rosetta. Rescan plug-ins. Downloaded release builds are ad-hoc signed and not
notarized, so macOS may block them: follow the README inside the zip (it removes the
quarantine from that one bundle) or install from source with `scripts/install.sh`
([PACKAGING.md](../release/PACKAGING.md)). `scripts/doctor.sh` reports the toolchain and
which Nocturne bundles are installed.

**No sound.** Check that the track sends MIDI to Nocturne; that Amp Env Amount and
Sustain (or Decay) are up; that Mixer > Osc 1 (or another source) is up; that the LP
filter Cutoff is not at the bottom and the HP filter Cutoff not at the top; and that
Master > Volume is up. In Chord mode with an odd chord, check Size and the notes.

**Notes stop when I change Unison, Unison Mode or the chord.** Intended: the notes
were laid out for the old setting, so they are released.

**The mod wheel does nothing.** It adds LFO depth: switch on at least one LFO
destination.

**Aftertouch to Amp does nothing.** At Amp Env Amount 127 positive pressure cannot
add level; lower Amount, or use a negative Aftertouch Amount.

**Pitch bend does nothing.** Globals > Bend Range is 0.

**My controller's knobs (CCs) do not move Nocturne's controls.** Nocturne answers only
the documented CC numbers (the "HW CC / NRPN" column); a knob sending another CC
does nothing. Set the knob to the listed CC, or use your DAW's MIDI mapping. If
NRPNs land on the wrong control in a VST3 host, see the VST3 note under [MIDI](#midi).

**A control jumps back after I move it.** A MIDI controller or a MIDI clip is sending
its CC or NRPN, or host automation is playing; the newest change wins.

**Something misbehaves in Ableton Live.** Compare with the
[Ableton Live checklist](../validation/ABLETON.md): it lists what to expect for loading,
automation, MIDI CCs, tempo sync, freeze and export, sample rates and latency, and how to
report a failure.

**Osc Quality seems not to change a held note.** A quality change
reaches each voice the next time it starts from silence.

**The sound is late against other tracks.** Nocturne reports 47 samples of latency
below 176.4 kHz; make sure your DAW's plug-in delay compensation is on.

**It distorts or sounds squashed.** Several mixer sources at full level overdrive the
mixer on purpose, and peaks above −1 dBFS are rounded off by the output stage. Lower
the mixer levels, Distortion or Master Volume.

**High CPU.** Set Osc Quality to Eco, switch off effects you do not need, or raise the host's buffer size. Benchmarks are in
[BENCHMARK.md](../perf/BENCHMARK.md).

**Something else.** Please open an issue on
[GitHub](https://github.com/RYUTAONO-lab0929/Nocturne/issues) with your macOS and DAW
versions, the sample rate and buffer size, and the steps to reproduce.
