# Feature Parity Matrix

Evidence: D = DOCUMENTED, I = INFERRED, U = UNVERIFIED (see `docs/research/REFERENCES.md`). Priority: P0 = core MVP, P1 = expected for parity, P2 = nice-to-have. Implementation status is tracked per row (NOT_STARTED / PARTIAL / DONE_BASELINE).

## In scope

| Feature | Evidence | Priority | Impl. status | Notes |
|---|---|---|---|---|
| 6-voice polyphony, voice allocation | D (OM p.1) | P0 | DONE_BASELINE | Same note, then free, then the released voice that started earliest, then the held one that started earliest (`SynthEngine::pickVoice`, INFERRED); test "Engine plays 6 voices and steals the oldest for a 7th" (tests/unit/test_dsp_core.cpp). Allocation/steal policy U. Click-free steal: a sounding voice taken by a different note fades out over 3 ms first (steal transient under −60 dB, #34, VCA.md) |
| Osc 1 & 2 continuous shape tri→saw→pulse | D (OM p.17-18) | P0 | DONE_BASELINE | Morph curve U; model: skewed triangle → saw → in-phase pulse (I, docs/architecture/OSC_MORPH.md) |
| Pulse width (bidirectional from square) | D (OM p.18) | P0 | DONE_BASELINE | Duty 5–95 %, centre square, linear (INFERRED, U-OSC-2; PARAMETER_MAPPING.md); tests in tests/unit/test_osc_alias.cpp and the regression "waveforms" check (tests/regression/README.md). | Moving-edge PolyBLEP for LFO/audio-rate PWM (NOC-DSP-OSC-006); aliasing vs oversampling in docs/validation/OSC_ALIASING.md |
| Osc coarse freq (semitones, 0-60) | D (OM p.18, p.79) | P0 | DONE_BASELINE | 24 = played note (INFERRED, U-OSC-3); `hw::freqSemitones`, tests/unit/test_hardware_mapping.cpp and the regression "pitch offsets" check (tests/regression/README.md) |
| Osc 2 fine ±50 cents | D (OM p.18) | P0 | DONE_BASELINE | Centre 127 and linear law INFERRED; `hw::fineCents`, regression "pitch offsets" check. Nocturne also has an Osc 1 fine (extension, `osc1_fine`) |
| Hard sync (Osc 1 slaved to Osc 2) | D (OM p.19) | P0 | DONE_BASELINE | Band-limited reset (two-sided PolyBLEP, NOC-DSP-OSC-002, #15); tests "Hard sync: slave output is periodic at the master frequency" and "Hard sync is band-limited …" (tests/unit/test_dsp_core.cpp) |
| Osc 2 Low Freq mode | D (OM p.19) | P1 | DONE_BASELINE | ×1/128 (7 octaves down, INFERRED; rate range U, U-OSC-4); test "Osc 2 Low Freq drops Osc 2 to sub-audio rates …" (tests/unit/test_dsp_core.cpp, #17) |
| Osc 2 Keyboard on/off | D (OM p.19) | P1 | DONE_BASELINE | Off = fixed C4 base plus pitch bend (INFERRED); test "Osc 2 Keyboard off holds Osc 2 at its base pitch for every note" (tests/unit/test_dsp_core.cpp, #17) |
| Sub octave (triangle, -1 oct Osc1) | D (OM p.21) | P0 | DONE_BASELINE | Divided from Osc 1's phase (INFERRED, U-OSC-5); tests "Sub oscillator is a triangle one octave below Osc 1" and the sync/Poly Mod sub tests (tests/unit/test_dsp_core.cpp, #16) |
| White noise | D (OM p.21) | P0 | DONE_BASELINE | Seeded per-voice PRNG (`dsp::Random`); test "Quality: noise is drawn once per sample and held over the steps" (tests/unit/test_quality_modes.cpp) and the regression "silence, DC" and determinism checks |
| Mixer (4 levels), overdrivable | D (OM p.21) | P0 | DONE_BASELINE | Summing stage: linear below a knee, smooth asymmetric bend to unequal rails, run in the LPF's 2x path (NOC-DSP-MIX-001, docs/architecture/MIXER_MODEL.md); curve INFERRED, U-FLT-3 open; per-voice mixer spread not done |
| 4-pole resonant LPF, self-oscillating | D (OM p.22) | P0 | DONE_BASELINE | Generic OTA 4-pole cascade, Newton-solved at 2x (NOC-DSP-LPF-002, docs/architecture/LPF_MODELS.md); topology and levels INFERRED, not calibrated (NOC-CAL-*) |
| 2-pole resonant HPF | D (OM p.22) | P0 | DONE_BASELINE | TPT state-variable, damping 2 − 1.9 × res (Q 0.5–10, no self-oscillation in this model; hardware self-osc U, U-FLT-4); tests "High-pass removes low frequencies" (tests/unit/test_dsp_core.cpp) and the regression "HPF response" check (#13) |
| Filter order | U | P0 | DONE_BASELINE | Both series orders, internal switch, default H1 HPF→LPF (INFERRED; docs/architecture/FILTER_ORDER.md, #23); hardware order UNVERIFIED (U-FLT-5) |
| Bipolar filter env amount per filter | D (OM p.23) | P0 | DONE_BASELINE | LPF (#7) and HPF (#20) each have their own bipolar amount on the shared filter envelope, ±kEnvOctaves (range INFERRED, docs/architecture/VCA.md) |
| Filter velocity on/off per filter | D (OM p.23) | P0 | DONE_BASELINE | LPF and HPF Velocity scale their own filter's env amount by velocity (curve INFERRED, docs/architecture/VCA.md); the HPF also has its own bipolar env amount and key amount (#20) |
| Filter key tracking off/half/full | D (OM p.23) | P0 | DONE_BASELINE | LPF (#7) and HPF (#20): Off / Half / Full = 0 / 0.5 / 1 oct per oct, pivot on middle C (pivot UNVERIFIED, INFERRED middle C: docs/research/FILTER_MODEL.md, docs/architecture/VCA.md) |
| Filter ADSR (shared) | D (OM p.24) | P0 | DONE_BASELINE | Shared by LPF and HPF; knob → time 0.5 ms … 20 s exponential, RC segments (INFERRED, ranges U-ENV-1/2; docs/architecture/ENVELOPES.md, #25) |
| Filter env "response" Poly Mod trick | D procedure / U mechanism (OM p.25-26) | P2 | NOT_STARTED | Both paths exist, but with identical scaling the procedure is only a smaller env amount (tested, docs/architecture/ENVELOPES.md §3); mechanism blocked on hardware U-ENV-3 (#25) |
| Amp ADSR + Env Amount + velocity | D (OM p.26-28) | P0 | DONE_BASELINE | Env Amount linear, velocity curve 0.3 + 0.7 v (INFERRED, docs/architecture/VCA.md); output stage: identity below −1 dBFS, soft knee to full scale above (INFERRED, docs/architecture/HEADROOM.md) |
| LFO 5 shapes + hidden noise | D (OM p.34-35) | P0 | DONE_BASELINE | Rate range U; noise only at Freq 254, uniform level (I, MODULATION_MODEL.md §1.0) |
| LFO destinations (6) + Initial Amt | D (OM p.35) | P0 | DONE_BASELINE | test "LFO reaches each destination with the right effect" |
| LFO sync to clock | D (OM p.35) | P1 | DONE_BASELINE | Phase locked to host PPQ (120 BPM internal clock without host); 19 divisions INFERRED (MODULATION_MODEL.md §1.1); no key reset while synced (I) |
| LFO key reset | D (OM p.35) | P1 | DONE_BASELINE | only when no other note is held (sustained notes count, I); off while synced (I) |
| Mod wheel → LFO depth | D (OM p.58) | P0 | DONE_BASELINE | sum with Initial Amt, clamped (law I) |
| Poly Mod (2 sources, 5 destinations) | D (OM p.36-37) | P0 | DONE_BASELINE | Per voice, audio rate; depths INFERRED (Freq 1 ±4 oct, Shape 1 ±1, PW 1 ±0.45, filters ±7 oct; U-PM-1); the "Poly Mod …" tests in tests/unit/test_dsp_core.cpp (#28) |
| Aftertouch (bipolar amt, 6 dest) | D (OM p.60-61) | P1 | DONE_BASELINE | channel pressure x amount, 5 ms glide; Freq 1/2 ±1 oct, LPF/HPF ±4 oct, Amp adds to Amp Env Amount (clamped 0–1), LFO Amt adds to the LFO depth (negative = inverted wave); ranges INFERRED (U-AT-1); curves: see Aftertouch curves below; prepare and All Sound Off zero the pressure (effects snap, voices silent), CC 121 Reset All Controllers (received, OM p.74) zeroes pressure and mod wheel with the 5 ms glide, centres the pitch bend and releases the sustain pedal (what CC 121 resets INFERRED after MIDI RP-015, hardware behaviour unknown, #173) |
| Pitch bend range 0-12 | D (OM p.59) | P0 | DONE_BASELINE | per-program parameter pbend_range, default 2; a range change applies to a held wheel at the next block; NRPN 31 printed 0-24: values above 12 clamp to 12 on receive (REFERENCES #3; issue #8) |
| Glide (4 modes, rate, on/off) | D (OM p.49-50) | P1 | DONE_BASELINE | polyphonic: each voice slides from its own last pitch, linear in pitch; FR = seconds per octave, FT = seconds per glide, auto modes only with a key held (sustained notes count); rate 0 = instant, else ~1 ms–5 s exponential (INFERRED, U-GLD-1); Osc 2 glides only with Keyboard on; filter key tracking follows the target note (INFERRED) (#33) |
| Unison 2-6 voices, detune via Slop | D (OM p.50-53) | P1 | DONE_BASELINE | 1–6 voices on one note (the manual names 2–6; 1 voice is the lowest mode index, INFERRED), each with its own Slop drift; with Pan Spread, even voices left and odd right; last-note priority with retrigger until the key modes (#34); held-key stack of 16; sustain pedal holds the stack; changing the setting releases the notes; priority, retrigger and mode indices INFERRED (U-UNI-1) (#32) |
| Unison chord memory (≤6 notes, saved) | D (OM p.51-52) | P2 | DONE_BASELINE | Chord mode (unison_mode 6): each key plays the stored chord, one voice per note, its lowest note on the key; key modes, retrigger/legato, glide and pedal as for a stack; no chord stored = 6 voices (old sound); notes past 0-127 fold by octaves. Stored as appended parameters unison_chord_size + unison_chord_note1..6 (MIDI notes, capture order), saved in the session and preset files. Capture: the Chord Learn switch (on = collect the first six different keys pressed, off = store them; audio thread collects, message thread writes the parameters). Reference note, capture rules and the rest INFERRED (U-UNI-2, U-UNI-3) (#32) |
| Key assign modes (6) | D (OM p.52, p.59) | P1 | DONE_BASELINE | Unison only. Low / high / last note priority over the held keys; the r modes restart the envelopes when the sounding note changes, the others change pitch only (legato); the first key after all are up always starts the envelopes; a key that does not change the sounding note does nothing. Index order and the no-change rule INFERRED (U-MIDI-1, U-UNI-1) (#34) |
| Slop (osc drift) | D (OM p.20) | P0 | DONE_BASELINE | Model M1: per-oscillator OU drift, RMS 25 cents × slop², 1 s correlation (INFERRED, U-SLOP-1; src/dsp/vintage/SlopDrift.h); the "Slop …" tests in tests/unit/test_dsp_core.cpp and the regression "Slop law" check (#30) |
| Vintage mode (per-voice variation) | D (ADD p.5) | P1 | DONE_BASELINE | Model M3: static per-voice deviates for pitch, cutoff, envelope times and VCA gain, scaled by Slop (INFERRED, U-VINT-1; src/dsp/vintage/VintageSpread.h); the "Vintage …" tests in tests/unit/test_dsp_core.cpp (#31) |
| Pan spread per voice | D (OM p.59) | P1 | DONE_BASELINE | notes alternate left/right (each note that starts an idle voice takes the next side; a sounding voice keeps its side); balance law (near side unity, far side 1 − spread), so a channel's worst-case peak is no higher than the mono sum's; linear knob, 5 ms glide; 0 or a one-channel output keeps the mono sum bit-exact; law, width and side order INFERRED (U-OUT-1) (#35) |
| Program volume | D (OM p.47) | P0 | NOT_STARTED | |
| Stereo analog distortion | D (OM p.48) | P1 | DONE_BASELINE | Baseline design in `docs/architecture/DISTORTION.md`: tanh curve at 4x with ADAA, bit-exact at 0. Curve, drive range and tone INFERRED (U-DIST-1) |
| FX A/B series, 13 types, mix, 2 params | D (OM p.28-33) | P1 | PARTIAL | Framework and plug-in parameters done (docs/specs/EFFECTS.md); algorithms: 13 of 13 (BBD, digital delay, chorus, phasers 1/2/3, ring mod with low-note tracking, flangers 1/2; hall, room, plate and spring reverbs) — behaviour and ranges INFERRED (U-FX-1..5); FL1/FL2 params U |
| FX true bypass | D (OM p.28) | P1 | DONE_BASELINE | Effects Off: plug-in output bit-identical to the dry path with a test effect loaded and selected, stereo and mono (test_plugin_fx.cpp); DSP chain tests incl. −0.0/NaN |
| Delay clock sync (1 s max, halving rule) | D (OM p.31) | P1 | PARTIAL | Both delays use it (tests [ddl], [bbd]); 4t / 8t read as 2/3 and 1/3 beat (typo, I, REFERENCES #9) |
| Hold (latch) | D (OM p.49) | P1 | NOT_STARTED | |
| Arpeggiator (5 modes, 1-3 oct, 10 values, relatch) | D (OM p.38-41) | P1 | NOT_STARTED | Swing amount U |
| Arp beat sync | D (OM p.39) | P2 | NOT_STARTED | |
| Clock BPM 30-250, tap tempo, host sync | D (OM p.40) | P1 | PARTIAL | Host sync + free-running clock done (NOC-CLOCK-001, docs/specs/CLOCK.md); internal BPM param and tap tempo with arp/seq |
| Step sequencer 64 steps, 6 notes/step, rests, ties, transpose | D (OM p.41-46) | P2 | NOT_STARTED | |
| Arp/seq MIDI note output | D (OM p.44) | P2 | NOT_STARTED | Plugin MIDI out |
| Global master tune / transpose | D (OM p.13) | P1 | NOT_STARTED | |
| Velocity curves (8) | D (OM p.16) | P2 | DONE_BASELINE | plug-in parameter `vel_curve` (global, saved with the state); applied once at note-on, so the VCA, the filter velocity and the unison stack all see the curved value. Shapes INFERRED (U-VEL-1): power curves x^g, g = 2^((k-3)/2), Curve 4 linear and the default (#29) |
| Aftertouch curves (8, OS1.6.7) | D (ADD p.5) | P2 | DONE_BASELINE | plug-in parameter `at_curve` (global); shapes the channel pressure before amount x pressure; a curve change re-shapes a held pressure and glides. Shapes INFERRED (U-AT-1), the same family as the velocity curves (#29) |
| Alternative tunings (16 built-in) | D (OM p.68-71) | P2 | NOT_STARTED | Tables documented; SysEx import out of scope |
| Stereo/Mono global | D (OM p.17) | P2 | DONE_BASELINE | plug-in parameter `stereo_mono` (global, saved with the state like Vintage mode); Mono defeats Pan Spread (D, OM p.17): the voices are centred, bit for bit the mono sum; switching glides the width over 5 ms; the distortion and effects stay stereo (INFERRED, U-OUT-4); like Vintage mode and Master Volume it is also written to preset files, so loading a preset sets it (#35) |
| MIDI CC map (documented numbers) | D (OM p.76) | P1 | NOT_STARTED | |
| NRPN receive (documented numbers) | D (OM p.79-80) | P2 | NOT_STARTED | |
| CC74 brightness, CC64 sustain, CC7 volume | D (OM p.74) | P1 | NOT_STARTED | |
| MPE (ch 2-7, per-voice PB, Y→LPF/PW) | D (ADD p.2-4) | P2 | NOT_STARTED | Z routing U |
| Program storage / presets (original content only) | D (OM p.2) | P1 | NOT_STARTED | Do not copy factory presets |
| Basic/init preset | D (OM p.5) | P0 | DONE_BASELINE | Original Nocturne init patch = the parameter defaults (`hw::HardwareValues`: Osc 1 saw at 102, open LPF, amp sustain full; PARAMETER_MAPPING.md); tests "Headroom: the default patch leaves room for chords" (tests/unit/test_headroom.cpp) and the schema defaults in tests/unit/test_state_format.cpp. No named preset file yet (#55, #60) |
| Live panel mode / compare | D (OM p.4-5) | P2 | NOT_STARTED | Plugin A/B compare equivalent |

## Out of scope (hardware-specific)

| Feature | Evidence | Reason |
|---|---|---|
| Poly chain (12 voices via MIDI) | D (OM p.8, p.39, p.45, p.53) | Requires two hardware units; a plugin can simply allow more voices if desired |
| USB-MIDI port, MIDI DIN ports/Thru, Clock Port, SysEx port, MIDI Out port selection | D (OM p.10, p.14, p.65) | Host handles MIDI I/O |
| Local Control | D (OM p.15) | No physical keyboard |
| Pot modes (Relative/Passthru/Jump) | D (OM p.15-16) | Physical potentiometers; host/GUI handles knob behaviour |
| Seq jack audio trigger/gate modes, footswitch polarity | D (OM p.10, p.15-16) | Physical jack; possible P2 sidechain feature later |
| Expression pedal jacks | D (OM p.11) | Mapped instead to MIDI CC7/CC74 |
| Oscillator/filter auto-calibration, wheel calibration | D (OM p.63-64) | Analog-hardware maintenance |
| OS update, boot loader | D (OM p.66, p.86) | Firmware |
| SysEx program/global dumps, device inquiry | D (OM p.81-84) | Program byte layout undocumented; compatibility would need verification |
| 1000-slot bank layout (user/factory banks) | D (OM p.2) | Replaced by plugin preset system; factory content not reproducible |
| Physical transpose buttons, master volume knob, LED dot indicator | D (OM p.4, p.15, p.48) | Hardware UI; transpose may exist as a plugin param |
