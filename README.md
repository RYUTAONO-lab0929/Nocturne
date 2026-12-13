# Nocturne

An original software synthesizer — six-voice, analog-style, piano black and gold — designed through a clean-room study of the Sequential Prophet-6's architecture and playability.

> **Status: early development (pre-Level A).** A playable 6-voice VST3/AU/Standalone builds and passes pluginval strictness 10, using baseline DSP models. Prophet-6 sound fidelity is **not** claimed; no hardware measurements exist yet. See `docs/specs/FEATURE_PARITY.md` and `project/progress.md`.

Nocturne is not affiliated with or endorsed by Sequential LLC. "Prophet-6" is used only to describe the reference instrument studied.

## Build (macOS, Apple Silicon)
```bash
git clone --recurse-submodules https://github.com/RYUTAONO-lab0929/Nocturne.git
cd Nocturne
cmake --preset release && cmake --build --preset release
# plug-ins: build/release/Nocturne_artefacts/Release/{VST3,AU,Standalone}
cmake --preset dsp-only && cmake --build --preset dsp-only && ctest --preset dsp-only
```
### Install (your user account only, no sudo)
```bash
./scripts/build.sh release
./scripts/install.sh      # VST3 + AU into ~/Library/Audio/Plug-Ins, app into ~/Applications
./scripts/uninstall.sh    # removes them again (kept in a backup folder, presets untouched)
```
The previous version is kept in `~/Library/Application Support/Nocturne/backups/` (newest 3), and a failed install restores it. Local builds are ad-hoc signed, not notarized: they run on the Mac that built them. `./scripts/update.sh` installs the latest GitHub release after checking its SHA-256 checksums and arm64 architecture (`--version X.Y.Z` for another one, `--from-source` to build from git); see [Updating](docs/release/PACKAGING.md#updating).

Release zips (arm64 VST3/AU/Standalone, SHA256SUMS, build report, SBOM; ad-hoc signed, not notarized): `./scripts/package.sh`, see [docs/release/PACKAGING.md](docs/release/PACKAGING.md).

## Layout
`src/dsp` JUCE-free engine · `src/plugin` JUCE wrapper · `tests/` Catch2 tests · `tools/` render & analysis · `docs/research` Prophet-6 study · `docs/specs` parity/parameter matrices · `project/` live status.

## Autonomous development
Development runs as a Claude Code loop. To resume, open this repo in Claude Code and run:
```
/loop Continue Nocturne development per .claude/loop.md and docs/MASTER_PLAN.md
```

## Licence
Nocturne is free software under the **GNU Affero General Public License v3.0** (AGPL-3.0-only); see [`LICENSE`](LICENSE). Copyright © 2026 the Nocturne contributors.

Third-party components: JUCE 9 (used under its AGPLv3 option), Catch2 (Boost Software License 1.0, tests only). Anyone who distributes Nocturne binaries must also offer the corresponding source under the same licence.
