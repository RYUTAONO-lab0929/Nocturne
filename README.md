# Nocturne

An original software synthesizer — six-voice, analog-style, piano black and gold — designed through a clean-room study of the Sequential Prophet-6's architecture and playability.

> **Status: early development, no tagged release yet (version 0.1.0).** A playable 6-voice VST3/AU/Standalone builds and passes pluginval strictness 10, with baseline DSP models for the oscillators, filters, envelopes, Poly Mod, LFO, aftertouch, glide, unison and chord memory, Slop/Vintage, distortion and all 13 effect types. The documented parameter CCs and NRPNs are received (receive only; no MIDI out yet). Not done yet: arpeggiator, sequencer, preset browser and factory presets, MIDI transmit, MIDI learn, MPE, and the final panel layout. Prophet-6 sound fidelity is **not** claimed; no hardware measurements exist yet. See [`docs/specs/FEATURE_PARITY.md`](docs/specs/FEATURE_PARITY.md) and `project/progress.md`.

Nocturne is not affiliated with or endorsed by Sequential LLC. "Prophet-6" is used only to describe the reference instrument studied. Sequential, Prophet-6 and related names are trademarks of their owners; no manufacturer code, images, presets, firmware or manual text are included.

## Formats and platform
macOS on Apple silicon (**arm64 only**), macOS 12 or newer: **VST3** (the priority format), **AU** and a **Standalone** app, all from one build. Windows, Linux and other ports are later goals.

## Install, update, uninstall
From a source checkout (your user account only, no sudo):
```bash
./scripts/build.sh release
./scripts/install.sh      # VST3 + AU into ~/Library/Audio/Plug-Ins, app into ~/Applications
./scripts/update.sh --from-source   # fetch main, build, install (release mode needs a published release)
./scripts/uninstall.sh    # removes them again (kept in a backup folder, presets untouched)
```
The previous version is kept in `~/Library/Application Support/Nocturne/backups/` (newest 3), and a failed install restores it. Local builds are ad-hoc signed, not notarized: they run on the Mac that built them. No GitHub release has been published yet, so today only `./scripts/update.sh --from-source` works. Once releases exist, `./scripts/update.sh` installs the latest one after checking its SHA-256 checksums and arm64 architecture (`--version X.Y.Z` for another one); see [Updating](docs/release/PACKAGING.md#updating).

Release zips (arm64 VST3/AU/Standalone, SHA256SUMS, build report, SBOM; ad-hoc signed, not notarized): `./scripts/package.sh`, see [docs/release/PACKAGING.md](docs/release/PACKAGING.md). A downloaded zip's `README.txt` explains how to install it and how to get past the "unverified developer" warning for that one bundle; never turn Gatekeeper off.

## Build from source (macOS, Apple Silicon)
Needs Xcode Command Line Tools, CMake and Ninja (`./scripts/bootstrap.sh` checks them and fetches the pinned JUCE 9.0.7 and Catch2 v3.9.1; `./scripts/doctor.sh` reports the environment).
```bash
git clone --recurse-submodules https://github.com/RYUTAONO-lab0929/Nocturne.git
cd Nocturne
cmake --preset release && cmake --build --preset release
# plug-ins: build/release/Nocturne_artefacts/Release/{VST3,AU,Standalone}
cmake --preset dsp-only && cmake --build --preset dsp-only && ctest --preset dsp-only
```

## Testing
```bash
./scripts/test.sh            # JUCE-free unit + audio regression tests + CPU guard (dsp-only)
./scripts/test.sh --asan     # the same, plus an ASan/UBSan build
./scripts/validate.sh        # pluginval strictness 10 on the built VST3, editor opened (as in CI)
cmake --build --preset release --target nocturne_plugin_tests   # plug-in integration tests
./build/release/nocturne_plugin_tests_artefacts/Release/nocturne_plugin_tests
tests/scripts/test_install.sh && tests/scripts/test_update.sh   # script tests (temporary HOME)
cd tools/analysis && python3 -m venv .venv && .venv/bin/pip install --require-hashes -r requirements.txt && .venv/bin/python -m pytest
```
The Python suite includes doc checks: [`test_user_manual.py`](tools/analysis/tests/test_user_manual.py) fails if the user manual misses, misnames or mis-describes the range or choices of any parameter. [`test_ableton_checklist.py`](tools/analysis/tests/test_ableton_checklist.py) fails if the Ableton checklist misses a MASTER_PLAN §17 item or marks one verified without naming a test. CI (`.github/workflows/ci.yml`) runs all of these on every pull request. The test layers are described in [DSP_ARCHITECTURE.md](docs/architecture/DSP_ARCHITECTURE.md#5-testing-layers).

## Documentation
- [User manual](docs/manual/USER_MANUAL.md): every control, signal flow, MIDI, presets, troubleshooting.
- [DSP architecture](docs/architecture/DSP_ARCHITECTURE.md) and the design notes in [`docs/architecture/`](docs/architecture/).
- Specs: [feature parity](docs/specs/FEATURE_PARITY.md), [parameter matrix](docs/specs/PARAMETER_MATRIX.csv), [parameter mapping](docs/specs/PARAMETER_MAPPING.md), [signal flow](docs/specs/SIGNAL_FLOW.md), [effects](docs/specs/EFFECTS.md), [state format](docs/specs/STATE_FORMAT.md).
- Research on the reference instrument: [`docs/research/`](docs/research/) (open questions in [UNKNOWN_PARAMETERS.md](docs/research/UNKNOWN_PARAMETERS.md)).
- [Packaging and release](docs/release/PACKAGING.md), [CPU benchmark](docs/perf/BENCHMARK.md), [analysis toolkit](docs/qa/ANALYSIS_TOOLKIT.md).
- [Ableton Live 12 checklist](docs/validation/ABLETON.md): what CI proves outside the host, and the manual checks to run in Live (not run yet: host-unverified).

## Layout
`src/dsp` JUCE-free engine · `src/plugin` JUCE wrapper · `src/state` parameter schema and state format · `src/gui` editor · `tests/` Catch2 tests · `tools/` render, benchmark & analysis · `docs/research` Prophet-6 study · `docs/specs` parity/parameter matrices · `project/` live status.

## Contributing
Issues and pull requests are welcome. Please:
- branch as `feature/<issue>-slug` (or `fix/…`), use [Conventional Commits](https://www.conventionalcommits.org/), and keep CI green;
- add a test that can fail for every change in behaviour, and never loosen a test to make it pass;
- keep `src/dsp` JUCE-free and allocation-free on the audio path, and never rename or reuse a parameter ID;
- tag claims about the hardware DOCUMENTED / INFERRED / UNVERIFIED / UNSUPPORTED (no MEASURED data exists yet);
- keep it clean-room: never copy Sequential manual text, images, presets or firmware (summaries and page references only);
- contribute under the project licence (AGPL-3.0-only), with AGPLv3-compatible dependencies only.

The full rules are in [docs/MASTER_PLAN.md](docs/MASTER_PLAN.md) and [CLAUDE.md](CLAUDE.md).

## Autonomous development
Development runs as a Claude Code loop. To resume, open this repo in Claude Code and run:
```
/loop Continue Nocturne development per .claude/loop.md and docs/MASTER_PLAN.md
```

## Licence
Nocturne is free software under the **GNU Affero General Public License v3.0** (AGPL-3.0-only); see [`LICENSE`](LICENSE). Copyright © 2026 the Nocturne contributors.

Third-party components ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)): JUCE 9 (used under its AGPLv3 option), the VST3 SDK bundled with JUCE (MIT), Catch2 (Boost Software License 1.0, tests only). The GUI embeds the Tenor Sans and Pinyon Script fonts under the SIL Open Font License 1.1 (`assets/fonts/*/OFL.txt`). Anyone who distributes Nocturne binaries must also offer the corresponding source under the same licence.
