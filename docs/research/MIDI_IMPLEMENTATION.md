# MIDI Implementation (Prophet-6, as documented)

All data DOCUMENTED from OM Appendix C pp.72-84 unless marked; MPE from ADD pp.2-4. Tables re-typed as data; descriptions paraphrased.

## 1. Global MIDI settings [OM p.13-14, p.72-73]

MIDI Channel (All, 1-16; OS 1.6.7 adds `mpe` after 16 [ADD p.2]), MIDI Clock (Off / Out / In / Slave Thru / In-no-start-stop), Clock Port (MIDI/USB), Param Xmit (Off/CC/NRPN; plus `cas`/`nas` = CC/NRPN + arp/seq note output [OM p.44]), Param Rcv (Off/CC/NRPN), MIDI Control (on/off — response to wheels, pedal, volume), SysEx port, MIDI Out port (MIDI/USB; `ply` for poly chain [OM p.8]). NRPN preferred because CCs are 7-bit [OM p.14].

## 2. Channel messages

Received [OM p.73]: Note Off (velocity ignored), Note On (vel 0 = off), Poly Key Pressure, CC, Program Change (0-99 within current bank), Channel Pressure, Pitch Bend (14-bit). System real-time: MIDI clock (F8) [OM p.73]; Start / Stop start and stop the sequencer [OM p.43] and are ignored in the In, No Start/Stop clock mode [OM p.14]; Continue is not mentioned. Nocturne (#205, INFERRED): Start / Continue / Stop press the sequencer's Play switch; the host transport keeps the position; MIDI clock and Song Position are ignored (docs/specs/SEQUENCER.md).

Transmitted [OM p.74]: Note Off/On, CC, Program Change, Channel Pressure, Pitch Bend.

## 3. Fixed controllers

Received [OM p.74]: CC1 Mod wheel; CC4 Foot controller (assignable); CC7 Volume (combined with master & voice volume); CC74 Brightness (added to LPF cutoff); CC32 Bank Select (0-4 user, 5-9 factory); CC64 Damper (≥64 holds envelopes in sustain); CC121 Reset All Controllers; CC123 All Notes Off.

Transmitted [OM p.75]: CC1, CC4/CC7/CC74 when assigned to pedals, CC32 (0-9), CC64 (0/127), CC7 volume knob.

## 4. Parameter CC map (Param Xmit/Rcv = CC) [OM p.76]

| CC | Parameter | CC | Parameter |
|---|---|---|---|
| 0 | Bank Select MSB | 71 | Osc 1 Pulse Width |
| 1 | Mod Wheel | 74 | Brightness |
| 3 | BPM | 75 | Osc 2 Freq |
| 4 | Foot Controller | 76 | Osc 2 Freq Fine |
| 5 | Glide Mode | 77 | Osc 2 Level |
| 6 | Data Entry MSB | 78 | Osc 2 Shape |
| 7 | MIDI Volume | 79 | Osc 2 Pulse Width |
| 8 | Sub Osc Level | 96 | Data Increment |
| 9 | Distortion Amount | 97 | Data Decrement |
| 38 | Data Entry LSB | 98 | NRPN Param LSB |
| 39 | Volume LSB | 99 | NRPN Param MSB |
| 40 | VCA Env Amt | 100 | RPN Param LSB |
| 41 | VCA Env Vel Amt | 101 | RPN Param MSB |
| 43 | VCA Env Attack | 102 | Low-pass Freq |
| 44 | VCA Env Decay | 103 | Low-pass Resonance |
| 45 | VCA Env Sustain | 104 | Low-pass Key Amt |
| 46 | VCA Env Release | 105 | Low-pass Vel On/Off |
| 47 | Low-pass Env Amt | 106 | High-pass Freq |
| 50 | Filter Env Attack | 107 | High-pass Resonance |
| 51 | Filter Env Decay | 108 | High-pass Key Amt |
| 52 | Filter Env Sustain | 109 | High-pass Vel On/Off |
| 53 | Filter Env Release | 120 | All Sound Off (also listed as Reset Controllers) |
| 54 | High-pass Env Amt | 121 | Reset Controllers |
| 58 | Arp On/Off | 122 | Local Control On/Off |
| 59 | Arp Mode | 123 | All Notes Off |
| 60 | Arp Range | 124 | Omni Mode Off |
| 62 | Arp Time Signature (= clock Value) | 125 | Omni Mode On |
| 64 | Damper Pedal | 126 | Mono Mode On |
| 65 | Glide On/Off | 127 | Poly Mode On |
| 67 | Osc 1 Freq | | |
| 69 | Osc 1 Level | | |
| 70 | Osc 1 Shape | | |

Notes: no CCs documented for Osc 1/2 sync, low freq, key, noise, slop, LFO, Poly Mod, aftertouch, effects, unison, glide rate, pan spread, program volume — NRPN only. CC 120 appears twice in the printed table. CC→internal value scaling for params with >128 steps: UNVERIFIED (INFERRED linear rescale).

## 5. NRPN format [OM p.77-78]

Send: CC99 (param MSB), CC98 (param LSB), CC6 (value MSB), CC38 (value LSB). 7-bit split; MSB normally 0-2. Receiver remembers the last NRPN number; supports CC96/97 increment/decrement; RPN reset (CC101/100 = 127) clears the selected NRPN.

## 6. Program NRPNs [OM p.79-80]

Ranges below are as printed. Where they contradict other pages, Nocturne's receive/transmit rules are decided in docs/research/REFERENCES.md, Known inconsistencies #1 (FX select), #3 (pitch bend) and #8 (unison mode); rows marked † are affected.

| NRPN | Range | Parameter | NRPN | Range | Parameter |
|---|---|---|---|---|---|
| 0 | 0-60 | Osc 1 Freq | 89 | 0-255 | LFO Initial Amt |
| 1 | 0-1 | Osc 1 Sync | 90 | 0-4 | LFO Shape |
| 2 | 0-127 | Osc 1 Level | 91 | 0-1 | LFO Sync |
| 3 | 0-254 | Osc 1 Shape | 93 | 0-1 | LFO → Freq 1 |
| 4 | 0-255 | Osc 1 Pulse Width | 94 | 0-1 | LFO → Freq 2 |
| 5 | 0-60 | Osc 2 Freq | 95 | 0-1 | LFO → PW 1,2 |
| 6 | 0-254 | Osc 2 Freq Fine | 96 | 0-1 | LFO → Amp |
| 7 | 0-127 | Osc 2 Level | 97 | 0-1 | LFO → Low-pass |
| 8 | 0-254 | Osc 2 Shape | 98 | 0-1 | LFO → High-pass |
| 9 | 0-255 | Osc 2 Pulse Width | 109 | 0-254 | Pressure (AT) Amt |
| 10 | 0-1 | Osc 2 Low Freq | 110 | 0-1 | AT → Freq 1 |
| 11 | 0-1 | Osc 2 Key On/Off | 111 | 0-1 | AT → Freq 2 |
| 27 | 0-127 | Osc 1 Sub Level | 112 | 0-1 | AT → Low-pass |
| 28 | 0-3 | Glide Mode | 113 | 0-1 | AT → High-pass |
| 29 | 0-1 | Glide On/Off | 114 | 0-1 | AT → VCA |
| 30 | 0-127 | Glide Rate | 115 | 0-1 | AT → LFO Amt |
| 31 | 0-24 † (clamp to 12, #3) | Pitch Bend Range | 119 | 0-5 † (receive 0-9, #1) | FX 1 Select |
| 32 | 0-127 | Noise Level | 120 | 0-127 | FX 1 Mix |
| 33 | 0-127 | Slop | 121 | 0-255 | FX 1 Param 1 |
| 45 | 0-164 | Low-pass Freq | 122 | 0-127 | FX 1 Param 2 |
| 46 | 0-255 | Low-pass Res | 123 | 0-1 | FX 1 Sync |
| 47 | 0-2 | Low-pass Key Amt | 127 | 0-9 † (receive 0-13, #1) | FX 2 Select |
| 48 | 0-1 | Low-pass Vel On | 128 | 0-127 | FX 2 Mix |
| 49 | 0-164 | High-pass Freq | 129 | 0-255 | FX 2 Param 1 |
| 50 | 0-255 | High-pass Res | 130 | 0-127 | FX 2 Param 2 |
| 51 | 0-2 | High-pass Key Amt | 131 | 0-1 | FX 2 Sync |
| 52 | 0-1 | High-pass Vel On | 135 | 0-1 | FX On/Off |
| 62 | 0-127 | Voice (Program) Volume | 143 | 0-254 | PolyMod Filter Env Amt |
| 63 | 0-127 | Pan Spread | 144 | 0-254 | PolyMod Osc 2 Amt |
| 64 | 0-127 | Distortion Amt | 145 | 0-1 | PolyMod → Freq 1 |
| 66 | 0-127 | VCA Env Amt | 146 | 0-1 | PolyMod → Shape 1 |
| 67 | 0-127 | VCA Env Attack | 147 | 0-1 | PolyMod → PW 1 |
| 68 | 0-127 | VCA Env Decay | 148 | 0-1 | PolyMod → Low-pass |
| 69 | 0-127 | VCA Env Sustain | 149 | 0-1 | PolyMod → High-pass |
| 70 | 0-127 | VCA Env Release | 156 | 0-1 | Unison On/Off |
| 71 | 0-1 | VCA Env Vel On/Off | 157 | 0-6 † (identity onto unison_mode, #8) | Unison Mode |
| 77 | 0-254 | Low-pass Env Amt | 158 | 0-5 | Key Mode |
| 78 | 0-127 | Filter Env Attack | 160 | 0-1 | Arp On/Off |
| 79 | 0-127 | Filter Env Decay | 161 | 0-4 | Arp Mode |
| 80 | 0-127 | Filter Env Sustain | 162 | 0-2 | Arp Range |
| 81 | 0-127 | Filter Env Release | 163 | 0-9 | Arp Time Sig (Value) |
| 82 | 0-254 | High-pass Env Amt | 167 | 30-250 | BPM |
| 88 | 0-254 | LFO Freq | 168 | 0-1 | Seq On/Off |
| | | | 169 | 0-63 | Seq Length |
| | | | 170 | 0-1 | Seq Mode |
| | | | 171 | 0-1 | Seq Play Mode |
| 236-255 | 32-125 | Name chars 0-19 | 256-319 | 12-108 | Seq steps 1-64, note 1 |
| 320-383 | 0-127 | Seq steps vel 1 | 384-447 | 12-108 | note 2 |
| 448-511 | 0-127 | vel 2 | 512-575 | 12-108 | note 3 |
| 576-639 | 0-127 | vel 3 | 640-703 | 12-108 | note 4 |
| 704-767 | 0-127 | vel 4 | 768-831 | 12-108 | note 5 |
| 832-895 | 0-127 | vel 5 | 896-959 | 12-108 | note 6 |
| 960-1023 | 0-127 | vel 6 | | | |

Value-meaning notes (INFERRED unless stated): bipolar 0-254 params centre at 127; Glide Mode 0-3 = FR, FRA, FT, FTA (order of manual, OM p.49-50); Arp Mode 0-4 = Up, Down, Up+Down, Random, Assign (OM p.41 order); Arp Range 0-2 = 1-3 octaves; Arp Time Sig 0-9 = the 10 clock values Half…32nd (OM p.40); Unison Mode 0-6 = voice counts and/or chord memory (UNVERIFIED mapping; Nocturne maps by identity, 0-5 = 1-6 voices, 6 = Chord, REFERENCES #8); Key Mode 0-5 = LO/LOr/Hi/Hir/LAS/LAr (order INFERRED: each priority followed by its retrigger variant; no source gives the values; an earlier draft of the parameter matrix guessed LO/Hi/LAS/LOr/Hir/LAr; the plug-in uses this order, NOC-VOICE-004; the default LAr is index 5 in both); Seq Mode / Seq Play Mode meanings UNVERIFIED (only names and ranges are printed; Nocturne ignores 170 / 171, #205); sequence data (169, 256-1023): numbers and ranges as printed, the meaning of the values (length = value + 1, velocity 0 = unused slot, rests and ties) INFERRED (U-SEQ-6, Nocturne receives them since #205, docs/specs/SEQUENCER.md); FX select index↔type mapping UNVERIFIED (Nocturne uses manual order, REFERENCES #1).

Not present in NRPN table: Hold, Osc 1 fine (does not exist), program-level vintage mode, MPE settings.

## 7. Global NRPNs [OM p.78; repeated p.80]

Ranges as printed; decisions for the contradictory ones are in docs/research/REFERENCES.md, Known inconsistencies #5, #6 and #11.

1024 Master Fine Tune 0-100 · 1025 Master Coarse Tune 0-24 · 1026 MIDI Channel 0-16 (0 = All) · 1027 MIDI Clock 0-3 (Off/Master/Slave/Slave Thru; p.80 says 0-4; not acted on, REFERENCES #6) · 1028 Clock Port 0-1 · 1029 Param Send 0-2 (NRPN/CC/Off; received not transmitted) · 1030 Param Receive 0-2 (transmitted, ignored on receive) · 1031 MIDI Control 0-1 · 1032 SysEx 0-1 · 1033 MIDI Out 0-3 (Off/MIDI/USB/MIDI+USB; p.80 says 0-1; not acted on, REFERENCES #6) · 1035 Local Control 0-1 · 1037 Pot Mode 0-2 · 1039 Seq Jack 0-3 · 1040 Sustain Polarity 0-3 · 1041 Velocity Response 0-3 (Nocturne 0-7, REFERENCES #11) · 1042 AT Response 0-3 (Nocturne 0-7, REFERENCES #5) · 1043 Mono/Stereo 0-1 · 1044 Alt Tuning 0-16.

Control NRPN (not stored) [OM p.81]: 1088 Seq Play/Stop 0-1 (normal seq-jack mode only). Nocturne (#205, INFERRED): sets the Play switch `seq_on`, like 168.

## 8. SysEx [OM p.81-84]

Manufacturer ID 0x01 (DSI), device 0x2D. Device inquiry reply family 0x2D/0x01. Requests: program dump (0x05, bank 0-9, prog 0-99), edit buffer (0x06), globals (0x0E). Dumps: program (0x02, 1024 bytes packed to 1171), edit buffer (0x03), globals (0x0F, 25 params as 50 nibbles; transmit-only). Packing: 7 data bytes + leading MSB byte per 8-byte packet. Program byte layout inside the 1024 bytes: UNVERIFIED (not documented; INFERRED to follow NRPN order).

## 9. MPE (OS 1.6.7) [ADD p.2-4]

- Enable: Global MIDI Channel → `mpe`. Six voices map to MIDI channels 2-7, Lower Zone. Receive only (keyboard does not send MPE).
- Globals Page 3 (hold Bank + press Globals): button 0 master PB range 1-96 st (default 2; overrides program PB range while MPE on); button 1 per-voice PB range 1-96 st (default 48); button 2 Y-axis (CC74) destination: LPF cutoff / PW1 / PW2 / PW all; button 3 Y-axis mode uni (adds 0..127) or bi (±63 around 64); button 4 = Vintage mode (not MPE).
- Per-note pressure (Z) routing: not described — UNVERIFIED (ADD p.2 mentions "volume swells" generally).
- Voices 1-6 respond to the bend of channels 2-7 respectively (ADD p.3) — DOCUMENTED. Not described: the MPE Configuration Message (RPN 6), RPN 0 on member channels, notes on the master channel — UNVERIFIED.
- Nocturne's implementation and its INFERRED choices (#58): `src/midi/Mpe.h`, the user manual's MPE section and FEATURE_PARITY.md. Difference from the hardware (INFERRED plug-in adaptation): the note channels default to 2-16 instead of 2-7, so 15-channel senders lose no notes; RPN 6 (value N = 1-15) on channel 1 narrows them to 2..N+1, is taken whether MPE is on or off, and is kept when MPE is switched on. Member-channel bend and CC 74 are sticky (as in the MPE spec and JUCE); All Notes Off clears per-channel pressure, All Sound Off clears all three. The zone is not saved: a new instance, and a session loaded into a running one (#222), start from 2-16. While MPE is on, a zone change (an MPE Configuration Message that changes the note channels, or the reset of a load that changes them) ends the notes as All Notes Off does (#226, INFERRED): the engine's notes, the sequencer's notes (playback goes on) and the arpeggiator's keys, latched ones too, so the arpeggiator does not start the ended notes again at its next step. It clears every channel's pressure, as CC 123 does, and beyond CC 123 it also resets every channel's bend and CC 74 (INFERRED). The sustain pedal and Hold stay as they are, as after CC 123. With MPE off, a zone change ends nothing. CC 6 of an MPE Configuration Message also reaches the parameter receiver, which drops RPN data entry. Member-channel CCs other than 74 / 121 / All Notes Off / All Sound Off are ignored, so they never reach MIDI learn.

## 10. Nocturne mapping guidance (INFERRED)

- Expose all program parameters as host-automatable plug-in parameters; optional MIDI-learn/CC map using the documented CC numbers for compatibility; optional NRPN receive using documented numbers and ranges.
- SysEx program import is a possible P2 compatibility feature but byte layout is undocumented → out of scope until verified.
- Sustain pedal and the channel-mode messages (#200, INFERRED; the hardware's behaviour is UNVERIFIED, OM p.74 lists only that CC 64, 121 and 123 are received). All Notes Off (CC 123) ends every note, including those the pedal holds (a Nocturne choice, so a host stop leaves no drone), but leaves the pedal down: the MIDI 1.0 rule that All Notes Off does not override the hold pedal, so a note played while the pedal is still down is held until CC 64 < 64. All Sound Off (CC 120) is the panic message: the pedal comes up with it, as held pressure (#173) and the MPE per-note controllers (#221) are cleared. Reset All Controllers (CC 121) lifts it (RP-015). Hold, a panel switch, survives all three. A host stop or transport reset that sends no MIDI changes nothing (Nocturne does not watch the transport for this); re-activating the plug-in (prepare) lifts the pedal. If a host stops with the pedal down and sends only CC 123, new notes sustain until a pedal-up: docs/validation/ABLETON.md M22 step 3 checks Live.
- Performance controllers and BPM (#193, INFERRED amounts): CC 7 multiplies Master Volume (value / 127, linear like the knob); CC 74 adds value semitones to the LPF cutoff of every voice (the MPE Y axis unit); both are received on every channel (the MPE master channel; CC 74 on a member channel stays the Y axis), are not parameters, are kept through CC 121 (RP-015 leaves volume and sound controllers), All Notes / Sound Off and prepare, and a learned CC 7 / 74 is a parameter instead. CC 39 is ignored. CC 3 (BPM) is not received: 7 bits cannot hold 30-250 and no scaling is documented. NRPN 167 (BPM, 30-250 clamped) writes the `bpm` parameter since #202 (in #193 it was a separate received tempo, not saved and not stepped by CC 96/97): the clock's tempo while the host reports none, from the next block; a host tempo always wins; CC 96/97 step it like any NRPN parameter. The arpeggiator NRPNs 160-163 were mapped in #57; Hold has no NRPN (§6). The hardware's MIDI Control global (§1, 1031) is not modelled: volume is always received.
- Implemented (NOC-MIDI-001, #57): receive of the §4 parameter CCs and the §6-7 NRPNs that have a Nocturne parameter, in `src/midi/MidiParamMap.h` (rows tagged per this file and REFERENCES) and `src/midi/ParamReceiver.h` (parser rules, INFERRED where §5 is silent). Transmit is not implemented (Param Xmit deferred, see below). VST3 caveat (INFERRED): the JUCE VST3 wrapper rebuilds CCs from per-controller parameter queues, so NRPN messages sent at the same sample offset can arrive reordered; AU and Standalone keep the order.
- Global MIDI settings (#193 item 3, INFERRED where the manual is silent): MIDI Channel (All, 1-16) and Param Rcv (Off, CC, NRPN, and Nocturne's CC + NRPN) are a plug-in setting in the session's MIDI element, set in the editor's background menu (MIDI), not parameters and not in presets, as MPE (#58): global on the hardware [OM p.13-14], so a preset load leaves them and a host cannot automate them. `src/midi/MidiSettings.h`. Defaults: All channels and CC + NRPN, Nocturne's behaviour before the setting existed. All is kept as the default: a host routes MIDI per track and many senders and DAW clips use other channels than 1, so a fixed channel would silently drop their notes; the hardware's factory default is not in the manual (UNVERIFIED). CC + NRPN has no hardware value; it stays the default because the CC and NRPN numbers never collide. A set channel filters every channel message (notes, bend, pressure, CCs, learned CCs, CC 7 / 74, and All Notes Off / All Sound Off on other channels, which the MPE path instead takes from any channel); realtime Start / Stop and the MPE Configuration Message on channel 1 still pass. With MPE on (the hardware's MIDI Channel = `mpe`) the zone decides and the channel setting does not apply. Any change of the input filter (the channel with MPE off, or MPE switched on or off) acts as CC 123 plus CC 121: the notes end (also the arpeggiator's latched keys and the sequencer's notes), the pedal comes up, the wheels and pressure rest, every NRPN selection clears (a note-off or pedal-up on a channel the new filter drops could never arrive). Param Rcv gates the parameter CCs and every NRPN, data NRPNs included: with CC or Off, sequence data (169, 256-1023), Seq Play/Stop (1088) and BPM (167, a parameter NRPN since #202) are dropped too; a mode change clears the NRPN selections. Learned CCs (the user's own assignment), the wheels, the pedal and CC 7 / 74 are not parameter changes and always pass. The global NRPNs 1026 (MIDI Channel) and 1029 / 1030 (Param Send / Receive) stay ignored on receive, so a stray message cannot switch receive off or move the channel away from the sender.
- Param Xmit (#193 item 1): deferred, not implemented. Sending anything needs the plug-in to declare a MIDI output: today `NEEDS_MIDI_OUTPUT FALSE`, `IS_MIDI_EFFECT FALSE`, `producesMidi()` false (CMakeLists.txt, PluginProcessor.h). Turning it on keeps the AU type (`aumu`, IS_SYNTH) and the VST3 class, but adds a VST3 event output bus and an AU MIDI output, so every host re-scans the bus layout, and JUCE then sends on whatever MIDI is left in processBlock's buffer: the processor would have to clear the received MIDI or echo all of it, a feedback loop when a host or the Standalone routes the output back in. Which hosts pass an instrument's MIDI output on (Logic for AU instruments, Live for VST3 instruments) is UNVERIFIED. The arpeggiator / sequencer note output (`cas` / `nas`, OM p.44; FEATURE_PARITY "Arp/seq MIDI note output") needs the same output, so the output is one decision for both, with a host check by the owner, not part of this issue. Nothing has shipped, so adding the output later breaks no saved session. When it is done (INFERRED design): transmit only panel and editor gestures, as the hardware sends front-panel changes [OM p.14]; never host automation playback (the host already plays it, a copy would double it) and never values received as CC / NRPN (a loop); behind a Param Xmit setting in the MIDI element, default Off. NRPN 1033 (MIDI Out) is ignored for another reason: it selects the hardware's output port (DIN or USB), which the host owns, and its printed ranges disagree (REFERENCES #6); it says nothing on whether Param Xmit can exist.
