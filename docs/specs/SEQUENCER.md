# Step sequencer (NOC-SEQ-002, #49)

Code: [`src/dsp/sequencing/Sequencer.h`](../../src/dsp/sequencing/Sequencer.h) and [`SequenceExchange.h`](../../src/dsp/sequencing/SequenceExchange.h) (JUCE-free, fixed arrays, no allocation), [`src/state/SequenceFormat.h`](../../src/state/SequenceFormat.h) (text form), wired in `NocturneProcessor::processBlock` / `handleMidi` / `get|setStateInformation` and mirrored by `tools/stress/SoakRig.h`.
Tests: `tests/unit/test_sequencer.cpp` (`[seq]`), `tests/unit/test_sequence_format.cpp` (`[seq][state]`), `tests/integration/test_plugin_seq.cpp` (`[plugin][seq]`), `tests/integration/test_soak_equivalence.cpp`.

## What the hardware documents

The research summary, claim by claim with page refs and tags, is [SEQUENCER_NOTES.md](../research/SEQUENCER_NOTES.md) (S1-S19). In short:

- DOCUMENTED: one sequence per program, up to 64 steps, up to 6 notes per step, rests and ties [OM p.41]; NRPN 168-171 and 256-1023 (six notes 12-108 and six velocities 0-127 per step) [OM p.80], 1088 [OM p.81].
- DOCUMENTED: Record, then play the steps on the keys; a chord keeps growing while a key stays held; tens/increment enters a rest (no key) or one more tied step per press (keys held) [OM p.42]; bank/decrement steps back and erases the step [OM p.44]; the sequence is saved with the program [OM p.42].
- INFERRED: the step is entered when the last key is released (S5).
- DOCUMENTED: Play runs at the BPM and Value shared with the arpeggiator [OM p.43, p.46]; holding Record and pressing a key while it plays transposes it from middle C, and with Unison on no Record is needed [OM p.43]. Middle C = MIDI 60 is INFERRED.
- DOCUMENTED: the arpeggiator and the sequencer disable each other [OM p.38, p.41]; MIDI Start / Stop can start and stop playback [OM p.43]; the CC table has no sequencer entries [OM p.76-77].

The manual's text is not reproduced here; the page numbers are the source.

## Parameters

| ID | Range | Default | Automatable | MIDI receive | Saved |
|---|---|---|---|---|---|
| `seq_on` | Off / On | Off | Yes | NRPN 168 (INFERRED: Seq On/Off read as Play) | yes |
| `seq_record` | Off / On | Off | No | — | always 0 |
| `seq_rest_tie` | Off / On | Off | No | — | always 0 |
| `seq_step_back` | Off / On | Off | No | — | always 0 |

Appended at the end of the schema (indices 99-102, hint 1). Rest/Tie and Step Back stand in for the hardware buttons: **every change** of their value is one press (so a panel click, which toggles, is one press). Their switch LEDs therefore show the parity of the presses, not a state; they are not reset after a press, because a reset would itself be a change, and a host or MIDI that set them meanwhile would be miscounted. Record, Rest/Tie and Step Back are actions, not program data: `getStateInformation` and `writePresetText` write them as 0 (the live parameters keep their value) and every load reads them as 0 (like Chord Learn), so a load never starts recording or enters a step. The length is part of the sequence data (set by recording), not a parameter; NRPN 169-171 and 256-1023 are not received yet (follow-up), and 1088 (Seq Play/Stop) is a jack-mode control NRPN, not mapped.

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

The audio thread never locks. The message side keeps the saved sequence under a mutex; `setSequence` (also called by `setStateInformation`) posts it through a lock-free triple buffer with a load epoch, and the audio thread takes it at its next block start. Recording publishes the changed sequence back through a second triple buffer, tagged with the epoch it was recorded on; the message side keeps it only if no newer load happened, so a recording never overwrites a sequence loaded after it. The message timer collects recordings and, when the saved sequence changed, calls `updateHostDisplay` with `nonParameterStateChanged`, so the host marks the project as having unsaved changes; `getStateInformation` collects before writing. The message-side bookkeeping is `dsp::SequenceStore` (JUCE-free, shared with the soak rig), so the epoch rule is unit-tested in the order load, stale recording, collect. Tested with a loader thread hammering `setSequence` / `setStateInformation` while audio runs.

## Not done (follow-ups)

Seq Mode / Seq Play Mode (meanings undocumented, U-SEQ-5), NRPN receive of length and step data, MIDI Start / Stop, sequencer MIDI note out (#48 / Feature row 54), a step editor and display (panel #54), internal BPM / tap tempo.
