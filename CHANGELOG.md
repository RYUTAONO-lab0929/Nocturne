# Changelog
All notable changes follow Keep a Changelog; versions follow SemVer.

## [Unreleased]
### Added
- Repository skeleton, pinned JUCE 9.0.7 and Catch2 v3.9.1, CMake presets.
- JUCE-free 6-voice engine: PolyBLEP/BLAMP VCOs, sub, noise, ZDF 4-pole LPF, SVF HPF, exponential ADSRs, oldest-first voice stealing, sustain.
- VST3 / AU / Standalone wrapper with permanent parameter IDs and state save/restore.
- Offline render CLI, 14 DSP unit tests, ASan/UBSan preset.
- Prophet-6 research docs, feature parity matrix and parameter matrix.
