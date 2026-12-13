# Unknown Parameters (need hardware measurement)

Nothing here can be filled from official documents. Each item lists the measurement that would resolve it. Until measured, Nocturne uses INFERRED defaults documented in the model files. Status for all rows: **UNVERIFIED**.

| ID | Area | Unknown | Suggested measurement |
|---|---|---|---|
| U-OSC-1 | Osc | Shape morph curve (positions of pure tri/saw/pulse on 0-254; crossfade law) | Record single osc at ~110 Hz sweeping shape in steps; spectral + waveform analysis |
| U-OSC-2 | Osc | PW min/max duty; PW effect outside pulse shape | Scope captures at PW extremes and at shape = saw |
| U-OSC-3 | Osc | Absolute pitch at Freq 0 and 60, transpose span | Tuner at each octave step |
| U-OSC-4 | Osc | Osc 2 Low Freq rate range | Record Osc 2 LF used as Poly Mod → Freq 1, measure period |
| U-OSC-5 | Osc | Sub osc derivation (follows FM? phase relation) | Record sub alone with Poly Mod Osc2→Freq1 on |
| U-OSC-6 | Osc | Waveform DC offsets, level differences per shape | Calibrated level measurement |
| U-SLOP-1 | Slop | Detune RMS & rate vs Slop value | Long tuner/pitch-tracker logs at Slop 0/32/64/127 |
| U-SLOP-2 | Slop | Static vs drifting offset; Osc1/Osc2 independence | Pitch tracking of both oscs separately over minutes |
| U-SLOP-3 | Unison | Detune distribution across stacked voices | Record each voice in unison individually (pan spread trick) |
| U-VINT-1 | Vintage | Per-voice variation magnitude for cutoff, env times, VCA gain, pitch | Play same note on each voice (voice rotation), compare |
| U-VINT-2 | Vintage | When values are re-randomised | Compare captures across power cycles / program loads |
| U-FLT-1 | LPF | Hz at cutoff 0 and 164; steps per octave | Self-osc pitch vs cutoff value |
| U-FLT-2 | LPF | Resonance → feedback curve; self-osc threshold; passband loss | Sweep resonance with saw input; frequency response |
| U-FLT-3 | LPF | Input saturation curve vs mixer level | THD vs mixer level with cutoff open (model in place: docs/architecture/MIXER_MODEL.md, INFERRED; compare its THD table) |
| U-FLT-4 | HPF | Topology, max resonance, self-osc capability | Frequency response with noise input |
| U-FLT-5 | Filters | Series order HPF→LPF vs LPF→HPF (or parallel) | Resonance interaction test: both resonant, compare peak behaviour. Decisive case: LPF self-oscillating well below the HPF cutoff (e.g. 300 Hz under 3 kHz). If the ring passes, the order is HPF→LPF (H1); if it is cut by about 40 dB, LPF→HPF (H2). Compare with `Voice::setFilterOrder` (docs/architecture/FILTER_ORDER.md) |
| U-FLT-6 | Filters | Env amount max sweep; key tracking pivot; velocity depth | Self-osc pitch measurements |
| U-ENV-1 | Env | A/D/R time range and knob curve | Record gated tones at value steps 0..127 |
| U-ENV-2 | Env | Segment shapes (attack overshoot, exp curves) | Amp env captured with DC-ish source / high sample rate |
| U-ENV-3 | Env | Filter env "response curve" Poly Mod trick mechanism | Self-oscillating LPF, key tracking off, Poly Mod → LPF only. Record the pitch trace for each path alone (LPF Env only; Poly Mod Filter Env only) at several amounts: this calibrates each path's depth and shape. Then check that combined settings equal the sum of the single-path traces. A differing shape or timing, or a combination that does not add, is the mechanism. Also repeat with LPF Velocity on (docs/architecture/ENVELOPES.md §3) |
| U-ENV-4 | Env | Retrigger from current level vs zero; how a steal by a different note sounds. Baseline guess (NOC-VOICE-004): a steal fades the old note over 3 ms and starts the new one from zero; same-note retrigger and unison from the current level | Fast repeated notes in mono/unison; 7th note over a held 6-note chord |
| U-LFO-1 | LFO | Rate range Hz; sync divisions; shape order 0-4 | Record LFO→Freq 1 at value steps |
| U-LFO-2 | LFO | Global vs per-voice; reset behaviour w/ sync off | Chord with staggered note-ons |
| U-LFO-3 | LFO | Initial amt / wheel / aftertouch summing law; depth units | Pitch tracking at known settings |
| U-PM-1 | Poly Mod | Depth scaling per destination; FM linear vs exponential | Spectral analysis of Osc2→Freq1 FM |
| U-AT-1 | AT | Depth scaling per destination; 8 curve shapes. Baseline guess (NOC-MOD-EXP-001): LFO ranges (Freq ±1 oct, LPF/HPF ±4 oct), Amp additive to Amp Env Amount, linear curve. Curves baseline (#29): power curves x^g, g = 2^((k-3)/2), index 3 linear; the hardware's 8 shapes and default curve unknown. | Pressure sweeps |
| U-VEL-1 | Vel | 8 velocity curve shapes; depth into filter/VCA. Baseline (#29): power curves x^g, g = 2^((k-3)/2), index 3 linear and the default; the hardware's shapes and default unknown. | Velocity sweeps |
| U-GLD-1 | Glide | Rate range for FR/FT modes. Baseline guess (NOC-VOICE-003): 0 = instant, else 1 ms–5 s exponential; FR per octave, FT per glide | Pitch tracking |
| U-GLD-2 | Glide | Glide source per voice (own last note vs last played note) and which voice takes which note; whether filter key tracking glides; Osc 2 with Keyboard off; whether a sustained note counts as held for the auto modes; whether rate changes reach a glide in progress | Pitch and cutoff tracking of a chord change with glide on |
| U-DIST-1 | Distortion | Transfer curve, gain range, tone, stereo. Baseline guess: odd tanh curve, drive x1 to x5, no tone filter, channels independent (`docs/architecture/DISTORTION.md`) | THD and harmonic levels (odd vs even) vs amount at several input levels; IMD; L/R crosstalk; level at full drive |
| U-FX-1 | FX | Delay time ranges for bbd/ddl; feedback max; BBD tone | Impulse responses |
| U-FX-2 | FX | Chorus/phaser/flanger rate & depth ranges; FL1/FL2 parameter meaning | Sweep params with noise input |
| U-FX-3 | FX | Reverb RT60 ranges, ER behaviour, spring tone | Impulse responses |
| U-FX-4 | FX | Ring mod frequency range; low-note tracking behaviour | Sine input tests |
| U-FX-5 | FX | Mix law (crossfade vs send); per-slot vs global mix | Level tests |
| U-FX-6 | FX | Sync value mapping onto Param 1 range | Step through values with sync on |
| U-OUT-1 | Output | Pan spread law and max width; which voice goes to which side. Baseline guess (NOC-STEREO-001): balance law, far side 1 − w, full width hard-panned, notes alternate sides starting left; in unison voice v on side v % 2 (a voice still releasing from poly may jump sides when unison restarts it) | L/R level per voice |
| U-UNI-1 | Unison | Whether an r key mode retriggers on every key or only when the sounding note changes; whether legato keeps the first note's velocity; what happens to held notes when Unison or its voice count changes; Unison Mode and Key Mode index order. Baseline guess (NOC-VOICE-002, NOC-VOICE-004): retrigger only on a change or a repeated note-on of the sounding key, velocity kept in legato, a key mode change while keys are held takes effect at the next key event, a full 16-key stack drops its oldest key that is not sounding (so in LO / Hi a lost note-off on the sounding key holds its pitch until that key is pressed and released again or All Notes Off), release on change, 0-5 = 1-6 voices, 6 = Chord, key modes LO, LOr, Hi, Hir, LAS, LAr | Play legato lines and chords with Unison on; NRPN transmit while stepping the mode |
| U-UNI-2 | Unison | How the chord memory plays (OM p.51-52 says only that each key plays the stored chord transposed): which chord note lands on the key; what happens to notes moved past the MIDI range; what Chord mode does with no chord stored; whether each chord note gets one voice or the voices are shared out; whether all chord voices take the key's velocity; whether the key modes and legato apply to the chord as to a stack; whether changing the stored chord releases held notes. Baseline guess (NOC-VOICE-002 part 2, INFERRED): the lowest stored note lands on the key; notes past 0-127 fold back by octaves; no chord stored = 6 voices on the key (the sound before chord memory); one voice per chord note, the rest idle; every voice takes the key's velocity; key modes, retrigger/legato, glide and the sustain pedal behave as for a stack; a changed chord releases the notes sounding | Store a chord whose lowest note is not the first played, play keys across the range in Chord mode with a tuner; play Chord mode on a fresh program; compare velocity response of each voice |
| U-UNI-3 | Unison | How a chord is captured on the hardware and stored: which keys count (held at the end vs pressed during the gesture), what happens past six keys or with none, whether capturing switches the program to Chord mode, whether the chord is per program. Baseline (NOC-VOICE-002 part 2, INFERRED): the plug-in's Chord Learn switch stands in for the gesture; the first six different keys pressed while it is on are kept in the order pressed (a released key stays), extra keys are ignored, an empty capture keeps the stored chord, capturing does not change Unison Mode; the keys pressed while learning sound as usual (in Chord mode each plays the stored, transposed chord); storing a changed chord releases the notes sounding in Chord mode; the switch is read once per block, so off and on again inside one block is not seen; restoring a state drops a capture in progress or not yet stored; the chord is saved with the program (DOCUMENTED that it is saved, OM p.51-52) | Capture chords of 3, 6 and 7 keys, with keys released before the end of the gesture; check the mode afterwards and after a program change |
| U-OUT-2 | Output | Program volume curve; overall headroom | Level tests |
| U-OUT-3 | Signal flow | Distortion before/after FX | Distort + reverb: listen for distorted tails |
| U-OUT-4 | Output | What global Mono does besides defeating the pan spread (OM p.17): whether the stereo distortion and effects are also folded to mono, and whether both outputs carry the signal. Baseline guess (NOC-STEREO-001 part 2): only the pan spread is defeated; effects and distortion stay stereo; both outputs carry the signal | Mono setting, chorus on: compare L and R outputs (follow-up #170) |
| U-MIDI-1 | MIDI | NRPN index ↔ enum meaning for Unison Mode, Key Mode, Seq Mode/Play Mode, FX select | NRPN transmit monitoring while changing panel |
| U-MIDI-2 | MIDI | SysEx program byte layout | Program dumps with single-parameter changes |
| U-ARP-1 | Arp | Swing amount for 8th S / 16th S; gate length | MIDI note out capture |
| U-SEQ-1 | Seq | Gate length per step, tie/rest encoding | MIDI note out capture |
