# Blockers requiring the owner

| ID | Blocker | Why only the owner can resolve it | Impact |
|---|---|---|---|
| NOC-CAL-003 | Access to a real Prophet-6 for measurement | Physical hardware | Blocks Level C calibration (M10) only. |
| — | Apple Developer ID signing + notarization | Requires the owner's paid Apple account/credentials | Release builds are ad-hoc signed; Gatekeeper may warn on other Macs. |
| — | Hot patches clip at Master 1 (not a blocker: tracked so it is not lost before the release) | Not owner-only. NOC-DSP-MIX-001 part 2 (#19) | With the output stage (#20) nothing passes full scale, but the HPF-resonance cluster (+12.6 dBFS into the stage), LPF resonance with Poly Mod (+5.5, simulated before the mixer model), pulse voicings (+2.1, about +2.35 at worst, since the in-phase pulse #140; record updated in #145) and effects with feedback (up to +9 dB) are hard-clipped and alias at Master 1. The mixer's summing stage is done (docs/architecture/MIXER_MODEL.md); the resonant levels belong to the filter models (docs/architecture/HEADROOM.md, Still open). |
| — | Low disk space (≈9.7 GB free on 2026-12-12) | Owner's files | Large builds/caches may fail; keep build dirs small. |

## Resolved
- Output headroom before the first tagged release (#20, NOC-DSP-VCA-001 part 2, 2026-12-12): the plug-in's last stage is the identity below −1 dBFS and rounds peaks above it off toward full scale, so output no longer passes 0 dBFS (docs/architecture/HEADROOM.md). Loud patches that hit it (HPF resonance ~+14 dBFS before the stage) are now audibly saturated; whether those levels are right is the mixer/filter model's job (#19), not this blocker.
- NOC-INFRA-004 — licence: the owner chose **AGPL-3.0-only** on 2026-12-12 (JUCE used under its AGPLv3 option; no commercial JUCE licence needed).
