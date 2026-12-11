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
