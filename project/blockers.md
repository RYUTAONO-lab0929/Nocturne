# Blockers requiring the owner

| ID | Blocker | Why only the owner can resolve it | Impact |
|---|---|---|---|
| NOC-CAL-003 | Access to a real Prophet-6 for measurement | Physical hardware | Blocks Level C calibration (M10) only. |
| — | Apple Developer ID signing + notarization | Requires the owner's paid Apple account/credentials | Release builds are ad-hoc signed; Gatekeeper may warn on other Macs. |
| — | Output headroom before the first tagged release | Not owner-only: tracked here so it is not forgotten. Owned by NOC-DSP-VCA-001 (#20) / NOC-DSP-MIX-001 (#19) | Nothing after the voices limits the output. After the −11 dB voice-bus gain (MIX-001 part 1) the init patch has room, but simulated peaks at Master Volume 1 still reach about +14 dBFS (HPF resonance), +5.5 dBFS (LPF resonance with Poly Mod) and +4.6 dBFS (non-resonant pulse voicings), and effects add up to about +9 dB (docs/architecture/HEADROOM.md). |
| — | Low disk space (≈9.7 GB free on 2026-12-12) | Owner's files | Large builds/caches may fail; keep build dirs small. |

## Resolved
- NOC-INFRA-004 — licence: the owner chose **AGPL-3.0-only** on 2026-12-12 (JUCE used under its AGPLv3 option; no commercial JUCE licence needed).
