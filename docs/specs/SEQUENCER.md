# Step sequencer (NOC-SEQ-002, #49)

Code: [`src/dsp/sequencing/Sequencer.h`](../../src/dsp/sequencing/Sequencer.h) and [`SequenceExchange.h`](../../src/dsp/sequencing/SequenceExchange.h) (JUCE-free, fixed arrays, no allocation), [`src/state/SequenceFormat.h`](../../src/state/SequenceFormat.h) (text form), wired in `NocturneProcessor::processBlock` / `handleMidi` / `get|setStateInformation` and mirrored by `tools/stress/SoakRig.h`.
Tests: `tests/unit/test_sequencer.cpp` (`[seq]`), `tests/unit/test_sequence_format.cpp` (`[seq][state]`), `tests/integration/test_plugin_seq.cpp` (`[plugin][seq]`), `tests/integration/test_soak_equivalence.cpp`.

## What the hardware documents

The research summary, claim by claim with page refs and tags, is [SEQUENCER_NOTES.md](../research/SEQUENCER_NOTES.md) (S1-S19). In short:

- DOCUMENTED: one sequence per program, up to 64 steps, up to 6 notes per step, rests and ties [OM p.41]; NRPN 168-171 and 256-1023 (six notes 12-108 and six velocities 0-127 per step) [OM p.80], 1088 [OM p.81].
- DOCUMENTED: Record, then play the steps on the keys; a chord keeps growing while a key stays held; tens/increment enters a rest (no key) or one more tied step per press (keys held) [OM p.42]; bank/decrement steps back and erases the step [OM p.44]; the sequence is saved with the program [OM p.42].
- INFERRED: the step is entered when the last key is released (S5).
- DOCUMENTED: Play runs at the BPM and Value shared with the arpeggiator [OM p.43, p.46]; holding Record and pressing a key while it plays transposes it from middle C, and with Unison on no Record is needed [OM p.43]. Middle C = MIDI 60 is INFERRED.
- DOCUMENTED: the arpeggiator and the sequencer disable each other [OM p.38, p.41]; MIDI Start / Stop can start and stop playback [OM p.43], and one MIDI clock mode (In, No Start/Stop) ignores them [OM p.14]; the CC table has no sequencer entries [OM p.76-77].
- DOCUMENTED: NRPN 170 Seq Mode and 171 Seq Play Mode are printed with a name and a 0-1 range only [OM p.80]; no page describes a sequencer mode or play mode. 1088 Seq Play/Stop 0-1 is a control NRPN, not saved with the program, available only in the normal seq-jack mode [OM p.81]; in that mode a footswitch on the seq jack starts the sequencer [OM p.15].

The manual's text is not reproduced here; the page numbers are the source.

## Parameters

| ID | Range | Default | Automatable | MIDI receive | Saved |
|---|---|---|---|---|---|
| `seq_on` | Off / On | Off | Yes | NRPN 168 (INFERRED: Seq On/Off read as Play); 1088 Seq Play/Stop and MIDI Start / Continue / Stop press it too (INFERRED, #205) | yes |
| `seq_record` | Off / On | Off | No | — | always 0 |
| `seq_rest_tie` | Off / On | Off | No | — | always 0 |
| `seq_step_back` | Off / On | Off | No | — | always 0 |

Appended at the end of the schema (indices 99-102, hint 1). Rest/Tie and Step Back stand in for the hardware buttons: **every change** of their value is one press (so a panel click, which toggles, is one press). Their switch LEDs therefore show the parity of the presses, not a state; they are not reset after a press, because a reset would itself be a change, and a host or MIDI that set them meanwhile would be miscounted. Record, Rest/Tie and Step Back are actions, not program data: `getStateInformation` and `writePresetText` write them as 0 (the live parameters keep their value) and every load reads them as 0 (like Chord Learn), so a load never starts recording or enters a step. The length is part of the sequence data (set by recording or NRPN 169), not a parameter. NRPN 169 and 256-1023 write the sequence data (see "Sequence data over NRPN" below, #205); 170-171 (Seq Mode / Play Mode, U-SEQ-5) are received and change nothing, and 1088 (Seq Play/Stop) sets Play (see "MIDI Start / Stop and NRPN 1088" below, #205).

## Behaviour

Every rule below is a Nocturne decision (INFERRED) unless marked; the open questions are U-SEQ-1 … U-SEQ-5 in [UNKNOWN_PARAMETERS.md](../research/UNKNOWN_PARAMETERS.md).

**Note path.** Keys pass through the sequencer first, then the arpeggiator. The sequencer's notes call the engine's own `noteOn` / `noteOff` with velocity `v / 127` (the float JUCE gives a played MIDI velocity byte), so unison, chord memory, glide, the velocity curve and voice allocation apply unchanged. The plug-in test checks a sequence sounds sample for sample like the same notes played as MIDI, at block sizes 1, 37 and 512. The sustain pedal sustains sequencer notes too, because it acts in the engine (U-SEQ-4). Hold does not: while the sequencer plays or records, Hold acts as off (`arpWithSequencer`), because with the arpeggiator off it would be the engine's sustain and turn the sequence into a wash; the manual says nothing about Hold and the sequencer [OM p.49] (U-SEQ-4). A latched arpeggio is released when Play or Record goes on. A sequencer note on a pitch a key also plays follows the engine's same-pitch rule (the later note-off ends it).

**Timing.** The steps follow the clock exactly as the arpeggiator's (ARPEGGIATOR.md, CLOCK.md): one step per Value, a tick every half step (straight) or third of a step (swing values, pairs long-short 2:1), notes end at half the step (gate 50 %, U-SEQ-1). Following the host, step `i` of the grid plays sequence step `i mod length`, with the grid on the host's bar position (origin 0), so a loop or seek lands on the step that belongs there. Host stopped: the grid starts at Play on (or at the transport stop), so step 1 sounds at once, then runs free at the last tempo. Events at a sample are applied before a tick at that sample; at one sample the sequencer's tick comes before the arpeggiator's.

**Steps.** A note step ends the previous notes and starts its own. A tie step lets the sounding notes go on (and at the previous step's gate end the notes are kept when the next step is a tie); a tie with nothing sounding is silent. A rest ends the notes. A tie at step 1 continues the last step across the loop point. Transposed notes outside 0-127 are left out.

**Transport and switches.** A transport start, stop, seek or loop, Play off, a sequence load, All Notes Off and All Sound Off end the sequencer's notes at once (playback goes on after All Notes Off). A Value change while playing starts the new rate on its own grid at the event's sample.

**Recording** (Record on, Play off; U-SEQ-2). A chord grows while any key is down (up to 6 different notes, in played order, velocity as played; a 7th or repeated key adds nothing) and becomes the next step when all keys are up. Rest/Tie with no key down enters a rest; with keys down it enters the held chord (if not yet entered) and then one tie step, and each further press another tie. Step Back erases the last step entered and the sequence ends there (and a chord being held is dropped). The old sequence stays until the first entry, which replaces it; the sequence's length is the number of steps entered. Entries beyond 64 steps are ignored. Switching Record off with keys held enters the chord. Keys sound while recording.

**Transposition** (Play on and Record on, or Play on and Unison on; U-SEQ-3). A key sets the transposition to `key − 60` from the next step, and neither it nor its release reaches the arpeggiator or the engine. Play on and a sequence load reset the transposition to 0.

**Arpeggiator** (U-SEQ-4). While Play or Record is on, the arpeggiator and Hold act as off (`arpWithSequencer`), so keys play along unarpeggiated and unlatched; switching Play and Record off hands the keys back to it.

**Stuck notes.** The sequencer remembers its own sounding notes (at most 6) and ends exactly those; a 40-seed fuzz (unit) and a plug-in fuzz check nothing is left gated after everything is switched off.

## State and hand-over

State version 3 (STATE_FORMAT.md). Sessions carry a `SEQUENCE` element whose `data` attribute holds the same lines as a preset file:

```
seq_length 3
seq_step 1 note 60:100 64:90
seq_step 2 tie
seq_step 3 rest
```

Presets (`NOCTURNE-PRESET 3`) append these lines after the parameters and parse them strictly (every step 1..length exactly once, nothing after the length, 1-6 distinct `note:velocity` pairs, plain decimals). Strict presets support the sequence: a sequence is program data and the hardware saves it with the program. Sessions read it leniently (bad steps become rests). Version 1 and 2 states and presets load with an empty sequence and the sequencer off; a version-2 preset containing sequence lines is rejected.

The audio thread never locks. The message side keeps the saved sequence under a mutex; `setSequence` (also called by `setStateInformation`) posts it through a lock-free triple buffer with a load epoch, and the audio thread takes it at its next block start. Recording publishes the changed sequence back through a second triple buffer, tagged with the epoch it was recorded on; the message side keeps it only if no newer load happened, so a recording never overwrites a sequence loaded after it. The message timer collects recordings and, when the saved sequence changed, calls `updateHostDisplay` with `nonParameterStateChanged`, so the host marks the project as having unsaved changes; `getStateInformation` collects before writing. A change collected by `getStateInformation` is still reported by the next timer tick (#205): a host may ask for the state without saving it (an undo point, a compare), so the change is not lost; after a real save the project then shows as modified once more (INFERRED trade-off: an extra prompt to save rather than a lost recording). A collect that changes nothing (no recording, or a take identical to the saved sequence) reports nothing, `getStateInformation` itself never calls `updateHostDisplay` (with any details) or changes a parameter, and repeated saves with nothing new write identical bytes (plug-in `[dirty]` tests), and a load (session restore, preset, `setSequence`) drops a change not yet reported, as the loaded sequence replaced it. The message-side bookkeeping is `dsp::SequenceStore` (JUCE-free, shared with the soak rig), so the epoch rule is unit-tested in the order load, stale recording, collect. Tested with a loader thread hammering `setSequence` / `setStateInformation` while audio runs.

## Sequence data over NRPN (#205)

Numbering and printed ranges are DOCUMENTED [OM p.80; MIDI_IMPLEMENTATION §6]: 169 Seq Length 0-63; 256-1023 are twelve blocks of 64 numbers, one per step 1-64, in the order note 1, velocity 1, note 2, velocity 2 ... velocity 6; notes 12-108, velocities 0-127. Received only on data entry completed by CC 38 (`ParamReceiver` hands the 14-bit value to the sequencer; `midi::applySequenceNrpn` decodes the number). What the values mean is INFERRED (U-SEQ-6):

- 169: value v is a length of v + 1 steps (64 lengths in 0-63; length 0, an empty sequence, cannot be sent). A longer length brings in the notes received for those positions (rests where nothing was received); a shorter one clears the steps past it (the canonical form), but the notes received for them are kept and come back with a longer length. Ties are not kept (INFERRED): a tie past a shortened length comes back as a rest. A load or a recording empties the slots of the steps past the length.
- 256-1023: each step has six slots, each with a note and a velocity. A slot with velocity 1-127 plays its note; velocity 0 leaves it out. The step plays its slots' notes in slot order (a repeated note once). A step with no slot playing is a rest, except that a tie that no write has made sound stays a tie (ties have no NRPN encoding; a velocity 0 or a note sent to a tie step leaves it a tie). Otherwise ties are not kept (INFERRED): a tie step that got a velocity and then lost it is a rest. Slots keep their note while their velocity is 0, so a note and its velocity may arrive in either order (a dump in table order sends every note 1 before every velocity 1). A step past the length is kept and enters with a longer length. After a load or a recording the slots start again from the sequence: a step's notes in slots 1..count, the other slots empty.
- Out of range: values clamp to the printed ranges (length 0-63, notes 12-108, velocities 0-127), as parameter NRPNs clamp to their parameter range. CC 96 / 97 do not step sequence data. While Record is on (step entry) sequence NRPNs are ignored: recording owns the sequence until it ends.
- Threads: the NRPN is parsed and applied on the audio thread, in the sequencer's own fixed arrays (no allocation, no lock). A change is published exactly as a recording is (the same triple buffer and load epoch), so it plays from the next tick, is saved, and the host is told the project changed; an edit made before a newer load is dropped. The soak rig mirrors the path and the soak equivalence test sends sequence NRPNs from its own random stream.

## MIDI Start / Stop and NRPN 1088 (#205)

Code: `midi::applyRealtime` ([`src/midi/SeqTransport.h`](../../src/midi/SeqTransport.h)) and `Sequencer::restart`, called by `handleMidi` and the soak rig alike; 1088 in `ParamReceiver::nrpnParam`.

- DOCUMENTED [OM p.43]: MIDI Start / Stop start and stop sequencer playback. The manual says nothing about Continue. One MIDI clock mode ignores Start / Stop [OM p.14]; Nocturne has no MIDI clock setting (NRPN 1027 is ignored, REFERENCES #6), so it always responds (INFERRED).
- INFERRED: the message presses Play (`seq_on`), as the panel switch: Start and Continue set it on, Stop sets it off. The value reaches the host like any received parameter value (the message timer), so the project shows Play as switched. Only the sequencer is switched; the arpeggiator is left as it is (the manual names the sequencer).
- INFERRED: **the host transport wins.** The messages never move the clock (CLOCK.md). Following the host, Play on joins the step of the host position (as Play on mid-bar), and a Start while playing changes nothing. Free-running (host stopped, no position or no play head), Play on starts step 1 at the message's sample, and a Start while playing begins a new run there: the sounding notes end, the transposition returns to 0 and step 1 sounds at once (MIDI Start means from the beginning). Continue never restarts; Nocturne keeps no stopped position, so a Continue after a Stop starts as Play on does. A message already in force (Start while on, Stop while off) sends nothing to the host.
- The realtime messages have no channel; they are handled before the MPE routing, so they work with MPE on.
- Formats: JUCE's VST3 wrapper turns only notes, poly pressure, SysEx and controllers into MIDI (VST3 has no event for system real-time), so **the VST3 build never receives MIDI Start / Continue / Stop**. AU receives them when the host forwards them; Standalone receives them from its MIDI input. NRPN 1088 works in all three: in VST3 it arrives through the emulated CCs 99 / 98 / 6 / 38 (with the VST3 ordering caveat in FEATURE_PARITY's NRPN row).
- Record on, Play off: a Start (or Continue, or 1088 = 1) switches Play on exactly as the panel switch does, so step entry ends and a chord still held is entered (the pending step is committed); with Record still on, keys then transpose the playing sequence.
- INFERRED: **1088 Seq Play/Stop** sets Play like 168 (0 = off, 1 = on, larger values clamp to 1; CC 96 / 97 step it). The hardware takes it only in the normal seq-jack mode; Nocturne has no seq jack (NRPN 1039 is not received) and acts as in that mode, whose footswitch starts the sequencer [OM p.15]. On the hardware 1088 is not program data; in Nocturne Play is `seq_on`, which the session saves, so a received 1088 is saved like a click on Play.
- Tests: `[seq][midi-transport]` (unit: Start / Stop sample positions at block sizes 1, 37, 1000; restart and transposition; host grid wins; Continue after Stop; which messages change Play), `[midi][nrpn]` (1088 and 170 / 171), `[plugin][seq][midi]` (the processor, MPE on and off; a Start or Continue following the host and 170 / 171 are sample-for-sample no-ops), and a soak equivalence case (seeds 41-43) that sends Start / Continue / Stop, 1088, 168 and 170 / 171 to the processor and the rig.

## Step editor (#205 item 5)

Code: [`src/gui/StepEditor.h`](../../src/gui/StepEditor.h) (display, mouse, keys, menu, accessibility), [`src/dsp/sequencing/SequenceEdit.h`](../../src/dsp/sequencing/SequenceEdit.h) (the editing rules, JUCE-free), `dsp::SequenceStore::edit` and `NocturneProcessor::editSequence` / `getPlayingStep`. Tests: `[seq][edit]` (unit), `[plugin][seq][edit]`, `[gui][steps]`, the `step_editor_specimen.png` snapshot.

DOCUMENTED: the hardware enters a sequence from the keys with Record, the rest / tie button and step back, and shows no steps [OM p.42-44]. It has no on-screen editor, so **every editing rule here is INFERRED** (U-SEQ-7); none claims hardware behaviour.

**Display.** The Sequencer section ends with 64 cells, four rows of 16, one per step [OM p.41]. A note step shows its first note's name (C4 = 60) and a dot per further note; a rest a dim dot; a tie a line from the step before; the steps past the length are dark; the caption gives the length ("STEPS: EMPTY" for none); the step playing is lit red. The editor polls the saved sequence (`getSequence`, which also takes a recording or an NRPN change) and the playing step at 30 Hz on the message thread. The playing step is an atomic the audio thread writes after each block: the sequencer's current step while Play is on, else -1.

**Editing rules.** Click selects a step; double-click turns a note step into a rest and any other step into a note step; the wheel, Up / Down (Shift: an octave) move the step's notes; Return makes a note step, Delete / Backspace a rest, T a tie, L ends the sequence at the step; the step menu sets one note (Note), adds or removes one (Add / Remove Note, up to six), Rest, Tie and End Sequence Here.

- A new note step takes the first note of the nearest note step before it, else C4 (60).
- A note entered from the panel has velocity 100 (the panel has no key velocity), or the velocity of the step's first note when the step plays notes already.
- Editing a step past the end lengthens the sequence to it; the steps in between are rests. End Sequence Here shortens it (the steps past it are cleared) or lengthens it with rests. The length is at least 1 once edited.
- A step that loses its last note is a rest. Transposing moves every note of the step by the same amount, or none when one would leave 0-127; rests and ties do not move. Panel notes cover 0-127 like recording, not only the NRPN range 12-108.
- While step entry owns the sequence (Record on, Play off) edits are refused and the menu's items are disabled, as the sequence NRPNs are ignored then. With Play on, Record transposes and editing is allowed.
- Edits are not steps of the panel's undo history (#56), which covers parameter gestures only.

**Threads and hand-over.** An edit runs on the message thread. `NocturneProcessor::editSequence` takes the sequence mutex (message side only) and calls `SequenceStore::edit`: it first collects a recording or NRPN change on the current epoch, applies the change to a copy, sanitizes it, and if it differs from the saved sequence saves it and posts it through the same lock-free triple buffer as a load, under a new epoch. The audio thread takes it at its next block start (`Sequencer::setPattern`), so the edit plays from then on: as with a load, the notes sounding end and the transposition returns to 0, and a recording or NRPN change made on the old epoch is dropped. Nothing on the audio path locks or allocates, and `src/dsp` stays JUCE-free. A plug-in test checks that rendering after an edit equals rendering after loading the edited sequence, sample for sample.

**Host notification and persistence.** A changed edit marks the change unreported, exactly as a collected recording does, and the processor's message timer then calls `updateHostDisplay` with `nonParameterStateChanged` once (never `getStateInformation`, never the edit itself). An edit that changes nothing reports nothing. The edited sequence is the saved sequence, so it is written by `getStateInformation` and presets and restored by `setStateInformation` like any other.

## Seq Mode / Seq Play Mode (NRPN 170 / 171, U-SEQ-5): not implemented

The manual prints the two numbers with a name and a 0-1 range [OM p.80] and describes no sequencer mode or play mode anywhere (checked: the sequencer chapter, p.40-47, the global settings, p.12-16, and the MIDI appendix, p.72-81). What the two values select is UNVERIFIED, so Nocturne adds no parameter for them: 170 / 171 are received, change no parameter and no sequence data (also with CC 96 / 97 after them), and leave the sound unchanged sample for sample (`[midi][nrpn]`, `[plugin][seq][midi]`). `midi::kUnimplementedSeqNrpns` keeps them out of the NRPN table. They can be implemented once NRPN transmit monitoring of a hardware unit shows what they do (U-SEQ-5).

## Not done (follow-ups)

Seq Mode / Seq Play Mode (UNVERIFIED, above), sequencer MIDI note out (#48 / Feature row 54). The step display and editor are done (#205 item 5, "Step editor" above). The internal BPM and Tap Tempo are done (#202 item 2 / #205 item 6, [CLOCK.md](CLOCK.md)): without a host tempo the sequencer plays at the BPM parameter.
