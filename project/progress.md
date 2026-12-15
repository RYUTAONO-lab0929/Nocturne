# Progress log

Resume: open the repo in Claude Code and run
`/loop Continue Nocturne development per .claude/loop.md and docs/MASTER_PLAN.md`

## Iteration 1 — 2026-12-12
- Environment: macOS 26.6 arm64, 16 GB, clang 21, CMake 4.2.1, gh authenticated, Ableton Live 12 Suite installed. Disk nearly full (~9.7 GB free).
- Repo was empty; initialised `main`, layout, pinned JUCE 9.0.7 + Catch2 v3.9.1.
- Research agent read the full Operation Manual 2.1 and OS 1.6.7 addendum; 14 research/spec docs written (107 parameters tracked).
- Built a baseline 6-voice engine and VST3/AU/Standalone. Verified: 14/14 unit tests, ASan/UBSan clean, pluginval strictness 10 SUCCESS, chord render clean.
- Baseline gaps found vs docs: sub osc should be triangle (NOC-DSP-OSC-003), osc freq range 0–60 (NOC-RES-002), no sync/poly mod/LFO/slop yet.
- Not verified: AU validation (auval), Ableton Live loading, CPU performance.

## Iteration 2–3 — 2026-12-12
- PR #73 merged: dev scripts + macOS arm64 CI (macos-14 image was retired → macos-15). Review found a zero-tests-pass hole, fixed with `--no-tests=error` and a render sanity gate.
- PR #74 merged: band-limited hard sync (−14.8 dB alias vs naive), triangle sub (was a pulse), 5 ms parameter smoothing. Review found the sync test could not detect a removed correction and that the sub clicked under sync; both fixed with mutant-checked tests.
- PR #75 merged: per-voice audio-rate Poly Mod (Filter Env / Osc 2 → Freq1, Shape1, PW1, LPF, HPF). Depths INFERRED. Review mutation testing found 3 weak tests; strengthened.
- Process note: every PR gets an independent review agent that runs mutants; negative controls are recorded in issue verification.
- Still not verified: auval, Ableton Live loading, CPU benchmark.

## Iteration 4 — 2026-12-12
- PR #77 merged: Slop as per-oscillator Ornstein-Uhlenbeck drift (INFERRED 25 cents RMS × slop², 1 s correlation). Review caught that Osc 2 drift and oscillator independence were untested; fixed.
- PR #78 merged: engine CPU benchmark + report. This Mac is an Apple **M2**, not the M1 target. Worst case 48k/128/6 voices: p99 3.6 % of the budget. Review fixed a crash on tiny durations and removed a misuse of the MEASURED tag.
- PR #79 merged: Vintage mode (static per-voice spread of pitch, cutoff, envelopes, VCA). Writing its test exposed a pre-existing envelope bug (times latched at noteOn); fixed. Review found D/R and filter-env spread untested; fixed.
- Still not verified: auval, Ableton Live loading, M1 CPU, in-DAW CPU.

## Iteration 5 — 2026-12-12
- PR #83 merged (NOC-RES-002, closes #7): plug-in parameters in DOCUMENTED hardware program ranges; one JUCE-free tested mapping (`HardwareMapping.h`, curves INFERRED); `docs/specs/PARAMETER_MAPPING.md`; 24 matrix rows IMPLEMENTED_BASELINE. NOC-DSP-OSC-004 verification recorded (PR #82).
- Independent review APPROVE; nits fixed (fine span DOCUMENTED, engine cutoff clamps documented, 3 surviving mutants killed). CI 48906536790 green: 61/61, pluginval SUCCESS.
- Note: development-build states saved before #83 load with wrong values (pre-release, hint 1).
- Next: NOC-STATE-001 (preset format + migration), NOC-CLOCK-001, LFO sync (#27), NOC-REL-001.

## Iteration 6 — 2026-12-12
- Licence: owner chose AGPL-3.0-only; PR #85 merged (LICENSE = FSF AGPLv3 text, NOC-INFRA-004 done, #5 closed). PR #84 merged (iteration-5 records).
- PR #86 merged (NOC-STATE-001, closes #59): `state/ParameterSchema.h` (one JUCE-free table of the 48 parameters; plug-in layout generated from it), `state/StateFormat.h` (state version 2, v1 migration, lenient session loading, strict `NOCTURNE-PRESET` text files), plug-in integration tests in CI, `docs/specs/STATE_FORMAT.md`.
- Review caught that builds #83–#85 wrote `stateVersion=1` in hardware units; fixed by range-based detection before merge. Re-review APPROVE; CI 48912674947 green.
- Next: NOC-CLOCK-001 (#47), LFO sync (#27), NOC-REL-001 (#66).

## Iteration 7 — 2026-12-12
- PR #88 merged (NOC-CLOCK-001, closes #47): `dsp/sequencing/HostClock.h` follows host tempo/PPQ/play state, free-runs when stopped, per-consumer `StepTracker`; processBlock feeds the play head. Timing identical for block sizes 32–2048 and vs an independent reference. `docs/specs/CLOCK.md`; parity row PARTIAL.
- Independent review took three rounds: tempo ramps lost/duplicated steps, sub-sample steps untested, tiny-step stall, step-size change burst/stall — all fixed with tests before merge. CI 48916086066 green.
- Next: LFO clock sync (#27), NOC-REL-001 (#66).

## Iteration 8 — 2026-12-12
- PR #90 merged (closes #27): LFO clock sync. New `lfo_sync` parameter (appended, ID 49). Synced phase = host PPQ / division, so cycles sit on the host grid and follow loops/seeks; Freq selects 19 divisions (8 bars … 1/64, INFERRED, MODULATION_MODEL.md §1.1); no key reset while synced; Random redraws per cycle number.
- Review round 1 found Random redrawn mid-cycle by small backward host corrections (tempo ramps) and an untested knob→period mapping; both fixed with tests before merge. CI 48919126740 green.
- Next: NOC-REL-001 (#66).

## Iteration 9 — 2026-12-12
- PR #92 merged (NOC-REL-001, closes #66): `scripts/install.sh` / `scripts/uninstall.sh` — user-space, no sudo, staged copy then swap, backups (UTC-named; this run's set and uninstall sets never pruned), rollback on errors, partial copies and INT/TERM/HUP. 62-check test runs in a temporary HOME with fake and real bundles (CI step).
- Found: the JUCE build's AU and Standalone bundles fail `codesign --verify --strict`; install ad-hoc signs the staged copy and verifies it (never claims Developer ID/notarization). The build itself still produces those bundles — worth fixing at the source later.
- Review round 1: pruning could delete this run's backup, no signal handling, partial placement nested the old version; while testing the fix a further race (signal between move-aside and its bookkeeping) was found and fixed. Round 2 APPROVE.
- Follow-up here: `--help` printed a truncated header (review nit), fixed.

## Iteration 10 — 2026-12-12
- New task NOC-INFRA-005 (#94) from the PR #92 finding; PR #95 merged: a POST_BUILD step ad-hoc signs the VST3, AU and Standalone bundles and verifies them strictly; CI checks all three before pluginval. Local signature only (Developer ID/notarization still blocked on owner credentials).
- Review APPROVE (POST_BUILD runs after JUCE's own steps incl. VST3 moduleinfo). Known limit: a resource-only rebuild without relinking keeps the old signature; install.sh covers it.
- Next: finish NOC-MOD-LFO-001 (random shape at max rate = white noise), then NOC-FX-001 / NOC-DSP-LPF-002.

## Iteration 11 — 2026-12-12
- PR #97 merged: LFO hidden white noise (Random + Freq fully clockwise, DOCUMENTED OM p.34-35; threshold/level INFERRED). Review found the full-depth path untested and a continuous 253.999 not counting as the top; both fixed with tests.
- NOC-MOD-LFO-001 done: every item has its own [lfo] test. FEATURE_PARITY LFO rows (destinations, key reset, mod wheel) corrected from NOT_STARTED to DONE_BASELINE with the test that proves each.
- Next: NOC-FX-001 (#36) or NOC-DSP-LPF-002 (#22).

## Iteration 12 — 2026-12-12
- PR #99 merged (NOC-FX-001 part 1): JUCE-free `EffectsChain` — slots A→B (reverbs B only), per-slot linear mix crossfade (INFERRED), true bypass (buffers untouched once faded out), 10 ms exact-ending ramps, resets, delay sync table with 1 s halving (two printed lengths read as typos, INFERRED). Review round 1: a type chosen while Off played the old type for 10 ms; re-prepare without a factory dropped all effects; four surviving mutants — all fixed with tests.
- PR #100 merged (part 2, closes #36): 11 parameters appended (`fx_on`, `fx_a_*`, `fx_b_*`, hint 1); setters run at the start of each block; chain after the voices with host-clock BPM; mono fold-back. Review round 1: processBlock before prepareToPlay crashed (stereo) or hung (mono), and the bit-exact tests could not fail without an algorithm — fixed with guards and `setEffectFactory` stand-in tests. CI 48930748870 green.
- NOC-FX-001 done. Next: the first effect algorithm (NOC-FX-DDL) or NOC-DSP-LPF-002 (#22).

## Iteration 13 — 2026-12-12
- PR #102 merged (NOC-FX-DDL, closes #38): first effect algorithm. Full-bandwidth stereo delay; Param 1 time (free 5 ms·200^p, INFERRED; synced note lengths with 1 s halving, DOCUMENTED), Param 2 feedback 0..0.95 (INFERRED); 50 ms time glide; `fx::makeEffect` is the processor's default factory; tail 2 s.
- Review round 1: denormals stayed in the lines forever after the sound stopped (now flushed below −300 dB), feedback-channel swap and fixed-tempo mutants survived, impulse test too tight — all fixed with tests. Round 2 APPROVE; right-channel silence check added. CI 48932894311 green.
- Acceptance "distinct from siblings" needs a sibling: the DDL-vs-BBD comparison test moves to #37.
- Next: NOC-FX-BBD (#37) or NOC-DSP-LPF-002 (#22).

## Iteration 14 — 2026-12-12
- PR #104 merged (NOC-FX-BBD, closes #37): bucket-brigade delay — 10–500 ms free (synced ≤ 1 s), treble loss tied to the delay time (one-pole before and after the line), tanh saturation of the line input, feedback ≤ 0.98; ranges INFERRED. Shared `DelayLine.h` (line, −300 dB flush, glide) now used by both delays (refactor verified sample-identical by the reviewer); `Effects.h` default factory.
- The DDL-vs-BBD "distinct algorithm" test carried from #38 is in: same synced time, DDL single-sample echo vs much darker, lower BBD echo.
- Found while working: moving the factory test had silently dropped two digital-delay tests — a surviving mutant exposed it; restored before the PR.
- Review round 1: in-loop saturation and reset jump untested (two surviving mutants), gain claim too broad, non-portable M_PI — fixed. Round 2 APPROVE. CI 48935288157 green.
- Next: NOC-FX-CHO (#39) or NOC-DSP-LPF-002 (#22).

## Iteration 15 — 2026-12-12
- PR #106 merged (NOC-FX-CHO, closes #39): chorus — modulated delay per channel around 7 ms, swing up to ±5 ms (Param 2, 20 ms smoothing), triangle LFO 0.1–10 Hz exponential (Param 1), right channel a quarter cycle behind; no feedback; Clock Sync ignored. Values INFERRED.
- Test method: a slow ramp through a linear-interpolated line returns exactly x − slope·delay, so the delay is read back sample by sample (right channel gets the inverted ramp so channels can't be swapped unnoticed).
- Distinct from the delays: a steady 1 kHz tone keeps < 0.01 % non-sine energy through a fixed delay, > 10 % through the chorus.
- Own slip: the stereo-offset test first had the lag direction backwards (code was right).
- Review round 1: four surviving mutants (R reads L line, R off by one, reset keeps depth, smoothing time untested) — tests added. Round 2 APPROVE; its leftover note (lineR reset unchecked) also closed. CI 48937676209 green.
- Next: NOC-FX-PH (#40) or NOC-DSP-LPF-002 (#22).

## Iteration 16 — 2026-12-12
- PR #108 merged (NOC-FX-PH, closes #40): phasers 1/2/3 — first-order all-pass chains sharing one break frequency, output (1−fb)/2·(v + chain(v)); PH1 6 stages fb 0.7, PH2 6 stages fb 0.3, PH3 4 stages no feedback, lower sweep, both channels in step. Sine LFO 0.05–10 Hz, exponential sweep. Values INFERRED; PH3 stage count UNVERIFIED.
- Distinct, measured from the impulse response: notches at the theoretical frequencies (3/3/2), resonance gains 0.174/0.474/0.707 matching (1−fb)√2/(2√(1+fb²)); delays and still chorus are flat at the phaser notches.
- Own slips: first peak bound (2.0) was wrong — all-pass chains keep energy, not peaks (measured ≈ 2.1); first silence test mistook PH1's real resonant tail for a denormal problem.
- Review round 1: the unit delay in the feedback loop made PH1's highs depend on the sample rate (0.245 at 44.1k vs 0.796 at 96k) — fixed by solving the loop exactly (the chain is affine in its input); three surviving mutants (right channel's coefficient, per-block smoothing, flush threshold) — tests added. Round 2 APPROVE; its nit (tiny signals only at 1e-9) closed with 1e-13. CI 48940775957 green.
- Next: NOC-FX-FL (flangers) or NOC-DSP-LPF-002 (#22).

## Iteration 17 — 2026-12-12
- PR #110 merged (NOC-FX-FL, closes #41): flangers 1/2 — short modulated delay with normalised feedback (FL1 0.85, FL2 0.3), exact comb notches for whole-sample still delays, unity-gain peaks; delay 0.5–8 ms exponential around 2 ms, triangle LFO, right a quarter cycle behind. Param meanings UNVERIFIED (rate/depth INFERRED).
- Distinct: 20 comb notches vs the phasers' 2–3; FL1's tail > 100× FL2's; delays/chorus flat at the notches.
- Started with the tests the phaser review asked for (right channel's sound, block-size invariance, tiny signals).
- Review round 1: fractional delays untested (a no-interpolation mutant survived), triangle shape untested, docs overclaimed exactness — fractional comb test at 44.1 kHz against the interpolated formula, triangle points, 22.05/192 kHz, docs qualified with measured high-comb softening. Round 2 APPROVE; its nits (zipper grit during the sweep, right-channel finite check) also closed. CI 48942938853 green.
- Effects: 8 of 13 algorithms. Next: NOC-FX-RING or NOC-DSP-LPF-002 (#22).

## Iteration 18 — 2026-12-12
- PR #112 merged (NOC-FX-RING, closes #42): ring modulator with low-note tracking — balanced out = in·sin(carrier); free carrier 10 Hz–5 kHz; tracking on: lowest held note ±2 octaves by Param 1, capped at 5 kHz, last held note remembered (also while tracking is off); 10 ms log-frequency glide. Behaviour INFERRED (tracking UNVERIFIED). Every slot-A type is now implemented.
- Wiring: fx::Clock::lowestNote, filled with the lowest note held at any moment of the block (block start + after each MIDI event) from the new SynthEngine::lowestHeldNote().
- Distinct: a sine becomes only the sum and difference tones; every other shipped effect keeps the input frequency.
- Review round 1: the note was read after the whole block (short notes lost, block-size dependent), note only remembered while tracking on, glide only checked internally, aliasing at high tracked carriers, accessor thread-safety wording — all fixed. Round 2 APPROVE; its nit (float phase step) closed with a 10 s tuning test. CI 48945583890 green.
- Effects: 9 of 13 algorithms. Next: reverbs or NOC-DSP-LPF-002 (#22).

## Iteration 19 — 2026-12-12
- PR #114 merged (NOC-FX-HALL + NOC-FX-ROOM, closes #43 #44): FDN reverb, one class, two voicings — mono in, pre-delay (20 / 4 ms), 4 all-pass diffusers, 8 lines with an 8×8 Hadamard / √8 feedback matrix, per-line gain for the low-band RT60 (hall 1–8 s, room 0.3–2.5 s), one-pole damping, 8 early-reflection taps scaled by Param 2. Structure and ranges INFERRED (U-FX-3). Plug-in tail length 2 s → 8 s.
- Review round 1: RT tolerance too loose (15 %), and the Householder matrix barely mixed the alternating-sign input (removing it went unnoticed). Fixed: Hadamard matrix, an independent reference model matching both impulse responses within 1e-5 (measured 1.2e-8), RT tolerance 10 % incl. hall 8 s (measured +1..−6 %). Round 2 APPROVE. CI 48948332113 green.
- Effects: 11 of 13 algorithms. Next: plate (#45), spring (#46), or NOC-DSP-LPF-002 (#22).

## Iteration 20 — 2026-12-12
- PR #116 merged (NOC-FX-PLATE, closes #45): third FDN voicing (1 ms pre-delay, 4.1–14.9 ms lines, diffusion 0.75, nominal 18 kHz damping, reflections 1.3–9.7 ms, RT 0.5–5 s). Review round 1 found a false claim left in EFFECTS.md from #114 (an autocorrelation test that had been dropped) — corrected, and a real tail-periodicity guard added (documented as catching gross cases only); diffusion pinned by the exact first late sample. CI 48950855180 green.
- PR #117 merged (NOC-FX-SPRING, closes #46): own structure — two springs (33.1 / 41.7 ms), each a loop with 40 first-order all-passes (corner 3743 Hz, bilinear map), 5 kHz loop damping, decay 0.5–4 s, tone 1–8 kHz. Measured group delay of the first and second echoes matches the theory; RT within 1.3 %. Review APPROVE; nits addressed. CI 48953148535 green.
- Effects: 13 of 13 algorithms (behaviour and ranges INFERRED, U-FX-1..5). Next: NOC-DSP-LPF-002 (#22).

## Iteration 21 — 2026-12-12
- PR #119 merged (NOC-DSP-LPF-002 part 1, refs #22 — stays open): three nonlinear 4-pole OTA-cascade candidates (TptNl linearised TPT; Newton exact trapezoidal with backtracking line search, cap 12, counted TptNl fallback; Ode RK4 x4), tests, tools/analysis/lpf_compare.cpp and docs/architecture/LPF_MODELS.md (simulation results, not MEASURED). Newton recommended (INFERRED): self-oscillation tracks fc at 0.851 to ~6 kHz at 48 kHz (mode-locks above; holds to 10 kHz at 96 kHz); TptNl drifts ~2 semitones.
- Review round 1 (REQUEST CHANGES) found the MEASURED mis-tag, a wrong explanation of Newton's 10 kHz pitch (mode-locking, not warping), and an undamped Newton 2-cycle making loud saws fall back — all fixed; round 2 APPROVE with cost nits addressed. CI 48956624065 green.
- Next: part 2 — Newton into the voice, oversampling (#24), pitch compensation.

## Iteration 22 — 2026-12-12
- PR #121 merged (NOC-DSP-LPF-002 part 2a, refs #22): `HalfBand` (95-tap Kaiser β=8 linear-phase FIR) and polyphase `Oversampler2x` (latency exactly 47 base samples), `NewtonLowpass` = Newton core at 2× the host rate. No pitch compensation (self-oscillation at 0.851·fc, documented). Review round 1: unreproducible doc numbers (lpf_compare extended), alias claim narrowed, resampler made polyphase (350 → 310 ns), tests for NaN/prepare/96 kHz/audio-rate cutoff; round 2 APPROVE. CI 48959913885 green.

## Iteration 23 — 2026-12-12
- PR #122 merged (NOC-DSP-LPF-002 part 2b, closes #22): every voice uses `NewtonLowpass`; the plug-in reports 47 samples latency (constructor + prepareToPlay). Benchmark 48k/128 worst p99 3.6 % → 14.4 % (target ≤ 50 %); 192 kHz at risk (noted on #24). FEATURE_PARITY LPF row DONE_BASELINE (INFERRED).
- Review round 1 (REQUEST CHANGES) found two regressions: a reused idle voice replayed ~1 ms of its previous note (0.454 peak), and controls acted early on the delayed audio (LPF cutoff 23.5 samples, HPF/VCA 47) — audio-rate Poly Mod timbre varied with pitch. Fixed with an LPF reset on idle start and per-voice control delays; tests for each. Three changed existing tests judged legitimate; Poly Mod blow-up bound 6 with a separate level pin. Headroom recorded as a release blocker (project/blockers.md, #19/#20).
- Round 2 found the delayed gain cut the last 47 samples of the release (click at 0.5 ms release); voice now stays active 47 samples after its envelope. Round 3 APPROVE. CI 48963061457 green.
- Next: output headroom (MIX-001 #19 / VCA-001 #20).

## Iteration 24 — 2026-12-12
- PR #124 merged (NOC-DSP-MIX-001 part 1, refs #19 — stays open): `SynthEngine::kVoiceBusGain` −11 dB before Master Volume, a nominal staging choice (INFERRED, U-OUT-2): the all-sources saw chord peaks at full scale ±1 dB (1.06 over 10 s); the init patch's 6-note chord was +2.2 dBFS and is now −8.6 dBFS; one init note −21 dBFS. docs/architecture/HEADROOM.md.
- Review round 1 (REQUEST CHANGES): "non-resonant patches cannot clip" was false (pulse voicings +4.6 dBFS), the resonant remainder was understated (HPF res +14 dBFS, LPF res + Poly Mod +5.5), effects add up to +9 dB, and several existing tests' absolute thresholds had silently become ~11 dB laxer. Fixed: claims reworded, worst cases at full severity in HEADROOM.md and the blocker row, thresholds scaled by kVoiceBusGain, 10 s headroom tests with ±1 dB reference bounds and characterisation of the known excesses. Round 2 APPROVE (doc nit fixed). CI 48967653185 green.
- Next: NOC-DSP-VCA-001 (#20) output-stage decision (release blocker).

## Iteration 25 — 2026-12-12
- PR #126 merged (NOC-DSP-VCA-001 part 1, refs #20 — stays open): three appended parameters `aenv_amount`, `aenv_velocity`, `lpf_velocity` (OM p.23, p.28). VCA gain = amp env × amount × (0.3 + 0.7 v if Amp Velocity); LPF Velocity scales the LPF env amount by v. Curves INFERRED; defaults 127 / on / off keep old sessions bit-identical (reviewer's main-vs-HEAD render byte-identical). 5 ms smoothing, new-note velocity snapped. docs/architecture/VCA.md.
- Review round 1 APPROVE with two test gaps: the LPF velocity snap and the Amp Env Amount glide were untested (mutants survived). Fixed with steal and twin-ratio tests (both mutants now fail); Poly Mod route and closed-at-0 claims tagged INFERRED/UNVERIFIED; matrix curve column filled. Round 2 APPROVE. CI 48974172314 green.
- Orca workers for #50 / #68 running separately; #50 blocked on macOS Desktop-folder access for git (owner asked).
- Next: #20 output-stage decision (release blocker) or MIX-001 part 2 (#19).

## Iteration 26 — 2026-12-12
- PR #128 merged (NOC-DSP-VCA-001 part 2, refs #20): `dsp::OutputStage`, the plug-in's last block after Master Volume and the effects — bit-exact identity up to −1 dBFS, above it knee + w·tanh((|x| − knee)/w), bounded below full scale. Rationale in HEADROOM.md Part 2 (analog output into its rails; argued against no stage, blanket tanh, gain-riding limiter, oversampled clipper, per-voice VCA, user switch). INFERRED (U-OUT-2). The output-headroom release blocker is resolved; hot patches that now hard-clip are a non-blocking row tracked under #19 (comment posted).
- Review round 1 (REQUEST CHANGES): the stage's position after the effects and the mono bus were untested (mutants survived), a missing include, rationale omitted "no stage", knee softness overstated. Fixed with an after-effects test (test effect L×3) and stereo+mono loops; round 2 APPROVE; wording nit fixed. CI 48979674067 green.
- Orca: after the owner allowed Desktop access and reopened Orca, the #50 worker opened PR #129 (GUI design system, under independent review); the #68 worker is running real-build package verification.
- Next: review/merge #129 and the #68 PR; DSP: MIX-001 part 2 (#19) or OSC-006 (#24).

## Iteration 27 — 2026-12-12
- PR #132 merged (NOC-DSP-OSC-006 part 1, refs #24 — stays open): the voice LPF runs at 2x below 176.4 kHz and at 1x from 176.4 kHz up. A 192 kHz host now runs the core at the same rate as a 96 kHz host (self-oscillation and aliasing tested equal), with latency 0 and half the cost: 192k/128 worst-case p99 55.6 % → about 33–35 %. 1x at 96 kHz was rejected (mode-locking at a 20 kHz cutoff; an existing test pins it). Voice control delays, release tail and plug-in latency (47 / 0) follow the rate. Against 2x at the same rate, hot input (about ±10) aliases up to ~25–30 dB more — inaudible at current voice levels (INFERRED).
- Review round 1 (REQUEST CHANGES): a rate change on one voice/processor was untested (mutant survived) and "nothing is lost" was overstated. Fixed with re-prepare tests (voice output identical to a fresh voice; processor 47/0/47) and a 192k-vs-96k aliasing parity test; docs reworded; raw benchmark JSON added. Round 2 APPROVE. Local pluginval strict 10 at 44.1–192 kHz SUCCESS. CI 48984791628 green.
- Orca: PR #131 (#68 packaging) got REQUEST CHANGES (CI red: macos-15 plutil prints errors to stdout; exit-status checks; ad-hoc signature mutant survived); the worker fixed it locally and was asked to push. PR #129 (#50 GUI) is blocked: macOS privacy denies the worker ~/Desktop mid-rebase — needs the owner (Full Disk Access for Orca and its terminal, or move the repo).
- Next: re-review #131 when pushed; #129 after the owner fixes access; DSP: MIX-001 part 2 (#19) or the oscillator aliasing measurement (#24).

## Iteration 28 — 2026-12-13
- PR #134 merged (NOC-DSP-OSC-006 part 2, refs #24 — stays open for the quality modes): oscillator aliasing vs oversampling (1x/2x/4x/8x, half-band decimators) for saw, pulse, hard sync (saw and pulse), audio-rate PWM, deep and stepped PWM, audio-rate FM, with CPU — `tools/analysis/osc_alias`, docs/validation/OSC_ALIASING.md (simulation, not MEASURED). Recommendation, not built: Eco 1x / Normal 2x (≈ +8–13 % per voice at 48 kHz, lower bound) / High 4x.
- The measurement found a bug: the pulse's falling edge was corrected as if it moved at the phase speed, so any width modulation aliased badly and backward or jumping edges were not corrected at all. Now each crossing of phase − width (either direction, up to two per sample) gets a sync-style two-sided PolyBLEP at its exact position. Every PWM case is better than before (5–18 dB at 1x; audio-rate PWM at 440 Hz, 8x: −55.6 → −96.7 dB); constant width is bit-exact; a synced pulse is unchanged. Remaining limits documented: stepped PWM gains ~6 dB per octave of oversampling; deep PWM at high notes is not monotonic in the factor.
- Review round 1 (REQUEST CHANGES): the first fix used different edge speeds on the two sides and still missed backward/jumping edges (worse than main in some settings); the FM probe had an off-by-one; the pitch choice ignored oscillator-rate folds (my own first draft had also counted aliases as signal at 110 Hz, ~30 dB too clean). All fixed; round 2 APPROVE; two extra mutant-killing tests added. Local ASan 260/260; CI green.
- Orca: both workers still blocked by macOS privacy (git cannot read ~/Desktop/Nocturne/.git); the owner chose Full Disk Access for Orca.
- Next: #24 part 3 (quality-mode parameter, oscillators at 2x feeding the 2x LPF), MIX-001 part 2 (#19).

## Iteration 29 — 2026-12-13
- PR #136 merged (NOC-DSP-MIX-001 part 2, refs #19): the mixer's summing stage. Exactly linear below a knee (0.60 / −0.55, so one saw/triangle/square at full level is untouched), then a smooth C2 bend toward unequal rails (1.20 / −1.10): odd and even harmonics as more sources are up. Runs inside the LPF's oversampled path (new `NewtonLowpass::process` overload with a pre-stage), 24–30 dB less aliasing than at the base rate. THD vs level table and plot in docs/architecture/MIXER_MODEL.md (INFERRED; U-FLT-3 open): 0.7 → −53 dB, 1.0 (two sources in phase) → −29 dB (3.4 %), 2.0 → −15 dB.
- Levels (Master 1, six voices): pulse voicing 1.71 → 1.15, HPF-resonance cluster 5.12 → 4.28, reference chord 1.06 → 0.92; HEADROOM.md, blockers.md and the headroom pins updated together.
- Review: APPROVE; follow-up tests for the stage on the 1x LPF path and the knee values (surviving mutants), doc figures fixed. Local ASan 264/264; CI green.
- Orca: both workers still blocked by macOS privacy (git cannot read ~/Desktop/Nocturne/.git).
- Next: #24 part 3 (quality-mode parameter, oscillators at 2x into the 2x LPF); per-voice mixer spread later.

## Iteration 30 — 2026-12-13
- PR #138 merged (NOC-DSP-OSC-006 part 3); #24 closed. Oscillator quality modes Eco / Normal / High, appended parameter `osc_quality` (default Normal; DSP default Eco). Normal keeps the oscillators at about 96 kHz, High at about 192 kHz; from 176.4 kHz every mode is the Eco engine, bit for bit. The oversampled stream is band-limited (the upsampler's half-band at 2x, a 189-tap filter at 4x) before the 2x LPF core; the latency is the same in every mode, a change reaches a voice only while it is idle.
- Engine aliasing at 48 kHz, Eco → Normal → High: saw −49 → −70 → −89 dB, sync 1.8 kHz −36 → −57 → −76 dB. CPU (worst case, 6 voices): Normal +6 %, High +61 % at 48 kHz; High +7 % at 96 kHz.
- Found while building it: the LPF core folds unfiltered ultrasonic oscillator harmonics back (hence the band limit), and the engine did not pass the mode to a note started before any render (fixed via SynthEngine::setParams).
- Review: APPROVE; follow-up made Eco bit-identical to main with noise (FMA rounding) and added a noise-hold test. Local ASan 273/273; CI green.
- Orca: both workers still blocked by macOS privacy (git cannot read ~/Desktop/Nocturne/.git).
- Next: per-voice mixer spread (#19), HPF Velocity, then the next MASTER_PLAN milestone items.

## Iteration 31 — 2026-12-13
- PR #140 merged (NOC-DSP-OSC-005, closes #18): the Shape morph. Four candidates were compared in docs/architecture/OSC_MORPH.md (with plots; INFERRED, U-OSC-1 open): linear, equal-power, linear with the pulse in phase, and a skewed triangle. The adopted model: over 0..0.5 the triangle's peak slides to the end of the cycle (a saw at 0.5); over 0.5..1 the saw fades into a pulse in phase with it, high for the last Pulse Width of the cycle (the width keeps its meaning).
- Results:
  - The old crossfade lost 14.5 dB, and its fundamental fell to 0.013; the level now holds exactly over 0..0.5.
  - Static aliasing at Shape 0.1–0.4: −53..−41 → −78..−70 dB.
  - A Shape sweep over 0..0.5: −37.9 → −61.5 dB.
  - CPU: +3–10 ns per oscillator sample.
- Band-limiting:
  - PolyBLAMP at the moving peak and at the wrap.
  - The falling side is latched until the wrap.
  - Corners and edges are corrected before sync resets.
  - Pitch-change bend on the fall.
  - Per-sample weights.
- OSC_ALIASING.md re-run. The PWM and sync-pulse rows now measure a mirrored pulse, and a few oversampled PWM cells are worse. Checked: with an ideal modulator, the old and the new oscillator measure the same (the band-limited osc 2 modulator meets the mirrored edge).
- Bugs found and fixed:
  - Fuzz found two blow-ups: a sync reset during a pitch jump (up to 1e7), and a sharp pitch drop on a short fall.
  - Review round 1 (REQUEST CHANGES) found NaN at syncReset 1.0, a spike after 0 Hz, and a latch test that could not fail.
  - Round 2 (REQUEST CHANGES) found a reset of 1.0 still off its limit (now clamped to 0.999999, as getWrapFraction reports).
  - Round 3: APPROVE.
- Tests: 14 new. Two near-equivalent mutants survive (≤ 0.4 dB), as documented. Local ASan 282/282, plug-in 305/305; CI green.
- Orca: both workers still blocked by macOS privacy (git cannot read ~/Desktop/Nocturne/.git).
- Next: per-voice mixer spread (#19 part 3), HPF Velocity, then the next MASTER_PLAN items.

## Iteration 32 — 2026-12-13
- PR #142 merged (NOC-DSP-VCA-001 part 3; #20 closed). The HPF gets its own Env Amount (bipolar, on the shared filter envelope), Key Amount (Off/Half/Full) and Velocity (scales only the HPF env amount), all built like the LPF's (OM p.23; ranges and curves INFERRED).
- Three appended parameter IDs: `hpf_env_amount`, `hpf_key_track`, `hpf_velocity`. Their defaults (centre, Off, off) keep old sessions' sound bit-for-bit.
- Tests: 7 new `[hpf]` cases, plus the state-format and plug-in wiring pins. Mutants (wiring, mapping, snap, envelope source, glide) are all caught.
- Review:
  - Round 1, REQUEST CHANGES: the filter envelope held at 1 in every test, so a static offset or the amp envelope in its place passed. Fixed with a decaying-envelope test and a mid-note glide test.
  - Round 2: APPROVE. One doc reference nit fixed.
- Parity rows for the bipolar env amount, velocity and key tracking per filter are now DONE_BASELINE.
- Local: DSP 295, ASan 293, plug-in 317. CI green.
- Orca: both workers still blocked by macOS privacy.
- Next: HPF/LPF ordering (#23), envelope curves (#25). The mixer spread (#19) waits for data.

## Iteration 33 — 2026-12-13
- PR #144 merged (NOC-DSP-HPF-002; #23 closed). The specs named H1 (HPF → LPF) the default, but the voice ran LPF → HPF. Both series orders are now behind an internal switch, `Voice::setFilterOrder`, with H1 the default; H2 is bit-identical to the old code.
- In H1 the HPF runs between the mixer's summing stage and the LPF core, at the core rate, with the LPF's control delay (23.5). Changes still reach the output at 47 samples.
- Effect on the sound:
  - the linear range is unchanged (RMS within 1 %);
  - a nonlinear LPF differs (−15 to −45 dB, simulated);
  - a self-oscillating LPF under a higher HPF passes in H1 and is cut by ≈ 43 dB in H2. This is the decisive hardware test, now in U-FLT-5.
- Review:
  - Round 1, REQUEST CHANGES: a loose onset window, swapped onset numbers, stale LPF_MODELS lines, an overstated claim, and 47 samples of silence on a mid-note switch. Fixed: onsets pinned per order, and order changes deferred to idle like the quality.
  - Round 2: APPROVE. Three nits fixed.
- Tests: 7 new filter-order cases, plus the alignment test in both orders. Four near-equivalent mutants are documented with their effect sizes. Local DSP 302, ASan 300, plug-in 324; CI green.
- Filed #145: the headroom pulse record says 1.15 but simulates 1.27. It predates #144 and is likely from #140.
- Orca: both workers still blocked by macOS privacy.
- Next: envelope curves (#25), #145.

## Iteration 34 — 2026-12-13
- PR #147 merged (NOC-DSP-ENV-002 part 1; #25 stays open). Tests and docs only.
- New docs/architecture/ENVELOPES.md:
  - the A/D/R knob → time mapping (0.5 ms … 20 s, exponential), with a table;
  - what "time" means per stage (attack to 1.0, decay to 99 %, release to 1 %);
  - the segment shapes. All INFERRED.
- The mapping is tested from panel value through `toSynthParams` to stage times, for both envelopes at 44.1, 48 and 96 kHz, against independently computed values.
- The OM p.25-26 filter-envelope "response" procedure was analysed. In this model the direct and Poly Mod paths are identical in scale and shape, so the procedure only reduces the depth (pinned across quality modes). With LPF Velocity on it becomes an offset 7·fe·(A·v + B).
- The mechanism is not invented. It waits for hardware measurement U-ENV-3, now a calibrated procedure: each path alone, then additivity. That depends on NOC-CAL-003.
- Review:
  - Round 1, REQUEST CHANGES: the mapping test compared the function with itself, U-ENV-3 assumed its answer, and the procedure test covered Eco only.
  - Round 2: APPROVE.
- The head SHA is now captured right before `--match-head-commit`: in iteration 33 the status PR merge ran with an empty value.
- Orca: both workers still blocked by macOS privacy.
- Next: #145 (headroom record), distortion (#26).

## Iteration 35 — 2026-12-13
- PR #149 merged (NOC-DSP-DIST-001, #26 closed).
  - Stereo distortion on the summed voices, before the effects.
  - Curve tanh(g x)/tanh(g), g = 5 · amount. Curve and range INFERRED (U-DIST-1).
  - 4x through polyphase IIR half-bands (about 100 dB image rejection, no host latency), first-order ADAA on the whole curve and a 5-tap EQ for ADAA's droop.
  - Worst tested alias: −64.5 dB (44.1 kHz, full drive, full-scale 10 kHz), against −9.5 dB for the naive curve.
  - Amount 0 is a bit-exact bypass that does no work. Leaving or entering it crossfades over 10 ms.
  - New appended parameter `distortion` (default 0).
  - Design and measurements: docs/architecture/DISTORTION.md.
- Review:
  - Round 1, REQUEST CHANGES: residual-only ADAA misaligned the linear part (+2.8 dB on H1 at 15 kHz); the docs misplaced Master Volume; three claims were untested.
  - Round 2: APPROVE.
- **Process failure: #149 was merged with a red CI check.** The DSP + ASan/UBSan job failed on an out-of-bounds read in the new test's `harmonics()` helper (test code only).
  - The pre-merge guard piped `gh pr checks` through `grep -qv`. In the agent's shell `grep` is a wrapper function and did not behave as expected, so the guard passed.
  - Disclosed on #149. Fixed in #151, merged only after both checks were SUCCESS.
  - Merges are now gated on `gh pr view --json statusCheckRollup`: non-empty, all COMPLETED and SUCCESS.
  - The earlier merges #147/#148 were genuinely green.
- Found in review: Master Volume is applied before the distortion, unlike SIGNAL_FLOW (#150).
- Orca: both workers still blocked by macOS privacy.
- Next: #150 (Master Volume placement), #145 (headroom record).

## Iteration 36 — 2026-12-13
- Status PR #152 merged (iteration 35).
- Picked #29 (NOC-MOD-EXP-001, P1, M4) ahead of the P2 follow-ups: its dependency #27 is closed.
- PR #153 merged (#29 part 1; the issue stays open for the curves).
  - Aftertouch: channel pressure x a bipolar amount (`at_amount`, centre 0). The product glides over 5 ms.
  - Destinations: Freq 1/2 (±1 oct), LPF/HPF (±4 oct), Amp and LFO Amt. Ranges INFERRED (U-AT-1).
  - Amp adds to Amp Env Amount, clamped 0–1. This matches the documented "no effect at full Env Amount" (OM p.61); the additive law is INFERRED.
  - LFO Amt adds to the LFO depth; a negative depth plays the inverted wave.
  - With no pressure, a centre amount or no destination, the output is bit-identical to before.
  - Pitch Wheel Range `pbend_range` (0–12, default 2 = the old fixed range). A range change applies to a held wheel at the next block.
  - 8 parameter IDs appended, 76 total.
- Review:
  - Round 1, REQUEST CHANGES: moving the amount under held pressure stepped the effect (only the pressure was smoothed). Fixed by smoothing the product. Also added tests for the return to off and made the glide test independent of waveform phase.
  - Round 2: APPROVE. A wording nit about destination switching was fixed before merge.
  - Mutants: 12 tried, 11 killed; the survivor is equivalent on output.
- CI on 1595e13: both checks SUCCESS, verified through the statusCheckRollup JSON before merge.
- Not done: aftertouch and velocity response curves (need the global curve settings); real-keyboard and DAW check of pressure.
- Orca: both workers still blocked by macOS privacy (waiting on the owner).
- Next: #150 (Master Volume placement), #145, then M4 voice issues #32–#35.

## Iteration 37 — 2026-12-13
- Status PR #154 merged (iteration 36).
- Picked #33 (NOC-VOICE-003, P1, M4). It stands alone; unison (#32) builds on the key modes (#34).
- PR #155 merged, #33 closed.
  - Polyphonic glide: each voice slides, linear in pitch, from the pitch it is at to the new note.
  - FR: Glide Rate is seconds per octave. FT: seconds per glide. The auto modes glide only with a key held; a note kept by the pedal counts as held.
  - Rate 0 = instant, otherwise 1 ms–5 s exponential (INFERRED, U-GLD-1).
  - Osc 2 glides only when it follows the keyboard. The filter key tracking uses the target note (INFERRED, U-GLD-2).
  - Rate and mode are read at note-on. Turning glide off, or the rate to 0, ends a glide in progress.
  - 3 parameter IDs appended, 79 total. Glide is off by default, so old states keep their sound.
- Review:
  - Round 1, APPROVE with should-fixes: the sustain-as-held behaviour was undocumented; parameter changes did not reach a glide in progress; the bit-exact test only covered the default path. All fixed.
  - Round 2: APPROVE.
  - Mutants: 10 tried, 8 killed. One survivor is equivalent; the other was dead code, later restored for the reset nit.
- CI on a6eb147: both checks SUCCESS, verified via the statusCheckRollup JSON before merge.
- Not done: listening and DAW check of glide; no hardware data for the rate curve.
- Orca: both workers still blocked by macOS privacy (waiting on the owner).
- Next: #150, #145, then #34 key modes.

## Iteration 38 — 2026-12-13
- Status PR #156 merged (iteration 37).
- Picked #35 (NOC-STEREO-001, P1, M4). Unison (#32) and key modes (#34) belong together and come later.
- PR #157 merged (#35 part 1; the issue stays open for the global Stereo/Mono mode).
  - Per-voice Pan Spread: each note that starts an idle voice takes the next side (left, right, …); a sounding voice keeps its side.
  - Balance law: the near side stays at unity and the far side is × (1 − w), with a 5 ms glide.
  - A channel's worst-case peak is no higher than the mono sum's (HEADROOM.md).
  - Spread 0, or a one-channel output, keeps the mono path bit-exact.
  - `pan_spread` appended (80 parameters). Law, width and side order INFERRED (U-OUT-1).
- Review:
  - Round 1, APPROVE with should-fixes: a single-note line sat on voice 0 (left only), now alternating; LFO and aftertouch under pan were untested, now tested; the headroom claim was overstated per sample, now reworded.
  - Round 2: APPROVE.
  - Mutants: 9 tried, all killed.
- CI on a420c6e: both checks SUCCESS, verified via the statusCheckRollup JSON before merge.
- Not done: listening and DAW check of the stereo image; CPU cost of the chunked panned path not measured.
- Orca: both workers still blocked by macOS privacy (waiting on the owner).
- Next: #150, #145, then #34 key modes and #32 unison.

## Iteration 39 — 2026-12-13
- Status PR #158 merged (iteration 38).
- Picked #32 (NOC-VOICE-002, P1, M4). The key modes (#34) apply only in unison (FEATURE_PARITY), so unison comes first.
- PR #159 merged (#32 part 1; the issue stays open for chord memory).
  - Unison plays one note on 1–6 voices, each with its own Slop drift.
  - A 16-key held stack gives last-note priority, with retrigger.
  - The sustain pedal holds the stack; changing the setting releases the notes sounding.
  - Pan Spread in unison: voice v on side v % 2.
  - `unison_on` and `unison_mode` appended (82 parameters). Chord plays as 6 voices for now.
  - Priority, retrigger and the mode indices are INFERRED (U-UNI-1).
- Review:
  - Round 1, APPROVE with should-fixes: a 2-voice stack could sit on one side with Pan Spread, and the off→on switch was untested. Both fixed.
  - Round 2, APPROVE with nits: the weak 1-voice pan check was fixed in 6ff9864.
  - Mutants: 12 tried, all killed.
- CI on 6ff9864: both checks SUCCESS, verified via the statusCheckRollup JSON before merge.
- Not done: listening and DAW check of unison; chord memory.
- Orca: both workers still blocked by macOS privacy (waiting on the owner).
- Next: #34 key modes and steal fade, then #150 and #145.

## Iteration 40 — 2026-12-13
- Status PR #160 merged (iteration 39).
- Picked #34 (NOC-VOICE-004, P1, M4). Part 1 is the six key modes on the unison stack from #159.
- PR #161 merged (#34 part 1; the issue stays open for the steal fade).
  - Priority: low, high or last held key.
  - The r modes retrigger when the sounding note changes or the sounding key is pressed again. The others play legato and keep the envelopes and the first note's velocity.
  - A full stack drops its oldest key that is not sounding.
  - `key_mode` appended (83 parameters). The default LAr keeps the unison sound from #159.
  - The index order and the timing rules are INFERRED (U-MIDI-1, U-UNI-1).
- Review:
  - Round 1, APPROVE with 4 should-fixes, all fixed: the retrigger test threshold margin, the repeated note-on retrigger, the full stack dropping the sounding key, and the untested legato velocity.
  - Round 2: APPROVE, plus 2 doc nits fixed.
  - Mutants: 15 tried, 12 killed, 3 equivalent.
- CI on ec811cc: both checks SUCCESS, verified via the statusCheckRollup JSON before merge.
- Not done: listening and DAW check of legato vs retrigger; the steal fade.
- Orca: both workers still blocked by macOS privacy (waiting on the owner).
- Next: #34 part 2 (steal fade), then #150 and #145.

## Iteration 41 — 2026-12-13
- PR #163 merged (NOC-VOICE-004 part 2, closes #34): click-free voice stealing.
  - Measured first: a pitch change on a steal did not click (about −85 dB on a 6 kHz, 4th-order high-pass detector). The velocity snap did: −41 dB for a velocity 1 → 0.1 steal on a dark patch.
  - A sounding voice taken by a different note now fades the old note out over 3 ms. The fade is a raised cosine on the VCA gain before its 47-sample delay, and the old note keeps its pitch. Then the new note starts with its amp envelope from zero.
  - The voice reports the new note, gate and active state during the fade, so note-offs and the allocator see it. The fade splits the block where it ends, so the result does not depend on the block size.
  - Result: −82 dB for the velocity steal and about −73 dB with a pitch change (simulated). The acceptance target was below −60 dB.
  - Same-note retrigger, idle starts and unison / key-mode moves are unchanged. The fade length and shape are INFERRED (U-ENV-4).
- Review:
  - Round 1: REQUEST CHANGES. Two blocking findings: a voice whose old note ran out mid-fade looked idle, which lost the held pending note and, with Pan Spread on, dropped the new note's first chunk (a click). Fixed with `isActive()` true while a steal is pending.
  - Also fixed: a plain start cut the fade short; test gaps on the LFO and pan chunk paths; "simulated" wording.
  - Round 2: APPROVE. Two nits done: the click test reads both channels, and a doc line covers a start during a fade.
  - Mutants: 13 tried, all killed.
- CI on 20b5d08: both checks SUCCESS, verified via the statusCheckRollup JSON before merge.
- Not done: listening and DAW check of the steal fade.
- Orca: both workers still blocked by macOS privacy (waiting on the owner).
- Next: #150 (Master Volume after the distortion), then #145.

## Iteration 42 — 2026-12-13
- PR #165 merged (NOC-DSP-VOL-001, closes #150): Master Volume at the outputs.
  - Before, the engine applied Master Volume while summing the voices, so the knob also set how hard the distortion was driven.
  - New order in the plug-in: voices → bus gain → distortion → effects → `dsp::MasterVolume` → output stage. Master Volume sits before the stage, so lowering it still brings a patch under the knee.
  - With distortion 0 and the effects off, the output is bit for bit as before: the same 20 ms smoother and the same rounding.
  - Intended sound change: the distortion and the BBD delay now see the full-volume bus (+3.1 dB at the default Master 0.7), and delay/reverb tails follow the knob at once. HEADROOM.md lists this and the exact scope of the bit-exact claim.
- Tests:
  - the engine with its volume off, plus `MasterVolume`, equals the engine with its volume on, bit for bit, on the mono and Pan Spread paths, with knob moves;
  - with the distortion at full, half the volume gives exactly half the output; the same through a saturating test effect. Both fail under the old order (diff 0.49 / 0.19);
  - the distortion reference model is updated to the new order and still compares bit for bit.
- Review:
  - Round 1: APPROVE, with 2 should-fixes (the doc section split the INFERRED list; the sound change was undocumented) and 4 nits, all done.
  - Round 2: APPROVE; the bit-exact scope was narrowed to "effects off".
  - Mutants: 10, all killed.
- CI on 57471fa: both checks SUCCESS, verified via the statusCheckRollup JSON before merge.
- Not done: listening and DAW check.
- Orca: both workers still blocked by macOS privacy (waiting on the owner).
- Next: #145 (stale headroom pulse record), then #35 global Stereo/Mono.

## Iteration 43 — 2026-12-13
- PR #167 merged (NOC-DSP-MIX-002, closes #145): the headroom record for the pulse low voicing.
  - The record said 1.15, but the test's window now simulates 1.270.
  - Bisect: I built the test's patch against each DSP commit's `src/`. The value is 1.146 through #138 and 1.270 from #140 (the in-phase pulse of the Shape morph); nothing else moved it. The mechanism is INFERRED.
  - Over twelve windows the level varies: 1.06–1.19 before #140 and 1.14–1.31 after, about +0.09 on average. The worst case is +2.35 dBFS.
  - The test range is re-centred on the record ±10 %: (1.0, 1.3) → (1.15, 1.40). It is not a revert detector, and HEADROOM.md says so.
  - HEADROOM.md, MIXER_MODEL.md and blockers.md are updated. blockers.md said "measured"; it now says "simulated".
- Review:
  - Round 1: REQUEST CHANGES (an overclaimed revert guard, a stale blockers.md, an output-stage note that contradicted itself). Fixed.
  - Round 2: APPROVE, with the +0.09 correction and wording nits done.
  - The reviewer reproduced the bisect independently.
- CI on 9a8f4e7: both checks SUCCESS, verified via the statusCheckRollup JSON before merge.
- Orca: both workers still blocked by macOS privacy (waiting on the owner).
- Next: #35 global Stereo/Mono, then #32 chord memory.

## Iteration 44 — 2026-12-13
- PR #169 merged (NOC-STEREO-001 part 2, closes #35): global Stereo/Mono.
  - New plug-in parameter `stereo_mono`, appended (84 parameters). It is global, saved with the state like Vintage mode, and defaults to Stereo, so old states are unchanged.
  - In Mono the voices are centred regardless of Pan Spread (OM p.17): bit for bit the mono sum. Switching glides the width over 5 ms.
  - The distortion and effects stay stereo (INFERRED, U-OUT-4). Follow-up #170 asks whether Mono should fold them too.
- Review:
  - Round 1: APPROVE, with 2 should-fixes. The glide test's "gate" claim was untested: the test now compares the next block with the centred engine bit for bit. The effects fold is flagged and became #170.
  - Round 1 nits, all done: the plug-in test checks L == R; presets carrying the global setting are documented; the comments are paraphrased.
  - Round 2: APPROVE, no findings.
  - Mutants: 6, all killed.
- CI on 22ba373: both checks SUCCESS, verified via the statusCheckRollup JSON before merge.
- Not done: listening and DAW check.
- Orca: both workers still blocked by macOS privacy (waiting on the owner).
- Next: #32 chord memory, then #29 curves.

## Iteration 45 — 2026-12-13
- PR #172 merged (NOC-MOD-EXP-001 part 2, closes #29): global velocity curves (OM p.16) and aftertouch curves (ADD p.5).
  - New parameters `vel_curve` and `at_curve`, appended (86 parameters). Both default to Curve 4, linear, so old states are unchanged.
  - Shapes INFERRED (U-VEL-1, U-AT-1): power curves x^g, g = 2^((k-3)/2).
  - The velocity curve is applied once at note-on. The aftertouch curve shapes the pressure before amount x pressure, and a curve change re-shapes a held pressure.
- Review:
  - Round 1: APPROVE, with nits. Fixed: the exact plug-in aftertouch ratio; a positive input never curves to 0; the choice name no longer asserts linear.
  - The pressure reset became follow-up #173.
  - Round 2: APPROVE.
  - Mutants: 13, all killed.
- CI on d0a037c: both checks SUCCESS, verified via the statusCheckRollup JSON before merge.
- Not done: listening and DAW check.
- Orca: both workers still blocked by macOS privacy (waiting on the owner).
- Next: #173 pressure reset (small), then #32 chord memory.


## Iteration 46 — 2026-12-13
- Owner decision: all work is done by Claude. The Orca workers are dropped, and their ~/orca worktrees are left untouched. Each issue gets its own worker subagent and worktree, running in parallel, and each PR gets an independent reviewer subagent that runs its own mutants.
- Merged in this batch (15 PRs, one at a time, each on current main, each through the statusCheckRollup JSON gate):
  - #175 (closes #173): held pressure reset on prepare, All Sound Off and CC 121.
  - #176 (closes #61): Python analysis toolkit (FFT, STFT, f0, THD, envelopes, drift, IR, reports), run in a new CI pytest job with hash-pinned requirements. #183 (closes #182) followed up on it.
  - #177 (closes #50): GUI design system and Nocturne LookAndFeel with OFL fonts. #131 / #129 (Orca) are superseded.
  - #178 (closes #32): unison chord memory with Chord Learn capture.
  - #179 (closes #68): arm64 packaging, verification and a tag-driven release workflow. No release has been tagged yet.
  - #180 (NOC-PERF-001): full-chain CPU benchmark, profiling guide and a ctest CPU guard. Measured on M2, not M1.
  - #184 (closes #8): documented research inconsistencies resolved, with a test of the decisions.
  - #185 (closes #52): gold knob component; ParameterText display units and text entry.
  - #186 (closes #62): non-circular audio regression tests (16).
  - #187 (closes #64): stress tools and a long-run soak. test_soak_equivalence compares the soak rig with the processor bit for bit. New unit test test_nonfinite_guard.
  - #189 (closes #67): scripts/update.sh, HTTPS-only with SHA256SUMS, arm64, version and codesign checks. Adds --from-source and an opt-in git hook. 100 checks.
  - #190 (closes #69): README refresh, docs/manual/USER_MANUAL.md covering all 94 parameters, and docs/architecture/DSP_ARCHITECTURE.md. A doc test fails if a control or choice list drifts. FEATURE_PARITY is back in sync with the code.
  - #191 (closes #53): red 7-segment display, LED components bound to parameters, and a footer readout of the last-changed parameter.
  - #188 (closes #57): receive the documented CC/NRPN map (33 CCs, 14-bit NRPN, CC 96/97, CC 121 clears the NRPN selection). Received values play sample-accurately on the audio thread and reach the host through a 30 Hz mailbox, without gestures. The soak rig follows the same path.
- Review: every PR had an independent review, and several took two or three rounds. Review findings that were fixed before merge, for example:
  - the doc test's prefix-only range check;
  - FEATURE_PARITY's stale rows and backwards hard-sync label;
  - the soak rig not being tied to the processor;
  - pending-MIDI precedence untested;
  - update.sh path and protocol checks.
- Process: CI is 3 checks: DSP + ASan/UBSan, Python analysis (pytest), and plug-in build + pluginval. Two rebases hit conflicts in the CMakeLists test list; each was resolved by keeping both sides, and CI was re-run before merge.
- Follow-up issues filed: #192 (soak nits), #193 (MIDI transmit, CC 7/74, MIDI settings page, arp/seq NRPNs), #194 (equivalence test mailbox drain), #195 (matrix rows for osc1_fine/master_volume), #196 (update.sh --rollback / skip-if-current), #181 (pluginval with GUI).
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Disk: about 5.8 GB free. New workers will start in smaller numbers and delete their build dirs.
- Next: #48 arp, #49 seq, #54 panel layout, #55 preset browser, #56 MIDI learn/undo/resize, #60 factory presets, #58 MPE, #65 Ableton checklist, #25, #170, #181, and the follow-ups above.

## Iteration 47 — 2026-12-14
- Process: per the owner's decision of 2026-12-13, Claude does all the work with parallel subagents, and each PR gets an independent reviewer subagent that runs its own mutants.
- Merged in this batch (4 PRs, one at a time, each on current main, each through the statusCheckRollup JSON gate):
  - #199 (closes #48): arpeggiator. Up / Down / Up+Down / Random / Assign, 1-3 octaves, 10 clock values, Hold; 5 parameters appended. 2 review rounds; follow-ups in #202.
  - #201 (closes #195): PARAMETER_MATRIX rows for osc1_fine and master_volume, and a new matrix coverage/format test, tools/analysis/tests/test_parameter_matrix.py.
  - #204 (refs #196): update.sh --rollback, skip-if-current and --force. test_update.sh grows from 100 to 162 checks. Item 3 of #196, the run against a real release, stays manual: no release exists yet.
  - #203 (closes #49): 64-step polyphonic sequencer (6 notes per step, rest, tie, step record). State format v3 with a SEQUENCE element; the step data is exempt from the matrix as STATE_DATA. 103 parameters. 2 review rounds; follow-ups in #205.
- CI on the #203 head f165502 (merged as 1c33851): all 3 checks SUCCESS, verified via the statusCheckRollup JSON.
- Issues filed: #200 (sustainDown survives CC 123), #202 (arp follow-ups), #205 (seq follow-ups).
- In progress: #51 panel renderer.
- Owner / hardware only: the Ableton checks M1-M22 in docs/validation/ABLETON.md; hardware calibration #19 and #70-#72; #196 item 3 (real-release run).
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #51 panel renderer, #54 panel layout, #55 preset browser, #56 MIDI learn/undo/resize, #60 factory presets, #58 MPE, #170, #181, #200, and the follow-ups #192-#194, #202, #205.

## Iteration 48 — 2026-12-14
- Merged in this batch (6 PRs, one at a time, each on current main):
  - #207 (closes #51): cached walnut frame and piano-black panel renderer (procedural grain, fixed seed, no photo assets).
  - #209 (closes #54): panel layout per the approved concept, re-flowed into rows; every one of the 103 parameters bound to exactly one control.
  - #210 (ci): `scripts/test.sh` runs ctest in parallel; the DSP job timeout goes from 30 to 45 minutes as headroom. The DSP + ASan/UBSan job took 23-27 minutes before (one run hit the 30-minute timeout); it took about 15.5 minutes on PR #210 and 16.8 minutes on main 38f4a79.
  - #208 (refs #196): rollback source no longer depends on backup-set name order (`backups/.latest`), plus the remaining review nits. #196 item 3 (real-release run) stays owner-only.
  - #215 (closes #214): test-only fix for the flaky GUI LED test; it waits for off-thread automation with a 2 s pumpUntil in place of the fixed 50 ms pump. No test cases added.
  - #212 (closes #56): MIDI learn, undo/redo, resizing and Retina. Approved by the independent reviewer after 2 rounds plus a final nit (no GitHub review). Squash-merged as ed3c948.
- In progress: #55 preset browser (no PR yet).
- Test totals on main after #212 (ed3c948), verified from the PR #212 CI run 49154004658 on 31fe5fb (all 3 jobs SUCCESS) and by counting TEST_CASEs in tests/integration: plug-in tests 145 cases, dsp ctest 503/503, pytest 168 passed.
- CI on main: the run on 38f4a79 (#210) had the flaky GUI test failure (1 of 128 plug-in cases, cross-thread LED check for `polymod_dest_freq1`, tests/integration/test_gui_display.cpp:374), tracked as #214 and fixed by #215. The runs on 37247ac (#209) and 78744b9 (#208) had their DSP jobs cancelled because no macOS arm64 runner was acquired (capacity), not because tests failed. On 78744b9 the plug-in and pytest jobs passed. The run on dff77a4 (#215, run 49153993372): all 3 jobs SUCCESS. The run on ed3c948 (#212, run 49155512436) was in progress when this was written.
- Issues filed: #211 (valueChanged a11y test does not detect a missing notifyAccessibilityEvent); #214 (flaky GUI LED test), filed and closed by #215. Still open from earlier: #200, #202, #205.
- Owner / hardware only: the Ableton checks M1-M22 in docs/validation/ABLETON.md; hardware calibration #19 and #70-#72; #196 item 3 (real-release run); freeing about 10 GB of disk would allow more parallel workers.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #55 preset browser, #58 MPE, #60 factory presets, #200, #211, #170, #181, #192-#194, and the follow-ups in #205 and #202.

## Iteration 49 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #213: status record for iteration 48 (squash 125a1f0).
  - #216 (closes #55): preset browser. JUCE-free PresetLibrary; BANK / PROGRAM 7-segment displays in the footer and an in-panel browser overlay. Presets are written as exact float text (exponent fallback, -0 kept). Session-key guards; symlinks and hidden entries are skipped; temp writes use unique names. 30 of 31 author mutants and 9 of 9 reviewer re-check mutants killed. Approved by the independent reviewer after 2 rounds (no GitHub review). Squash-merged as 23fe921.
- In progress: #60 original factory presets (no PR yet).
- Test totals on main after #216 (23fe921), verified from the PR #216 CI run 49159236814 on 5291cf2 (all 3 jobs SUCCESS; 5291cf2 and 23fe921 have the same tree, e8923ab) and by counting TEST_CASEs in tests/integration: plug-in tests 155 cases, dsp ctest 514/514 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed.
- CI on main: the run on ed3c948 (#212, run 49155512436), in progress at iteration 48: all 3 jobs SUCCESS. The run on 125a1f0 (#213, run 49158204536): all 3 jobs SUCCESS. The run on 23fe921 (#216, run 49160665296) was in progress when this was written (pytest SUCCESS; DSP and plug-in jobs still running).
- Issues filed: none. Still open from earlier: #200, #202, #205, #211.
- Owner / hardware only: the Ableton checks M1-M22 in docs/validation/ABLETON.md; hardware calibration #19 and #70-#72; #196 item 3 (real-release run).
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #60 factory presets, #58 MPE, #200, #211, #170, #181, #192-#194, and the follow-ups in #205 and #202.

## Iteration 50 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #217: status record for iteration 49 (squash 62ec213).
  - #218 (for #60): 100 original factory presets in 8 banks (Ambient and Drone 25, Pads and Strings 20, Cinematic 15, Bass 10, Lead 10, Brass 5, Keys and Organ 5, Experimental 10). Every preset is rendered through soak::Chain with no NaN; the pre-stage peak is at or below -1 dBFS; each note window must sound for at least 0.3 s; a tail-growth check; negative controls through the Tap and renderPhrase. The generator's `--check` and `--self-test` run as ctests. The presets are bundled into VST3, AU and Standalone, with LINK_DEPENDS re-signing. All 100 are tagged UNVERIFIED (not human-auditioned). Approved by the independent reviewer after 2 rounds (no GitHub review). Squash-merged as 6714cbe.
- In progress: #58 MPE (no PR yet).
- Test totals on main after #218 (6714cbe), verified from the PR #218 CI run 49170195620 on f67d94e (all 3 jobs SUCCESS; f67d94e and 6714cbe have the same tree, e0e7860) and by counting TEST_CASEs in tests/integration: plug-in tests 157 cases, dsp ctest 532/532 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed.
- CI on main: the run on 23fe921 (#216, run 49160665296), in progress at iteration 49: all 3 jobs SUCCESS. The run on 62ec213 (#217, run 49163035907): all 3 jobs SUCCESS. The run on 6714cbe (#218, run 49171833806) was in progress when this was written (pytest SUCCESS; DSP and plug-in jobs still running).
- Issues filed: #219 (review nits from #218). Still open from earlier: #200, #202, #205, #211.
- Owner / hardware only: the Ableton checks M1-M22 in docs/validation/ABLETON.md; hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #58 MPE, #200, #211, #170, #181, #192-#194, #219, and the follow-ups in #205 and #202.

## Iteration 51 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #220: status record for iteration 50 (squash a13a257).
  - #221 (for #58): MPE. MPE is a plug-in state setting, not a parameter; it is switched in the background right-click menu, and Shift+F10 opens that menu from the keyboard. The hardware's lower zone is master channel 1 with members 2-7 (DOCUMENTED, ADD p.2); the plug-in's default zone is 2-16 (INFERRED plug-in adaptation). RPN 6 is handled whether MPE is on or off. Each member note gets its own bend, CC 74 (to the cutoff or pulse widths) and pressure (UNVERIFIED). All Sound Off clears the per-channel expression; All Notes Off clears the pressure, while bend and CC 74 stay per channel between notes. The MPE-off engine is byte-identical to main (checked by the reviewer). Host steps are UNVERIFIED; ABLETON M23 added. Approved by the independent reviewer after 2 rounds (no GitHub review). Squash-merged as a16e197.
- In progress: #200 + #222 sustain after All Notes Off and MPE follow-ups (no PR yet).
- Test totals on main after #221 (a16e197), verified from the PR #221 CI run 49179789454 on 7cf58d1 (all 3 jobs SUCCESS; 7cf58d1 and a16e197 have the same tree, e2fc52f) and by counting TEST_CASEs in tests/integration: plug-in tests 167 cases, dsp ctest 547/547 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed.
- CI on main: the run on 6714cbe (#218, run 49171833806), in progress at iteration 50: all 3 jobs SUCCESS. The run on a13a257 (#220, run 49173940936): all 3 jobs SUCCESS. The run on a16e197 (#221, run 49181730145) was in progress when this was written (pytest SUCCESS; DSP and plug-in jobs still running).
- Issues filed: #222 (review nits from #221). Still open from earlier: #200, #202, #205, #211, #219.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #200, #211, #170, #181, #192-#194, #219, #222, and the follow-ups in #205 and #202.

## Iteration 52 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #223: status record for iteration 51 (squash 4df9e56).
  - #224 (for #222; Refs #200): sustain after All Notes Off and MPE follow-ups. Sustain (INFERRED; hardware UNVERIFIED, OM p.74 only says CC 64/121/123 are received): CC 123 All Notes Off keeps the pedal state down (as in MIDI 1.0) but still ends the notes the pedal holds; that part departs from MIDI 1.0 and is a Nocturne choice, so a host stop leaves no drone. CC 120 All Sound Off lifts the pedal, through the arpeggiator too, and Hold still holds. CC 121 and re-activation (prepare) lift the pedal; loading a project into the running plug-in does not. MPE follow-ups: a state load resets the MPE zone to 2-16 on the next audio block (atomic flag) and clears the RPN selection; if MPE is on and the zone changed, the notes end. Shift+F10 is ignored while the preset browser is open. The keyboard-opened menu is anchored at the focused control or the panel centre; ABLETON M23 updated (the focus path is covered only manually). A stale comment fixed and a CC 6 comment added. Mutants: 14/14 killed in the author's final run (the author's 10 plus the reviewer's 4 round-1 survivors M5, M8, M11, M13, which got new tests); the reviewer re-ran those 4 and confirmed them killed. Approved by the independent reviewer after 2 rounds (no GitHub review). Squash-merged as 12cbddc. Issue #222 is now in the CLOSED state, and #200 stays open until the owner runs ABLETON M22.
- Known follow-up #226: after an MPE zone change, the arpeggiator re-triggers its latched keys.
- In progress: #200 waits on the owner's ABLETON M22 (code merged in #224).
- Test totals on main after #224 (12cbddc), verified from the PR #224 CI run 49188410802 on 71f04bd (all 3 jobs SUCCESS; 71f04bd and 12cbddc have the same tree, f802666) and by counting TEST_CASEs in tests/integration: plug-in tests 170 cases, dsp ctest 549/549 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed.
- CI on main: the run on a16e197 (#221, run 49181730145), in progress at iteration 51: all 3 jobs SUCCESS. The run on 4df9e56 (#223, run 49183680131): all 3 jobs SUCCESS. The run on 12cbddc (#224, run 49190078261) was in progress when this was written (pytest SUCCESS; DSP and plug-in jobs queued).
- Issues: #222 now CLOSED; filed #226 (arp re-trigger after an MPE zone change or state-load reset). Still open from earlier: #200 (owner ABLETON M22), #202, #205, #211, #219.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is now also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #211, #170, #181, #192-#194, #219, #226, the follow-ups in #205 and #202, and #200 once the owner has run ABLETON M22.

## Iteration 53 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #225: status record for iteration 52 (squash 5b2eacc).
  - #227 (for #219): factory preset checks and pluck purposes. Pluck purposes: the purposes of 4 presets (Felt Hammer, Smoky Clav, Toy Harpsichord, Fractured Mirror) are reworded to promise a medium or ringing decay instead of a short one, because their decays had been raised to pass the 0.3 s floor (the test comment now records the shortest dry sounds, Ticking Clock, Smoky Clav, Toy Harpsichord and Felt Hammer, at 0.53-0.77 s of the low note's 1.4 s); only MANIFEST.csv changed, all 100 .nocturnepreset files are byte-identical, and all 100 are still UNVERIFIED. Isolated note groups: each of the 3 note groups (low note, chord, high note) renders on its own from a fresh chain, held as long as it sounds alone in the phrase plus 0.6 s of its own release; a fresh-chain check, a synthetic slow-swell control and an event and timing check were added, and the phrase is built from the same note groups. Dry measurement: each group's sounding time is measured before the effects (at the distortion's output), so a click into a wet reverb fails; the full phrase still checks NaN, clipping, silence and tail growth. Generator ctests: with $CI set, a missing Python 3 is a configure error; elsewhere both tests report Skipped (exit 77). Cost: 8.2 s of audio per preset; the DSP CI job takes about 11.5-15 min, inside its 45-min timeout. Mutants: the author killed 9 of 9 in round 1; in round 2 the reviewer killed the chain-continue, prepared-once, tail = 0 and 4 phrase-builder and alone-time mutants; one chain-reuse mutant (reloaded and re-prepared every render) is equivalent. Approved by the independent reviewer after 2 rounds (no GitHub review). Squash-merged as 375b8cf. Issue #219 is now in the CLOSED state.
- In progress: #226 arp re-trigger after an MPE zone change (no PR yet); #200 still waits on the owner's ABLETON M22.
- Test totals on main after #227 (375b8cf), verified from the PR #227 CI run 49197739061 on a66b9ce (all 3 jobs SUCCESS; a66b9ce and 375b8cf have the same tree, 54b265a) and by counting TEST_CASEs in tests/integration: plug-in tests 170 cases, dsp ctest 550/550 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed.
- CI on main: the run on 12cbddc (#224, run 49190078261), in progress at iteration 52: all 3 jobs SUCCESS. The run on 5b2eacc (#225, run 49192929075): all 3 jobs SUCCESS. The run on 375b8cf (#227, run 49199560833) was in progress when this was written (pytest SUCCESS; DSP and plug-in jobs still running).
- Issues: #219 now CLOSED. Still open from earlier: #200 (owner ABLETON M22), #202, #205, #211, #226.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets.
- Evidence tags: still no MEASURED data (the preset sounding times are the test's own render measurements).
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #211, #170, #181, #192-#194, #226, the follow-ups in #205 and #202, and #200 once the owner has run ABLETON M22.

## Iteration 54 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #228: status record for iteration 53 (squash ed64f70).
  - #229 (for #226): a zone change also ends the sequencer's notes and the arpeggiator's keys. When: while MPE is on, a zone change ends notes the same way All Notes Off (CC 123) does; this covers an MPE Configuration Message that changes the zone, and the zone reset after a state load when the zone changed. What ends: the sequencer's notes (playback continues), the arpeggiator's keys (latched ones too) and the engine's notes; a zone change also resets every channel's bend and CC 74, which All Notes Off keeps, and its pressure, which All Notes Off already clears. What stays: the sustain pedal and Hold. MPE off: a zone change ends nothing. Code: endNotesAsAllNotesOff is now the single body of CC 123, and endNotesForZoneChange calls it and then resets the channels. Docs: MIDI_IMPLEMENTATION, USER_MANUAL and FEATURE_PARITY updated. All of this is INFERRED plug-in behaviour. Mutants: the author killed 12 of 12; the reviewer's round-1 survivors (zone detection ignoring the RPN selection; no channel reset) are killed by new tests. Optional follow-up noted by the reviewer: the pressure reset is not directly tested (same code path as bend and CC 74). Approved by the independent reviewer after 2 rounds (no GitHub review). Squash-merged as b03a082. Issue #226 is now in the CLOSED state.
- In progress: #211 a11y valueChanged test gap (no PR yet); #200 still waits on the owner's ABLETON M22.
- Test totals on main after #229 (b03a082), verified from the PR #229 CI run 49208355471 on fc14dd2 (all 3 jobs SUCCESS; fc14dd2 and b03a082 have the same tree, 1a8b144) and by counting TEST_CASEs in tests/integration: plug-in tests 174 cases, dsp ctest 550/550 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed. The DSP job took 13m22s.
- CI on main: the run on 375b8cf (#227, run 49199560833), in progress at iteration 53: all 3 jobs SUCCESS. The run on ed64f70 (#228, run 49203804232): all 3 jobs SUCCESS. The run on b03a082 (#229, run 49209972336) was in progress when this was written (pytest SUCCESS; DSP and plug-in jobs still running).
- Issues: #226 now CLOSED. Still open from earlier: #200 (owner ABLETON M22), #202, #205, #211.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #211, #170, #181, #192-#194, the follow-ups in #205 and #202, and #200 once the owner has run ABLETON M22.

## Iteration 55 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #230: status record for iteration 54 (squash 58a3c70). Its review caught one wording error (All Notes Off already clears per-channel pressure); the record was corrected before merge and a correction comment was posted on #229.
  - #231 (for #211): valueChanged is now observed on the live accessibility handler. Seam: `gui::a11y::notify(component, event)` in src/gui/AccessibilityEvents.{h,cpp} delivers the event to the component's live accessibility handler; a test-only `ScopedEventRecorder` records what it delivers. Production change: only one null check and a message-thread assert. Callers: GoldKnob, LedSelector, Led and SevenSegmentDisplay route through the seam, and the old counters are removed. Tests: new tests/integration/test_gui_a11y_events.cpp (5 cases) puts each control inside a parent component on the desktop and covers user edits, message-thread automation and host automation from another thread, no event for an unchanged value, event totals, and no event without a live handler. LiveAccessibility.h: under CI=true a missing native peer now fails instead of skipping; the CI logs show the macOS runner has a native peer, so the live tests run. Mutants: the author killed 17 of 18; only M14 survives (the seam's single handler call, not observable headless), and the reviewer agreed (JUCE's notifyAccessibilityEvent is non-virtual and gated on the VoiceOver preference); the reviewer's own mutants were killed too. Follow-up: #232 (7-segment displays send valueChanged on every refresh even when the value is unchanged, about 60 events/s with a screen reader; INFERRED). Approved by the independent reviewer after 2 rounds (no GitHub review). Squash-merged as d28f8d2. Issue #211 is now in the CLOSED state.
- In progress: #232 7-seg valueChanged on unchanged refresh (no PR yet); #200 still waits on the owner's ABLETON M22.
- Test totals on main after #231 (d28f8d2), verified from the PR #231 CI run 49216016179 on 31480e8 (all 3 jobs SUCCESS; 31480e8 and d28f8d2 have the same tree, 5e316db) and by counting TEST_CASEs in tests/integration: plug-in tests 178 cases, dsp ctest 550/550 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed. The DSP job took 13m31s.
- CI on main: the run on b03a082 (#229, run 49209972336), in progress at iteration 54: all 3 jobs SUCCESS. The run on 58a3c70 (#230, run 49212386627): all 3 jobs SUCCESS. The run on d28f8d2 (#231, run 49217830500) was in progress when this was written (pytest SUCCESS; DSP and plug-in jobs still running).
- Issues: #211 now CLOSED; #232 opened. Still open from earlier: #200 (owner ABLETON M22), #202, #205.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #232, #170, #181, #192-#194, the follow-ups in #205 and #202, and #200 once the owner has run ABLETON M22.

## Iteration 56 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #233: status record for iteration 55 (squash 7e1522d). Approved by the review in 1 round; 3 optional wording nits were not applied.
  - #234 (for #232): 7-segment displays now announce only real changes. SevenSegmentDisplay: `apply()` notifies valueChanged only when the text or what is shown (cells, status) changes, and `setAccessibleText()` returns early when the accessible text is the same. Effect: `PresetBar::refresh()` (15 Hz) and `ParameterReadout` now announce only on real changes, about 2 events per real change instead of about 60 per second (INFERRED; VoiceOver not tested). Tests: 2 new cases in tests/integration/test_gui_a11y_events.cpp, a display test (same text or same accessible text twice gives one event, each change one more) and a PresetBar test on a temp preset folder (the test binary's `NOCTURNE_PRESET_ROOT_OVERRIDE` plus `setRoots` on a temp directory; the strip stays quiet over 30 editor ticks until the preset or its edited state changes). Mutants: the author killed 10 of 10; the reviewer killed 7 of 11, and the 4 survivors are equivalent mutants or untested edges, tracked in the new issue #235. Docs commit (Refs #226): USER_MANUAL (around line 1018) and MIDI_IMPLEMENTATION.md:146 now say that, of what a zone change resets, only bend and CC 74 are unlike All Notes Off; pressure is cleared by both. Approved by the independent reviewer after 1 round with no should-fix items (no GitHub review). Squash-merged as 358304e. Issue #232 is now in the CLOSED state.
- In progress: #235 a11y test gaps from #234 review (no PR yet); #200 still waits on the owner's ABLETON M22.
- Test totals on main after #234 (358304e), verified from the PR #234 CI run 49220708172 on 36c439b (all 3 jobs SUCCESS; 36c439b and 358304e have the same tree, e6d7ddf) and by counting TEST_CASEs in tests/integration: plug-in tests 180 cases (178 + 2 new), dsp ctest 550/550 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed. The DSP job took 16m26s.
- CI on main: the run on d28f8d2 (#231, run 49217830500), in progress at iteration 55: all 3 jobs SUCCESS. The run on 7e1522d (#233, run 49219888757): all 3 jobs SUCCESS. The run on 358304e (#234, run 49222975821) was in progress when this was written (pytest SUCCESS; DSP and plug-in jobs still running).
- Issues: #232 now CLOSED; #235 opened. Still open from earlier: #196 (item 3, owner), #200 (owner ABLETON M22), #202, #205.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #235, #170, #181, #192-#194, the follow-ups in #205 and #202, and #200 once the owner has run ABLETON M22.

## Iteration 57 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #236: status record for iteration 56 (squash 907a186). Approved by the review in 1 round; one nit was applied: the DSP job duration range was widened to 11.5-16.5 min.
  - #237 (for #235): a11y event tests now check the value at notify time. `gui::a11y::ScopedEventRecorder::Sent` now records the live handler's value string when the event is sent, and a new `lastValue(component)` helper reads it; the value is read only when a recorder exists, so production cost is unchanged. Tests in tests/integration/test_gui_a11y_events.cpp: 1 new case (a 7-segment `clear()` after text adds 1 event and leaves nothing to read), and ordering asserts that the recorded value equals the new value in the 7-segment, knob, LED selector and LED tests. Mutants: the author killed 8 of 8; the reviewer killed all 6 of its intended kills, and 3 passed as expected (1 not over-strict, 2 equivalent). Optional nits, not applied: the LED selector and LED other-thread steps have no value assert; the handler check in `lastValue` is not exercised; some knob steps do not assert that the value moved. Approved by the independent reviewer after 1 round with no should-fix items (no GitHub review). Squash-merged as 083e590. Issue #235 is now in the CLOSED state.
- In progress: #181 pluginval with the GUI in CI (no PR yet); #200 still waits on the owner's ABLETON M22.
- Test totals on main after #237 (083e590), verified from the PR #237 CI run 49226617609 on 171ef35 (all 3 jobs SUCCESS; 171ef35 and 083e590 have the same tree, c20e0f4) and by counting TEST_CASEs in tests/integration: plug-in tests 181 cases (180 + 1 new), dsp ctest 550/550 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed. The DSP job took 14m05s.
- CI on main: the run on 358304e (#234, run 49222975821), in progress at iteration 56: all 3 jobs SUCCESS. The run on 907a186 (#236, run 49225822419): all 3 jobs SUCCESS. The run on 083e590 (#237, run 49228601856) was queued when this was written (pytest SUCCESS; DSP and plug-in jobs queued).
- Issues: #235 now CLOSED. Still open from earlier: #196 (item 3, owner), #200 (owner ABLETON M22), #202, #205.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets. Note: #170 (Global Mono folding the effects, U-OUT-4) needs a hardware check or an owner decision, so it is not taken by an agent.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #170 (hardware check or owner decision), #181, #192-#194, the follow-ups in #205 and #202, and #200 once the owner has run ABLETON M22.

## Iteration 58 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #238: status record for iteration 57 (squash c96ffde). Approved by the review in 1 round; one optional nit (the order of #170 in Next) was not applied.
  - #239 (for #181): pluginval in CI now runs with the editor opened. The plug-in job's pluginval step is now "pluginval (strictness 10, editor opened)" and calls `scripts/validate.sh` without `--skip-gui`; job names are unchanged. validate.sh fails unless pluginval's log shows the editor cold and warm open times, so a run that silently skips the GUI tests cannot pass. A window server probe step was added as a diagnostic; the CI log shows WindowServer and an Aqua session, so the macOS runner has a real GUI session (the old assumption that it had none was wrong). The step costs about +55 s. Local fault injection: the new gate fails on a throwing editor constructor, on `SKIP_GUI_TESTS=1` and on a throwing `NocturnePanel::paint`; the old `--skip-gui` gate passed all three. Not caught by pluginval: a host resize fault and `NocturneEditor::paint` (never called); a nullptr `createEditor()` is not seen by pluginval but is caught by nocturne_plugin_tests. Docs updated: ABLETON.md (M3 stays PARTIAL), DSP_ARCHITECTURE, GUI_DESIGN_SYSTEM and README. Follow-ups filed as #240 (release.yml still headless, step timeout, resize/paint blind spots, grep -qF). Approved by the independent reviewer after 1 round with no should-fix items (no GitHub review). Squash-merged as 5439db5. Issue #181 is now in the CLOSED state.
- In progress: #194 soak equivalence: mailbox drain path (no PR yet); #200 still waits on the owner's ABLETON M22.
- Test totals on main after #239 (5439db5), verified from the PR #239 CI run 49233840468 on 9350747 (all 3 jobs SUCCESS; 9350747 and 5439db5 have the same tree, 3669ddb) and by counting TEST_CASEs in tests/integration: plug-in tests 181 cases (unchanged), dsp ctest 550/550 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed. The DSP job took 14m16s.
- CI on main: the run on 083e590 (#237, run 49228601856), queued at iteration 57: pytest and DSP SUCCESS, but the plug-in job was cancelled because no hosted runner picked it up ("The job was not acquired by Runner of type hosted even after multiple attempts"). That is runner capacity, not a test failure; it was not re-run, so 083e590 is not confirmed green. The run on c96ffde (#238, run 49231257788): all 3 jobs SUCCESS; c96ffde differs from 083e590 only by the docs-only status commit. The run on 5439db5 (#239, run 49236782744) was in progress when this was written (pytest SUCCESS; DSP and plug-in jobs in progress).
- Issues: #181 now CLOSED; #240 opened (pluginval GUI gate follow-ups). Still open from earlier: #170 (hardware check or owner decision), #192, #193, #194, #196 (item 3, owner), #200 (owner ABLETON M22), #202, #205.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets. Note: #170 (Global Mono folding the effects, U-OUT-4) needs a hardware check or an owner decision, so it is not taken by an agent.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #170 (hardware check or owner decision), #194, #240, #192, #193, the follow-ups in #205 and #202, and #200 once the owner has run ABLETON M22.

## Iteration 59 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #241: status record for iteration 58 (squash 369daba). Approved by the review in 1 round with no changes.
  - #242 (for #194): test_soak_equivalence now drains the MIDI parameter mailbox at random block boundaries on both sides (`applyMidiParameterChanges` against `SoakRig::deliverMidi`) and compares the host values bit for bit. Covered: the resync when the host changes a value after delivery, and parameter MIDI plus CC 120/121/123 on random channels (notes, wheels, aftertouch and sustain stay on channel 1). The new JUCE-free `soak::Chain::hostValueAfterWrite` mirrors JUCE 9.0.7: a float normalise/denormalise, twice for Float/Choice and once for Bool, plus the APVTS keep-old `approximatelyEqual` rule; the reviewer checked it line by line against the pinned sources. New test case: the rig is compared with the real APVTS for every parameter. Mutants: the author killed 10 of 11 (one-trip-vs-two is equivalent while all ranges start at 0, checked exhaustively); the reviewer killed 7 of 7. Soak runtime about 0.5 s. Files: tests/integration/test_soak_equivalence.cpp, tools/stress/SoakRig.h, docs/perf/SOAK.md; no src/ change. Behaviour note (INFERRED, inaudible, not filed as a bug): when JUCE keeps the old host value (within FLT_EPSILON relative), the sound keeps the received value. Follow-ups filed as #243 (precision and doc nits, plus a better method for the protected-folder check). Approved by the independent reviewer after 1 round with no should-fix items (no GitHub review). Squash-merged as cec9d3b. Issue #194 is now in the CLOSED state.
- In progress: #240 pluginval GUI gate follow-ups (no PR yet); #200 still waits on the owner's ABLETON M22.
- Test totals on main after #242 (cec9d3b), verified from the PR #242 CI run 49239119544 on 92a8f81 (all 3 jobs SUCCESS; 92a8f81 and cec9d3b have the same tree, b1e60f5) and by counting TEST_CASEs in tests/integration: plug-in tests 182 cases (181 + 1 new), dsp ctest 550/550 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed. The DSP job took 15m30s.
- CI on main: the run on 5439db5 (#239, run 49236782744), in progress at iteration 58: all 3 jobs SUCCESS. The run on 369daba (#241, run 49239082770): all 3 jobs SUCCESS. The run on cec9d3b (#242, run 49241729512) was queued when this was written (pytest SUCCESS; DSP and plug-in jobs queued), so cec9d3b is not yet confirmed green.
- Issues: #194 now CLOSED; #243 opened (soak rig and equivalence test nits). Still open from earlier: #170 (hardware check or owner decision), #192, #193, #196 (item 3, owner), #200 (owner ABLETON M22), #202, #205, #240.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets. Note: #170 (Global Mono folding the effects, U-OUT-4) needs a hardware check or an owner decision, so it is not taken by an agent.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, and any hardware comparison (no hardware data).
- Next: #170 (hardware check or owner decision), #240, #243, #192, #193, the follow-ups in #205 and #202, and #200 once the owner has run ABLETON M22.

## Iteration 60 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #244: status record for iteration 59 (squash d3d52ca). Approved by the review in 1 round with no changes.
  - #245 (for #240): release.yml's pluginval step now opens the editor ("pluginval (strictness 10, editor opened)", the same `scripts/validate.sh` call as ci.yml), plus the same window server probe step. It is documented as not exercised until the first v* tag; a GUI flake there means "Re-run failed jobs", not a re-tag. Both workflows: `timeout-minutes: 10` on the pluginval step and a new "pluginval log (on failure)" step (`if: failure()`, `continue-on-error`, `cat … || true`). validate.sh now uses `grep -qF`; a stub test with canned logs passed 9 cases. The resize test (test_gui_learn_undo_scale.cpp) now sets sizes past the limits: 4000×3000 → 200 %, 500×400 → 75 %, and off-ratio 500×1500 → 75 % with a uniform transform. These kill the author's M5 (clamp removed) and the reviewer's R6 (aspect lost below the limit); no src/ change. The paint blind spot is documented as by design in GUI_DESIGN_SYSTEM.md (the opaque panel covers `NocturneEditor::paint`). Docs updated: ABLETON.md and PACKAGING.md. Protected-folder check: the sorted before/after listings were identical for both the author and the reviewer. One optional nit (paragraph placement in PACKAGING.md) was not applied. Approved by the independent reviewer after 2 rounds (round 1: approve with changes, one docs should-fix; round 2: approve; no GitHub review). Squash-merged as e77ac9c. Issue #240 is now in the CLOSED state.
- In progress: #243 soak rig and equivalence test nits (no PR yet); #200 still waits on the owner's ABLETON M22.
- Test totals on main after #245 (e77ac9c), verified from the PR #245 CI run 49248338252 on db3244f (all 3 jobs SUCCESS; db3244f and e77ac9c have the same tree, 3db4e3a) and by counting TEST_CASEs in tests/integration: plug-in tests 182 cases (unchanged; the new resize checks are inside an existing case), dsp ctest 550/550 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed. The DSP job took 15m05s.
- CI on main: the run on cec9d3b (#242, run 49241729512), queued at iteration 59: all 3 jobs SUCCESS. The run on d3d52ca (#244, run 49245506557): all 3 jobs SUCCESS. The run on e77ac9c (#245, run 49251146214) was in progress when this was written (pytest SUCCESS; DSP job in progress, plug-in job queued), so e77ac9c is not yet confirmed green.
- Issues: #240 now CLOSED. Still open: #170 (hardware check or owner decision), #192, #193, #196 (item 3, owner), #200 (owner ABLETON M22), #202, #205, #243.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets. Note: #170 (Global Mono folding the effects, U-OUT-4) needs a hardware check or an owner decision, so it is not taken by an agent.
- Evidence tags: still no MEASURED data (the editor open times in the pluginval log are a gate, not measurements).
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release (release.yml's new step has not run yet), and any hardware comparison (no hardware data).
- Next: #170 (hardware check or owner decision), #243, #192, #193, the follow-ups in #205 and #202, and #200 once the owner has run ABLETON M22.

## Iteration 61 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #246: status record for iteration 60 (squash df13128). Approved by the review in 1 round; one optional wording nit was not applied.
  - #247 (for #243): SoakRig.h comments now name JUCE 9.0.7, say that skew, symmetricSkew and custom lambdas are not modelled (the rig-vs-APVTS case is the guard), and note the `listenersNeedCalling` first-change exception. The coverage thresholds go from 20/50/20/10 to 100/80/80/50, plus the upper bounds `keptOld <= moved` and `resyncs <= deliveredValues`; the reviewer proved both are structural invariants. keptOld is now counted precisely (978 → 925) via the NaN probe, which must now equal the FLT_MAX probe bit for bit; its floor is raised to 400. INFO prints values with `%.9g` plus hex bits. SOAK.md: channel wording, and only the rig-vs-APVTS case exercises keep-old. PluginProcessor.cpp: comment only (the reviewer proved the object file is byte-identical). .claude/agents/independent-review.md now describes a full recursive sorted listing of the Plug-Ins folder at absolute scratch paths. Mutants: the author killed 4/4, plus R8, R1 and R4 in round 2; the reviewer's N1 and N4 over-count the larger side of a ≤ bound and were accepted. CI: in attempt 1 the DSP job was cancelled for runner capacity ("not acquired by Runner", annotation confirmed); one re-run of the failed job succeeded. Approved by the independent reviewer after 2 rounds (round 1: approve with changes, one should-fix; round 2: approve; no GitHub review). Squash-merged as f4cbd19. Issue #243 is now in the CLOSED state.
- In progress: #192 soak follow-ups: hotter headroom patch, play head in equivalence test, fp-contract pin (no PR yet); #200 still waits on the owner's ABLETON M22.
- Test totals on main after #247 (f4cbd19), verified from the PR #247 CI run 49257777587 on 078c49d (078c49d and f4cbd19 have the same tree, df54b61; DSP job from attempt 2, plug-in and pytest jobs from attempt 1, all SUCCESS) and by counting TEST_CASEs in tests/integration: plug-in tests 182 cases (unchanged; #247 changed thresholds inside existing cases), dsp ctest 550/550 (stress label 10/10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed. The DSP job took 15m00s.
- CI on main: the run on e77ac9c (#245, run 49251146214), in progress at iteration 60: all 3 jobs SUCCESS. The run on df13128 (#246, run 49254482974): DSP and pytest SUCCESS, but the plug-in job was cancelled for runner capacity ("The job was not acquired by Runner of type hosted even after multiple attempts"). That is infrastructure, not a test failure; it was not re-run (docs-only status commit), so df13128 is not confirmed green. The run on f4cbd19 (#247, run 49263511972) was queued when this was written (pytest SUCCESS; DSP and plug-in jobs queued), so f4cbd19 is not yet confirmed green.
- Issues: #243 now CLOSED. Still open: #170 (hardware check or owner decision), #192, #193, #196 (item 3, owner), #200 (owner ABLETON M22), #202, #205.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets; the branch prefix convention (CLAUDE.md says `feature/<issue>-slug`, while PRs use chore/fix/test/ci/feature). Note: #170 (Global Mono folding the effects, U-OUT-4) needs a hardware check or an owner decision, so it is not taken by an agent.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release (release.yml's editor-opened step has not run yet), and any hardware comparison (no hardware data).
- Next: #170 (hardware check or owner decision), #192, #193, the follow-ups in #205 and #202, and #200 once the owner has run ABLETON M22.

## Iteration 62 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #248: status record for iteration 61 (squash 85307c0). Approved by the review in 1 round; two optional nits (about mutant labels) were not applied. CI: in attempt 1 the DSP job was cancelled for runner capacity; one re-run was green.
  - #249 (for #192): soak follow-ups. Hot probe patch: filter envelope at full amount and sustain, HPF resonance at full, a 1 s measurement window. The margin is better on average, not guaranteed: the lowest peak per 150 s run (seeds 11-16) went from 1.15-1.37 to 1.37-1.99, while a 10-min seed-64 run still reached 1.38 (simulated, not MEASURED). New faults pin the 1.0 limit from both sides: `--inject cold` with ctest stress.soak_detects_cold_headroom, and `--inject warm` (one voice, Osc 1 + sub, full distortion; Master Volume peak about 0.92-0.96) with stress.soak_detects_warm_headroom (the `> 0.7f` and `> 0.9f` limit mutants are killed). Equivalence test: a stub AudioPlayHead (tempo incl. out of range, PPQ, play/stop, locates, missing fields, no position, no head) is mirrored in the rig; effect A is held as a tempo-synced delay; both sides are re-prepared at a new sample rate and block size at block 200; blocks 120-199 force a sequencer window. Per-path floors on blocks at a host tempo: arp 10, seq 50, LFO sync 10, synced delay 15; processor and rig stay bit-identical. fp-contract pin: `-ffp-contract=on` on nocturne_dsp (INTERFACE), Apple clang's default, so the objects are byte-identical and no reference values changed; checked by ctest build.fp_contract_pinned, a fixture self-test (build.fp_contract_check_detects_unpinned) and tests/unit/test_fp_contract.cpp. Seed-1 DC window: already holds on main (doc only, docs/perf/SOAK.md). The reviewer found a rig/processor divergence with the sequencer on, broader than the 32nd-note case the author first found and already reachable on main with other seeds; this PR's committed seeds avoid it. It is unexplained (lead: the CC 123 handling difference) and is tracked in new issue #250; until it is resolved, the soak's bit-identity holds only for the committed seeds. Approved by the independent reviewer after 2 rounds (round 1: approve with changes, 3 should-fix items: summed synced-block count hid paths, headroom limit not pinned, a wrong `arp.reset` survival claim; round 2: approve); no GitHub review. CI on 9574117 (run 49279236125): all 3 jobs SUCCESS in attempt 1. Squash-merged as 9909cb3. Issue #192 is now in the CLOSED state.
- In progress: #250 soak equivalence rig/processor divergence with the sequencer on (no PR yet); #200 still waits on the owner's ABLETON M22.
- Test totals on main after #249 (9909cb3), verified from the PR #249 CI run 49279236125 on 9574117 (9574117 and 9909cb3 have the same tree, 4508319; all 3 jobs SUCCESS in attempt 1) and by counting TEST_CASEs in tests/integration: plug-in tests 182 cases (unchanged; #249 extended existing cases), dsp ctest 555/555 (was 550; stress label 12/12, was 10; under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed. The DSP job took 15m33s.
- CI on main: the run on df13128 (#246) had the plug-in job cancelled for runner capacity, as recorded at iteration 61. The run on f4cbd19 (#247, run 49263511972): in attempt 1 DSP and pytest SUCCESS, but the plug-in job was cancelled for runner capacity; one re-run (attempt 2) of the plug-in job was also cancelled for runner capacity ("The job was not acquired by Runner of type hosted even after multiple attempts"), and it was not re-run again. Its tree equals 078c49d, whose PR #247 CI was all green, but f4cbd19 is not confirmed green on main. The run on 85307c0 (#248, run 49272813460): DSP and plug-in jobs both cancelled for runner capacity (same annotation), pytest SUCCESS; docs-only status commit, not re-run, so not confirmed green. The run on 9909cb3 (#249, run 49283793902) was in progress when this was written (pytest SUCCESS; DSP and plug-in jobs in progress), so 9909cb3 is not yet confirmed green. Infrastructure note: macOS arm64 runner capacity cancellations were frequent today (5 cancelled jobs across 3 main runs: 1 on df13128, 2 on f4cbd19, 2 on 85307c0; plus the DSP job in attempt 1 on PR #247 and on PR #248); none were test failures.
- Issues: #192 now CLOSED; #250 opened. Still open: #170 (hardware check or owner decision), #193, #196 (item 3, owner), #200 (owner ABLETON M22), #202, #205, #250.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets; the branch prefix convention (CLAUDE.md says `feature/<issue>-slug`, while PRs use chore/fix/test/ci/feature). Note: #170 (Global Mono folding the effects, U-OUT-4) needs a hardware check or an owner decision, so it is not taken by an agent.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release (release.yml's editor-opened step has not run yet), and any hardware comparison (no hardware data).
- Next: #170 (hardware check or owner decision), #193, the follow-ups in #205 and #202, and #200 once the owner has run ABLETON M22.

## Iteration 63 — 2026-12-14
- Merged in this batch (2 PRs, one at a time, each on current main):
  - #251: status record for iteration 62 (squash 1a2c13b). Approved by the review in 1 round; one optional nit was not applied in that PR: the record called #248's two optional nits "wording nits", but they were about mutant labels. This record corrects that wording in the iteration 62 entry here and in status.json.
  - #252 (for #250): soak rig fix, test-only. Root cause: the soak rig did not lift the sustain pedal at CC 120 (All Sound Off), while the processor has done so since #200/#224, which is the documented behaviour (MIDI_IMPLEMENTATION.md, USER_MANUAL.md, test_plugin_arp.cpp). The rig was wrong; `tools/stress/SoakRig.h` now lifts the pedal at CC 120. No DSP or plug-in behaviour changed. The reviewer confirmed the root cause independently by comparing `NocturneProcessor::handleMidi` with `soak::Chain::handle` message by message; CC 123 (`endNotesAsAllNotesOff` equals the rig's three calls) and the other paths the test exercises were ruled out; MPE member routing/RPN, MIDI learn and chord capture are not modelled by the rig and never produced by the test stream (untested rather than divergent). New default test: CC 120/121/123 with the pedal down, sequencer off and playing, rig vs processor bit for bit plus a behavioural check (paired processor+rig mutants are caught only by the behavioural check). New hidden sweep `[soak-sweep]` (ctest stress.soak_equivalence_sweep): seeds 1-24 x 3 variants (plain, LFO sync off, 32nd-note clock), 72 runs, its own CI step in the plug-in job ("Soak equivalence seed sweep", 26 s in CI run 49291188723, about 15 s locally); with the fix reverted 26 of 72 runs fail; energy floor 0.01 (quietest run 0.027). Committed sections unchanged. Mutants: the reviewer's 6 (fix reverted; rig CC 121 skips `resetChannel`; rig CC 123 calls `allSoundOff`; both keep the pedal at CC 120; both lift it at CC 123; rig CC 120 omits `arp.clearKeys`) all killed. Files: .github/workflows/ci.yml, CMakeLists.txt, docs/perf/SOAK.md, tests/integration/test_soak_equivalence.cpp, tools/stress/SoakRig.h. Independent reviewer: approve with changes, nits only (none blocking); the 4 nits (sweep energy margin, a 5-min step timeout, keep `resyncs <= deliveredValues` in the floor-less branch, a comment on the sequencer-off behavioural check) are tracked in new issue #253; no GitHub review. CI on b5d1755 (run 49291188723): all 3 jobs SUCCESS in attempt 1. Squash-merged as 97ca0f8. Issue #250 is now in the CLOSED state.
- In progress: no soak item (#250 closed); #200 still waits on the owner's ABLETON M22.
- Test totals on main after #252 (97ca0f8), verified from the PR #252 CI run 49291188723 on b5d1755 (b5d1755 and 97ca0f8 have the same tree, 9443eb6; all 3 jobs SUCCESS in attempt 1) and by counting TEST_CASEs in tests/integration: plug-in tests 183 test cases (was 182; +1 default test; 184 TEST_CASEs in tests/integration, of which the `[.][soak-sweep]` sweep is hidden from the default run), dsp ctest 555/555 (unchanged; stress label 12/12 in the dsp-only build; 13 in a release build with the plug-in tests, which adds stress.soak_equivalence_sweep (correction at iteration 64: the 13 comes from the #252 review's local release run and CMakeLists.txt, not from a CI log; CI runs only the dsp-only ctest, which shows 12, and runs the sweep as its own step in the plug-in job); under ASan ctest reports the perf CPU guard as skipped), pytest 168 passed. The DSP job took 16m25s.
- CI on main: the run on 9909cb3 (#249, run 49283793902), in progress at iteration 62: all 3 jobs SUCCESS, the first fully green main run since e77ac9c. The run on 1a2c13b (#251, run 49290603139): all 3 jobs SUCCESS. The run on 97ca0f8 (#252, run 49294915757) was in progress when this was written (pytest SUCCESS; DSP and plug-in jobs in progress), so 97ca0f8 is not yet confirmed green.
- Disk: about 2.7 GB free. C++ builds and tests (local builds, worktrees with submodules) are paused until the owner frees disk space; docs-only work continues.
- Issues: #250 now CLOSED; #253 opened (soak sweep follow-ups from the PR #252 review). Still open: #170 (hardware check or owner decision), #193, #196 (item 3, owner), #200 (owner ABLETON M22), #202, #205, #253.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets; the branch prefix convention (CLAUDE.md says `feature/<issue>-slug`, while PRs use chore/fix/test/ci/feature); free disk space (about 2.7 GB free; C++ work is paused until then). Note: #170 (Global Mono folding the effects, U-OUT-4) needs a hardware check or an owner decision, so it is not taken by an agent.
- Evidence tags: still no MEASURED data.
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release (release.yml's editor-opened step has not run yet), and any hardware comparison (no hardware data).
- Next: #170 (hardware check or owner decision), #193, #253, the follow-ups in #205 and #202, and #200 once the owner has run ABLETON M22.

## Iteration 64 — 2026-12-15
- Merged in this batch (4 PRs, one at a time, each on current main):
  - #254: status record for iteration 63 (squash f76c039). Approved by the review in 1 round with no should-fix findings; its 3 optional nits were not applied there and are handled in this record (see "Nits from #254" below).
  - #258 (#205 items 2 and 7, Refs #205): item 7, the dirty flag: `getStateInformation` → `SequenceStore::get()` collected a recording and dropped the "changed" result, so the timer never told the host; a host that asks for the state without saving (an undo point, a compare) could lose the recording. `SequenceStore` now keeps an unreported flag, set by any collect that changes the saved sequence (including the one inside `get()`), cleared by `takeUnreportedChange()`, dropped by a load; `updateHostDisplay` is still called only from the timer. Trade-off (INFERRED, SEQUENCER.md): after a real save that collected a change, the project shows as modified once more. Item 2: sequence NRPN receive for 169 (Seq Length) and 256-1023 (twelve blocks of 64, note 1, velocity 1, … velocity 6); numbering and ranges DOCUMENTED (MIDI_IMPLEMENTATION §6, OM p.80), value meanings INFERRED under new U-SEQ-6 (length = value + 1, a slot sounds at velocity 1-127, a step with no sounding slot is a rest, data past the length kept, values clamped, CC 96/97 do not step it, ignored while recording). Applied on the audio thread with fixed arrays (no allocation, no lock) and published like a recording (same triple buffer and load epoch). SoakRig mirrors it; the equivalence test injects sequence NRPNs from its own RNG (new floor of 60 per committed section, measured 128 / 135 / 117), the main stream and per-path floors unchanged. No parameters added. Mutants: 19 killed, 0 survived (incl. the reviewer's M3: NRPN 1023 dropped). Independent reviewer: round 1 approve with changes (2 should-fix: cover the `applySequenceNrpn` range check; correct the tie wording), fix round dbf999b checked; reviewer ASan/UBSan 562/562 and TSan with no product-code races (local runs). CI on dbf999b (run 49354527196): all 3 jobs SUCCESS in attempt 1, no capacity cancellations. Squash-merged as 7e76c1d. #205 stays open (items 1, 3, 4, 5, 6).
  - #257 (#202 items 1, 5 and 7, Refs #202): item 1, U-ARP-3: no behaviour change; new test (18 keys with the arp off and Hold on: the newest 16 are kept, the 2 dropped notes are released; switching the arp on arpeggiates all 16), kills mutant N1. Item 5, Random double count: won't-fix, documented (U-ARP-2 UNVERIFIED, so no evidence for merging, and merging would change audible output) and pinned by a test against an independent xorshift32 (60/72/84 come out about 1000/2000/1000). Item 7, HostClock free-run from a sample counter: position = anchor + integer samples since the anchor × tempo, the anchor moving only when free-running starts or the tempo changes. Before the fix (1 h, 137 BPM, 44.1 kHz, sixteenths, simulated, not MEASURED): 4225 of 32880 boundaries one sample off with 1-sample blocks, 155 with 37-sample blocks, 106 with 2048-sample blocks; after: 0 boundaries off at every block size tested, position error under 4e-8 samples. Free-running step timing moves by at most 1 sample against the old code; host-following playback is bit-identical. New tests: 1 h free-run at block sizes 1, 37, 1021, 2048 and varying odd sizes against a long-double reference; `prepare()` at a new sample rate forgets the free-running position (kills review mutant R-A2). Mutants: 10, all killed. Independent reviewer: approve with changes (nits only; it judged item 7 acceptable without owner sign-off), fix round b4f69a8 checked. CI: see "Runner capacity" below; after the rebase onto 7e76c1d, run 49360029123 on 46ffd57 attempt 2 (its one re-run): all 3 jobs SUCCESS. Squash-merged as 2c8c9d3. #202 stays open (items 2, 3, 4, 6).
  - #259 (#193 items 2 and 4, Refs #193): CC 7 and CC 74 are received (DOCUMENTED, OM p.74) as engine state, not parameters, so no new IDs. CC 7 multiplies Master Volume by value / 127 (INFERRED; via `SynthEngine::outputVolume()` at the MasterVolume stage, 20 ms block-rate glide); CC 74 adds value semitones to every voice's LPF cutoff (INFERRED, the MPE Y-axis unit, through the cutoff smoother; 0 adds nothing). Received on every channel (with MPE on, the master channel; on a member channel CC 74 stays the per-note Y axis); CC 121, All Notes Off, All Sound Off and prepare keep both; a MIDI-learned CC 7 / 74 still wins; a `static_assert` keeps both out of `kCcMap`; with nothing received the output is bit-identical (unit test). Item 4: NRPNs 160-163 were already mapped in #57, and Hold has no documented NRPN; NRPN 167 BPM (30-250, DOCUMENTED, no parameter) is used as the clock tempo only for blocks where the host reports none (no play head, or no tempo, as in Standalone), from the next block; a reported host tempo always wins, it is not saved, CC 96/97 do not step it (all INFERRED); CC 3 is not received. SoakRig mirrors CC 7 / 74, the received BPM and `outputVolume()`; new equivalence case (3 seeds × 600 blocks) checks bit-exact output, engine state and clock tempo; main soak stream, seeds and floors untouched. Mutants: 13 by the author, all killed; the reviewer's 11, all killed. Independent reviewer: round 1 approve with changes (1 should-fix: FEATURE_PARITY still listed NRPN 167 as not mapped), fix round 0c74d46 (rebased onto 2c8c9d3) checked. CI: run 49365285443 on 0fc0dcb capacity-cancelled and not re-run; run 49371712030 on 0c74d46: all 3 jobs SUCCESS in attempt 1. Squash-merged as 3738829. #193 stays open (items 1, 3, 5).
- In progress (open PRs, not merged when this was written): #255 (for #253, soak sweep nits; head 5eb54d3, run 49376792787: pytest and DSP SUCCESS, plug-in job cancelled for runner capacity in attempt 1, attempt 2 in progress); #260 (#202 item 3, Arp Beat Sync, appends the new parameter `arp_beat_sync`; run 49376539624 on 3211582 attempt 1: pytest and DSP SUCCESS, plug-in job cancelled for runner capacity, not re-run; head now 35b0c34 (docs commit with review notes), run 49383994215 queued). #200 still waits on the owner's ABLETON M22.
- Test totals on main after #259 (3738829), from the PR #259 CI run 49371712030 on 0c74d46 (0c74d46 and 3738829 have the same tree, e9c9c8c; all 3 jobs SUCCESS in attempt 1) and by counting TEST_CASEs in tests/integration: dsp ctest 576/576 (was 555; the same in the Release and ASan/UBSan passes; stress label 12/12 in that dsp-only build), plug-in tests 193 test cases (was 183; 194 TEST_CASEs in tests/integration, of which the `[.][soak-sweep]` sweep is hidden from the default run and runs as its own CI step: 1 test case, 7705 assertions, 29 s), pytest 168 passed. The DSP job took 16m06s. Per PR in CI: #258 run 49354527196 dsp 564, plug-in 188, pytest 168; #257 run 49360029123 attempt 2 (rebased onto #258) dsp 568, plug-in 188, pytest 168. Local figures (author or reviewer runs, not CI logs): release stress label 13/13 including stress.soak_equivalence_sweep (#257, #258 and #259 PR bodies and review summaries; CI never runs a release ctest, so no CI log shows 13); #259's release unit binary 526 cases; #257 before its rebase dsp 559, plug-in 183; #259 before its rebase dsp 572, and its local trial merge with #255 and #257 dsp 576, plug-in 193, stress 13.
- CI on main: the run on 97ca0f8 (#252, run 49294915757), in progress at iteration 63: all 3 jobs SUCCESS. The run on f76c039 (#254, run 49298907233): all 3 jobs SUCCESS. The runs on 7e76c1d (#258, run 49359981101), 2c8c9d3 (#257, run 49368603537) and 3738829 (#259, run 49376744519): in each, the DSP and plug-in jobs were cancelled for runner capacity ("The job was not acquired by Runner of type hosted even after multiple attempts"), pytest SUCCESS; none was re-run, so none of the three is confirmed green on main. Each has the same tree as its PR head, whose PR CI was all green (dbf999b, 46ffd57, 0c74d46).
- Runner capacity: macOS arm64 capacity cancellations were frequent again (infrastructure, not test failures; every cancelled job carries the "not acquired by Runner" annotation). Since iteration 63, 21 jobs were cancelled: on #255, 8 jobs (b85946f attempt 1 DSP and plug-in; 919390c attempt 1 DSP and plug-in, attempt 2 DSP; ac6779e attempts 1 and 2 plug-in; 5eb54d3 attempt 1 plug-in); on #257, 4 (cbd2eb8 attempt 1 DSP; b4f69a8 attempts 1 and 2 DSP; 46ffd57 attempt 1 DSP); on #259, 2 (0fc0dcb attempt 1 DSP and plug-in); on #260, 1 (3211582 attempt 1 plug-in); on main, 6 (2 in each of the 3 runs above). Each run was re-run at most once, per the rule; a PR got a fresh run only from a new push or rebase. Every merge happened only after a fully green run (#258 on dbf999b attempt 1, #257 on 46ffd57 attempt 2, #259 on 0c74d46 attempt 1).
- Disk: about 16 GB free on the data volume when this was written (about 2.7 GB at iteration 63), so the C++ pause is over; #257, #258 and #259 ran their builds and tests locally.
- Nits from #254: (1) the "13 in a release build" stress figure came from the #252 review's local release run and CMakeLists.txt, not from a CI log; corrected in place in the iteration 63 entry and in status.json, and this record marks every local figure as local. (2) status.json `next` lacked #253; `next` now lists every open follow-up, #253 included. (3) The open-issue list leaves out #19, #25, #63 and #70-#72 by convention: they are long-running tracking issues (hardware calibration #19, #70-#72; NOC-DSP-ENV-002 #25 blocked on hardware; NOC-PERF-001 #63) and are covered by status.json `in_progress` and the owner-only list; this is now stated explicitly.
- Issues: none closed (#258, #257 and #259 use Refs). Opened: #256 (from the PR #255 review: the sweep's post-re-prepare half can be silent) and #261 (from the PR #260 review: the soak deliveries floor of 80 is close to its measured minimum after `arp_beat_sync` is appended, 112 / 114 / 86, about 7 % headroom; options need an owner decision on the threshold). Still open: #170 (hardware check or owner decision), #193 (items 1, 3, 5 left), #196 (item 3, owner), #200 (owner ABLETON M22), #202 (items 2, 3, 4, 6 left; item 3 is in #260), #205 (items 1, 3, 4, 5, 6 left), #253 (#255 not merged), #256, #261. By convention this list leaves out the long-running tracking issues #19, #25, #63 and #70-#72, which are also open.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); hardware calibration #19 and #70-#72; the #170 decision (Global Mono folding the effects, U-OUT-4; hardware check or owner decision, so it is not taken by an agent); #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets; the branch prefix convention (CLAUDE.md says `feature/<issue>-slug`, while PRs use chore/fix/test/ci/feature); the #261 threshold decision (lower the deliveries floor, or re-measure on each appended parameter; option 2, a soak stream independent of the parameter count, changes no threshold and could be done without the owner).
- Evidence tags: still no MEASURED data (the #257 drift figures are simulated).
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release (release.yml's editor-opened step has not run yet), and any hardware comparison (no hardware data).
- Next: #253 (merge #255 once a run is fully green), #202 item 3 (merge #260 once green), #256, #261 (owner decision, or option 2), #170 (hardware check or owner decision), the remaining items of #193 (1, 3, 5), #205 (1, 3, 4, 5, 6) and #202 (2, 4, 6), and #200 once the owner has run ABLETON M22.

## Iteration 65 — 2026-12-15
- Merged in this batch (9 PRs, one at a time, each on current main; listed in merge order from `gh pr view --json mergedAt`, so #262 comes after #264). For every PR the merged head and its squash commit have the same tree (checked with `git rev-parse <sha>^{tree}`):
  - #255 (Closes #253; #253 is CLOSED, closed by #255): soak seed sweep nits from the #252 review, test/CI/docs only, `src/` untouched, committed sections unchanged. N1: each sweep run must be audible (block peak above 1e-4) in at least 20 of its 400 blocks (fewest measured 69), energy backstop lowered from 0.01 to 0.001 (quietest 0.027); N2: the sweep CI step has `timeout-minutes: 5`; N3: the floor-less branch keeps `CHECK (resyncs <= deliveredValues)`; N4: a comment on why the CC 120/121/123 behavioural check runs only with the sequencer off; each variant's output hash (FNV-1a) must differ from the plain run's, with a 16th-note fallback for the Clock Value variant (seed 10 only at the time; fails if more than 3 seeds fall back). Known limit recorded at the time: 4 of 72 runs had no audible block after the re-prepare (tracked in #256). Mutants: the author's 6, all killed. Review: round 1 (independent reviewer, findings addressed in b85946f), round 2 on b85946f APPROVE; then an author docs-only commit (919390c, SOAK.md names #256). CI: green on 5eb54d3 (rebased onto 3738829), run 49376792787 attempt 2 (its one re-run; attempt 1 had the plug-in job capacity-cancelled, counted at iteration 64). Squash-merged as bc0d054.
  - #260 (Refs #202, item 3): Arp Beat Sync (OM p.39, DOCUMENTED as a global on/off; the grid, the default off and the "before" behaviour INFERRED under new U-ARP-4). Off is bit-identical to main; on, with the host stopped, a new chord, relatch or switch-on waits for the next step of the clock's own grid; following the host nothing changes (tested). New parameter `arp_beat_sync` appended at index 103 (count 104), Globals section, the 100 factory presets gain one line each. The new parameter shifted the soak random streams (deliveries minimum 86 against the floor of 80, tracked in #261); no floor changed. Mutants: the author's 9, all killed; the reviewer's 5 plus 3 of the author's, all killed. Review: round 1 on 3211582 APPROVE with changes (2 should-fix: rebase over the FEATURE_PARITY conflict with #259; the soak deliveries margin, noted in SOAK.md and tracked in #261; 2 nits); fix round 35b0c34 checked by the orchestrator. CI: green on 4c334db (rebased onto bc0d054), run 49386586502 attempt 2 (attempt 1 had the DSP and plug-in jobs capacity-cancelled). Squash-merged as 8756709. #202 item 3 done.
  - #263 (Refs #205, items 1 and 3): item 3, MIDI Start / Continue / Stop and NRPN 1088 set Play (`seq_on`) (DOCUMENTED OM p.14/15/43/81; behaviour INFERRED): the host transport wins and the messages never move the clock; free-running, Start restarts step 1 at the message's sample; Continue never restarts (Nocturne keeps no stopped position). JUCE's VST3 wrapper delivers no system real-time messages, so the VST3 build never sees Start / Continue / Stop (AU, when the host forwards them, and Standalone do); NRPN 1088 works in all formats. Item 1, Seq Mode / Seq Play Mode (NRPN 170/171): not implemented, "won't do yet": the manual prints only names and 0-1 ranges, U-SEQ-5 stays UNVERIFIED; 170/171 are received and change nothing. New soak equivalence case (seeds 41-43); the main soak stream is unchanged. Mutants: the author's 8 plus a one-sample-offset mutant in the fix round, all killed; the reviewer's 10, all killed (M1, M6 and T2 only by the soak case, by design). Review: APPROVE with changes, no blockers (ASan/UBSan clean, a custom TSan build of the plug-in tests 0 warnings); fix round c4e187f (rebased onto 8756709; VST3 caveat in USER_MANUAL / SEQUENCER / FEATURE_PARITY, sample-accurate plug-in test). CI: run 49390237309 on 6f90cfa capacity-cancelled (DSP and plug-in), not re-run; green on c4e187f, run 49400132825 attempt 2 (attempt 1 had the DSP job capacity-cancelled). Squash-merged as 1a7693e. #205 item 3 done.
  - #264 (Closes #256; #256 is CLOSED, closed by #264): the sweep's post-re-prepare half is made audible on purpose (sweep only, `Variant::Window`): blocks 200-279 are a second forced window (head playing at 250 BPM, located to the next whole beat at block 200, patch held audible, no random numbers drawn); plain and Clock Value variants play the sequencer, the LFO-sync-off variant plays the arpeggiator (key 60 at block 200). New per-half floor: at least 4 audible blocks before and from block 200 (measured minima 9 / 9). Committed sections byte-identical. Mutants (sweep runs failing of 72): output zeroed from block 200 72 (was 5 without the window), rig skips `seq.reset()` 29, rig skips `arp.reset()` 7 (was 1), silent from block 280 only 3 (known limit). Review: round 1 APPROVE with changes (1 should-fix: with the sequencer window in every variant the arpeggiator never ran in blocks 200-279); rework 91a404c (arpeggiator window for the LFO-sync-off variant), checked by the orchestrator. CI: run 49391415485 on dd7306c had the DSP job capacity-cancelled, not re-run; green on e6383ed (rebased onto 1a7693e), run 49406409438 attempt 2 (attempt 1 had the DSP job capacity-cancelled). Squash-merged as c3450b4.
  - #262: status record for iteration 64 (squash 0043531). Approved by the independent reviewer (the review summary names no fix round); its 2 optional nits were not applied (the PR comments do not say what they were). It was written before #255, #260, #263 and #264 merged, so it lists them as open; this record covers them. CI: runs on ddf94b5 (49396040695: DSP capacity-cancelled in attempts 1 and 2) and 09a5bd5 (49406400019: DSP and plug-in capacity-cancelled in attempts 1 and 2) not re-run further; green on 66b1c5e (rebased onto c3450b4), run 49417941706 attempt 1.
  - #265 (Closes #261, option 2; #261 is CLOSED, closed by #265): the soak streams' parameter domain is frozen. `soak::kStreamParamCount = 104` (`tools/stress/SoakRig.h`): the main random stream draws parameter indices, initial values and CC / NRPN rows only below it; parameters appended later get their writes (initial value, host writes, CCs / NRPNs, the #194 resync) from a separately seeded side stream, still compared bit for bit, and are kept out of the per-path counts. Guards: `static_assert (kParamCount >= kStreamParamCount)` and `STATIC_REQUIRE (kStreamParamCount == 104)`. No floor or threshold changed; raising the constant means re-measuring the floors (owner's call). Main vs branch identity: committed sections, the #263 case, all 72 sweep runs and the `nocturne_soak` JSON (timing fields aside) identical. Mutants: the author's 8 (M1-M7, with M3a/M3b), all killed except M3b, which is identical today (104 == 104) and is killed once a parameter is appended (compile error, and on the BPM branch seed 12 fails LFO sync); the reviewer's 4 plus 3 of the author's, all killed. Review: APPROVE with changes, no blockers; fix round aed4a6c, 81409db (side MIDI on channels 2-16 in the standalone soak, SOAK.md wording on output-based checks, side #194 resyncs, renames), checked by the orchestrator. CI: green on c321584 (update-branch onto 0043531), run 49423157065 attempt 2 (attempt 1 had the DSP job capacity-cancelled). Squash-merged as f1de1da.
  - #266 (Refs #205, item 7): tests and docs only, no source change. Finding: no bug on main (#258 already fixed the behaviour). New `[plugin][seq][record][dirty]` tests with an `AnyChangeListener`: repeated saves with nothing new write identical bytes and send 0 notifications and 0 parameter changes (reviewer mutant P5); a save that collects a recording keeps it, and the host is told once, by the next timer tick. SEQUENCER.md states that `getStateInformation` never notifies the host. Mutants: the author's 6, all killed (M2 and M5 only by the new tests); the reviewer's 11, all killed (6 only by the new tests). Review: APPROVE, no should-fix findings, TSan on the `[dirty]` and `[seq]` tests 0 warnings; 2 optional nits not applied (SEQUENCER.md:63 run-on sentence; a sanity check in the identical-take section). CI: run 49423167684 on 94bbeb5 had the plug-in job capacity-cancelled in attempts 1 and 2, not re-run again; green on 119d710 (rebased onto f1de1da), run 49431527822 attempt 2 (attempt 1 had the plug-in job capacity-cancelled). Squash-merged as 37c43a9. #205 item 7 done (#258 + #266).
  - #268 (Refs #193, items 1 and 3): item 3, the MIDI Channel (All, 1-16) and Param Rcv (Off / CC / NRPN / CC + NRPN) globals (OM p.13-14), in the editor's background menu and a new `MIDI` session element; not parameters (no appended IDs, preset loads leave them alone, the soak streams and `kStreamParamCount` untouched); defaults All and CC + NRPN, Nocturne's behaviour before (keeping All is INFERRED; the hardware default is UNVERIFIED, new U-MIDI-3). A set channel filters every channel message with MPE off; any change of the effective input filter acts as CC 123 + CC 121; Param Rcv gates the parameter CCs and every NRPN. Item 1, Param Xmit: deferred, because Nocturne declares no MIDI output (`NEEDS_MIDI_OUTPUT` FALSE) and enabling one should be a single decision with the arp/seq note output and an owner host check; moved to new issue #269; the intended rules are in MIDI_IMPLEMENTATION §10. Mutants: first round 10 (9 killed, 1 equivalent); review round 11 of 11 killed (the 5 reviewer survivors A2, R1-R4 now killed). Review: approve with changes (one bug: switching MPE off with a set channel left the pedal and bend stuck; test gaps); fixed in f26ea84, delta checked by the orchestrator. CI: no capacity cancellations; run 49435223111 on 6a5bf31 green in attempt 1; green on f26ea84, run 49444290603 attempt 1. Squash-merged as fa2da96. #193 item 3 done; item 1 deferred to #269.
  - #267 (Refs #202 item 2, Refs #205 item 6): `bpm` parameter appended at index 104 (30-250, default 120, automatable, saved as a program value, INFERRED under U-CLK-1; the 100 factory presets gain `bpm 120`); a tempo the host reports wins, otherwise the clock runs at `bpm` (default 120 = the old free-run tempo, so sessions without a host tempo play bit-identically); NRPN 167 is now a `kNrpnMap` row (a saved parameter, no longer a transient received tempo as in #259); Tap Tempo (`dsp::TapTempo`: 4 taps, mean of the last 3 intervals, 2 s timeout, rounded and clamped) and a `TapTempoButton` beside BPM in a new Clock panel section (row 6: Chord · Clock · Globals · Master). `bpm` sits above `soak::kStreamParamCount` (104, unchanged), so the main soak stream is unchanged and the side stream drives it; no floor changed. Behaviour change: a host that loses its tempo now falls back to `bpm`, not to the last host tempo. Tap LED flashing is not modelled. Mutants: the author's M1-M12, all killed; the review counted 14 killed (4 of the author's re-run plus the reviewer's 10). Review: approve with should-fixes, no blockers; fix round eea5981 → 27ac7cc (TapTempo.h header sentence paraphrased, 0 7-gram hits against the manual; "saved with the program" tagged INFERRED; comments), rebased onto fa2da96. CI: run 49433702650 on 69b985d had the DSP and plug-in jobs capacity-cancelled, not re-run; run 49441593737 on eea5981 attempt 1 had the plug-in job capacity-cancelled, attempt 2 green (earlier head); green on 27ac7cc, run 49447288778 attempt 1. Squash-merged as 63cbd4f. #202 item 2 and #205 item 6 done.
- In progress: no PR was open when this was written. A worker is implementing #202 item 6 and #205 item 5 in the concept panel. #269 waits on an owner host check. #200 still waits on the owner's ABLETON M22.
- Test totals on main after #267 (63cbd4f), from the PR #267 CI run 49447288778 attempt 1 on 27ac7cc (27ac7cc and 63cbd4f have the same tree, e159ad3; all 3 jobs SUCCESS) and by counting TEST_CASEs in tests/integration: dsp ctest 598/598 (was 576; the same in the Release and ASan/UBSan passes; stress label 12/12 in that dsp-only build; under ASan ctest reports the perf CPU guard as skipped), plug-in tests 220 test cases, 506397 assertions (was 193; 221 TEST_CASEs in tests/integration, of which the `[.][soak-sweep]` sweep is hidden from the default run and runs as its own CI step: 1 test case, 8186 assertions, about 23 s), pytest 168 passed. The main push run on 63cbd4f (run 49450203901) is also all green in attempt 1, so these totals are confirmed on main itself. The DSP job took 20m25s. Per PR in CI (dsp ctest / plug-in test cases / pytest): #255 run 49376792787 attempt 2: 576 / 193 / 168; #260 run 49386586502 attempt 2: 582 / 194 / 168; #263 run 49400132825 attempt 2: 588 / 200 / 168; #264 run 49406409438 attempt 2: 588 / 200 / 168; #262 run 49417941706 attempt 1: 588 / 200 / 168; #265 run 49423157065 attempt 2: 588 / 201 / 168; #266 run 49431527822 attempt 2: 588 / 203 / 168; #268 run 49444290603 attempt 1: 590 / 217 / 168; #267: 598 / 220 / 168. Local figures (author or reviewer runs, not CI logs): release stress label 13/13 including stress.soak_equivalence_sweep (#255, #260, #263-#267; #268 reports release ctest 808/808 including the stress label; #262 is docs-only); #266's PR body says 202 plug-in test cases locally (CI shows 203); #268's release ctest 808/808 and #267's plug-in ctest 805/805 are ctest counts on a release build, not Catch2 test-case counts.
- CI on main (push runs since 3738829): bc0d054 (#255, run 49386522220), c3450b4 (#264, run 49417919319), f1de1da (#265, run 49431511074), 37c43a9 (#266, run 49437164589) and fa2da96 (#268, run 49446543963) and 63cbd4f (#267, run 49450203901): all 3 jobs SUCCESS in attempt 1. 8756709 (#260, run 49395987460): plug-in job cancelled for runner capacity, DSP and pytest SUCCESS; 1a7693e (#263, run 49406355827): DSP job cancelled for runner capacity, plug-in and pytest SUCCESS; 0043531 (#262, docs-only, run 49423125569): DSP job cancelled for runner capacity, plug-in and pytest SUCCESS; none of the three was re-run, so none is confirmed green on main (each has the same tree as its all-green PR head: 4c334db, c4e187f, 66b1c5e). The iteration 64 main runs on 7e76c1d, 2c8c9d3 and 3738829 are still at attempt 1, not re-run, so still not confirmed green.
- Runner capacity: macOS arm64 capacity cancellations stayed frequent (infrastructure, not test failures; every job counted here carries the "The job was not acquired by Runner of type hosted even after multiple attempts" annotation). Since iteration 64, 25 jobs were cancelled for capacity: on #260, 2 (4c334db attempt 1 DSP and plug-in); on #262, 8 (66d2eba attempt 1 DSP and plug-in; ddf94b5 attempts 1 and 2 DSP; 09a5bd5 attempts 1 and 2 DSP and plug-in); on #263, 3 (6f90cfa attempt 1 DSP and plug-in; c4e187f attempt 1 DSP); on #264, 2 (dd7306c attempt 1 DSP; e6383ed attempt 1 DSP); on #265, 1 (c321584 attempt 1 DSP); on #266, 3 (94bbeb5 attempts 1 and 2 plug-in; 119d710 attempt 1 plug-in); on #267, 3 (69b985d attempt 1 DSP and plug-in; eea5981 attempt 1 plug-in); on main, 3 (one job in each of the 3 runs above); #255 and #268, none new. Not counted: runs cancelled by the workflow's concurrency group when a newer push or update arrived ("Canceling since a higher priority waiting request ... exists"): 35b0c34 (#260), 01a1093 and 66d2eba attempt 2 (#262), 91a404c (#264), cdd1884 and 81409db (#265), 5002208 (#266). Each run was re-run at most once; every merge happened only after a fully green run on the merged head.
- Disk: about 10 GB free on the data volume when this was written (`df -h`; about 16 GB at iteration 64). C++ work continues.
- Issues: closed #253 (by #255), #256 (by #264), #261 (by #265, option 2, so the #261 owner threshold decision is no longer needed). Opened: #269 (plug-in MIDI output: #193 item 1 Param Xmit, #202 item 4 arp MIDI note output, #205 item 4 sequencer note output; needs an owner host check of MIDI-out routing in at least one AU and one VST3 host, then implement with tests or document as won't-do). Item state: #193: 2 and 4 done (#259), 3 done (#268), 1 deferred to #269, 5 (hardware checks of the UNVERIFIED value orders: LFO shape, effect type, Stereo/Mono) needs hardware data. #202: 1, 5, 7 done (#257), 3 done (#260), 2 done (#267), 4 in #269, 6 (arp/clock section in the concept panel layout, #54) in progress. #205: 2 done (#258), 3 done (#263), 7 done (#258 + #266), 6 done (#267; Tap LED flashing not modelled), 1 documented as not implemented in #263 (won't do yet, U-SEQ-5 UNVERIFIED; #266's body still lists it as open), 4 in #269, 5 (step display and editor, #54) in progress. Still open: #170 (hardware check or owner decision), #193, #196 (item 3, owner), #200 (owner ABLETON M22), #202, #205, #269. By convention this list leaves out the long-running tracking issues #19, #25, #63 and #70-#72, which are also open.
- Owner / hardware only: the Ableton checks M1-M23 in docs/validation/ABLETON.md (M22 is also what #200 waits on; M23 is MPE); the #269 host check of plug-in MIDI-out routing (AU and VST3 hosts); hardware calibration #19 and #70-#72; #193 item 5 (hardware value orders); the #170 decision (Global Mono folding the effects, U-OUT-4; hardware check or owner decision, so it is not taken by an agent); #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets; the branch prefix convention (CLAUDE.md says `feature/<issue>-slug`, while PRs use chore/fix/test/ci/feature/docs branches); raising `soak::kStreamParamCount` (it means re-measuring the soak floors, the owner's call per #265).
- Evidence tags: still no MEASURED data (the #255 and #264 sweep figures are local soak measurements of the model, not hardware data).
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release (release.yml's editor-opened step has not run yet), any hardware comparison (no hardware data), whether hosts deliver MIDI Start / Stop to the AU build (#263), and whether hosts route an instrument's MIDI output (#269).
- Next: #202 item 6 and #205 item 5 (a worker is implementing them in the concept panel); #269 once the owner has run the host check; #205 item 1 (Seq Mode / Play Mode, needs evidence for U-SEQ-5); #193 item 5 (hardware data); #170 (hardware check or owner decision); and #200 once the owner has run ABLETON M22.

## Iteration 66 — 2026-12-15
- Merged (1 PR, on current main; the merged head and its squash commit have the same tree, f7f797f, checked with `git rev-parse <sha>^{tree}`):
  - #271 (Refs #202 item 6, Refs #205 item 5; closes neither, both have other items open): concept panel row 4 is now Clock (BPM, Value, Tap) · Arpeggiator (On, Mode, Octaves, Hold, Beat Sync) · Sequencer (Play, Record, Rest/Tie, Back, then the new step editor), the order of the hardware's sections (OM p.38, DOCUMENTED); Value moved from Arpeggiator to Clock, Beat Sync from Globals to Arpeggiator (a layout decision, INFERRED); rows 5 and 6 re-flowed (Aftertouch · Chord · Vintage; Effects · Globals · Master); editor size, parameters and the matrix unchanged. New 64-cell step editor (`src/gui/StepEditor.{h,cpp}`, 4 rows of 16): note names, chord dots, rests, ties, steps past the length, the playing step; click, double-click, wheel, keys and a step menu; editing rules in the JUCE-free `src/dsp/sequencing/SequenceEdit.h`, all INFERRED under new U-SEQ-7; edits refused during step entry; the edited sequence is the saved sequence; one keyboard focus stop with list / listItem accessibility. Review: three rounds, each by an independent reviewer agent in its own worktree.
    - Round 1 (head 6ec10f6), changes requested. S1, a lost update: panel edits went to the audio thread as whole-sequence loads, so NRPN step and length writes made in between were lost (1541 of 2000 trials in the TSan harness); also S2 (docs), S3 (wheel and trackpad), N1-N6. Fix: a per-step edit-number merge. `SequenceStore::edit` posts a `SeqEditSlot` (no new epoch), `Sequencer::applyEdit` overwrites only the steps and length not yet applied, publishes carry an ack, and `collect` keeps the saved value for steps edited after the ack.
    - Round 2 (head 407d420), approve once two should-fixes are in. SF-A: an edit based on an old length could cut down a length that NRPN 169 had just raised; fixed with `SeqLengthEdit` ("at least n" for edits past the end, "set n" for End Sequence Here / L). SF-B: the edit-before-load read order had no test (mutant R2 survived); the paired read moved into `SequenceStore::deliver (seq, sink, between)` with `between` as a test seam, and `receive()` and `takeEdit()` were removed. Nits 1, 3 and 4 also fixed.
    - Round 3 (head 3cc419f): approve.
    - Mutants: the worker's 64, 62 killed; #4 (the step display ignores Play) is equivalent; #61 (`editSequence` drops the length rule) cannot be reached by a single-threaded plug-in test (NRPN changes are published at the end of the block and `editSequence` collects first) and is covered at the store level and by TSan race3, which the reviewer accepted. The reviewer's: 26 in round 2 and 4 in round 3, all killed or explained (R2 with the seam before both reads cannot be caught by a seam test; the read order is documented in the code and covered by race3).
    - TSan on 3cc419f (clang `-fsanitize=thread`), no reports: race3 3000 trials, 0 lost, 0 diverged; race2 2000 trials, 0 lost; len.cpp length 16 on both sides.
    - CI: run 49474710417 on 407d420 had the plug-in job fail in attempt 1 (the #272 abort below), all jobs green on its one re-run (attempt 2); green on 3cc419f, run 49493172778 attempt 1, no re-runs. Squash-merged as 0af1dac. #202 item 6 and #205 item 5 done.
- #205 item 1 (Seq Mode / Seq Play Mode, NRPN 170/171, U-SEQ-5), re-evaluated against the manual on 2026-12-15: won't do without hardware evidence. DOCUMENTED: the NRPN table gives only the names and a 0-1 range. UNSUPPORTED: no behaviour is described anywhere in the manual. The current receive-and-ignore behaviour is pinned by tests/unit/test_midi_param_map.cpp and tests/integration/test_plugin_seq.cpp. Unblock: an NRPN capture from real hardware. Recorded on #205 as an issue comment; no code or doc change was needed.
- In progress: no PR was open when this was written. #269 waits on an owner host check. #200 still waits on the owner's ABLETON M22.
- Test totals on main after #271 (0af1dac), from the PR #271 CI run 49493172778 attempt 1 on 3cc419f (same tree as 0af1dac; all 3 jobs SUCCESS): dsp ctest 615/615 (was 598; the same in the Release and ASan/UBSan passes), plug-in tests 237 test cases, 509961 assertions (was 220; the hidden `[.][soak-sweep]` step: 1 test case, 8186 assertions), pytest 168 passed. The DSP job took 14m33s. Local figures from the #271 runs (not CI logs): release ctest 853/853, stress label 13/13 including stress.soak_equivalence_sweep, ASan 611/611 (round 2), `nocturne_unit_tests` 565 test cases. The soak equivalence sweep does not cover panel edits, because the soak rig makes none.
- CI on main: cea6aff (#270, docs-only, run 49456132358): plug-in job failed in attempt 1 (the #272 abort), all 3 jobs SUCCESS on its one re-run (attempt 2). 0af1dac (#271, run 49496167568): in progress when this was written.
- #272 opened (CI: pluginval "Editor Automation" aborts with an `AppleParavirtCommandBuffer` assertion in the macOS VM's paravirtual GPU driver, at the very start of that test). Seen on main cea6aff (run 49456132358) and on PR #271 head 407d420 (run 49474710417), both attempt 1, on the same runner image (macos-15-arm64 20261207.0585.1) as the passing 63cbd4f run; identical code both passed and crashed, so it is read as nondeterministic (INFERRED). Each run was re-run once after the investigation, and both passed on attempt 2; #271's final head 3cc419f passed on attempt 1 (run 49493172778). The issue stays open to record further occurrences. Policy: at most one re-run per run, after investigation.
- Runner capacity: no capacity-cancelled jobs since iteration 65 (#271's runs: 623fd7a attempt 1 green, 407d420 green in attempt 2 after the #272 abort, 3cc419f attempt 1 green).
- Disk: about 13 GB free on the data volume when this was written (`df -h`; about 10 GB at iteration 65).
- Issues: opened #272. Item state: #202: 6 done (#271); 4 in #269; the rest done. #205: 5 done (#271); 1 won't do without hardware evidence (above); 4 in #269; the rest done. Still open: #170, #193, #196, #200, #202, #205, #269, #272. By convention this list leaves out the long-running tracking issues #19, #25, #63 and #70-#72, which are also open.
- Owner / hardware only (unchanged, plus one): the Ableton checks M1-M23 in docs/validation/ABLETON.md; the #269 host check of plug-in MIDI-out routing; hardware calibration #19 and #70-#72; the #170 decision; #193 item 5 (hardware value orders); #196 item 3 (real-release run); human audition of the 100 UNVERIFIED factory presets; the branch prefix convention; raising `soak::kStreamParamCount` (owner's call per #265); new: an NRPN 170/171 capture from real hardware (#205 item 1).
- Evidence tags: still no MEASURED data. #271's panel layout and step editing rules are INFERRED (U-SEQ-7).
- Not verified: listening, auval, Ableton Live loading, M1 CPU, a real GitHub release, any hardware comparison, whether hosts deliver MIDI Start / Stop to the AU build (#263), whether hosts route an instrument's MIDI output (#269), and the cause of the #272 GPU-driver abort.
- Next: #269 once the owner has run the host check; #272 (record further occurrences); #193 item 5 (hardware data); #205 item 1 (only with an NRPN 170/171 capture from hardware); #170 (hardware check or owner decision); and #200 once the owner has run ABLETON M22.
