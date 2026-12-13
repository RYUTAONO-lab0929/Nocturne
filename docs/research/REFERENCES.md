# References

Access date for all sources: **2026-12-12**.

## Evidence tags used across docs/research and docs/specs

| Tag | Meaning |
|---|---|
| **DOCUMENTED** | Stated in an official Sequential document. Always cited as `[doc p.N]`. |
| **INFERRED** | Engineering reasoning from documented facts or general analog-synth practice. Basis is stated. |
| **UNVERIFIED** | No official source found; placeholder or open question. |
| ~~MEASURED~~ | Not used. No Prophet-6 hardware measurements exist in this project. |

## Citation keys

| Key | Document | Version / date | URL | Status |
|---|---|---|---|---|
| `OM` | Prophet-6 Operation Manual | Manual v2.1 (PDF created 2019-02-15, modified 2021-02-12, 100 PDF pages; title page states "Operation Manual") | https://www.sequential.com/wp-content/uploads/2021/02/Prophet-6-Operation-Manual-2.1.pdf | Accessed, fully read |
| `ADD` | Prophet-6 OS 1.6.7 Addendum | OS 1.6.7, 6 pages | https://sequential.com/wp-content/uploads/2022/02/Prophet-6-Manual-Addendum-OS-v1.6.7.pdf | Accessed, fully read |
| `WEB` | Prophet-6 product page incl. "Prophet-6 Specifications" list | page © 2025 | https://sequential.com/modern-analog/prophet-6/ | Accessed |
| `DOCPAGE` | Prophet-6 documentation download page | page © 2025 | https://sequential.com/support/download/prophet-6-documentation/ | Accessed (index page only) |

Other documents linked from `DOCPAGE` but **not read** for this research:
- German manual (Benutzerhandbuch): https://sequential.com/wp-content/uploads/2022/04/Prophet-6-Handbuch.pdf
- Factory preset list: https://sequential.com/wp-content/uploads/2015/06/Prophet-6-Factory-Presets.pdf
- OS update page referenced in ADD p.1: https://www.sequential.com/updating-the-prophet-6-os/

## Page numbering convention

`OM p.N` uses the **printed page number** at the foot of each manual page (PDF page index = printed page + 10). Front-panel diagram is OM p.1; the MIDI appendix is OM pp.72-84. `ADD p.N` uses the printed page number of the addendum (pp.1-5).

## Known inconsistencies inside the official documents

These are recorded so implementers do not treat any single number as authoritative. Each item states both readings with page references, the behaviour Nocturne adopts, the reason, the evidence tag of the decision, and what the code does today (NOC-RES-003, #8). Every item must keep the fields **Reading A**, **Reading B**, **Decision**, **Rationale**, **Evidence**, **Code** and **Follow-up**; `tools/analysis/tests/test_reference_decisions.py` (run by the `pytest` CI job) fails otherwise.

General rule behind several decisions: plug-in parameter ranges are part of saved state and host automation (a range change re-scales every saved normalised value), so a range is only widened or narrowed with a state migration (docs/specs/STATE_FORMAT.md). Where a printed NRPN range disagrees with the panel range, the panel range wins for the plug-in parameter, and the NRPN map (NOC-MIDI-001, #57) adapts on receive.

### 1. Effect type lists vs FX select NRPN ranges

- **Reading A:** The type lists for slot A and slot B name Off plus 9 types (A) and Off plus 13 types (B), including PH3, rin, FL1 and FL2 [OM p.29-30, p.33]. The "Type" list on OM p.31 leaves those four out.
- **Reading B:** NRPN 119 (FX 1 Select) is printed as 0-5 and NRPN 127 (FX 2 Select) as 0-9 [OM p.80], fewer values than either type list.
- **Decision:** Nocturne offers the full lists in manual order: `fx_a_type` 0-9 (Off, BBD, DDL, CHO, PH1, PH2, PH3, rin, FL1, FL2) and `fx_b_type` 0-13 (the same plus HAL, rOO, PLA, SPr). The NRPN map receives the full 0-9 / 0-13 ranges in that order; the printed upper bounds are not enforced.
- **Rationale:** Three pages describe the longer lists and two of them describe the extra types' behaviour, while the short ranges match an older, shorter list (INFERRED: the NRPN table predates the OS that added PH3, rin and the flangers). Dropping documented effects to honour a stale table would lose features. The NRPN index-to-type order on the hardware is not documented (U-MIDI-1).
- **Evidence:** INFERRED (both readings DOCUMENTED; the index order UNVERIFIED, U-MIDI-1).
- **Code:** Agrees. `dsp::fx::Type` in `src/dsp/effects/EffectsChain.h` is in manual order; `kSlotATypeCount` = 10 and `kSlotBTypeCount` = 14 set the parameter ranges in `src/state/ParameterSchema.h`. NRPN 119 / 127 receive 0-9 / 0-13 in that order (`src/midi/MidiParamMap.h`, #57).
- **Follow-up:** done in #57 (PR #188): NRPN 119/127 receive the full ranges above.

### 2. Missing parameter descriptions for PH3, rin, FL1, FL2

- **Reading A:** The effect parameter table [OM p.32] covers the other types but omits PH3, rin, FL1 and FL2.
- **Reading B:** PH3 and rin are described in prose [OM p.33] (rin: Param 1 modulation frequency, Param 2 low-note tracking on/off); FL1 and FL2 are only named and characterised (high vs low resonance) [OM p.29-30]; their Param 1 / Param 2 meaning is not described anywhere.
- **Decision:** PH3 and rin follow the prose on OM p.33. FL1 and FL2 use Param 1 = LFO rate and Param 2 = sweep depth, like the other modulation effects; FL1 has high feedback and FL2 low feedback.
- **Rationale:** Rate and depth are the two controls every other modulated effect in the table exposes, so a user moving from a chorus or phaser finds the same layout. The values stay UNVERIFIED until measured (U-FX-2).
- **Evidence:** DOCUMENTED for PH3 / rin; INFERRED for FL1 / FL2 parameter meaning (UNVERIFIED, U-FX-2).
- **Code:** Agrees. `src/dsp/effects/Flanger.h` (`rateHz (param1)`, `depth (param2)`), `src/dsp/effects/RingModulator.h`, `src/dsp/effects/Phaser.h`; see docs/specs/EFFECTS.md.
- **Follow-up:** none.

### 3. Pitch-bend range

- **Reading A:** The panel setting runs 0-12 semitones per program [OM p.59, see also p.57].
- **Reading B:** NRPN 31 is printed as 0-24 [OM p.79]; WEB says 1 to 12 semitones.
- **Decision:** `pbend_range` is 0-12 semitones (0 = bend off), default 2. On NRPN receive, values 13-24 are clamped to 12; transmit sends 0-12.
- **Rationale:** The panel range is the one the operating instructions describe and the one a user can set; WEB is a summary and its lower bound of 1 contradicts the documented 0. The meaning of NRPN values above 12 is unknown (they may be a wider internal scale or a table error), so clamping keeps any received value inside the documented panel range without guessing a second scale. Widening the plug-in range would re-scale saved automation (general rule above).
- **Evidence:** DOCUMENTED (panel range, OM p.59); INFERRED (clamp policy); UNVERIFIED (hardware response to NRPN 31 above 12).
- **Code:** Agrees. `pid::pbendRange` 0-12 in `src/state/ParameterSchema.h` (#29). NRPN 31 receive clamps to 12 (`src/midi/ParamReceiver.h`, #57); Nocturne transmits no MIDI yet.
- **Follow-up:** done in #57 (PR #188): NRPN 31 clamps to 0-12 on receive; transmit (0-12) waits for MIDI out.

### 4. Resonance resolution

- **Reading A:** The Pot Mode explanation uses resonance as an example and gives an internal range of 0-127 [OM p.15].
- **Reading B:** NRPN 46 (Low-pass Res) and NRPN 50 (High-pass Res) are 0-255 [OM p.79].
- **Decision:** `lpf_resonance` and `hpf_resonance` are 0-255, mapped linearly to 0-1 (res = v/255).
- **Rationale:** OM p.15 is an illustration of knob pickup behaviour (Pot Mode, out of scope for a plug-in), while OM p.79 is the program parameter table that NRPN, presets and the GUI share (docs/specs/PARAMETER_MAPPING.md). The finer range loses nothing: a 0-127 source maps onto it by doubling. The resonance-to-feedback curve itself is still unknown (U-FLT-2).
- **Evidence:** INFERRED (both readings DOCUMENTED).
- **Code:** Agrees. 0-255 in `src/state/ParameterSchema.h`, mapping in `src/dsp/params/HardwareMapping.h`.
- **Follow-up:** none.

### 5. Aftertouch curves

- **Reading A:** 4 aftertouch curves [OM p.16]; NRPN 1042 (AT Response) is 0-3 [OM p.78].
- **Reading B:** OS 1.6.7 offers 8 aftertouch curves [ADD p.5].
- **Decision:** 8 curves, `at_curve` 0-7 (global, saved with the plug-in state). NRPN 1042 receive, if mapped, accepts 0-7 (receive rule INFERRED).
- **Rationale:** The addendum is the newer document and explicitly changes this setting; the manual and its NRPN table describe the older OS. The 8 shapes are unknown (U-AT-1).
- **Evidence:** DOCUMENTED (ADD p.5 supersedes OM p.16 / p.78); NRPN receive rule INFERRED; curve shapes INFERRED (U-AT-1).
- **Code:** Agrees. `pid::atCurve` 0-7 in `src/state/ParameterSchema.h` (#29). NRPN 1042 receive accepts 0-7, identity (`src/midi/MidiParamMap.h`, #57).
- **Follow-up:** done in #57 (PR #188): NRPN 1042 accepts 0-7.

### 6. MIDI Clock and MIDI Out NRPN ranges

- **Reading A:** Global table: NRPN 1027 (MIDI Clock) 0-3 and NRPN 1033 (MIDI Out) 0-3 [OM p.78].
- **Reading B:** The continuation of the table: NRPN 1027 0-4 and NRPN 1033 0-1 [OM p.80].
- **Decision:** Not modelled. Nocturne has no MIDI Clock mode or MIDI Out port parameter and does not act on NRPN 1027 or 1033.
- **Rationale:** Both settings select hardware ports and clock routing; in a plug-in the host owns MIDI I/O and the transport clock (FEATURE_PARITY "Out of scope": USB/DIN/Clock Port/MIDI Out port selection). Which printed range is right does not change Nocturne's behaviour.
- **Evidence:** INFERRED (out of scope; both readings DOCUMENTED).
- **Code:** Agrees: no such parameters exist; the clock follows the host (docs/specs/CLOCK.md). NRPN 1027 and 1033 are listed as ignored in `src/midi/MidiParamMap.h` (a compile-time check keeps them unmapped); Nocturne transmits no MIDI (#57).
- **Follow-up:** done in #57 (PR #188): NRPN 1027 and 1033 are ignored on receive and never transmitted.

### 7. First LFO waveshape

- **Reading A:** The LFO shapes are triangle, sawtooth, reverse sawtooth, square and random [OM p.34-35].
- **Reading B:** The WEB specification list names sine in place of triangle.
- **Decision:** Triangle. `lfo_shape` 0-4 = Triangle, Sawtooth, Reverse Sawtooth, Square, Random.
- **Rationale:** The operation manual describes the LFO section in detail and is the primary source; the web list is a marketing summary. Index order is UNVERIFIED (U-LFO-1).
- **Evidence:** DOCUMENTED (OM p.34-35 preferred over WEB); index order UNVERIFIED (U-LFO-1).
- **Code:** Agrees. `Lfo::Shape` in `src/dsp/modulation/Lfo.h`, labels `kLfoShapes` in `src/state/ParameterSchema.h`.
- **Follow-up:** none.

### 8. Unison voice count

- **Reading A:** Unison stacks 2 to 6 voices [OM p.53].
- **Reading B:** WEB says from one to all six voices.
- **Decision:** `unison_mode` 0-5 = 1-6 voices, 6 = Chord. A 1-voice setting is kept.
- **Rationale:** 1-6 is a superset of both readings; a single unison voice is a useful mono-legato mode with key priority and costs nothing. The NRPN index order (whether 0 means 1 or 2 voices) is UNVERIFIED (U-MIDI-1, U-UNI-1); NRPN 157 (0-6) maps by identity onto `unison_mode` (0 = 1 voice … 5 = 6 voices, 6 = Chord), INFERRED, and the plug-in keeps its order because parameter values are part of saved state.
- **Evidence:** INFERRED (both readings DOCUMENTED; NRPN identity mapping INFERRED, hardware index order UNVERIFIED).
- **Code:** Agrees: index 6 = Chord with chord memory (PR #178); 0-5 = 1-6 voices (`kUnisonModes` in `src/state/ParameterSchema.h`, engine in `src/dsp/voices`, #32, #34). NRPN 157 maps by identity onto `unison_mode` (`src/midi/MidiParamMap.h`, #57).
- **Follow-up:** done in #57 (PR #188): NRPN 157 maps by identity onto `unison_mode` (0-6).

### 9. Triplet entries in the clock-synced delay table

- **Reading A:** The synced delay table lists "4t" as 1 beat and "8t" as 1/2 beat [OM p.31], the same as the straight "4" and "8" entries.
- **Reading B:** The labels and the ordering of the table (dotted and triplet values between the straight ones) imply triplets: 2/3 and 1/3 beat.
- **Decision:** 4t = 2/3 beat, 8t = 1/3 beat. The 11 divisions are, in beats: 4, 3, 2, 2/3, 1.5, 1, 0.75, 0.5, 1/3, 0.375, 0.25, with the documented 1 s maximum and halving rule [OM p.31]. Param 1 maps onto the 11 divisions in equal ranges (U-FX-6).
- **Rationale:** A table entry that duplicates its neighbour's value but carries a triplet label is far more likely a typo than a second, identical division; a "t" suffix on a note value conventionally denotes a triplet, i.e. 2/3 of the straight value.
- **Evidence:** INFERRED (typo reading); Param 1 mapping UNVERIFIED (U-FX-6).
- **Code:** Agrees. `kDelaySyncBeats` in `src/dsp/effects/EffectsChain.h`; tests `[ddl]`, `[bbd]` and `tests/unit/test_effects_chain.cpp:295` (`delaySyncSeconds (3, 120)` = 1/3 s, quarter triplet).
- **Follow-up:** none.

### 10. MIDI appendix letter

- **Reading A:** The MIDI implementation appendix is titled Appendix C [OM p.72].
- **Reading B:** OM p.14 sends readers to Appendix D for the CC and NRPN lists.
- **Decision:** Nocturne docs cite the MIDI tables by page (OM pp.72-84) and call the appendix Appendix C.
- **Rationale:** Editorial only; the page numbers are unambiguous and the title on the appendix itself is the better label.
- **Evidence:** DOCUMENTED.
- **Code:** Not applicable (no behaviour).
- **Follow-up:** none.

### 11. Velocity curves

- **Reading A:** 8 velocity curves [OM p.16].
- **Reading B:** NRPN 1041 (Velocity Response) is 0-3 [OM p.78].
- **Decision:** 8 curves, `vel_curve` 0-7 (global, saved with the plug-in state). NRPN 1041 receive, if mapped, accepts 0-7 (receive rule INFERRED).
- **Rationale:** The setting description is specific about 8 curves; the NRPN table has the same 0-3 bound as AT Response (item 5), which suggests a copied or outdated row. The shapes are unknown (U-VEL-1).
- **Evidence:** INFERRED (both readings DOCUMENTED); curve shapes INFERRED (U-VEL-1).
- **Code:** Agrees. `pid::velCurve` 0-7 in `src/state/ParameterSchema.h` (#29). NRPN 1041 receive accepts 0-7, identity (`src/midi/MidiParamMap.h`, #57).
- **Follow-up:** done in #57 (PR #188): NRPN 1041 accepts 0-7.
