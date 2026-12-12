# State and preset format (NOC-STATE-001)

Code: [`src/state/ParameterSchema.h`](../../src/state/ParameterSchema.h), [`src/state/StateFormat.h`](../../src/state/StateFormat.h) (both JUCE-free), plug-in glue in `src/plugin/PluginProcessor.cpp`.

## One schema
`ParameterSchema.h` lists every parameter once: permanent ID, display name, range, kind (continuous / stepped / choice / toggle) and the `hw::HardwareValues` field it maps to. Defaults come from `HardwareValues`. The plug-in parameter layout, session-state loading and preset files are all built from this table, so they cannot drift apart. New parameters are appended; IDs are never renamed or reused.

## Versions
| Version | Saved by | Units |
|---|---|---|
| 1 | all development builds before this change, and sessions with no (or unreadable) `stateVersion` | **two meanings**: before PR #83 engine units (Hz, seconds, semitones, cents, 0..1, −1..1); from PR #83 until this change already hardware units |
| 2 | current | hardware program units (PARAMETER_MAPPING.md) |

Because builds from #83 to #85 kept writing `stateVersion="1"`, a version-1 state is classified by its values (`isEngineUnitState`): it is treated as engine units only if every value whose meaning changed lies inside its old engine range (e.g. HPF 20 Hz–20 kHz, sustain 0..1, fine ±50). APVTS saves every parameter, and a hardware-unit session breaks at least one of these in practice (default HPF 0, sustain 127, fine 127), so it loads unchanged. The rule could only misjudge a hardware-unit session whose every converted value happens to sit in the old engine ranges (both fines ≤ 50, every level, sustain and resonance ≤ 1, HPF ≥ 20 …), which no musical setting reaches.

Engine-unit values run through `migrateV1ToV2`, the inverse of the version-2 mapping, so an old session keeps its sound. The migration test checks each converted parameter through `toSynthParams` (1e-4 relative for the exponential curves). Values at the old range edges land on the new edges.

## Session state (DAW projects) — lenient
APVTS XML with `stateVersion`. Validation: size ≤ 4 MiB, correct root tag, version ≥ 1. Then per value: unknown IDs skipped, non-numeric or non-finite values → default, out-of-range → clamped, choice/stepped/toggle values rounded, last duplicate wins, missing IDs → default. A session from a newer Nocturne loads on a best-effort basis; an unreadable version attribute is treated as missing (version 1); an explicit version 0 is ignored (no build ever wrote it). Rationale: a DAW project must never fail to open because of one bad value.

## Preset files — strict
Plain UTF-8 text, locale-independent numbers (`.` decimal point, no locale parsing):
```
NOCTURNE-PRESET 2
name Night Mist
osc1_freq 24
osc1_fine 127
...
```
Rejected (nothing applied): empty, > 64 KiB, > 1024 lines, a line > 256 bytes, wrong magic, version not a positive integer or newer than supported, missing, empty or duplicate `name`, name > 64 bytes, not valid UTF-8 or with control characters, IDs outside `[a-z0-9_]`, values that are not plain decimals (`nan`, `inf`, `0x10`, `1,5`, trailing text), duplicate IDs, values out of range (beyond a 1e-4 × range tolerance). Unknown IDs are reported and skipped, so presets from newer builds with extra parameters still load. `\r\n` line ends are accepted. Writing uses 6 decimals and is stable (write → read → write is identical).

Preset browsing / file dialogs come with the GUI (M6) and the preset library (M7); this task provides the format and its validation.

## Tests
- `tests/unit/test_state_format.cpp`: schema consistency, every entry wired to its own field, v1→v2 migration through `toSynthParams`, lenient repair, round trip, 32 malformed-file cases, line-count and name-length boundaries, number parser, and a seeded fuzz loop (20 000 mutated or random inputs, run under ASan/UBSan in CI: no crash, every accepted value finite, in range and stepped where required).
- `tests/integration/test_plugin_state.cpp` (needs JUCE, runs in the plug-in CI job): the real processor exposes exactly the schema, round-trips state, migrates engine-unit version-1 and unversioned sessions, keeps hardware-unit sessions labelled version 1, and ignores or repairs malformed session data.
