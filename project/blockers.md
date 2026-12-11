# Blockers requiring the owner

| ID | Blocker | Why only the owner can resolve it | Impact |
|---|---|---|---|
| NOC-INFRA-004 | Choose a licence (AGPLv3-compatible open source, or buy a JUCE commercial licence) | Legal/licensing decision; may involve payment | Blocks public binary releases (M9). Development continues. |
| NOC-CAL-003 | Access to a real Prophet-6 for measurement | Physical hardware | Blocks Level C calibration (M10) only. |
| — | Apple Developer ID signing + notarization | Requires the owner's paid Apple account/credentials | Release builds are ad-hoc signed; Gatekeeper may warn on other Macs. |
| — | Low disk space (≈9.7 GB free on 2026-12-12) | Owner's files | Large builds/caches may fail; keep build dirs small. |
