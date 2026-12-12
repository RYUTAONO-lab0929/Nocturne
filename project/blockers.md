# Blockers requiring the owner

| ID | Blocker | Why only the owner can resolve it | Impact |
|---|---|---|---|
| NOC-CAL-003 | Access to a real Prophet-6 for measurement | Physical hardware | Blocks Level C calibration (M10) only. |
| — | Apple Developer ID signing + notarization | Requires the owner's paid Apple account/credentials | Release builds are ad-hoc signed; Gatekeeper may warn on other Macs. |
| — | Output headroom before the first tagged release | Not owner-only: tracked here so it is not forgotten. Owned by NOC-DSP-MIX-001 (#19) / NOC-DSP-VCA-001 (#20) | The Newton LPF (#22) self-oscillates about 2x louder than the baseline. Since NOC-DSP-MIX-001 part 1 (−11 dB voice-bus gain, docs/architecture/HEADROOM.md) non-resonant patches stay at or below full scale; resonant extremes still reach about +1.7 dBFS at Master Volume 1 (output-stage decision: #20). |
| — | Low disk space (≈9.7 GB free on 2026-12-12) | Owner's files | Large builds/caches may fail; keep build dirs small. |

## Resolved
- NOC-INFRA-004 — licence: the owner chose **AGPL-3.0-only** on 2026-12-12 (JUCE used under its AGPLv3 option; no commercial JUCE licence needed).
