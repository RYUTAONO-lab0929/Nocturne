# Musical clock (NOC-CLOCK-001)

Code: [`src/dsp/sequencing/HostClock.h`](../../src/dsp/sequencing/HostClock.h) (JUCE-free); fed by `NocturneProcessor::processBlock` from the host play head.

## Behaviour
- **Source.** The Prophet-6 clock runs at 30–250 BPM and can follow MIDI clock (DOCUMENTED, OM p.40). In the plug-in, the host transport replaces MIDI clock: each block reads tempo, PPQ position (quarter notes) and play state.
- **Following.** While the host plays and reports a finite PPQ, the clock uses the host position for the block start. Tempo is clamped to 30–250 BPM; NaN or ≤ 0 tempo keeps the last tempo.
- **Free-running.** When the host is stopped, reports no position, or has no play head, the clock continues from its last position at the last tempo (default 120 BPM), like the hardware's internal clock. A host start jumps to the host position.
- **Steps.** `forEachStep(tracker, f)` reports every boundary k·step on the first sample whose position ≥ the boundary (a boundary between two samples belongs to the later one). Positions are always derived from the block-start PPQ plus samples × tempo, never accumulated, so with a steady tempo the result does not depend on block size. A 1e-6-sample tolerance absorbs double rounding when a boundary falls exactly on a sample.
- **Tempo ramps.** Hosts report one tempo per block, so inside a block the clock extrapolates at that tempo and the next block's host PPQ differs slightly. Each consumer owns a `StepTracker` (its step size, last step, last block). While playback is continuous — the new block starts within half a block of where the previous one was heading, and the consumer saw the previous block — a step is never reported twice, and a step the host position moved past is reported once at offset 0 (up to one block late). A seek or loop (larger jump), a block the consumer did not see, or a change of the consumer's step size (e.g. arp rate) restarts from the position rule: the loop start fires, skipped steps are not flushed, and a new step size starts on its own grid without a burst or a gap.
- **Limits.** Steps smaller than 1/64 sample, non-finite steps, and positions beyond 1e15 steps report nothing (no audio-thread stall, no integer overflow).
- **Phase.** `phaseAt(offset, periodPpq)` gives the 0..1 phase of a synced cycle (for LFO sync, #27).

## Not yet
Internal BPM parameter, tap tempo and the Clock section UI (with the arpeggiator/sequencer); delay sync consumes this clock in its own task. LFO sync (#27) uses it: the processor passes `ppqAt(pos)` and `ppqPerSample()` to the engine before each render segment.

## Tests
`tests/unit/test_host_clock.cpp`: 7 tempo/rate/step cases (exact and non-integer spacing, pre-roll, 30 and 250 BPM, 128th notes, 3 steps per sample) replayed with block sizes 32, 64, 128, 256, 512, 1024, 2048, 37, 1 and 4000 random sizes 1–2048 — boundaries identical to each other and to an independent long-double reference; half-sample boundaries; tempo step change, smooth 30↔250 BPM ramps over 60 s (block sizes 32–8192 and 37): every sixteenth exactly once and in order; exact step sequence around a loop jump and a forward seek; a consumer that skips a block; stop/free-run/restart; clamping and bad input; phase. `tests/integration/test_plugin_clock.cpp`: the real processor follows a fake play head, free-runs when stopped, and survives a missing play head; with LFO Sync on the LFO phase equals the host position modulo the division, including after a loop jump.
