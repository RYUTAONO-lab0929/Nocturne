# Parameter mapping — hardware units → engine units (NOC-RES-002)

Plug-in parameters use the **Prophet-6 program value ranges** (DOCUMENTED, OM p.79-80) so that NRPN (NOC-MIDI-001), presets (NOC-STATE-001) and the GUI share one value space. Conversion to engine units is done in one place, [`src/dsp/params/HardwareMapping.h`](../../src/dsp/params/HardwareMapping.h), tested by `tests/unit/test_hardware_mapping.cpp`.

**Every curve is INFERRED.** The hardware's internal scaling is UNVERIFIED and is to be calibrated against measurements (M10, NOC-CAL-*). The ranges themselves are DOCUMENTED.

## Mapping table

| Matrix ID | Plug-in ID | Hardware range | Default | Engine value | Curve (INFERRED unless noted) |
|---|---|---|---|---|---|
| osc1_freq / osc2_freq | osc1_freq / osc2_freq | 0–60, stepped | 24 | semitones = v − 24 | 1 step = 1 semitone; 24 = played note |
| osc2_fine | osc2_fine | 0–254 | 127 | cents = (v − 127)/127 × 50 | ±50 cents span DOCUMENTED (OM p.18); centre and linearity INFERRED |
| osc1_fine (Nocturne extension) | osc1_fine | 0–254 | 127 | same as osc2_fine | the hardware has Fine on Osc 2 only |
| osc1_shape / osc2_shape | osc1_shape / osc2_shape | 0–254 | 127 | shape = v/254 (0 tri, 0.5 saw, 1 pulse) | linear morph; breakpoints UNVERIFIED |
| osc1_pw / osc2_pw | osc1_pw / osc2_pw | 0–255 | 127.5 | duty = 0.05 + 0.9 × v/255 | centre = square, narrow at both ends (DOCUMENTED); linear |
| mix_osc1 / mix_osc2 | osc1_level / osc2_level | 0–127 | 102 / 0 | level = v/127 | linear |
| mix_sub | sub_level | 0–127 | 0 | level = v/127 | linear |
| mix_noise | noise_level | 0–127 | 0 | level = v/127 | linear |
| lpf_cutoff / hpf_cutoff | lpf_cutoff / hpf_cutoff | 0–164 | 164 / 0 | Hz = 20000 × 2^((v − 164)/12) | 1 step = 1 semitone (consistent with key tracking, OM p.23); top = 20 kHz; 0 ≈ 1.5 Hz. The engine clamps the LPF at 10 Hz and the HPF at 5 Hz, so LPF 0–≈32 and HPF 0–≈20 sound the same until modulation lifts them |
| lpf_resonance / hpf_resonance | lpf_resonance / hpf_resonance | 0–255 | 0 | res = v/255 | linear. OM p.15 mentions 0–127 internally; 0–255 kept (REFERENCES #4, NOC-RES-003) |
| lpf_env_amt | lpf_env_amount | 0–254 | 127 | amount = (v − 127)/127 | bipolar, centre 127 = 0 |
| lpf_key_amt | lpf_key_track | 0/1/2 | 0 (Off) | 0 / 0.5 / 1 octave per octave | Off / Half / Full (DOCUMENTED); was a 0–1 float before this change |
| hpf_env_amt | hpf_env_amount | 0–254 | 127 | amount = (v − 127)/127 | bipolar, centre 127 = 0; same env range as the LPF's (INFERRED); NOC-DSP-VCA-001 part 3 |
| hpf_key_amt | hpf_key_track | 0/1/2 | 0 (Off) | 0 / 0.5 / 1 octave per octave | Off / Half / Full (DOCUMENTED), as the LPF's |
| pbend_range | pbend_range | 0–12, stepped | 2 | semitones at full wheel = v | wheel −8192..8191 → ±1, × range; 0 = wheel off; range DOCUMENTED (OM p.59), default 2 = the fixed range used before; NOC-MOD-EXP-001 |
| at_amount | at_amount | 0–254 | 127 | amount = (v − 127)/127, −1..1 | effect = amount × channel pressure (0–1, after the `at_curve` response curve), 5 ms glide (U-AT-1) |
| at_dest_freq1 / _freq2 / _lpf / _hpf / _amp / _lfo_amt | same | 0/1 | 0 | on/off | full scale (INFERRED, U-AT-1): Freq ±1 oct, LPF/HPF ±4 oct; Amp adds to Amp Env Amount, clamped 0–1 (no effect at full Env Amount, DOCUMENTED OM p.61); LFO Amt adds to the LFO depth, clamped −1..1, negative = inverted wave |
| glide_on | glide_on | 0/1 | 0 | on/off | off keeps old states' sound; NOC-VOICE-003 |
| glide_rate | glide_rate | 0–127 | 64 | seconds = 0.001 · 5000^(v/127), 0 = instant | FR: seconds per octave; FT: seconds per glide; read at note-on (a change reaches the next note; 0 ends a glide in progress); range and curve INFERRED (U-GLD-1) |
| glide_mode | glide_mode | 0–3 | 0 | FR, FRA, FT, FTA | modes DOCUMENTED (OM p.49-50); "auto" = glide only while another key is held (a sustained note counts, INFERRED); index order INFERRED |
| unison_on | unison_on | 0–1 | 0 | toggle | NOC-VOICE-002 |
| unison_mode | unison_mode | 0–6 | 5 | 0–5 → 1–6 voices, 6 → Chord (the stored chord; 6 voices when none is stored) | index meaning INFERRED (U-MIDI-1, U-UNI-1); NOC-VOICE-002 |
| unison_chord (no single NRPN known) | unison_chord_size | 0–6, stepped | 0 | number of chord notes; 0 = no chord | saved with the program (OM p.51-52); NOC-VOICE-002 part 2 |
| unison_chord_note1 … _note6 | unison_chord_note1 … _note6 | 0–127, stepped | 60 | MIDI note numbers in capture order; notes past the size ignored | a key plays note i + (key − lowest note) (reference INFERRED, U-UNI-2); absolute notes keep the captured pitches, so a different reference rule found on hardware needs no state migration; size and notes are not host-automatable (program data, and each change releases the chord sounding) |
| chord_learn (Nocturne) | chord_learn | 0/1 | 0 | on = collect keys, off = store them as the chord | stands in for the hardware capture gesture (U-UNI-3); not host-automatable; every load path (session, preset file) loads it off and preset files always write 0; a restore also drops a capture not yet stored. The capture is written to the parameters by a message-thread timer (about 30 Hz): with no message loop running it is not applied; each changed parameter is its own host gesture (up to 7 undo steps) |
| vel_curve | vel_curve | 0–7 | 3 | Curve 1–8; y = v^g, g = 2^((k−3)/2) (0.35 … 4), 3 linear | global (OM p.16); applied at note-on; shapes INFERRED (U-VEL-1); NRPN 1041 range 0–3 vs 8 curves open; NOC-MOD-EXP-001 |
| at_curve | at_curve | 0–7 | 3 | as vel_curve, on channel pressure | global (ADD p.5, OS 1.6.7); before amount x pressure; shapes INFERRED (U-AT-1); NOC-MOD-EXP-001 |
| stereo_mono | stereo_mono | 0–1 | 0 | 0 Stereo, 1 Mono | global (OM p.17); Mono defeats Pan Spread, the voices centred (bit-exact mono sum); a 5 ms width glide on switching; effects stay stereo (INFERRED, U-OUT-4); NOC-STEREO-001 |
| key_mode | key_mode | 0–5 | 5 | 0 LO, 1 LOr, 2 Hi, 3 Hir, 4 LAS, 5 LAr | unison only; priority = index / 2 (low, high, last), retrigger = odd index; order INFERRED (U-MIDI-1); NOC-VOICE-004 |
| pan_spread | pan_spread | 0–127 | 0 | width w = v/127 | notes alternate left/right; far channel × (1 − w), near × 1; 0 = centred mono sum (bit-exact); law and linearity INFERRED (U-OUT-1); NOC-STEREO-001 |
| distortion | distortion | 0–127 | 0 | amount = v/127; drive g = 5 · amount | curve tanh(g x)/tanh(g); 0 = bit-exact bypass; range and curve INFERRED (U-DIST-1); NOC-DSP-DIST-001, `docs/architecture/DISTORTION.md` |
| hpf_velocity | hpf_velocity | 0/1 | 0 (off) | HPF env amount × velocity when on | as LPF Velocity (curve INFERRED), docs/architecture/VCA.md |
| fenv_* / aenv_* attack, decay, release | same IDs | 0–127 | A 17, D 80, R 77 | s = 0.0005 × 40000^(v/127) | exponential 0.5 ms … 20 s; range UNVERIFIED |
| fenv_sustain / aenv_sustain | same IDs | 0–127 | 0 / 127 | level = v/127 | linear |
| polymod_fenv_amt / polymod_osc2_amt | same IDs | 0–254 | 127 | amount = (v − 127)/127 | bipolar, centre 127 = 0 |
| slop | slop | 0–127 | 0 | slop = v/127 | linear (drift RMS itself is ∝ slop², VINTAGE_MODEL.md) |
| lfo_freq | lfo_freq | 0–254 | 102 (≈ 2.0 Hz) | Hz = 0.05 × 10000^(v/254) | exponential 0.05 … 500 Hz; with LFO Sync on, selects a clock division instead (table in MODULATION_MODEL.md §1.1, INFERRED) |
| lfo_initial_amt | lfo_initial_amt | 0–255 | 0 | depth = v/255 | linear |
| lfo_shape | lfo_shape | 0–4 | 0 | Lfo::Shape | order INFERRED (manual order) |
| master_volume (global knob) | master_volume | 0–1 | 0.7 | gain | not a program parameter on the hardware; kept 0–1 |
| lfo_sync | lfo_sync | 0/1 | 0 | bool | appended after the 48 original IDs (hint 1, no release yet) |
| fx_on | fx_on | 0/1 | 0 | chain On/Off | true bypass when off (docs/specs/EFFECTS.md); default off INFERRED |
| fx_a_type / fx_b_type | same IDs | 0–9 / 0–13 | 0 (Off) | fx::Type, manual order | B adds Hall, Room, Plate, Spring; order INFERRED; the printed NRPN select ranges (0–5 / 0–9) are not enforced (REFERENCES #1) |
| fx_a_mix / fx_b_mix | same IDs | 0–127 | 64 | mix = v/127 | linear dry/wet crossfade, INFERRED |
| fx_a_param1 / fx_b_param1 | same IDs | 0–255 | 128 | v/255 | meaning depends on the effect type (per-effect tasks) |
| fx_a_param2 / fx_b_param2 | same IDs | 0–127 | 64 | v/127 | meaning depends on the effect type |
| fx_a_sync / fx_b_sync | same IDs | 0/1 | 0 | bool | delays only: Param 1 picks a clock division (EffectsChain.h) |
| toggles | osc1_sync, osc2_low_freq, osc2_keyboard, vintage_mode, polymod_dest_*, lfo_dest_* | 0/1 | see Parameters.cpp | bool | — |

The 11 effects IDs are appended after lfo_sync (hint 1). Defaults other than Off are INFERRED (middle of the range).

Defaults were chosen to keep the previous engine defaults (e.g. attack 17 → 2.07 ms, decay 80 → 0.40 s, release 77 → 0.31 s, osc 1 level 102 → 0.80), except the LPF, which now defaults to fully open (164) and the HPF, which defaults to fully closed (0, clamped to 5 Hz in the SVF).

## ID differences (permanent IDs are kept)

The plug-in IDs were fixed before the parameter matrix names settled. IDs are permanent, so the differences are recorded here rather than renamed: `osc1_level`↔`mix_osc1`, `osc2_level`↔`mix_osc2`, `sub_level`↔`mix_sub`, `noise_level`↔`mix_noise`, `lpf_env_amount`↔`lpf_env_amt`, `lpf_key_track`↔`lpf_key_amt`, `hpf_env_amount`↔`hpf_env_amt`, `hpf_key_track`↔`hpf_key_amt`, `stereo_mono`↔`g_stereo_mono`, `vel_curve`↔`g_vel_response`, `at_curve`↔`g_at_response`, `arp_beat_sync`↔`g_arp_beat_sync`. `osc1_fine` (a Nocturne extension) and `master_volume` (the hardware's global knob, not a program parameter) have matrix rows under their plug-in IDs, tagged UNSUPPORTED (Nocturne-only). `tools/analysis/tests/test_parameter_matrix.py` reads this list: every plug-in ID needs a matrix row under its own ID or its alias here.

## Compatibility

No tagged release exists, so ranges under version hint 1 may still change (CLAUDE.md). Session state is versioned: development sessions saved in engine units (version 1) are migrated to these hardware units (version 2) on load, see [STATE_FORMAT.md](STATE_FORMAT.md).

## Arpeggiator and Hold (NOC-SEQ-001, #48)

| Matrix ID | Plug-in ID | Hardware range | Default | Engine value | Notes |
|---|---|---|---|---|---|
| arp_on | arp_on | 0/1 | 0 | on/off | DOCUMENTED (NRPN 160, CC 58) |
| arp_mode | arp_mode | 0–4 | 0 (Up) | Up, Down, Up+Down, Random, Assign | modes DOCUMENTED (OM p.41); index order INFERRED (manual order) |
| arp_octaves | arp_octaves | 0–2 | 0 | 1–3 octaves = v + 1 | range DOCUMENTED (OM p.40); index meaning INFERRED |
| clock_value | clock_value | 0–9 | 6 (16th) | step in quarter notes: 2, 1, 0.5, 0.75, 0.5 swing, 1/3, 0.25, 0.25 swing, 1/6, 0.125 | values DOCUMENTED (OM p.40); order, default, swing 2:1 and gate 50 % INFERRED (U-ARP-1) |
| hold | hold | 0/1 | 0 | on/off | existence DOCUMENTED (OM p.49); not in the NRPN table; behaviour INFERRED (U-ARP-3) |
| g_arp_beat_sync | arp_beat_sync | 0/1 | 0 | `ArpSettings::beatSync` off/on | global setting, on/off and its purpose DOCUMENTED (OM p.39); no CC or NRPN in the MIDI tables; default off and the grid rule INFERRED (U-ARP-4, #202) |

`hw::toArpSettings` rounds and clamps (non-finite values fall back to the defaults' meaning). Behaviour: [ARPEGGIATOR.md](ARPEGGIATOR.md).

## Step sequencer (NOC-SEQ-002, #49)

| Matrix ID | Plug-in ID | Hardware range | Default | Engine value | Notes |
|---|---|---|---|---|---|
| seq_on | seq_on | 0/1 | 0 | Play on/off | Play switch DOCUMENTED (OM p.43, p.46); NRPN 168 Seq On/Off DOCUMENTED (OM p.80), read as the Play switch INFERRED (U-SEQ-5); 1088 Seq Play/Stop (OM p.81) and MIDI Start / Continue / Stop (OM p.43) press it too, INFERRED (#205) |
| seq_record | seq_record | 0/1 | 0 | Record on/off | switch DOCUMENTED (OM p.42, p.46); not automatable, saved as 0 |
| seq_rest_tie | seq_rest_tie | 0/1 | 0 | each change = one press | tens/increment button DOCUMENTED (OM p.42); not automatable, saved as 0 |
| seq_step_back | seq_step_back | 0/1 | 0 | each change = one press | bank/decrement button DOCUMENTED (OM p.44); not automatable, saved as 0 |

`hw::toSeqSettings` takes Clock Value from `toArpSettings` (shared, OM p.46) and Unison from `unison_on`. The sequence length and steps (NRPN 169, 256-1023) are sequence data saved with the program, not parameters (received into the sequence, #205); Seq Mode / Play Mode (170 / 171) are received and ignored: the manual gives no meaning (U-SEQ-5, #205). Behaviour: [SEQUENCER.md](SEQUENCER.md).

## Clock (#202 item 2, #205 item 6)

| Matrix ID | Plug-in ID | Hardware range | Default | Engine value | Notes |
|---|---|---|---|---|---|
| bpm | bpm | 30–250 (stepped, 1 BPM) | 120 | `HostClock::setInternalBpm`: the tempo of blocks whose host reports none | range DOCUMENTED (OM p.39-40, p.45; NRPN 167 OM p.80); saved with the program INFERRED (U-CLK-1: the p.79-80 table also lists globals 1024-1044, so table membership proves nothing; 167 sits among the 160-171 arp / seq program NRPNs, and 168 Seq On/Off is saved the same way); default 120 (the free-running tempo before #202) and the precedence (host tempo wins) INFERRED; CC 3 not received |

Tap Tempo is a panel button (`TapTempoButton`, `dsp::TapTempo`), not a parameter: it writes `bpm`. Behaviour: [CLOCK.md](CLOCK.md).

## State data (not parameters)

Some matrix rows are program data stored in the plug-in state outside the APVTS parameters, so they have no plug-in parameter ID. Each is listed here with the state element and the key of its data that carries it; `tools/analysis/tests/test_parameter_matrix.py` keeps the same list, checks that the processor writes and reads the element and that the key is defined in the element's format, and exempts only these rows from being a plug-in ID (a listed row may not be NOT_STARTED, a plug-in ID or an alias):

- `seq_length`⇒`SEQUENCE.seq_length` — the sequence length ([SEQUENCER.md](SEQUENCER.md), `src/state/SequenceFormat.h`)
- `seq_step_notes`⇒`SEQUENCE.seq_step` — the step notes
- `seq_step_vel`⇒`SEQUENCE.seq_step` — the step velocities
- `g_mpe_enable`⇒`MPE.on` — MPE on/off, the hardware's MIDI Channel = mpe (ADD p.2; #58, `src/midi/Mpe.h`). The MPE settings are global on the hardware, so they live in the session state only, not in presets
- `g_mpe_master_pb`⇒`MPE.master_bend_range` — master channel bend range 1–96, default 2 (ADD p.3)
- `g_mpe_voice_pb`⇒`MPE.note_bend_range` — per-note bend range 1–96, default 48 (ADD p.3)
- `g_mpe_y_dest`⇒`MPE.y_axis` — Y axis (CC 74) destination `lpf` / `pw1` / `pw2` / `pwa` (ADD p.4)
- `g_mpe_y_mode`⇒`MPE.y_mode` — Y axis mode `uni` / `bi` (ADD p.4)
- `g_midi_channel`⇒`MIDI.channel` — MIDI Channel `all` or 1–16, default `all` (OM p.13; #193, `src/midi/MidiSettings.h`). Global on the hardware: session state only, not in presets; MPE on overrides it
- `g_param_rcv`⇒`MIDI.param_rcv` — Param Rcv `off` / `cc` / `nrpn` / `all` (CC + NRPN, the default; OM p.14)

## Not yet mapped
Program volume, master tune / transpose, alternative tunings and pedal parameters — added with their features.
