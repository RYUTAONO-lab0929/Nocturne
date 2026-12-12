# Nocturne — instructions for Claude

Read **docs/MASTER_PLAN.md** (the full directive) and **.claude/loop.md** (per-iteration procedure) before working.
Live state: `project/status.json`, `project/progress.md`, `project/blockers.md`, GitHub issues/PRs.

## Build & test
```bash
git submodule update --init --depth 1          # JUCE 9.0.7, Catch2 v3.9.1
cmake --preset dsp-only && cmake --build --preset dsp-only && ctest --preset dsp-only   # fast, no JUCE
cmake --preset release && cmake --build --preset release                               # VST3 + AU + Standalone
cmake --preset asan && cmake --build --preset asan && ctest --preset asan              # sanitizers
./scripts/validate.sh                                                                  # pluginval strictness 10
```

## Hard rules (summary — MASTER_PLAN wins)
- `src/dsp/` stays JUCE-free and allocation-free on the audio path.
- Parameter IDs in `src/plugin/Parameters.h` are permanent. Never rename/reuse. Hint 1 = everything before the first tagged release; bump the hint for parameters added after it.
- Every feature needs a test that can fail. Never weaken a test to make it pass.
- Tag claims DOCUMENTED / MEASURED / INFERRED / UNVERIFIED / UNSUPPORTED. No MEASURED data exists yet.
- Never copy Sequential manual text, images, presets or firmware. Summaries + page refs only.
- Licence: AGPL-3.0-only (owner decision 2026-12-12). New dependencies must be AGPLv3-compatible; do not change the licence.
- Conventional Commits; branches `feature/<issue>-slug`; never merge with red CI.
