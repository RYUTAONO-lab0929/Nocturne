# State and preset format (NOC-STATE-001)

Code: [`src/state/ParameterSchema.h`](../../src/state/ParameterSchema.h), [`src/state/StateFormat.h`](../../src/state/StateFormat.h) (both JUCE-free), plug-in glue in `src/plugin/PluginProcessor.cpp`.

## One schema
`ParameterSchema.h` lists every parameter once: permanent ID, display name, range, kind (continuous / stepped / choice / toggle) and the `hw::HardwareValues` field it maps to. Defaults come from `HardwareValues`. The plug-in parameter layout, session-state loading and preset files are all built from this table, so they cannot drift apart. New parameters are appended; IDs are never renamed or reused.

## Versions
| Version | Saved by | Units |
|---|---|---|
| 1 | all development builds before this change, and sessions with no (or unreadable) `stateVersion` | **two meanings**: before PR #83 engine units (Hz, seconds, semitones, cents, 0..1, −1..1); from PR #83 until this change already hardware units |
| 2 | builds before the step sequencer | hardware program units (PARAMETER_MAPPING.md) |
| 3 | current | as 2, plus the step sequence ([SEQUENCER.md](SEQUENCER.md)); older states load with an empty sequence and the sequencer off |

Because builds from #83 to #85 kept writing `stateVersion="1"`, a version-1 state is classified by its values (`isEngineUnitState`): it is treated as engine units only if every value whose meaning changed lies inside its old engine range (e.g. HPF 20 Hz–20 kHz, sustain 0..1, fine ±50). APVTS saves every parameter, and a hardware-unit session breaks at least one of these in practice (default HPF 0, sustain 127, fine 127), so it loads unchanged. The rule could only misjudge a hardware-unit session whose every converted value happens to sit in the old engine ranges (both fines ≤ 50, every level, sustain and resonance ≤ 1, HPF ≥ 20 …), which no musical setting reaches.

Engine-unit values run through `migrateV1ToV2`, the inverse of the version-2 mapping, so an old session keeps its sound. The migration test checks each converted parameter through `toSynthParams` (1e-4 relative for the exponential curves). Values at the old range edges land on the new edges.

## Session state (DAW projects) — lenient
APVTS XML with `stateVersion`. Validation: size ≤ 4 MiB, correct root tag, version ≥ 1. Then per value: unknown IDs skipped, non-numeric or non-finite values → default, out-of-range → clamped, choice/stepped/toggle values rounded, last duplicate wins, missing IDs → default. A session from a newer Nocturne loads on a best-effort basis; an unreadable version attribute is treated as missing (version 1); an explicit version 0 is ignored (no build ever wrote it). Rationale: a DAW project must never fail to open because of one bad value.

Action parameters (`chord_learn`, `seq_record`, `seq_rest_tie`, `seq_step_back`) are written and loaded as 0 whatever the state says, so a load never starts a capture or recording or enters a step.

From version 3 the root also holds a `SEQUENCE` element whose `data` attribute is the sequence in the preset lines below, read leniently (`readSequenceLenient`: a bad step becomes a rest, a bad length 0). It is ignored in a state below version 3.

Two more optional elements, added by NOC-GUI-007 ([#56](https://github.com/RYUTAONO-lab0929/Nocturne/issues/56)) without a version bump (they are not parameters, and older builds ignore unknown elements):

- `MIDI_LEARN`: one `<MAP cc="20" param="lpf_cutoff"/>` per learned controller, by permanent parameter ID. On load the saved mappings replace the current ones; a state without the element (every older session) has none. A row whose `cc` is not a whole number 0–127 that the user may learn (not 0, 1, 6, 32, 38, 64, 96–101, 120–127) or whose `param` is not a known automatable parameter is skipped; for two rows on one parameter the last wins (one CC per parameter).
- `EDITOR`: `scale`, the editor size as a factor of its logical 1360 × 1016 px, clamped to 0.75–2. A state without it, or whose value is not one complete finite number (e.g. `-`, `+`, `1.2x`, `nan`), keeps the current size.

A third optional element, `PRESET` (NOC-GUI-006, [#55](https://github.com/RYUTAONO-lab0929/Nocturne/issues/55)), also without a version bump, holds the preset slot: `<PRESET name="Drone" bank="User/Bass" bankNumber="3" program="1" file="user:Bass/drone.nocturnepreset" modified="0"/>`. `name` is the preset's name (the same rules as a preset file's name line; an invalid or missing name drops the element), `bank` the bank's name, `bankNumber` / `program` the 1-based numbers shown in the footer when saved (a value that is not 1-4 plain digits becomes 0, shown as dashes), `file` the preset file relative to the user (`user:`) or factory (`factory:`) preset folder (a path with `..`, or an absolute one, is never followed; it is only used to find the preset in the library again for prev / next), `modified` 1 when the sound differed from the preset when saved (it then stays "modified" until the next load or save, because the preset's own values are not in the session). The element is written only while a preset is current, so a session without one is byte-for-byte what earlier builds wrote; a session without it (every older one) loads with no preset. Restoring it is not reported to the host as a change.

A session load also clears the panel's undo history (its steps would refer to the replaced values) and forgets a gesture held across it. Loading mappings is not reported to the host as a change (the project stays unmodified); learning, assigning or forgetting one afterwards is.

## Preset files — strict
Plain UTF-8 text, locale-independent numbers (`.` decimal point, no locale parsing):
```
NOCTURNE-PRESET 3
name Night Mist
osc1_freq 24
osc1_fine 127
...
seq_length 2
seq_step 1 note 60:100 64:90
seq_step 2 tie
```
Preset files have the extension `.nocturnepreset` (the preset library ignores other files). Rejected (nothing applied): empty, > 64 KiB, > 1024 lines, a line > 256 bytes, wrong magic, version not a positive integer or newer than supported, missing, empty or duplicate `name`, name > 64 bytes, not valid UTF-8 or with control characters, IDs outside `[a-z0-9_]`, values that are not plain decimals (`nan`, `inf`, `0x10`, `1,5`, trailing text), duplicate IDs, values out of range (beyond a 1e-4 × range tolerance). Unknown IDs are reported and skipped, so presets from newer builds with extra parameters still load. `\r\n` line ends are accepted. Sequence lines (version 3): `seq_length` 0-64 once, then exactly one `seq_step <n>` for each n in 1..length (`rest`, `tie`, or `note` with 1-6 distinct `note:velocity` pairs, note 0-127, velocity 1-127); anything else, a step beyond the length, a missing or duplicate step, or sequence lines in a version-1/2 file rejects the file. No sequence lines = empty sequence. Action parameters are written as 0 and loaded as 0. Writing uses the fewest of 6 to 12 decimals that read back to exactly the same 32-bit value (`formatFloatExact`, #55; before #55 always 6, which lost the last bits of some values), so a preset saved and loaded holds bit-identical parameter values; it is stable (write → read → write is identical), and readers are unchanged (the format version stays 3).

## Preset library (NOC-GUI-006, #55)

Code: [`src/state/PresetLibrary.h`](../../src/state/PresetLibrary.h) (JUCE-free, `std::filesystem`), the plug-in's slot in `src/plugin/PresetManager.{h,cpp}`.

- **Folders.** User presets: `~/Library/Application Support/Nocturne/Presets` on macOS (`userApplicationDataDirectory` + `Application Support/Nocturne/Presets`; `%APPDATA%/Nocturne/Presets` elsewhere), created on the first save. Factory presets: the bundle's `Contents/Resources/Presets`, read-only; none ship yet (#60). Both roots are injectable (`PresetManager::setRoots`); the test binary is compiled with `NOCTURNE_PRESET_ROOT_OVERRIDE` (its default folders are under `build/<preset>/test-presets`) and every test sets its own temporary folder, so no test reads or writes the real folder. Nothing is read from disk until the library is first used.
- **Banks.** Each folder under a root that holds presets is a bank named after its path (`Factory`, `Factory/Pads`, `User`, `User/Live Set/Bass`), up to 4 folders deep; deeper folders are reported and skipped. `User` (the root) is always listed. Order: factory banks, then user banks, by name (ASCII case folded); presets by name, then file name. The name shown is the file's `name` line.
- **Scan.** Every `*.nocturnepreset` file (hidden files and other extensions ignored, directory symlinks not followed) is read (at most 64 KiB; a larger file is refused before it is read) and parsed strictly; a file that fails is not listed and is reported with the reason, prefixed by its file name (e.g. `future.nocturnepreset: preset needs a newer Nocturne (version 99)`). At most 4096 files per root are read. No filesystem call throws (error codes throughout).
- **Writing** (user presets only; every factory preset is read-only): Save As (refused if a preset of that name, ASCII case folded, or its file exists in the bank), overwrite (keeps name and file), rename (re-reads the file strictly, writes it under the new name and file, then deletes the old one), delete (`std::filesystem::remove`, permanent; the GUI asks twice). File names are the preset name with `/ \ : * ? " < > |` and control characters replaced by `_` and leading / trailing dots and spaces removed. Every write goes to a hidden temporary file in the same folder that is then renamed over the target.
- **Loading** a preset goes through the processor's state path (`applyProgram`, also used by a session restore): every parameter and the step sequence are set, actions off; MIDI-learn mappings and the editor size are not part of a preset. Like a session load it clears the undo history. The parameter changes reach the host as parameter changes; the slot change is reported once as a non-parameter state change (load, save, rename or delete of the current preset), never for a session restore.

## Tests
- `tests/unit/test_state_format.cpp`: schema consistency, every entry wired to its own field, v1→v2 migration through `toSynthParams`, lenient repair, round trip, 32 malformed-file cases, line-count and name-length boundaries, number parser, and a seeded fuzz loop (20 000 mutated or random inputs, run under ASan/UBSan in CI: no crash, every accepted value finite, in range and stepped where required).
- `tests/unit/test_sequence_format.cpp`: exact text, preset round trip with the full 64 × 6 sequence, version 1/2 migration to an empty sequence, 26 malformed sequence cases, lenient session parsing and a 20 000-iteration fuzz. `tests/integration/test_plugin_seq.cpp`: session round trip with a recorded sequence, old sessions load empty and off, concurrent loads during playback.
- `tests/integration/test_gui_learn_undo_scale.cpp`: MIDI-learn mappings and the editor size round-trip through the session, old sessions load without them, malformed `MAP` rows are skipped, out-of-range sizes are clamped and junk ignored.
- `tests/unit/test_preset_library.cpp` (dsp-only too): nested banks and their order, seven kinds of bad file (corrupt, newer version, oversized, empty, bad value, bad name, too deep) reported with the file name and skipped, missing or odd roots, the per-root file limit, 20 000 random floats written and read back bit-exactly plus 50 random programs with sequences through a file, prev / next wrap-around across banks (skipping an empty one), find by name, user-only save as / overwrite / rename / delete with name clashes, and safe file names.
- `tests/integration/test_gui_presets.cpp`: the test build's default folders are not the real one; a full random program saved by one processor and loaded by another is bit-identical (all parameters) with its sequence; a load clears undo, keeps MIDI learn, tells the host once; a bad file loads nothing; the modified flag (edit, edit back, action parameters, sequence, save); `PRESET` round-trips (with `modified`), restores silently, old sessions load with no preset, junk is lenient and `..` is not followed.
- `tests/integration/test_plugin_state.cpp` (needs JUCE, runs in the plug-in CI job): the real processor exposes exactly the schema, round-trips state, migrates engine-unit version-1 and unversioned sessions, keeps hardware-unit sessions labelled version 1, and ignores or repairs malformed session data.
