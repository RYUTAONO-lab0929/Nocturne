# Arpeggiator and Hold (NOC-SEQ-001, #48)

Code: [`src/dsp/sequencing/Arpeggiator.h`](../../src/dsp/sequencing/Arpeggiator.h) (JUCE-free, no allocation), wired in `NocturneProcessor::processBlock` / `handleMidi`.
Tests: `tests/unit/test_arpeggiator.cpp` (`[arp]`), `tests/integration/test_plugin_arp.cpp` (`[plugin][arp]`).

## What the hardware documents (DOCUMENTED)

- Arpeggiator on/off, five modes (Up, Down, Up+Down, Random, Assign = the order the keys were played), a range of 1, 2 or 3 octaves, and ten clock values from Half to 32nd, including dotted, swing and triplet values [OM p.38-41, p.40]. NRPN 160-163, CC 58, 59, 60, 62 [OM p.76, p.80].
- Hold latches the notes; with the arpeggiator on it latches the arpeggio, and a new set of keys replaces it ("relatch") [OM p.38-41, p.49].
- The arpeggiator runs on the clock (internal BPM or MIDI clock) [OM p.40]. In the plug-in the host transport stands in for MIDI clock, and the `bpm` parameter (with Tap Tempo, #202) is the internal BPM while the host reports no tempo (docs/specs/CLOCK.md).
- Arp Beat Sync is a global on/off setting (the lower globals row) described as new in OM 2.1. On, notes played during arpeggiator playback are quantized to the clock value, so they start only on the beat however the keys are timed; without it, a new note or chord retriggered the arpeggio at once, on or off the beat [OM p.39]. The manual gives no CC or NRPN for it and no default.

The manual's text is not reproduced here; the page numbers are the source.

## Parameters

| ID | Range | Default | MIDI receive |
|---|---|---|---|
| `arp_on` | Off / On | Off | CC 58, NRPN 160 |
| `arp_mode` | Up, Down, Up+Down, Random, Assign | Up | CC 59, NRPN 161 |
| `arp_octaves` | 1, 2, 3 octaves | 1 | CC 60, NRPN 162 |
| `clock_value` | Half, Quarter, 8th, 8th Dotted, 8th Swing, 8th Triplet, 16th, 16th Swing, 16th Triplet, 32nd | 16th | CC 62, NRPN 163 |
| `hold` | Off / On | Off | — (not in the NRPN table) |
| `arp_beat_sync` | Off / On | Off | — (a global setting; not in the MIDI tables) |

Appended at the end of the schema; off by default, so every older session and preset loads with the arpeggiator and Hold off and plays as before. `arp_beat_sync` was appended later (#202), after the sequencer's IDs; it is global on the hardware, so it sits in the panel's Globals section, factory presets keep it at its default (off), and a session or preset without it loads it off: the timing before #202 (INFERRED default, U-ARP-4). Index orders follow the manual's listing order (INFERRED, U-MIDI-1). The default clock value is INFERRED. BPM (NRPN 167, CC 3) and tap tempo are not parameters yet: the host tempo rules (follow-up).

## Behaviour

Every rule below is a Nocturne decision (INFERRED) unless marked; the open questions are U-ARP-1 … U-ARP-3 in [UNKNOWN_PARAMETERS.md](../research/UNKNOWN_PARAMETERS.md).

**Step sequencer.** Keys reach the arpeggiator after the step sequencer ([SEQUENCER.md](SEQUENCER.md)); while the sequencer plays or records the arpeggiator acts as off (they exclude each other, OM p.38, p.41; U-SEQ-4).

**Note path.** Every key, sustain-pedal, All Notes Off, All Sound Off and Reset All Controllers message goes through the arpeggiator. Off, it passes keys straight on; on, it plays the notes. Its notes call the engine's own `noteOn` / `noteOff` — the path played notes take — so unison, chord memory, glide, velocity curve, key reset of the LFO and voice allocation all apply to them unchanged. The plug-in test checks that an arpeggio sounds sample for sample like the same notes played in.

**Pattern.** One pass of the pattern lists the keys ascending (Up, Down, Up+Down, Random) or in played order (Assign), one octave after another (`n`, then `n + 12`, …); notes moved above 127 are left out.
- Up: the pass in order. Down: the pass reversed (top octave first).
- Up+Down: up, then down without repeating the top and bottom notes (`60 64 67 64 | 60 …`); a single key just repeats.
- Random: each step picks uniformly from a position of the pass, so an octave copy that equals a held key counts twice (keys 60 and 72 over two octaves: the pass is 60 72 72 84, and 72 comes up half the time). Kept on purpose (#202): the pass is the one Up, Down and Up+Down play, and they play that note twice per pass too, so every mode gives each note the same share; merging only in Random would make Random disagree with the other modes, and the hardware's Random distribution is UNVERIFIED (U-ARP-2), so there is no evidence to prefer either. Tested exactly against an independent xorshift and by count. Seeded xorshift; the sequence restarts with the pattern at a transport start, stop, seek or loop, so a loop sounds the same every time.
- Assign: played order. A key pressed again while still in the list (held by the pedal or Hold) keeps its place; a new key goes last.
- The position carries on when keys are added or removed (wrapping in the new length). The first key after none starts the pattern from its first note; a mode or octave change restarts it at the next step.
- Up to 16 keys (as many as the unison stack); a full list drops its oldest key not held down (with the arpeggiator off, that key's note is also released, so it can never stick).

**Timing.** Notes start on the steps of the clock value and end at half the step (gate 50 %, U-ARP-1). Swing values play the steps of a pair long-short, 2:1 (the first takes 2/3 of the pair, U-ARP-1). Ticks come from `HostClock::forEachStep` (a tick = half a step, or a third for swing), so note-ons and -offs are sample-accurate and identical for any block size, at any tempo and sample rate: following the host (the host-grid timing test: 30-250 BPM, 44.1-192 kHz, blocks of 1 to 2048 and random sizes, against a long-double grid), and free-running at a steady tempo (the free-running position comes from a sample counter since #202, and a tempo change re-anchors it at a block boundary; CLOCK.md). Free-running is tested by the HostClock hour test (44.1 kHz, 137 then 91.3 BPM, blocks of 1 to 2048 and odd sizes) and the short free-running arpeggiator test (90 BPM, 48 kHz, blocks of 64, 333 and 1024). Key and parameter events at a sample are applied before a tick at that sample, so a key played on the grid sounds at once.
- Host playing: steps sit on the host's bar grid (PPQ 0); a key between steps waits for the next step.
- Host stopped (or no transport): the clock free-runs at the last tempo (CLOCK.md), and the arpeggio's grid starts on the first key, so its first note sounds at once. `StepTracker::originPpq` carries that anchor.
- Transport start, stop, seek or loop: the sounding note ends at once (at the block start) and the pattern restarts. After a stop, latched or held keys carry on at once on the free-running clock.
- A clock value change mid-note: the new rate starts on its own grid; the sounding note ends at that grid's next tick.

**Arp Beat Sync (U-ARP-4, #202).** Off (the default) is Nocturne's behaviour before #202, bit for bit: free-running, the first key after none, a relatch, or the arpeggiator switched on with keys held starts the grid on that key; keys added while one is down join the pattern without restarting anything. This is narrower than the manual's "before", where any note or chord change during playback retriggered at once; treating Off as close enough to the hardware's behaviour without Beat Sync is INFERRED (U-ARP-4), and Nocturne does not add retriggers on every change. With it on, the arpeggio keeps the clock's own grid (`originPpq` 0: PPQ multiples of the step, the grid the host's bar grid continues into when the host stops):
- Host stopped: a new chord, a relatch or the switch-on waits for the next step of that grid; the pattern still starts from its first note. Keys added while one is down join as before (they never restarted anything).
- Transport stop: the sounding note still ends at once, but the arpeggio carries on at the next step of the host's grid, which the free clock continues, instead of at the stop.
- Host playing: no change. The arpeggio already waits for the next step of the bar grid there, with or without Beat Sync (tested with a random workload, loop jump included: identical output).
- Switching Beat Sync on mid-arpeggio moves the arpeggio onto the clock's grid at once (inside a block too); like a clock value change, the sounding note ends at the new grid's next tick. Switching it off keeps the grid until the next chord starts its own.
- "The beat" is read as the step of the clock value (the manual: quantized to the clock value), on the clock's running position. Whether the hardware measures it from the running clock, a bar or something else, and what it does under MIDI clock, is UNVERIFIED.

**Ending notes.** At most one arpeggiated note sounds at a time and the arpeggiator always ends exactly that note: at its gate end, before the next note, and at once on: switching the arpeggiator off, All Notes Off (CC 123), All Sound Off (CC 120), a transport jump. A mode or octave change lets the sounding note finish its gate. A fuzz test (random keys, pedal, settings, Beat Sync in 20 of its 60 seeds, All Notes Off and transport) checks that every note-on is ended, at engine level and in the plug-in.

**Switching on and off (U-ARP-3).** On: the keys sounding as played notes are released in the engine and the arpeggio takes them over. Off: the arpeggiated note ends; held keys are not restarted as played notes (a state or preset change switching the arpeggiator off must not start a burst of notes); the next key plays normally.

**Hold (U-ARP-3).** With the arpeggiator on, keys released while Hold is on stay in the arpeggio. The first key pressed after all keys are up replaces the latched keys (relatch); keys pressed while one is still down join. Hold off drops the latched keys. With the arpeggiator off, Hold acts like a held sustain pedal on the engine (notes ring until Hold goes off), and Reset All Controllers does not release it. There is no relatch with the arpeggiator off: the released keys pile up in the arpeggiator's list (16 at most, the oldest dropped and its note released), and switching the arpeggiator on with Hold still on plays all of them (tested with 18 keys, #202).

**Sustain pedal (U-ARP-3).** With the arpeggiator on, the pedal keeps released keys in the arpeggio until it comes up, and the engine's own sustain stays up, so every arpeggiated note keeps its gate. With it off, the pedal works on the engine as before. All Notes Off leaves the pedal down; All Sound Off and Reset All Controllers lift it (#200, INFERRED).

**Velocity.** Each arpeggiated note takes the velocity of the key it comes from (latched keys keep theirs); the global velocity curve is applied by the engine as for any note.

**Unison and chord memory.** The arpeggiator plays single notes into the engine, so with Unison on each step plays the whole stack on that note, and in Chord mode the stored chord moved to that note (tested). The note ends before the next starts, so the key modes see a new key each step.

**Chord Learn** captures the keys played, not the arpeggiated notes.

## Real time

No allocation, no locks: fixed arrays for 16 keys, 48 pattern entries and 1024 ticks per block. The smallest tick is 1/16 quarter note, so 1024 ticks need a block of over 600 000 samples (44.1 kHz, 250 BPM); further ticks in such a block are dropped, never overrun (tested).

## Not yet

Arpeggiator MIDI note output (OM p.44, P2: the plug-in has no MIDI out), a GUI Clock/Arp section in the concept layout (#54).
