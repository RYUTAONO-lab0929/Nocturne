# Nocturne — Master Plan

Persisted development directive (structured restatement of the owner's master prompt, 2026-12-12).
Every loop iteration and every agent reads this file. If this file and an agent's memory disagree, this file wins.

## 0. Mission
Build **Nocturne**, an original, professional-quality software synthesizer that studies and closely reproduces the sound, analog behaviour, playability, features and control scheme of the Sequential Prophet-6 — not a demo, mockup or generic subtractive synth.
- Repo: https://github.com/RYUTAONO-lab0929/Nocturne
- Priority platform: macOS Apple Silicon (M1, 16 GB), Ableton Live, **VST3**. Also AU, Standalone; later Windows/Linux and a Raspberry Pi DSP port; DSP reusable as a MusicaScript engine. Ports must never block the macOS VST3.
- Work autonomously: research, design, implement, test, fix, integrate, release. Record user-only items (hardware measurement, licensing, payment, credentials, signing identity) as blockers in `project/blockers.md` and keep working on everything else.

## 1. Non-negotiable rules
1. Never stop at a plan; create GitHub issues and write real code.
2. Tasks must be independently verifiable; issues carry dependencies and acceptance criteria.
3. Use subagents for parallel work (initially max 3–4 implementation agents; separate worktrees/branches; never two agents on one file).
4. Fix failing tests by root cause. Never delete tests or loosen thresholds to hide failures.
5. No dummy implementations, inoperable GUI, or always-passing tests. Never report unimplemented features as done.
6. Never claim acoustic identity with the Prophet-6 without measured hardware data.
7. Do not destroy existing user changes. No credentials/keys/personal data in the repo.
8. Never bypass branch protection or security settings. No paid services or cloud costs without owner approval.
9. Clean-room implementation: never copy commercial code, images, presets, firmware or manual text (summaries + page references only).

## 2. Agents (`.claude/agents/`)
project-director, analog-research, oscillator-dsp, filter-circuit, modulation-voice, effects, plugin-integration, gui-design, sound-design, audio-qa, devops-release, independent-review.

## 3. Research deliverables (done in M1, keep current)
`docs/research/{PROPHET6_ARCHITECTURE, OSCILLATOR_MODEL, FILTER_MODEL, ENVELOPE_MODEL, MODULATION_MODEL, VINTAGE_MODEL, EFFECTS_MODEL, MIDI_IMPLEMENTATION, SOUND_CHARACTER, UNKNOWN_PARAMETERS, REFERENCES}.md`,
`docs/specs/{FEATURE_PARITY.md, PARAMETER_MATRIX.csv, SIGNAL_FLOW.md}`.
Evidence tags: **DOCUMENTED** (official doc) / **MEASURED** (hardware) / **INFERRED** (reasoned) / **UNVERIFIED** / **UNSUPPORTED**.
PARAMETER_MATRIX.csv columns: Parameter ID, Display Name, Section, Type, Minimum, Maximum, Default, Unit, Scaling Curve, Quantization, Bipolar, Modulation Source, Modulation Destination, Modulation Depth, MIDI CC, NRPN, Firmware Version, Source URL, Source Page, Evidence Status, Implementation Status, Test ID, GitHub Issue.

## 4. Tech stack
C++20, JUCE (pinned 9.0.7 @ ae9ad0d7, AGPLv3/commercial dual licence), CMake + presets, Clang, Catch2 (pinned v3.9.1), CTest, Python/NumPy/SciPy/pytest for analysis, pluginval, GitHub Actions. Pin every dependency by version or SHA.

## 5. Architecture
JUCE-free DSP engine in `src/dsp/` (oscillators, filters, envelopes, modulation, voices, vintage, effects, sequencing, tuning, core), testable without the plugin. Plugin glue in `src/plugin`, GUI `src/gui`, state/presets/midi in their own folders. Full tree per the original prompt (assets/, tests/{unit,integration,regression,audio,performance,fixtures}, tools/{analysis,calibration,rendering,benchmarking}, scripts/, docs/, project/{backlog.json,status.json,progress.md,blockers.md}).

## 6. DSP requirements
- **Voices**: 6 independent voices, each with own VCO1, VCO2, sub, noise, mixer, LPF, HPF, filter env, amp env, VCA, poly mod, drift, component variation, stereo placement. No improper sharing of state.
- **VCO**: tri/saw/pulse, continuous shape morph (not only a linear crossfade — compare algorithms on continuity, harmonics, phase, modulation), PWM, hard sync, freq/fine, low-frequency mode, key tracking, free-running phase, sub, white noise, audio-rate modulation. Study PolyBLEP/minBLEP/BLAMP/oversampling; aliasing under sync/PWM/FM is a priority.
- **Mixer**: justified nonlinear model (headroom, level-dependent harmonics, DC, gain spread). No blanket tanh on every stage; each stage needs a rationale.
- **LPF**: 4-pole 24 dB/oct resonant, self-oscillation, key track, bipolar env amount, velocity, audio-rate cutoff mod, input-level saturation. Compare TPT/ZDF, nonlinear state-space, WDF, circuit ODE. A generic Moog ladder is not a Prophet-6 reproduction.
- **HPF**: 2-pole 12 dB/oct resonant; verify interaction with LPF; order is a hypothesis until measured.
- **Envelopes**: non-linear curves, retrigger/legato, velocity, amount, time-constant spread, click suppression, knob-to-time mapping; study the manual's filter-envelope response adjustment.
- **VCA**: model level dependence/gain curve if measurement justifies it.
- **LFO**: tri, saw, reverse saw, square, random; freq, initial amount, clock sync, mod wheel; destinations per manual.
- **Poly Mod** (priority): per-voice, sources Filter Env and Osc 2, bipolar depths, documented destinations, audio-rate (oversampled if needed). Not a generic mod matrix.
- **Slop / Vintage** (critical): per manual; per-voice static offsets + slow stochastic drift (OU / band-limited random walk), correlated and independent components, temperature-like drift; never per-sample white noise on pitch. Seeded reproducible test mode.
- **Voice allocation**: 6-voice, stealing (click-free), priority, repeated notes, sustain, hold, unison, chord memory, glide, legato, all notes/sound off, MIDI channel.
- **Stereo**: per-voice pan spread, mono compatible, smoothed; no always-on chorus.
- **Arp/Sequencer**: arp up/down/up-down/random/assign, octave range, hold, internal clock, DAW sync, divisions; 64-step polyphonic (6-note) sequencer with rest/tie/record/playback. Block-size independent timing; correct with Live tempo/loop/stop/restart.
- **Distortion + 2 effect slots**: BBD delay, digital delay, chorus, phaser 1/2/3, flanger 1/2, ring mod, hall, room, plate, spring — each a distinct algorithm; independent modelling labelled as such; dry path unchanged.

## 7. Real-time quality
No allocation, file/network I/O, blocking locks, sleeps, logging, GUI calls or unbounded work on the audio thread. Prepare-time allocation, parameter smoothing, NaN/Inf/denormal guards, bounded nonlinear solvers with fallback. 44.1/48/88.2/96/192 kHz; variable block sizes. Quality modes Eco/Normal/High/Ultra; oversampling chosen by measurement; report latency to host. Optimise only after profiling.

## 8. GUI
Concept: "an analog synthesizer with the poise of a concert grand, for playing nocturnes". Keyboard-less, wide desktop unit; piano-black panel; all knobs gold/brass; thin gold section lines and gold lettering; dark walnut frame on four sides with varnished grain; subtle red LEDs; red 7-segment display; script "Nocturne" logo bottom right; restrained reflections. No Sequential or Steinway logos/trademarks/images. Palette: Piano Black #080808, Panel Black #111110, Brass Gold #C5A15C, Highlight Gold #F1D28B, Dark Gold #715022, Walnut #4B281A, Walnut Highlight #825233, LED Red #E62E27, Display BG #130504. Approved concept image: `assets/design/` (rows: Poly Mod, Osc A, Osc B, Mixer, Filter / LFO, Env Filter, Env Amp, HP Filter, Aftertouch, Vel / Glide, Unison, Bank/Program displays, Select 1–8, Write, Globals, Preset, logo). Add missing sections (Vintage, FX, Clock, Arp, Sequencer, Performance) in the same style. Knob-per-function, JUCE native, custom LookAndFeel, vector, Retina, resizable, licensed fonts, drag/wheel/fine/double-click reset, value display, MIDI learn, automation, undo/redo, preset browsing, cached rendering. Every control drives a real parameter. Audio unaffected by opening/closing the GUI.

## 9. DAW / MIDI
APVTS, permanent parameter IDs, state serialization + migration, automation, note on/off, pitch bend, mod wheel, channel and poly aftertouch, velocity, sustain, CC, MPE (distinguish P6 OS 1.6.7 behaviour vs general DAW usage), program change, NRPN as needed, alternate tuning, preset save/load. Investigate a lawful P6 SysEx importer; never ship factory P6 data. Validate all external data. Hardware-only features (OS update, USB config, poly chain) only if meaningful; document exclusions.

## 10. Presets
≥100 original presets: Ambient/Drone 25, Pads/Strings 20, Cinematic 15, Bass 10, Lead 10, Brass 5, Keys/Organ 5, Experimental 10. Night-time, misty, slowly dissolving, tape-like wobble, warm, cinematic. Purpose-defined, not random. Each rendered offline and checked for silence, clipping, stability; mark "not human-auditioned" until a person listens.

## 11. Measurement & calibration
Python toolkit: FFT, STFT, log-spectral distance, f0, harmonics, THD/THD+N, envelope extraction, frequency response, centroid, noise floor, IMD, drift, stereo correlation, IR analysis, feature distance; outputs CSV/JSON/plots/Markdown. Hardware capture protocol (OS version, warm-up, interface, levels, SR, notes, settings, repeats). Parameter fitting with SciPy using train/validation splits across pitch, cutoff, resonance, shape, envelope, velocity, poly mod, chords, vintage. Without hardware data: build tools, keep calibration issues BLOCKED (M10). Never present synthetic data as hardware measurement.

## 12. Testing
Unit (VCO freq, ranges, PWM, sync, filter coeffs/stability, ADSR timing, routing, allocation, param conversion, presets, state, MIDI, sequencer timing), integration (MIDI→stereo, polyphony, all-param automation, sustain, stealing, preset switching, tempo/SR/block changes, GUI open/close, multi-instance, session restore), audio regression (seeded, feature-based, non-circular, documented tolerances), stress tests.
Initial targets (Nocturne goals, not P6 data): ±1 cent with vintage off; no NaN/Inf; silence after All Sound Off; 6 voices; 44.1–192 kHz; 32–2048 block sizes; pluginval strict; ASan/UBSan clean; M1 48k/128/6 voices p99 ≤ 50% of buffer in Normal; long stress run clean.

## 13. Issue management
Every issue: Task ID, title, background, goal, references, implementation details, files, dependencies, agent, priority, test method, acceptance criteria, DoD, risks, verification results. Labels area:*, priority:p0–p2, status:*, type:*. Milestones M0–M10 (M10 = hardware calibration, never blocks release). Task IDs make issue creation idempotent (`scripts/sync_issues.py` + `project/backlog.json`).

## 14. Git workflow
main always builds. Per issue: check deps → status:in-progress → branch/worktree from main (`feature/<n>-slug`, `fix/…`, `research/…`) → implement + tests → local build/test → Conventional Commit → push → PR → CI → independent review → fix → merge only when green → verify main → record results, close issue → update project/status.json. Never merge red CI; never loop re-runs without diagnosis.

## 15. CI/CD
PR: configure, debug+release build, unit/integration/regression tests, static analysis, pluginval, sanitizers, license check. Main: release build, arm64 VST3/AU/Standalone, render tests, artifacts. Release (tag): `Nocturne-macOS-arm64-{VST3,AU,Standalone}.zip`, SHA256SUMS, RELEASE_NOTES, FEATURE_PARITY_REPORT, AUDIO_VALIDATION_REPORT, PERFORMANCE_REPORT, SBOM, licences. Preserve bundle structure/signatures; verify arm64 with `file`/`lipo`; pin actions by SHA; separate light/PR/nightly/release test tiers.

## 16. Install / update
Scripts (idempotent, clear errors): bootstrap, build, test, validate, install, update, uninstall, package, doctor. User-space install: `~/Library/Audio/Plug-Ins/VST3/Nocturne.vst3`, `~/Library/Audio/Plug-Ins/Components/Nocturne.component`, `~/Applications/Nocturne.app`; no sudo; back up + roll back; never delete user presets. `update.sh` fetches the latest suitable release, verifies checksum + arch; `--from-source` builds locally. Optional opt-in git hook for pull-to-update (never overwrite user hooks, disable-able, verified artifacts only). Ad-hoc sign locally; never fake Developer ID/notarization; never disable Gatekeeper.

## 17. Ableton Live verification
Live 12 Suite is installed locally. Verify (without touching the user's projects): VST3 recognised as instrument, loads on MIDI track, GUI opens, sound, 6-note chords, knobs, automation, presets, save/reload, offline render, tempo follow, multi-instance. Never mark host items verified unless actually done; otherwise publish a manual checklist.

## 18. Loop
Per iteration (see `.claude/loop.md`): recover state → reconcile GitHub/local → pick highest-priority unblocked issue → execute (subagents for parallel work) → verify independently → integrate → update project/*.md/json → reassess parity → continue or stop. Stop only when nothing executable remains or only user-only blockers remain; then write the final report. No infinite loops, duplicate issues or empty commits. Restart command in README and project/progress.md.

## 19. Definition of Done
- **Level A** Functional prototype: VST3 builds, 6-voice, VCO/VCF/VCA/ADSR, MIDI, basic GUI. *Not an end point.*
- **Level B** Production release: VST3+AU+Standalone, mandatory parity items, documented exclusions, finished GUI, ≥100 presets, automation, state, MIDI+MPE, tests, pluginval, CPU measured, no critical bugs, install/update scripts, artifacts, GitHub Release, README + manual, licence audit, Ableton verification or explicit manual checklist ("host-unverified" if not done).
- **Level C** Hardware-calibrated: measured P6 data, comparisons, fitted models, held-out validation, documented differences, quantitative + listening evaluation. Never claimed without data.

## 20. Final deliverables
Source; arm64 VST3/AU/Standalone; GitHub Release; install/update/uninstall scripts; ≥100 presets; user manual; DSP architecture doc; P6 feature comparison; measurement/calibration tools; audio validation report; CPU report; test results; GUI screenshots; demo MIDI; original demo WAVs; remaining limitations; future plan. Final report lists URLs, versions, commit SHAs, test results and the real verification environment.
