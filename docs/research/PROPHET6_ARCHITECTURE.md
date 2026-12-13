# Prophet-6 Architecture (research summary)

Clean-room summary for the Nocturne project. Citation keys and tags: see `REFERENCES.md`.

## 1. Top-level facts

| Item | Claim | Tag / source |
|---|---|---|
| Voices | 6-voice polyphonic analog synth with voltage-controlled oscillators, filters, amplifiers | DOCUMENTED [OM p.1] |
| Poly chain | Two units linked by MIDI give 12 voices | DOCUMENTED [OM p.8] (out of scope, see FEATURE_PARITY) |
| Per-voice sources | 2 oscillators (VCO), 1 sub-octave (triangle, one octave below Osc 1), 1 white-noise generator | DOCUMENTED [OM p.17, p.21] |
| Per-voice filters | 4-pole 24 dB/oct resonant LPF + 2-pole 12 dB/oct resonant HPF | DOCUMENTED [OM p.22]; "two discrete filters per voice", LPF "inspired by the original Prophet-5" [WEB] |
| Envelopes | Two ADSR per voice: Filter Envelope (shared by LPF and HPF), Amplifier Envelope (VCA) | DOCUMENTED [OM p.24, p.26] |
| LFO | One LFO section; 5 shapes + hidden noise | DOCUMENTED [OM p.34-35]. Whether it is a single global LFO or one per voice: **UNVERIFIED** (INFERRED global: manual always says "the LFO" and it is synced/reset as one unit [OM p.35]) |
| Poly Mod | Sources Filter Env & Osc 2, five destinations | DOCUMENTED [OM p.36-37] |
| Distortion | Stereo analog distortion, single amount knob | DOCUMENTED [OM p.48] |
| Effects | Two digital effects A and B in series, 24-bit/48 kHz, true bypass when off | DOCUMENTED [OM p.28-29] |
| Output | Stereo L/R unbalanced outputs + headphones; per-voice pan spread; global stereo/mono | DOCUMENTED [OM p.12, p.17, p.59] |
| Program memory | 1000 programs, banks 0-4 user, 5-9 factory | DOCUMENTED [OM p.2, p.53] |
| Arp / Seq | Arpeggiator (5 modes, 1-3 oct) and 64-step polyphonic sequencer (6 notes/step); mutually exclusive | DOCUMENTED [OM p.38, p.41]; sequencer details: SEQUENCER_NOTES.md |
| Keyboard | Velocity + channel (mono) aftertouch | DOCUMENTED [OM p.59]. 4-octave semi-weighted [WEB] |
| OS features after manual | MPE, Prophet-5 Rev4-style "vintage" mode, 8 aftertouch curves (OS 1.6.7) | DOCUMENTED [ADD p.1] |

## 2. Section map (front panel → Nocturne modules)

| Panel section | Controls (documented) | Doc |
|---|---|---|
| Oscillator 1 | Frequency, Shape, Pulse Width, Sync | OM p.17-19 |
| Oscillator 2 | Frequency, Fine, Shape, Pulse Width, Low Freq, Keyboard | OM p.17-19 |
| Slop | Amount | OM p.20; ADD p.5 |
| Mixer | Osc 1, Osc 2, Sub Octave, Noise | OM p.21 |
| High-Pass Filter | Cutoff, Resonance, Env Amount, Velocity, Keyboard (Half/Full) | OM p.22-23 |
| Low-Pass Filter | Cutoff, Resonance, Env Amount, Velocity, Keyboard (Half/Full) | OM p.22-23 |
| Filter Envelope | Attack, Decay, Sustain, Release | OM p.24-25 |
| Amplifier Envelope | Env Amount, Velocity, Attack, Decay, Sustain, Release | OM p.26-28 |
| Low Frequency Oscillator | Frequency, Shape, Initial Amt, LFO Sync, dest. Freq 1 / Freq 2 / PW 1+2 / Amp / Filter | OM p.34-35 |
| Poly Mod | Filter Env amt, Osc 2 amt, dest. Freq 1 / Shape 1 / PW 1 / Filter | OM p.36-37 |
| Aftertouch | Amount, dest. Freq 1 / Freq 2 / LFO Amt / Amp / Filter | OM p.59-61 |
| Effects | On/Off, Effect A/B select, Type, Mix, Param 1, Param 2, Clock Sync | OM p.29-33 |
| Distortion | Amount | OM p.48 |
| Clock / Arp / Seq | Tap Tempo, BPM, Value, Arp On/Off, Octaves, Mode, Seq Record, Play | OM p.38-46 |
| Misc | Key Mode, P Whl Range, Pan Spread, Prgm Vol | OM p.58-59 |
| Performance | Transpose, Hold, Glide (on/off + rate + 4 modes), Unison (+voice count / chord memory), Pitch & Mod wheels | OM p.48-58 |
| Global | Master Vol (not programmable), globals pages 1-3 | OM p.12-17; ADD p.3-5 |

Panel layout note: on the panel the LFO, Poly Mod and Aftertouch sections each show a single "FILTER" destination button [OM p.1, p.34, p.36, p.60], while the text and NRPN table list separate LP and HP filter destinations [OM p.35, p.37, p.61, p.79-80]. **INFERRED**: the single button steps through LP / HP / both. Exact UI cycle **UNVERIFIED**.

## 3. Voice architecture

See `docs/specs/SIGNAL_FLOW.md` for the diagram. Summary:

- Osc 1 (+ sub octave), Osc 2, Noise → Mixer → filters → VCA. Filters before VCA: DOCUMENTED [OM p.26 "after passing through the filters"]. LPF/HPF ordering: **UNVERIFIED** (only "act as a band-pass" when both used [OM p.22]).
- Per-voice pan spread [OM p.59] implies per-voice stereo placement before summing. **INFERRED**.
- Summed stereo voice bus → stereo analog distortion [OM p.48] → digital effects added via mix [OM p.28] → outputs. Relative order of distortion and effects: **UNVERIFIED**.

## 4. Gain staging philosophy

The manual explicitly states the instrument does not limit internal levels, allowing intentional overload at several points; suggested remedies for clipping are lowering mixer levels, VCA env amount, resonance, or program volume. DOCUMENTED [OM p.21, p.23, p.28, p.59]. **INFERRED** implication for Nocturne: the mixer→filter input and the output stage should have soft-saturating stages rather than hard clipping, and level parameters should be allowed to exceed unity-sum.

## 5. Program vs global scope

- Programmable: all sound parameters, program volume, pan spread, key mode, PB range, glide mode, unison settings incl. chord memory, arp settings, BPM, sequence, effects. DOCUMENTED [OM p.42, p.47, p.51; NRPN table OM p.79-80].
- Global (not stored in program): transpose (octave buttons) [OM p.48], master tune/transpose, velocity/AT curves, stereo/mono, MIDI settings, alt tuning [OM p.13-17], vintage mode [ADD p.5], MPE settings [ADD p.2-4].
- Master Volume is not programmable [OM p.15].

## 6. Firmware versions relevant to parity

| Feature | First documented in |
|---|---|
| Baseline feature set | OM 2.1 |
| Arp Beat Sync, MIDI note out from arp/seq, seq step-back editing | OM 2.1 (described as new behaviour, OM p.39, p.44) |
| MPE, Vintage mode, 8 AT curves | OS 1.6.7 [ADD p.1] |
