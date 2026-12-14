# Step sequencer — what the hardware documents (research summary)

Clean-room summary for NOC-SEQ-002 (#49), in our own words. Source: Prophet-6 Operation Manual 2.1 [OM]; page numbers are the printed page numbers. The manual's text is not reproduced. Tags as in `REFERENCES.md`. Nocturne's behaviour and its INFERRED rules are in [SEQUENCER.md](../specs/SEQUENCER.md); open questions are U-SEQ-1 … U-SEQ-5 in [UNKNOWN_PARAMETERS.md](UNKNOWN_PARAMETERS.md).

| # | Claim | Tag / source |
|---|---|---|
| S1 | One sequence (per program), up to 64 steps, rests and ties, up to 6 notes per step; you can play along while it runs | DOCUMENTED [OM p.41] |
| S2 | While the sequencer plays, the arpeggiator is disabled; while the arpeggiator plays, the sequencer is disabled. Which one wins when both are switched on is not stated | DOCUMENTED [OM p.38, p.41]; precedence UNVERIFIED (U-SEQ-4) |
| S3 | Recording starts with the Record switch; you then play the sequence on the keys, one step after another | DOCUMENTED [OM p.42, p.46] |
| S4 | A step can be a chord: notes keep being added to the step as long as at least one key stays held | DOCUMENTED [OM p.42] |
| S5 | The step is entered when the last key is released | INFERRED from S4 (the manual does not say when the step closes) |
| S6 | The tens/increment button enters a rest (pressed with no key held) | DOCUMENTED [OM p.42] |
| S7 | Holding the note(s) and pressing tens/increment repeatedly extends them by one tied step per press | DOCUMENTED [OM p.42] |
| S8 | The bank/decrement button steps back while recording and erases that step; steps after it have to be recorded again | DOCUMENTED [OM p.44] |
| S9 | The sequence is saved together with the program | DOCUMENTED [OM p.42] |
| S10 | Play starts and stops playback; it runs at the current BPM, and BPM, Value and tap tempo set its speed; Value is shared with the arpeggiator | DOCUMENTED [OM p.43, p.46] |
| S11 | While playing, holding Record and pressing a key transposes the sequence by the key's interval from middle C | DOCUMENTED [OM p.43] |
| S12 | "Middle C" is MIDI note 60 | INFERRED (the manual names no note number) |
| S13 | With Unison on, a key transposes the playing sequence without holding Record | DOCUMENTED [OM p.43] |
| S14 | MIDI Start / Stop (and the seq jack footswitch) can start and stop playback; one MIDI clock mode ignores Start / Stop; in the normal seq-jack mode the footswitch starts the sequencer. Nothing is said about Continue | DOCUMENTED [OM p.14, p.15, p.43]; Nocturne's handling INFERRED (#205, SEQUENCER.md) |
| S15 | Sequencer and arpeggiator notes can be sent as MIDI notes | DOCUMENTED [OM p.44-45] (Nocturne: not yet, FEATURE_PARITY row 54) |
| S16 | NRPN: 168 Seq On/Off 0-1, 169 Seq Length 0-63, 170 Seq Mode 0-1, 171 Seq Play Mode 0-1; 256-1023 six note numbers (12-108) and six velocities (0-127) for each of the 64 steps; 1088 Seq Play/Stop (only in the normal seq-jack mode) | DOCUMENTED [OM p.80-81]; meaning of 168 vs the Play switch, 170 and 171 UNVERIFIED (U-SEQ-5: the manual prints only their names and ranges and describes no such modes, #205); how the 169 and step values encode a length, rests, ties and unused slots UNVERIFIED (U-SEQ-6) |
| S17 | The CC table has no sequencer entries | DOCUMENTED by absence [OM p.76-77] |
| S18 | Hold keeps played notes sounding until switched off, and latches the arpeggio; the manual says nothing about Hold and the sequencer | DOCUMENTED [OM p.49]; Hold and sequencer notes UNVERIFIED (U-SEQ-4) |
| S19 | Gate length, swing amount and how a tie is played on the wire are not documented | UNVERIFIED (U-SEQ-1) |
