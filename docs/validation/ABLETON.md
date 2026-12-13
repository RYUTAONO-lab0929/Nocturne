# Ableton Live 12 checklist (NOC-QA-004, #65)

MASTER_PLAN §17 asks for Nocturne to be checked in Ableton Live 12 Suite without
touching the owner's projects, and says: never mark a host item verified unless it was
really done; otherwise publish a manual checklist. This file is that checklist.

**Status: host-unverified.** Nobody has run these checks in Live yet. The table below
says, for each item, what the automated tests and CI already prove *outside* Live, and
gives a manual check (M1 … M22) for the part that only Live can show. Fill in the
[results](#results) when you run them.

Evidence tags (as in the rest of the project): **DOCUMENTED** (Ableton's documentation
says so), **INFERRED** (our expectation, reasoned from the code or the documentation;
Live may differ), **UNVERIFIED** (unknown until someone tries), **UNSUPPORTED** (Live or
Nocturne does not offer it). Nothing here is measured.

Contents: [Scope and safety](#1-scope-and-safety) ·
[AU and VST3](#au-and-vst3-in-live) · [Coverage table](#2-coverage-table) ·
[Before you open Live](#before-you-open-live) · [Manual checks](#manual-checks) ·
[Results](#results) · [Reporting a failure](#reporting-a-failure) ·
[Doc test](#the-doc-test)

## 1. Scope and safety

- **Never use an existing project.** Create a new, empty Live Set and save it into a
  scratch folder made for this, for example `~/Music/Nocturne-QA/<date>/`. Do not
  open, save over or "Collect All and Save" any of your own Sets. Do not save presets
  into your User Library except where a check says so (M19), and delete those
  afterwards.
- **Install from a source build**, in your own user account (no sudo):

  ```bash
  ./scripts/build.sh release
  ./scripts/install.sh
  ```

  `install.sh` puts the VST3 into `~/Library/Audio/Plug-Ins/VST3/`, the AU into
  `~/Library/Audio/Plug-Ins/Components/` and the app into `~/Applications/`. It
  checks every bundle first, swaps them in as one transaction (a failure part-way
  restores the previous version) and moves any older Nocturne into
  `~/Library/Application Support/Nocturne/backups/<time>/` (`0` = VST3, `1` = AU,
  `2` = app). Note the folder it prints. It never touches other plug-ins, presets or
  settings ([PACKAGING.md](../release/PACKAGING.md)). Local builds are ad-hoc signed,
  not notarized: they run on the Mac that built them. Never turn Gatekeeper off.
- **Rescan in Live.** Quit and restart Live after installing (Live loads a plug-in
  binary once per session). In Settings → Plug-Ins, check that "Use Audio Units v2"
  (or "Use Audio Units") and "Use VST3 Plug-In System Folders" are on, then press
  Rescan (Live 12.1: hold Alt/Option and press Rescan for a full rescan). See
  Ableton's articles *Rescanning plug-ins in Live 12.1* and *VST/AU plug-in doesn't
  appear in Live's Browser* on help.ableton.com.
- **Afterwards: uninstall.** Close the scratch Set, quit Live, then
  `./scripts/uninstall.sh`. It moves the bundles into a backup set
  (`…/backups/<time>-uninstall/`) rather than deleting them. If you had an older
  Nocturne installed before, it is in the backup folder `install.sh` printed: move its
  three bundles back by hand. Rescan in Live again so it forgets the plug-in. Delete the
  scratch folder when you are done reporting.
- **Live's own files.** Live keeps its plug-in database and `Log.txt` in
  `~/Library/Preferences/Ableton/Live 12.x.x/`. Read them for a report; do not edit
  or delete them.

### AU and VST3 in Live

| | VST3 | AU |
|---|---|---|
| Bundle | `Nocturne.vst3` | `Nocturne.component` |
| Identity | category Instrument / Synth, manufacturer "Nocturne Audio" | type `aumu` (music device), subtype `Nct6`, manufacturer `Nctn` |
| Checked by CI | pluginval strictness 10, headless (GUI tests skipped in CI) | **not checked by CI**: run `auval` (M1) |
| Found by Live | scans the VST3 system folders | asks macOS for registered Audio Units; a component that fails Apple's validation may be hidden (INFERRED) |
| Received CC / NRPN | the host turns CCs into parameter streams, so the four messages of an NRPN sent at the same instant can arrive out of order (INFERRED, see the manual's MIDI section) | CCs arrive as MIDI, in order |
| Sets | a Set saved with the VST3 reopens with the VST3; Live does not swap one format for the other (INFERRED) | the same for AU |

Test both formats, on separate tracks or in separate Sets. The plug-in's saved state is
the same format in both, but Live stores the instance per format.

## 2. Coverage table

Status: **VERIFIED** = proved automatically by the named tests or CI steps, nothing in
Live needed for the claim made in the row; **PARTIAL** = the named tests prove
Nocturne's side, the Live side is the manual check; **MANUAL** = only Live can show it.
"§17 item" is the wording of MASTER_PLAN §17 (each one appears once); "—" marks an extra
check asked for in #65. No row says that anything was verified in Live.

<!-- checklist:begin -->
| Check | §17 item | Status | Automated evidence (outside Live) | Manual |
|---|---|---|---|---|
| Plug-in conforms to the VST3 API | — | VERIFIED | `scripts/validate.sh` and `.github/workflows/ci.yml` step "pluginval (strictness 10, headless)"; release builds also in `.github/workflows/release.yml` | — |
| Bundles are arm64-only and correctly signed | — | VERIFIED | `.github/workflows/ci.yml` steps "Verify arm64 binaries" and "Bundle signatures (ad-hoc, strict verify)" | — |
| Install, update, uninstall with backup and rollback | — | VERIFIED | `tests/scripts/test_install.sh`, `tests/scripts/test_update.sh`, run by `.github/workflows/ci.yml` step "Install/uninstall scripts (temporary HOME)" | — |
| Live lists the VST3 as an instrument; AU passes auval | VST3 recognised as instrument | PARTIAL | VST3 category and synth flags are what pluginval loads: `.github/workflows/ci.yml` "pluginval (strictness 10, headless)". The AU is not validated anywhere | M1 |
| Loads on a MIDI track (VST3 and AU) | loads on MIDI track | PARTIAL | `tests/integration/test_plugin_state.cpp` "Plug-in exposes exactly the schema parameters with schema defaults" | M2 |
| Editor opens, closes, reopens; Retina; window size | GUI opens | PARTIAL | `tests/integration/test_gui_editor.cpp` "Every editor control is attached to a real parameter, and every parameter has one" and "Editor renders like the stored reference image" (offscreen). pluginval's GUI tests run only locally (`scripts/validate.sh` without `--skip-gui`) | M3 |
| Notes play; output level sane | sound | PARTIAL | `.github/workflows/ci.yml` "Render smoke test"; `tests/integration/test_plugin_output.cpp` "Plug-in output stays below full scale for the loudest known patch, stereo and mono" | M4 |
| 6-note chords, 7th note steals, unison | 6-note chords | PARTIAL | `tests/unit/test_dsp_core.cpp` "Engine plays 6 voices and steals the oldest for a 7th"; `tests/unit/test_unison.cpp` "Unison stacks 1-6 voices on one note"; `tests/integration/test_plugin_output.cpp` "Plug-in Unison: a 1-voice unison plays only the newest key of a chord" | M5 |
| Panel knobs and Live's parameter view | knobs | PARTIAL | `tests/integration/test_gui_knob.cpp` "Every editor knob is a GoldKnob that edits its parameter in one gesture" and "Gold knob: double-click resets to the parameter default in one gesture" | M6 |
| Automation record (touch / latch behaviour), read, override | automation | PARTIAL | `tests/integration/test_gui_display.cpp` "LED bound to a parameter follows it, including host automation from another thread"; `.github/workflows/ci.yml` "pluginval (strictness 10, headless)" (automation tests) | M7 |
| MIDI CC / NRPN from a clip; #57 recording caveat; VST3 NRPN order | — | PARTIAL | `tests/integration/test_plugin_midi_params.cpp` "Plug-in: every mapped CC reaches its parameter", "Plug-in: NRPN through processBlock, 14-bit, clamp and ignore" and "Plug-in: MIDI-driven writes open no gesture and keep the user's" | M8 |
| Device preset save / load; host program list | presets | PARTIAL | `tests/unit/test_state_format.cpp` "Preset text round-trips exactly at 6 decimals" and "Malformed preset files are rejected" (Nocturne's own preset files; no browser yet, #55) | M19 |
| Save and reopen the Set, compare | save/reload | PARTIAL | `tests/integration/test_plugin_state.cpp` "Plug-in state round-trips and is written as the current version" and "Plug-in ignores malformed session data without crashing" | M10 |
| Duplicate track | — | PARTIAL | `tests/integration/test_plugin_state.cpp` "Plug-in state round-trips and is written as the current version" (Live duplicates through the same state) | M11 |
| Freeze, Flatten, Export equal real-time playback | offline render | PARTIAL | `tests/integration/test_plugin_midi_params.cpp` "Plug-in: the same MIDI clip renders the same at any block size"; `tests/regression/test_audio_regression.cpp` "determinism: seeded random sources render identically, at any block size" | M12 |
| LFO and delay sync to tempo; loop; seek | tempo follow | PARTIAL | `tests/integration/test_plugin_clock.cpp` "Processor clock follows the host play head" and "LFO Sync locks the LFO phase to the host position"; `tests/unit/test_host_clock.cpp` "Tempo changes and loop jumps: no step lost or duplicated"; `tests/unit/test_lfo_sync.cpp` "Synced LFO ignores the free rate and key reset; follows host jumps"; `tests/unit/test_effects_chain.cpp` "Delay sync: manual divisions, 1 s maximum by halving" | M9 |
| Several instances at once | multi-instance | PARTIAL | `tests/regression/test_audio_regression.cpp` "determinism: two engines alive at once render identically"; pluginval (`.github/workflows/ci.yml` "pluginval (strictness 10, headless)") | M17 |
| Sample rate 44.1 … 192 kHz | — | PARTIAL | `tests/regression/test_audio_regression.cpp` "pitch and envelope timing do not depend on the sample rate"; `tests/integration/test_plugin_latency.cpp` "The processor reports the new latency when the host changes the sample rate"; `CMakeLists.txt` soak tests "stress.soak_short_seed" (re-prepare scene, 44.1–192 kHz) | M13 |
| Buffer size changes | — | PARTIAL | `tests/integration/test_plugin_midi_params.cpp` "Plug-in: the same MIDI clip renders the same at any block size"; `tests/integration/test_plugin_fx.cpp` "Host blocks longer than prepared are handled (mono fold-back chunks)" | M14 |
| Latency report (47 samples below 176.4 kHz) and delay compensation | — | PARTIAL | `tests/integration/test_plugin_latency.cpp` "The processor reports the voice LPF latency to the host, and its audio really is that late" | M15 |
| CPU meter | — | PARTIAL | `tests/performance/test_cpu_guard.cpp` via `.github/workflows/ci.yml` "CPU guard (relative cost)"; numbers in `docs/validation/PERFORMANCE_REPORT.md` | M16 |
| Undo of parameter changes | — | MANUAL | — | M18 |
| Mono and stereo output | — | PARTIAL | `tests/integration/test_plugin_output.cpp` "Plug-in Stereo/Mono: Mono centres the voices whatever Pan Spread is"; `tests/integration/test_plugin_fx.cpp` "Mono: a host block longer than prepared is processed in every chunk" | M20 |
| Reverb tail after stop and in renders (8 s reported) | — | PARTIAL | `tests/integration/test_plugin_fx.cpp` "Hall, room, plate and spring reverbs in slot B: audible when On, bit-exact dry when Off, tail reported" | M21 |
| No hanging notes on stop (All Notes Off) | — | PARTIAL | `tests/unit/test_unison.cpp` "All Notes Off and All Sound Off clear the unison key stack"; `tests/unit/test_dsp_core.cpp` "All Sound Off silences immediately"; `CMakeLists.txt` "stress.soak_detects_" (stuck-voice check after All Notes Off) | M22 |
<!-- checklist:end -->

Summary: 12 of 12 §17 items are PARTIAL (Nocturne's side tested, Live side manual); none
is VERIFIED in Live. Of the 13 extra rows, 3 are VERIFIED without Live (pluginval,
binaries and signatures, install scripts), 9 PARTIAL and 1 MANUAL.

## Before you open Live

These run without Live and check the guarantees the manual checks rely on. Run them on
the commit you install:

```bash
./scripts/test.sh                       # unit, audio regression, soak, CPU guard (dsp-only)
./scripts/validate.sh                   # pluginval strictness 10, GUI tests included
cmake --build --preset release --target nocturne_plugin_tests
./build/release/nocturne_plugin_tests_artefacts/Release/nocturne_plugin_tests
```

## Manual checks

Use one scratch Set per format (`Nocturne-VST3.als`, `Nocturne-AU.als`) unless a check
says otherwise. Default Live settings: 48 kHz, buffer 256, Delay Compensation on
(Options menu). "Init patch" means a freshly loaded Nocturne. Where a check says
*expected*, anything else is a failure worth reporting.

### M1 · Live lists Nocturne as an instrument; auval

1. After installing and rescanning, open Live's browser → Plug-Ins.
2. Find Nocturne under VST3 → Nocturne Audio, and under Audio Units → Nocturne Audio.
3. For the AU, run in Terminal (read-only; it loads the installed component):
   `auval -v aumu Nct6 Nctn`

Expected: Nocturne appears once per format, with Live's instrument icon (not as an
audio effect). `auval` ends with "AU VALIDATION SUCCEEDED". If the AU is missing in Live
while the VST3 is there, attach the `auval` output.

### M2 · Loads on a MIDI track

1. Drag the VST3 onto an empty MIDI track; in the second Set, the AU.
2. Try dragging it onto an audio track.

Expected: on the MIDI track the device appears and the track meter stays at silence
until a note plays. On an audio track Live places it on a new MIDI track instead
(instruments need MIDI, DOCUMENTED Live behaviour) or refuses. No error dialog; nothing
new in `Log.txt` about Nocturne.

### M3 · Editor: open, close, Retina, size

1. Open the plug-in window (wrench / window button in the device title bar). Close it.
   Reopen it 5 times, also while a clip plays.
2. On a Retina display, zoom into a knob with the macOS accessibility zoom and look at
   the edges and text.
3. Try to resize the window from its corner.
4. With the window open, move the Live window to a non-Retina display if you have one.

Expected: the panel opens in under a second each time, shows every section; playing
audio does not click or drop when the window opens or closes (MASTER_PLAN §8); edges and
text are sharp on Retina (vector drawing); the window has a **fixed size**: resizing is
not offered yet (#56, UNSUPPORTED for now), and Live must not stretch it.

### M4 · Sound

1. Init patch. Make a one-bar MIDI clip with C3, E3, G3 quarter notes; play it.
2. Turn Filter > Cutoff down and Resonance up while it loops.

Expected: a clean sawtooth, the track meter well below 0 dB, the filter audibly sweeping,
no clicks between notes, silence once the clip stops (after the release).

### M5 · 6-note chords, voice stealing, unison

1. Clip: a 6-note chord (C3 E3 G3 B3 D4 F4) held for one bar, then a 7-note chord.
2. Turn Voice > Unison on; play the 6-note chord again; then set Unison voices 1 … 6.

Expected: all 6 notes of the first chord sound; in the 7-note chord the oldest note is
taken over (a short 3 ms fade, no click). With Unison on, one note at a time sounds on a
stack of voices; the newest key wins with the default key mode.

### M6 · Knobs

1. Drag a knob, Shift-drag (fine), use the mouse wheel, double-click (reset).
2. In Live's device view, press Configure (or use the automation chooser) and pick a
   few Nocturne parameters; move them from Live's generic sliders.

Expected: the knob and the value read-out follow each gesture; double-click returns to
the default; Live's slider and the panel knob move together; the parameter names in
Live are the names in the [manual](../manual/USER_MANUAL.md#controls).

### M7 · Automation: record, read, override

Live has no named Write / Touch / Latch modes. While recording automation, a control
moved with the **mouse** stops recording when the mouse is released ("touch" in other
hosts); a control moved from a **MIDI controller** keeps recording until the end of the
clip loop ("latch") (DOCUMENTED, Live manual, *Automation and editing envelopes*).

1. Arrangement: arm Automation Arm, press Arrangement Record, drag Filter > Cutoff with
   the mouse for two bars, release, keep recording two more bars. Stop.
2. Play it back without touching anything.
3. If you have a MIDI controller, map a knob to Cutoff (Live's MIDI Map mode), record
   again in Session View into a clip, turn the knob, then let go.
4. During playback, move the automated knob by hand.
5. Press Re-Enable Automation.

Expected: (1) the envelope holds the movement and stops at release; (2) the knob and the
sound follow the envelope; (3) recording continues after you let go until the loop end;
(4) the automation is overridden (Live shows the control as overridden) and the sound
follows your hand; (5) playback follows the envelope again. No zipper noise (parameters
are smoothed).

### M8 · MIDI CC and NRPN from a clip

The CC and NRPN numbers are in the manual's control tables ("HW CC / NRPN").

1. In a MIDI clip draw a CC 102 envelope (LPF cutoff) from 0 to 127 over one bar
   (clip Envelopes → MIDI Ctrl). Play it.
2. Send a 14-bit NRPN to LPF cutoff (NRPN 45): CC 99 = 0, CC 98 = 45, CC 6 = 0,
   CC 38 = 80, spaced at least one tick apart. Then the same four at the same instant.
3. **#57 caveat.** In the Arrangement, arm Automation Arm and Arrangement Record while
   the clip from step 1 plays.

Expected: (1) the cutoff knob and the sound follow the CC (the knob may lag by about
1/30 s). (2) Spaced: the cutoff goes to 80 in both formats. At the same instant: the AU
gets it right; the VST3 may apply it to the wrong control or not at all, because Live
delivers CCs to a VST3 as separate parameter streams (INFERRED; record what happens).
(3) Received values are written to the host without a touch gesture. Live may still
record them as automation of Cutoff (UNVERIFIED): note whether a Cutoff envelope
appears. Either result is acceptable; it must not break the clip or the Set. Undo
removes it.

### M9 · Tempo follow: LFO sync, delay sync, loop, seek

1. LFO > Sync on, Amp destination on, Initial Amt up, square shape. Tempo 120. Play a
   held note for 4 bars.
2. Change the tempo to 90, then 140, while playing.
3. Loop bars 1–2 in the Arrangement; let it loop 4 times. Then click (seek) to bar 9
   and back to bar 1 while playing.
4. Effects On, Effect A = Digital Delay with Sync on; play staccato notes.

Expected: the tremolo stays on the beat grid at every tempo; after each loop jump and
seek the LFO phase restarts in line with the bar, not where it was (it follows the host
position); the delay repeats land on the note divisions and change with the tempo.
Stopped transport: the LFO keeps running at the last tempo (free-running, CLOCK.md).

### M10 · Save, reload, compare

1. Change 10 or more parameters (include an effect type, Unison and a chord stored with
   Chord Learn). Export a 4-bar render (A).
2. Save the Set, close it, reopen it. Export the same 4 bars again (B).
3. Compare: put A and B on two audio tracks, one with Utility phase-inverted, and play.

Expected: every parameter shows the same value after reopening; Chord Learn is off; A
and B cancel to silence (or below about −90 dBFS) when Slop is 0. With Slop or noise on,
renders differ only by the random drift (INFERRED: seeded per instance).

### M11 · Duplicate track

1. Duplicate the Nocturne track (Cmd-D). Play both, then solo each.
2. Change a knob on the copy.

Expected: the copy sounds the same as the original; changing the copy does not change
the original; both play at once without dropouts.

### M12 · Freeze, Flatten, Export: offline equals real time

1. Patch with Effect B = Hall, a 4-bar clip. Resample the track's output in real time
   into an audio track (input from the Nocturne track) (R).
2. Freeze the track; play it. Flatten a copy of the Set's track (scratch Set only).
3. Export Audio of the same range (E).
4. Phase-invert compare R, the flattened clip and E as in M10.

Expected: frozen, flattened, exported and real-time audio cancel when Slop and noise are
0 (the rendering does not depend on block size). The hall tail continues past the clip
end in the frozen and flattened audio (8 s tail reported, M21).

### M13 · Sample rates 44.1 … 192 kHz

1. In Settings → Audio, set the sample rate to 44.1, 48, 88.2, 96, 176.4 and 192 kHz in
   turn (as far as your interface allows), playing the M4 clip each time.

Expected: same pitch and envelope timing at every rate, no crash, no burst on the
switch; CPU higher at higher rates. At 176.4 kHz and above the latency becomes 0 (M15).

### M14 · Buffer sizes

1. In Settings → Audio, change Buffer Size: 32, 64, 128, 256, 512, 1024, 2048 samples,
   while a clip plays.

Expected: playback continues (Live may pause briefly), no change in sound, no crash.
Dropouts at 32 samples are a CPU limit, note the CPU meter value.

### M15 · Latency and delay compensation

1. 48 kHz. Init patch with Amp Env Attack at minimum. Clip: one note per beat.
2. Resample into an audio track (M12 step 1) and zoom into a note start next to the
   beat line.
3. Options → Delay Compensation off, repeat; turn it back on.

Expected: with compensation on, each note starts on the beat line (within the attack, a
few samples). With it off, it starts 47 samples (about 1 ms) late. At 176.4 kHz or 192 kHz
the offset is 0 either way (manual, *Latency*).

### M16 · CPU meter

1. 48 kHz, buffer 128. Play the 6-note chord with the hall and chorus on, Osc Quality
   Normal. Read the CPU meter in the Control Bar (and the track's Performance Impact
   meter, if your Live version shows it).
2. Repeat with 4 instances (M17).

Expected: steady playback with no dropouts; note the CPU % per instance. There is no
pass threshold for Live's meter; CI's guard is on Nocturne's own code
([BENCHMARK.md](../perf/BENCHMARK.md)).

### M17 · Several instances

1. Put Nocturne on 4 MIDI tracks with different patches; play all.
2. Open two plug-in windows at once; move a knob in one.
3. Delete one instance while playing.

Expected: each instance plays its own patch; a knob moves only its own instance; deleting
one does not stop the others; no crash.

### M18 · Undo

1. Move a knob, then Cmd-Z, then Shift-Cmd-Z.
2. Store a chord with Chord Learn, then undo.
3. Change Effect A type, undo.

Expected: the knob returns and comes back, one undo step per gesture. Storing a chord
may take up to 7 undo steps (one per changed chord parameter, written by the message
thread; see the manual, *Chord memory*). Nocturne has no undo of its own yet (#56); Live's
undo is the one tested.

### M19 · Presets

1. Device title bar → Save Preset; save into the User Library as
   `Nocturne-QA-test.adv`.
2. Load it on a new MIDI track from the browser.
3. Look at the host program list (the plug-in's program menu, if Live shows one).
4. Delete `Nocturne-QA-test.adv` from the User Library afterwards.

Expected: the loaded preset sounds and shows the same values. The program list shows
one program, "Init". Nocturne's own preset browser and factory presets do not exist yet
(#55, #60: UNSUPPORTED today).

### M20 · Mono and stereo

1. Globals > Output = Mono with Pan Spread up; listen in stereo.
2. Add Live's Utility after Nocturne with Width 0 (mono) and compare with Output =
   Stereo.

Expected: Output = Mono centres every voice. Folded to mono by Utility, the stereo patch
keeps its level (Pan Spread is mono compatible). Live gives an instrument track a
stereo output, so Nocturne's mono bus layout (tested in CI) is not reachable from Live
(INFERRED).

### M21 · Tail at stop and in renders

1. Effect B = Hall, Param 1 at maximum (8 s). Play one short note, then stop the
   transport.
2. Export a range that ends right after the note, then one that ends 8 s later.

Expected: after stop, the reverb tail rings out (Live keeps processing devices while
stopped, INFERRED) unless Live sends All Sound Off. In the export the tail is present if
the export range covers it; freeze keeps it (Nocturne reports an 8 s tail). Record what
Live does.

### M22 · No hanging notes on stop

1. Hold a long chord in a clip, stop the transport in the middle of it (Stop once, then
   twice).
2. With the sustain pedal (CC 64) down in the clip, stop.

Expected: all notes release (release stages play out, no drone). Nocturne itself does
not watch the transport for this: it relies on the note-offs, CC 123 (All Notes Off)
or CC 120 (All Sound Off) that Live sends on stop (UNVERIFIED which ones Live sends).
A note that keeps sounding is a failure.

## Results

Copy a row per run and per format. Result: PASS / FAIL / PARTIAL / NOT RUN. Leave a row
NOT RUN rather than guessing.

| Date | Live version | macOS | Format (VST3 / AU) | Nocturne commit | Checks | Result | Notes |
|---|---|---|---|---|---|---|---|
| | | | | | | | |

## Reporting a failure

Open a GitHub issue (`gh issue create --label area:testing`), one per failure, with:

- the check (for example "M8 step 2"), the format, Live version and build number, macOS
  version, Mac model, audio interface, sample rate and buffer size;
- the Nocturne commit (`git rev-parse HEAD`) and the output of `./scripts/doctor.sh`;
- what you expected and what happened; a screen recording or a short render if the
  problem is audible;
- Live's `Log.txt` (`~/Library/Preferences/Ableton/Live 12.x.x/Log.txt`) and any crash
  report from `~/Library/Logs/DiagnosticReports/` that names Live or Nocturne;
- the scratch Set, if it is small (never one of your own projects).

Then record the issue number in the Results table.

## The doc test

`tools/analysis/tests/test_ableton_checklist.py` (run by CI's Python job) reads the §17
list from [MASTER_PLAN.md](../MASTER_PLAN.md) and the table between the `checklist`
markers above. It fails if a §17 item has no row, appears twice or is misspelled; if a
status is not VERIFIED, PARTIAL or MANUAL; if a VERIFIED or PARTIAL row names no test
(a backticked file that exists plus a quoted test or CI step name found in that file);
if a quoted name is not in the files its row cites; if a PARTIAL or MANUAL row has no
manual check, or names one that has no `### M<n>` section; if a manual section is not
used by any row; or if the table claims a MEASURED result. It does not check that the
manual steps are right: that is what running them in Live is for.
