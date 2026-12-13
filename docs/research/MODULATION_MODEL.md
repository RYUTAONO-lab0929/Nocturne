# Modulation Model

Tags/citations: see `REFERENCES.md`.

## 1. LFO

| Topic | Summary | Tag / source |
|---|---|---|
| Shapes | Triangle, Sawtooth, Reverse Sawtooth, Square, Random (sample & hold) | DOCUMENTED [OM p.34-35]. WEB lists "sine" instead of triangle; Nocturne follows the manual (REFERENCES #7) |
| Hidden noise | Random shape with Frequency fully clockwise produces white noise | DOCUMENTED [OM p.34-35] |
| Polarity | Triangle and Random are bipolar; Square, Saw, Reverse Saw are unipolar (positive only) | DOCUMENTED [OM p.34] |
| S&H | Random holds a new random value for one cycle | DOCUMENTED [OM p.34] |
| Rate | Sub-audio up into the audible range | DOCUMENTED [OM p.34] |
| Sync | LFO Sync locks rate to arp/seq/MIDI clock (BPM) | DOCUMENTED [OM p.35, p.40] |
| Key reset | By default the LFO cycle resets on key press, except when other notes are already held (described under LFO Sync) | DOCUMENTED [OM p.35]. Whether reset also applies with Sync off: UNVERIFIED |
| Initial Amount | Constant LFO depth to selected destinations; at zero, depth comes only from the Mod Wheel | DOCUMENTED [OM p.35, p.58] |
| Destinations (on/off each) | Freq 1, Freq 2, PW 1+2 (one switch for both), Amp, LP Filter, HP Filter | DOCUMENTED [OM p.35]; NRPN 93-98 [OM p.79] |
| Mod Wheel | Adds LFO depth to the same selected destinations | DOCUMENTED [OM p.58] |
| Aftertouch | Can add (positive) or add inverted-waveform (negative) LFO depth | DOCUMENTED [OM p.61] |

Ranges [OM p.79]: LFO Freq 0-254 (NRPN 88), Initial Amt 0-255 (89), Shape 0-4 (90), Sync 0-1 (91), destination switches 0-1 (93-98).

### 1.0 Hidden noise (Nocturne implementation)
- DOCUMENTED [OM p.34-35]: Random with Frequency fully clockwise produces white noise.
- INFERRED: only the top knob value (254) switches to noise (253 is still sample & hold at ≈480 Hz); the noise is uniform −1..1, the same range as the S&H values, a new value every sample; Sync on overrides it (254 then selects the 1/64 division). Level and spectrum on hardware: UNVERIFIED.

### 1.1 Sync (Nocturne implementation, issue #27)
- DOCUMENTED [OM p.35, p.40]: with LFO Sync on, the LFO rate follows the clock BPM.
- INFERRED (not from the manual, UNVERIFIED on hardware): the Freq knob (0-254) selects one of 19 divisions in equal ranges, slow to fast, strictly decreasing period: 8 bars 0-13, 4 bars 14-26, 2 bars 27-40, 1 bar 41-53, dotted 1/2 54-67, 1/2 68-80, dotted 1/4 81-93, 1/2 triplet 94-107, 1/4 108-120, dotted 1/8 121-134, 1/4 triplet 135-147, 1/8 148-161, dotted 1/16 162-174, 1/8 triplet 175-187, 1/16 188-201, 1/16 triplet 202-214, 1/32 215-228, 1/32 triplet 229-241, 1/64 242-254.
- INFERRED: the phase is the musical position (quarter notes) divided by the division, so the cycle starts on the host grid (bar lines) and follows loops and seeks immediately; key reset is off while synced; Random draws a new value when the cycle number changes (new cycle, or a seek/loop into another cycle); small backward host corrections inside a cycle (tempo ramps) keep the value. Cycles are numbered on the current division, so changing the division during playback, or a backward correction that crosses a cycle boundary, also draws a new value.
- Without a host position (stopped host, plain standalone) the LFO runs on the clock's free-running position (120 BPM default, see CLOCK.md).

Unverified / inferred:
- Rate range in Hz and the real hardware's synced division table — UNVERIFIED (Nocturne's table above is INFERRED).
- Shape index order 0-4 — INFERRED to follow manual order (tri, saw, rev saw, square, random). UNVERIFIED.
- Global vs per-voice LFO — UNVERIFIED (INFERRED global; key reset behaviour "unless other notes held" fits a single shared LFO).
- Wheel/initial combination law (sum vs max, clamping) — UNVERIFIED. INFERRED: `depth = clamp(initial + wheel*k + at*at_amt)`.

## 2. Poly Mod

| Item | Content | Source |
|---|---|---|
| Sources | **Filter Envelope** (bipolar amount), **Oscillator 2** (bipolar amount) | DOCUMENTED [OM p.36-37]; [WEB] |
| Destinations | **Osc 1 frequency (Freq 1)**, **Osc 1 waveshape (Shape 1)**, **Osc 1 pulse width (PW 1)**, **LP filter cutoff**, **HP filter cutoff** | DOCUMENTED [OM p.36-37] |
| Routing | Each source's amount knob applies to all enabled destinations (destinations are shared on/off switches) | DOCUMENTED [OM p.36-37] |
| Osc 2 character | Mod character follows Osc 2 waveshape; Osc 2 Low Freq mode turns it into an extra LFO | DOCUMENTED [OM p.19, p.37] |
| Typical uses | FM (Osc 2→Freq 1), sync sweeps (Filt Env→Freq 1 with Sync on), audio-rate filter mod | DOCUMENTED [OM p.19, p.36-37] |
| Per-voice | Poly Mod is per voice (name and source = per-voice Filter Env & Osc 2) | INFERRED |

Ranges [OM p.80]: PolyMod Filter Env Amt 0-254 (143), Osc 2 Amt 0-254 (144), dest switches 145-149 (0-1).

Unknown: scale of each destination at full amount (semitones / cutoff semitones / shape units) — UNVERIFIED. INFERRED: Osc 2 → Freq 1 exponential FM; Osc 2 output taken post-shape including PW.

## 3. Aftertouch (channel pressure)

- Mono/channel aftertouch: pressure on any key affects all held notes. DOCUMENTED [OM p.59].
- Amount: bipolar (NRPN 109, 0-254). DOCUMENTED [OM p.60, p.79].
- Destinations (each on/off): **Freq 1, Freq 2, LFO Amount, Amp, LP Filter, HP Filter**. DOCUMENTED [OM p.60-61]; NRPN 110-115 [OM p.79-80].
- Amp destination with Amp Env Amount at full has no effect (VCA already max). DOCUMENTED [OM p.61].
- Response curves: 4 [OM p.16] → 8 in OS 1.6.7 [ADD p.5].
- Implementation (NOC-MOD-EXP-001, baseline): effect = amount × pressure, smoothed 5 ms as a product (so moving either the pressure or the amount glides), sent to the voices per sample beside the LFO; with pressure held, switching on the first voice destination glides in, and other destination switches take effect at once, as the LFO's do. Freq 1/2 ±1 octave and LPF/HPF ±4 octaves at full scale, as the LFO (INFERRED, U-AT-1). Amp adds amount × pressure to Amp Env Amount, clamped 0..1, which matches the documented "no effect at full Env Amount" (law INFERRED). LFO Amt adds amount × pressure to the LFO depth, clamped −1..1; a negative depth plays the inverted wave (on the Amp: gain 1 + d·u). No pressure, a centre amount or no destination leaves the output bit-identical. Curves: linear only (pressure = value/127) until the global curve setting exists.
- Poly key pressure is listed as received [OM p.73]; whether it drives anything outside MPE: UNVERIFIED.

## 4. Velocity

- Filter velocity on/off per filter (scales env amount effect). DOCUMENTED [OM p.23].
- Amp velocity on/off (modulates VCA env amount). DOCUMENTED [OM p.28].
- Velocity curves: 8 global curves 0-7 [OM p.16] (NRPN 1041 says 0-3 [OM p.78]; Nocturne uses 8 curves, REFERENCES #11).
- Velocity is not documented as a Poly Mod or LFO source.

## 5. Wheels, pedals, MIDI controllers

| Controller | Routing | Source |
|---|---|---|
| Pitch wheel | Bend range 0-12 semitones per program (NRPN 31 0-24) | DOCUMENTED [OM p.57, p.59, p.79] |
| Mod wheel | Scales LFO to LFO-selected destinations | DOCUMENTED [OM p.58] |
| Expression pedal 1 | Volume | DOCUMENTED [OM p.11] |
| Expression pedal 2 | LP filter cutoff | DOCUMENTED [OM p.11] |
| Sustain pedal | Sustain; CC64 holds envelopes in sustain | DOCUMENTED [OM p.10, p.74] |
| CC4 Foot Controller | "directly assignable" — target not documented | DOCUMENTED existence [OM p.74]; target UNVERIFIED |
| CC74 Brightness | Added to LPF cutoff | DOCUMENTED [OM p.74] |
| CC7 Volume | Combined with master and voice (program) volume | DOCUMENTED [OM p.74] |
| MPE | Per-voice pitch bend, CC74 Y-axis to LPF/PW1/PW2/PW-all, see MIDI_IMPLEMENTATION | DOCUMENTED [ADD p.2-4] |

## 6. Other modulation

- Glide: 4 modes FR, FRA, FT, FTA; rate 0-127; polyphonic glide. DOCUMENTED [OM p.49-50, p.79]; [WEB].
- Implementation (NOC-VOICE-003, baseline): each voice slides from the pitch it is at (its last note, or mid-glide) to the new note, linear in semitones. A voice that has never played, or after All Sound Off, does not glide. FR: Glide Rate sets seconds per octave; FT: seconds per glide (a retrigger restarts the time over the remaining interval). Auto modes (FRA, FTA) glide only when another key is held at note-on; a note kept by the sustain pedal counts as held. Rate and mode are read at note-on; turning glide off or the rate to 0 ends a glide in progress at the next block. Which old pitch a voice glides from follows voice allocation (first free voice, else the oldest released, else the oldest held), not the nearest note. Rate 0 = instant; otherwise 0.001 · 5000^(v/127) s. The glide applies to Osc 1 and to Osc 2 only when Osc 2 follows the keyboard; the filter key tracking uses the target note. All of this beyond the mode names is INFERRED (U-GLD-1, U-GLD-2).
- Key tracking to filters: off/half/full. DOCUMENTED [OM p.23].
- Pan Spread: per-voice alternating L/R panning. DOCUMENTED [OM p.59].
- Implementation (NOC-STEREO-001, baseline): each note that starts an idle voice takes the next side in turn (left, right, …), so chords and single-note lines both alternate; a voice already sounding (retrigger, steal) keeps its side. Balance law: the near channel stays at unity and the far channel is scaled by 1 − w, w = Pan Spread / 127, smoothed 5 ms. A channel's worst-case peak (the sum of the voices' magnitudes) is therefore no higher than the centred mono sum's, though a single sample can exceed the mono sum when voices cancel in it. With spread 0, or a one-channel output, the engine keeps the mono path bit-exact. Law, width and side order INFERRED (U-OUT-1). Cost: while the spread is above 0 the voices render in 64-sample chunks, like the LFO path.
- Slop: per-voice oscillator detune drift (see VINTAGE_MODEL). DOCUMENTED [OM p.20].
- Unison: one note on a stack of voices, detuned by each voice's own Slop drift. DOCUMENTED [OM p.50-53].
- Implementation (NOC-VOICE-002, baseline): with Unison on, voices 0 … n−1 (n = 1–6 from Unison Mode) all play the key chosen by the Key Mode (NOC-VOICE-004): the lowest (LO, LOr), highest (Hi, Hir) or newest (LAS, LAr, the default) held key. The engine keeps a stack of up to 16 held keys (a full stack drops its oldest key that is not sounding; a key pressed again takes one place). Pressing or releasing a key moves the stack only when the chosen key changes; otherwise nothing happens, except that the r modes retrigger when the sounding key is pressed again (a repeated note-on); a key mode change while keys are held takes effect at the next key event; a full stack drops its oldest key that is not sounding; the last key up releases the stack, or the sustain pedal keeps it until the pedal is up. When the stack moves, the r modes (LOr, Hir, LAr) restart the envelopes, and the others change only the pitch, with envelopes and velocity carrying on (legato, DOCUMENTED [OM p.52] for which modes retrigger). The first key after all keys are up always starts the envelopes, even when the pedal still holds the stack. A move counts as legato for the auto glide modes. Changing Unison on/off or the voice count releases the notes sounding. With Pan Spread, voice v of the stack sits on side v % 2 (even left, odd right), unlike the per-note alternation of poly mode, so a stack of 2 or more voices is always spread evenly (INFERRED, U-OUT-1). Chord mode (NOC-VOICE-002 part 2): each key plays the stored chord (up to 6 notes), one voice per chord note (voice i plays chord note i), moved so that the lowest stored note lands on the key; the key modes, retrigger/legato, glide and the sustain pedal work as for a stack, every voice takes the key's velocity, notes moved past 0-127 fold back by octaves, and a changed chord releases the notes sounding. With no chord stored, Chord mode plays as 6 voices on the key, the sound it had before chord memory existed, so earlier states are unchanged. The chord is captured with the Chord Learn switch: while it is on the first six different keys pressed are collected in order (on the audio thread); switching it off publishes them through one lock-free atomic word and the message thread writes them into the chord parameters (no parameter is written from the audio thread); an empty capture keeps the stored chord. Chord Learn and the chord parameters are not host-automatable; Chord Learn always loads off and is written as 0 in preset files, and restoring a state drops a capture in progress or not yet stored (an epoch in the published word), so it cannot overwrite the chord just loaded. All of this beyond "the chord is transposed to the key and saved with the program" is INFERRED (U-UNI-2, U-UNI-3). The index order of the key modes, the no-move-no-retrigger rule and the mode-change rule are INFERRED (U-MIDI-1, U-UNI-1).

## 7. Consolidated matrix

| Source \ Dest | Freq1 | Freq2 | Shape1 | PW1 | PW2 | LPF | HPF | Amp | LFO amt |
|---|---|---|---|---|---|---|---|---|---|
| LFO (initial + wheel) | ✔ | ✔ | | ✔ (PW1+2) | ✔ (PW1+2) | ✔ | ✔ | ✔ | |
| Poly Mod Filter Env | ✔ | | ✔ | ✔ | | ✔ | ✔ | | |
| Poly Mod Osc 2 | ✔ | | ✔ | ✔ | | ✔ | ✔ | | |
| Aftertouch | ✔ | ✔ | | | | ✔ | ✔ | ✔ | ✔ |
| Filter Env (direct) | | | | | | ✔ | ✔ | | |
| Amp Env | | | | | | | | ✔ | |
| Velocity | | | | | | ✔ (sw) | ✔ (sw) | ✔ (sw) | |
| Key track | (pitch) | (pitch unless key off) | | | | ✔ | ✔ | | |
| Pitch wheel | ✔ | ✔ | | | | | | | |
| Mod wheel | via LFO | | | | | | | | ✔ |
| Exp. pedal / CC74 | | | | | | ✔ | | (vol pedal) | |
| MPE Y (CC74) | | | | ✔ (PW1/PWA) | ✔ (PW2/PWA) | ✔ | | | |

All ✔ cells DOCUMENTED per sections above; depth scalings UNVERIFIED.

## Nocturne implementation notes (NOC-MOD-POLY-001)
- Poly Mod runs per voice and per sample: `pm = fenvAmt * filterEnv + osc2Amt * osc2Out` (Osc 2 post-shape, INFERRED), applied to every enabled destination.
- Full-scale depths are INFERRED placeholders pending hardware calibration (M10): Freq 1 ±4 octaves (exponential), Shape 1 ±1.0 (full range), PW 1 ±0.45, LPF/HPF cutoff ±7 octaves.
- Audio-rate FM currently runs at the base sample rate; oversampling is tracked in NOC-DSP-OSC-006.

## Nocturne implementation notes (NOC-MOD-LFO-001, baseline)
- One global LFO in the engine, evaluated per sample and passed to voices in 64-sample chunks. Key reset when no other note is held; notes sustained by the pedal count as held (INFERRED). Free-running between notes. On reset, random draws a fresh value (INFERRED).
- Shapes in manual order; triangle starts at 0 rising; random holds one value per cycle (seeded, reproducible).
- Depth = clamp(initial amount + mod wheel, 0, 1), smoothed 5 ms (law INFERRED); with LFO Amt as an aftertouch destination, + amount × pressure, clamped −1..1 (§3). With depth exactly 0 for a whole block the engine renders voices in one call, as without an LFO (bit-identical); otherwise in 64-sample chunks. No destination selected also leaves the output bit-identical.
- INFERRED full-depth ranges: Freq 1/2 ±1 octave, PW 1+2 ±0.45, LPF/HPF ±4 octaves; Amp gain = 1 − depth·(1 − u), u = LFO mapped to 0..1 (bipolar shapes rescaled), so the VCA never exceeds unity or inverts.
- Rate 0.05–500 Hz (INFERRED). Not yet: clock sync (NOC-CLOCK-001), random-at-max-rate white noise. LFO waveforms are not band-limited at audio rates.
