# GUI design system

Status: NOC-GUI-001 (#50), with the gold knob (#52), the 7-segment display and LEDs (#53), the cached walnut frame and panel renderer (#51) and the panel layout after the approved concept (#54). Defines the palette, typography, spacing and the custom JUCE LookAndFeel. All of it is original work for Nocturne. No Sequential or Steinway logos, trademarks or images are used, and the concept image is used only as a style reference.

Concept (docs/MASTER_PLAN.md §8, `assets/design/nocturne-concept-approved.webp`): "an analog synthesizer with the poise of a concert grand". Piano-black panel, gold/brass knobs, thin gold section lines and gold lettering, subtle red LEDs, walnut frame, red 7-segment displays and a script "Nocturne" logo at the bottom right.

## Where it lives

| File | Role |
|---|---|
| `src/gui/DesignSystem.h` | tokens: `palette::`, `type::`, `metrics::`. The only place colours, font sizes and the grid are defined. |
| `src/gui/NocturneLookAndFeel.{h,cpp}` | `juce::LookAndFeel_V4` subclass: knobs, LED switches, section outlines, selectors, menus, bundled typefaces. Everything is vector-drawn. |
| `src/gui/GoldKnob.{h,cpp}` | the knob control (NOC-GUI-003, #52): drag, wheel, fine, reset, read-out, keyboard, accessibility, host gestures. |
| `src/plugin/ParameterText.{h,cpp}` | value text of the float parameters (units, note names) and its inverse, used by the host and the knob read-out. |
| `src/gui/SevenSegmentDisplay.{h,cpp}` | the red 7-segment read-out (#53): glyph table, text layout, number formatting, vector drawing. |
| `src/gui/Led.{h,cpp}` | the LED component (#53): round or rectangular, off / dim / on, optionally bound to a parameter. |
| `src/gui/ParameterReadout.{h,cpp}` | the editor's footer read-out (#53): a 4-digit display of the parameter that changed last, with its name. |
| `src/gui/PanelRenderer.{h,cpp}` | the editor background (#51): walnut frame, piano-black face with gloss, footer rule, logotype; rendered once per size and scale, then blitted. |
| `src/gui/PanelSections.h` | the panel layout (#54): sections in panel order, each with its row placement (`Place`), and per control its caption and widget (`Widget`). Every parameter is listed; none is hidden. Parameters it does not list yet are shown in a trailing "More" section. |
| `src/gui/LedSelector.{h,cpp}` | a choice parameter as a column of LEDs with legends (#54): the LFO shape (waveform legends) and the filters' key amounts. |
| `src/gui/NocturneEditor.{h,cpp}` | the plug-in editor. It shows every parameter on the LookAndFeel, replacing JUCE's generic editor. |
| `assets/fonts/` | bundled OFL fonts, their licences and provenance (`assets/fonts/README.md`). |

## Palette

From MASTER_PLAN §8. `palette::` in `DesignSystem.h`; the test "Design tokens match the approved palette" pins each value.

| Token | Hex | Use |
|---|---|---|
| `pianoBlack` | `#080808` | panel face, window background, selector and menu fill, knob pointer |
| `panelBlack` | `#111110` | section fill; switch caps are derived from it |
| `brassGold` | `#C5A15C` | knob body, section lines, all lettering |
| `highlightGold` | `#F1D28B` | knob dome highlight, highlighted menu text |
| `darkGold` | `#715022` | knob shading and knurl, selector and menu borders, menu highlight |
| `walnut` | `#4B281A` | frame body (#51) |
| `walnutHighlight` | `#825233` | frame: lit outer edge, early-wood grain lines (#51) |
| `walnutDark` | `#26120B` | frame: late-wood grain lines, pores, the lip at the face (#51); not in MASTER_PLAN §8, added for the grain |
| `ledRed` | `#E62E27` | lit LEDs, 7-segment digits (#53) |
| `displayBg` | `#130504` | 7-segment display window (#53) |

Derived colours are computed from these tokens instead of being new hex values: the unlit LED is `ledRed` at 28 % brightness (`ledOff()`), the dim LED `ledRed` at 60 % brightness (`ledDim()`), an unlit 7-segment segment `displayBg` mixed 12 % towards `ledRed` (`segmentOff()`), and the switch cap is a gradient from `panelBlack.brighter(0.7)` to `pianoBlack`.

## Typography

| Role | Face | Size (px at scale 1) | Tracking | Case |
|---|---|---|---|---|
| Section title | Tenor Sans | 13 | 0.14 | upper |
| Control caption | Tenor Sans | 10.5 | 0.08 | upper; wraps to 2 lines and is never squeezed |
| Values, selectors | Tenor Sans | 12 (menus 13) | 0 | as written |
| Footer group title (#54) | Tenor Sans | 11.5 | 0.14 | upper |
| LED-column legend (#54) | Tenor Sans | 9 | 0.08 | upper, at most 4 characters |
| Logotype "Nocturne" | Pinyon Script | 50 (40 before #54) | 0 | as written |

Both faces are SIL OFL 1.1, bundled unmodified and compiled in as binary data. `NocturneLookAndFeel::getTypefaceForFont` maps every font request to a bundled face, so the panel never falls back to a system font. That keeps the look the same on every Mac and makes the snapshot test deterministic. Tenor Sans was chosen for its classical, wide capitals, which suit gold lettering on black. Pinyon Script is a formal copperplate script for the logotype.

## Components

- **Gold knob** (`drawRotarySlider`): soft contact shadow; knurled skirt with 48 knurl lines and a brass-to-dark-gold gradient; domed cap with a radial gradient whose highlight is at the upper left; dark pointer with rounded ends; 11 gold scale dots. Travel is `setRotaryParameters(1.2π, 2.8π)`, i.e. 288° with the gap at the bottom. Disabled knobs are drawn at 40 % alpha. The drawing is `NocturneLookAndFeel::drawGoldKnob`, shared by `drawRotarySlider` and `GoldKnob`.
- **GoldKnob** (NOC-GUI-003, #52): every knob in the editor. It holds a `juce::ParameterAttachment` to its parameter, so every edit is reported to the host inside a gesture.
  - *Drag*: vertical; 200 px sweep the whole range, up = more. Shift or Cmd (Ctrl on Windows/Linux) is fine at 1/10 of that, and the modifier can change mid-drag without a jump. The drag position is kept unsnapped, so slow drags still move stepped parameters. One drag = one gesture. It opens on the first movement and closes on mouse-up, or when the knob is disabled or destroyed. A click without movement sends nothing.
  - *Wheel*: 0.15 of the range per unit of wheel delta (fine with the same modifiers). It honours reversed ("natural") scrolling, and Shift+wheel arrives as a horizontal delta on macOS. A wheel notch always moves a stepped parameter by at least one step; trackpad scrolling accumulates. Each wheel event is one complete gesture.
  - *Double-click*: resets to the parameter's default as one gesture. A press that JUCE counts as a second click (within 400 ms and 8 px) starts dragging only after JUCE's drag threshold (4 px). So jitter cannot undo the reset or add a gesture, and a quick second stroke after a drag still works.
  - *No nested gestures*: a key or accessibility edit during a drag becomes part of the drag's gesture, and the drag continues from the new value. The wheel is ignored while the button is down.
  - *Keyboard* (the knob takes focus on click or Tab): ↑/→ and ↓/← move one step (one interval for stepped parameters, else 1 % of the range; Shift = 0.1 %). Page Up/Down move 10 % (rounded to whole steps), Home/End go to minimum/maximum. Each key is one gesture. A highlight-gold focus ring is drawn only for keyboard focus.
  - *Read-out*: while the knob is hovered or dragged, a black plate with a dark-gold border and highlight-gold value text (Tenor Sans 12) sits over the caption. It is added to the editor, so it is never clipped by the section, and it is kept inside the editor. Its text is the parameter's own text: Hz/kHz for the cutoffs, ms/s for envelope and glide times, cents and semitones for the oscillators, signed % for bipolar amounts, % for master volume, note names (C4 = 60) for the chord-memory notes, choice names for stepped choices, and the hardware value otherwise. LFO Frequency is still shown as its hardware value: with clock sync on, the same knob selects a division, so a Hz text would be wrong half the time (left for #53). `GoldKnob::setFormatter` can override it per knob. The units come from the engine curves in `HardwareMapping.h`, which are INFERRED. They describe what Nocturne does, not measured Prophet-6 values.
  - *Accessibility*: slider role; title = parameter name; description = "Section: Caption"; help text explains the gestures. The value interface reads the formatted text, and its setters (number or typed text, e.g. "1 kHz", "E3") edit as one gesture. Typed text that does not parse (not starting with a number, or not a note name) is ignored by the knob. The host still needs a number for such text, so it gets the range minimum, or C4 for note parameters (`textToValue`).
- **LED switch** (`drawToggleButton`): red LED above a small black rectangular cap, caption below, laid out like a knob cell so the rows line up. In the editor the LED is an `Led` component (child of the button, component ID `<parameter ID>.led`) bound to the switch's parameter, and the button carries the `NocturneLookAndFeel::externalLedProperty` so the LookAndFeel does not draw a second LED. A plain `ToggleButton` without that property still gets the LookAndFeel LED (the LookAndFeel specimen).
- **Section** (`drawGroupComponentOutline`): a raised plate (#51, strengthened in #54): a vertical gradient from `panelBlack.brighter (metrics::sectionPlateLift)` (0.45) at the top to `panelBlack`, at 85 % alpha (`metrics::sectionFillAlpha`) so the face's gloss still shows through faintly, with a 1 px white line at 8 % (`sectionPlateEdgeAlpha`) inside the top edge; 1 px `brassGold` outline at 85 % alpha (`sectionOutlineAlpha`), 3 px corner radius, title at the top left. The plate top is at least 20 brightness levels above the face around it and no brighter than 0x50 (tested), so the sections read as plates without turning grey.
- **Footer group** (#54): a `GroupComponent` with `NocturneLookAndFeel::bareSectionProperty` set draws no plate and no outline, only its title in small gold capitals above its controls, like the concept's BANK / PROGRAM headings. Glide and Voice use it.
- **LED selector** (`LedSelector`, #54): a choice parameter as a column of `Led` components (round, 6 px lamp), one per choice, each bound to the parameter with `Led::whenChoice (k)` (component ID `<parameter ID>.led<k>`), with a legend beside it: a small gold waveform for the LFO shape (triangle, saw, reverse saw, square, random), else the choice name in capitals cut to four characters (`OFF`, `HALF`, `FULL`). A click on a row selects it; ↑/← and ↓/→ step (clamped), Home/End go to the ends. With Cmd, Ctrl or Alt held the keys are passed on to the host. While disabled it ignores clicks, keys, accessible text and the press action. Each edit is one complete gesture through a `ParameterAttachment`, so the column follows automation on the message thread. Accessibility: combo-box role, title = parameter name, value = the choice name (settable by name or by 1-based number), press = next choice; every change of selection, from any source, sends `AccessibilityEvent::valueChanged` as JUCE's ComboBox does (and so does `GoldKnob` on every change of value, as JUCE's Slider does). The keyboard focus ring is drawn only for keyboard focus.
- **Selector** (`drawComboBox`): `pianoBlack` fill, `darkGold` border (gold when focused), gold triangle arrow. Menus use the same colours.
- **LED** (`Led`, drawn by `NocturneLookAndFeel::drawLed`, #53): a round lamp (diameter = the shorter side of its lamp area) or a rectangular one (rounded 1 px), in `ledRed` by default (the concept shows no other LED colour). States: *off* (`ledOff`, faint highlight), *dim* (60 % brightness, faint halo) and *on* (full red, white highlight, halo). The halo is one radial gradient fill around the lamp and can be turned off. `setLampSize` sets the lamp inside the component; the rest of the component is room for the halo. `bindToParameter (param, rule)` makes the LED follow a parameter: `Led::whenOn()` (value ≥ 0.5, for switches) or `Led::whenChoice (k)` (for "choice k is selected"). The binding is a `juce::ParameterAttachment`, so a change made on the message thread updates the LED at once and a change from any other thread (host automation on the audio thread) is posted to the message thread; nothing on the audio thread touches the GUI. Accessibility: label role, value "Off" / "Dim" / "On". The editor's switch LEDs are marked not accessible, because the switch already reports its state.
- **7-segment display** (`SevenSegmentDisplay`, #53): a fixed number of digit cells, each seven hexagonal segments plus a decimal point, drawn as paths (no font), leaning right by `metrics::segmentSlant` like the concept's program display. The window is `displayBg` with a faint dark-gold border. Unlit segments are drawn in `segmentOff()`, so the "8." pattern is dimly visible, as on a real LED display. Lit segments are `ledRed`, with an optional glow: one stroke of the lit outline at 22 % alpha, so its cost does not depend on the number of digits lit. The paths are built in `resized()`; a repaint fills two paths (unlit, lit) and strokes one.
  - *Glyphs*: `0-9 A b C c d E F G H h J L n o O P r S t U u y - _` and space (`sevenseg::supportedCharacters`). A letter without its own glyph borrows the other case's (`a` → `A`, `N` → `n`, `T` → `t`, …). `O` is the full-height O (for "OFF"), `o` the small one. `I`, `K`, `M`, `Q`, `V`, `W`, `X`, `Z` and all other characters are unsupported.
  - *Text*: one cell per character. `.` lights the point of the cell before it, or takes a blank cell when there is none (or that point is already lit). Shorter text is right-aligned, so numbers line up. Text that is too long or holds an unsupported character is refused: `setText` returns false, every cell shows a dash and `getStatus()` says why (`tooLong` / `unsupported`). `setValue (v, maxDecimals)` uses `formatNumber`, which drops decimals before it overflows and never shows "-0".
  - *Accessibility*: label role with a read-only text value interface. The value is `setAccessibleText` if set, else the text as requested (also when it was refused and dashes are shown).
- **Value read-out** (`ParameterReadout`, #53): a 4-digit display in the footer strip, after the Glide and Voice groups and under a small gold "VALUE" title like theirs (#54), with the name of the parameter in gold beside it. It shows the parameter that changed last, for any reason: a panel control, host automation, MIDI, or a state load (the last parameter written wins). It holds one `ParameterAttachment` per parameter, so it too is updated on the message thread only. The display shows switches as "On" / "OFF", choices as their 1-based number, and float parameters as their hardware value (the value the knob sets), as an integer, or with up to two decimals when the range is no wider than 10 (Master Volume 0–1). Every parameter's text fits four digits at its minimum, middle and maximum (tested). The accessible value is "<parameter name>: <value text>", with the units from `ParameterText` (the same text as the knob read-out). Until a parameter changes, the display is blank (unlit segments only).

## Panel background (`PanelRenderer`, NOC-GUI-002, #51)

The editor's `paint()` draws nothing itself: it asks the `PanelRenderer` to blit the background, and the sections, knobs and read-out are drawn over it.

- **Walnut frame**: `metrics::frameThickness` (20 px since #54, about 1.5 % of the width as in the concept; 10 px in #51) of wood on all four sides, inside the 28 px `panelMargin`, which leaves 8 px of piano-black face between the wood and the sections. The two side cheeks run the full height over the ends of the top and bottom rails, as in the concept. Each piece has its grain along its length. The grain is procedural: a base gradient (lit outer edge, `walnut` middle, darker inner lip), about one grain line per 1.1 px across the piece that all follow one slow "figure" wave plus a small wave of their own (70 % dark late wood in `walnutDark`, 30 % lighter early wood in `walnutHighlight`), short dark pores, a varnish sheen and specular line along the outer edge, a dark outline outside and a dark lip where the wood meets the face. The random values come from a fixed-seed xorshift generator per piece, so the wood is deterministic: the same size gives the same pixels on a given platform (no photo assets). Across platforms the last bit of `std::sin` and of the float path rasteriser may differ between libm/CPU implementations; macOS CI has so far reproduced local references exactly.
- **Piano-black face** (`PanelRenderer::faceArea`: the bounds less the frame): `pianoBlack`, a soft lacquer sheen from the top, one broad diagonal reflection (white at most `metrics::faceGlossAlpha` = 7 %), and the frame's shadow on the face (`metrics::faceShadowDepth`, 5 px; deepest under the top rail).
- **Silk-screen**: the gold footer rule (`metrics::footerDividerInset` below the top of the footer, the divider between the section rows and the footer strip) and the script logotype at the bottom right, both moved here from the editor's `paint()`. The section outlines and titles stay with the LookAndFeel.
- **Footer** (#54): the rule is `footerDividerInset` (12 px) below the top of the 162 px footer. Under it, the footer groups (Glide, Voice) and the read-out sit in one strip, and the logotype (`PanelRenderer::logoArea`, just as wide as its text) is right-aligned level with their control band, as the concept's logotype is level with its PRESET switch.

**Caching.** `draw (g, bounds)` takes the context's physical pixel scale (`getPhysicalPixelScaleFactor`, limited to 0.25–8 by `sanitiseScale`). The cache is keyed on the logical size and the physical pixel size it covers, round(w × scale) × round(h × scale) (`physicalSize`): it renders only when one of them changes, so a scale change too small to change the pixel size reuses the image. The background is drawn by JUCE's software renderer into an image of exactly that pixel size (the same pixels whatever the host's graphics back end), converted once to the platform's native image type, and kept. Every later `paint()` is one image blit with the inverse of the context's scale, so each image pixel lands on one device pixel, also at fractional scales such as 1.1, 1.25 or 1.333 (no resampling), as long as the component's origin is on a whole device pixel (the editor's is at 0, 0). A Retina display (scale 2) gets a 2× image and stays sharp. The renderer holds one image: a size or scale change replaces it. It handles any size and scale (needed for resizing, #56). `prepare` and `draw` are message-thread only (`JUCE_ASSERT_MESSAGE_THREAD`).

Tests (`tests/integration/test_gui_panel.cpp`, `[gui][panel]`, and the panel snapshots in `test_gui_editor.cpp`):

1. **Geometry**: at 1360 × 1016, 900 × 600, 2000 × 1300 (scale 1), 700 × 520 (scale 2) and 1360 × 1016 (scale 1.5), the cached image has the scaled size, pixels in the middle of each frame piece and in two corners are walnut (warm brown: red > green ≥ blue), and the face centre and points just inside the frame shadow are near-black and neutral. 1.5 px either side of the frame edge are wood and not wood.
2. **Grain**: along the middle of the top rail the red channel varies (standard deviation > 3, more than 15 levels), so a flat fill fails.
3. **Determinism** (on this platform): two renders at 1× and at 2× are pixel-identical, and two independent renderers' caches equal the software render. The cache's image type is the platform's native type (`NativeImageType`), so the software image really is converted.
4. **Cache reuse**: the editor renders nothing before its first paint, renders once on the first paint, not again on three repaints (which are pixel-identical), once more after a height-only resize and after a width-only resize (the bottom rail and the right cheek move with them), once more after a resize of both (and not on its repaint), once more at scale 2 (cache 3000 px wide for a 1500 px editor; the frame is 2 × as many physical pixels), not for scale 2.0001 (same pixel size), again for 2.004 (3006 px), and again on the way back to scale 1.
4a. **Fractional scales** (1.1, 1.25, 1.333, 1.5, 1.75), through the software renderer and through the native context (CoreGraphics): the cache is exactly the rounded physical size, and every sampled frame pixel on all four sides that the editor covers fully equals the cached pixel (a resampled blit would blend the grain). Only the native context catches a blit a hair off 1:1, because the software renderer treats a transform within 0.2 % of a translation as one.
5. **paint() after the cache is warm** (scale 1 and 2): no render, and no more heap allocations than one plain `drawImage` of a same-sized image costs (JUCE's software renderer allocates one clip-region object per image blit; the test measures that floor with a counting `operator new` and requires it to be at most 1). A render would allocate an image and many paths.
6. **No overlap**: every section, control, caption and the footer read-out lies on the face, clear of the frame (with and without the "More" sections). The stricter #54 checks are in `test_gui_layout.cpp` (below).
6a. **±1 device pixel** (#207 review, #54): a scale change that moves the physical width by exactly one pixel (1360 → 1361 at 1.00044 and → 1359 at 0.99956, height unchanged) re-renders once, to exactly that width, and a repeat at the same scale does not; through the editor's `paint()` too. The fractional-scale test (4a) now reads the render count *before* calling `prepare()`, so it checks that `prepare()` reuses what `paint()` cached (it used to read it after, which made the check vacuous).
7. **Snapshots**: `panel_renderer_1x.png` (480 × 300) and `panel_renderer_2x.png` (960 × 600, the same panel at scale 2), from the renderer's cache, with the usual tolerance; `editor_default.png` was regenerated for the frame, the raised translucent section plates, and the read-out 5 px higher. #54 regenerated all three for the 20 px frame, the 162 px footer and the larger logotype.

Fault injection (#51, listed in the pull request): 16 mutants, each killed: cache never reused, cache ignoring a size change, cache ignoring a height-only or a width-only change, the image not converted to the native type, a blit stretched to the bounds instead of 1:1, scale always 1×, frame missing, grain missing, a random grain seed, `paint()` rendering every time, a walnut face, a frame thicker than the margin, the read-out over the bottom rail, gloss removed, and an editor that paints no panel.

## Grid

The `metrics::` values are logical pixels at scale 1. Knob cells are 72 px wide, switch cells 54 px (66 before #54; the concept's switches are narrower than its knobs), selector cells 104 px, LED-column cells 56 px, and every cell is 92 px tall: a 66 px control band plus a 26 px caption band. A cell is widened in 2 px steps until its caption fits in at most two lines, never squeezed, with `captionInset` (5 px) clear on either side, so neighbouring captions are at least 10 px apart. Captions are also *drawn* in that inset width (the caption label's border, `NocturneLookAndFeel::switchCaptionArea` for switches), so they wrap exactly where the layout measured them and alike in every section ("LP FILTER" and "HP FILTER" both take two lines in a switch cell) (`NocturneEditor::captionLines` does the word wrap; "KEYBOARD", for example, widens its switch cell, and "PULSE WIDTH" wraps). Sections have a 26 px title band and 8 px padding, with 10 px gaps between them in a row and 14 px (`rowGap`) between rows. Rows are 1304 px wide (`maxRowWidth` = 1360 − 2 × 28); within a row, spare width is spread evenly so every row is flush on both sides. The editor is 1360 × 1016 px (`editorWidth`; the height grows a row at a time only if "More" sections are needed).

The layout tokens added by #54 (`metrics::` unless noted):

| Token | Value | Use |
|---|---|---|
| `switchCellWidth` / `choiceCellWidth` | 54 / 104 px | switch and selector cells (66 / 112 before #54) |
| `ledColumnCellWidth` | 56 px | an LED-column (LedSelector) cell |
| `captionInset` | 5 px | a caption's clearance from the sides of its cell |
| `rowGap` | 14 px | between section rows |
| `panelMargin` | 28 px | the frame plus 8 px of face around the sections |
| `editorWidth`, `maxRowWidth` | 1360, 1304 px | the editor and a row of sections |
| `footerHeight` | 162 px | from the end of the rows to the bottom edge |
| `footerDividerInset` | 12 px | the gold rule below the top of the footer |
| `footerGroupInset` | 4 px | a footer group's top below the rule |
| `footerTitleBand` | 18 px | a footer group's (and the read-out's) title above its cells |
| `footerGroupGap` | 24 px | between footer groups and before the read-out |
| `type::footerTitleHeight` | 11.5 px | footer titles ("GLIDE", "VOICE", "VALUE") |
| `type::legendHeight` | 9 px | LED-column legends |
| `sectionPlateLift`, `sectionFillAlpha`, `sectionPlateEdgeAlpha`, `sectionOutlineAlpha` | 0.45, 0.85, 0.08, 0.85 | section plate strength |

## Panel layout (NOC-GUI-005, #54)

The concept (`assets/design/nocturne-concept-approved.webp`) shows about 35 controls in two rows of sections over a performance strip: Poly Mod, Oscillator A, Oscillator B, Mixer, Filter; LFO, Env (Filter), Env (Amplifier), HP Filter, Aftertouch, Vel; then Glide, Unison, the Bank and Program displays, Select 1–8, Write, Globals, Preset and the logotype. Nocturne has 103 parameters, about three times as many, and its sections are wider (Poly Mod alone has 7 controls). The concept's first row would need about 1 900 px with Nocturne's controls, more than a 1920 × 1080 screen allows with the window's frame. So the editor keeps 1360 × 1016 and keeps the concept's **reading order**, re-flowed:

| Row | Sections | In the concept |
|---|---|---|
| 1 | Poly Mod · Oscillator 1 · Oscillator 2 | row 1, left |
| 2 | Mixer · Filter · HP Filter · Velocity | row 1 right; HP Filter and VEL from row 2 |
| 3 | LFO · Env (Filter) · Env (Amplifier) | row 2, left |
| 4 | Aftertouch · Arpeggiator · Sequencer | Aftertouch from row 2; the rest is not in the concept |
| 5 | Effects · Vintage | not in the concept |
| 6 | Chord · Globals · Master | not in the concept |
| footer | Glide · Voice, the value read-out, the logotype | the performance strip (GLIDE, UNISON, displays, logotype) |

- **Velocity** is the concept's VEL section: the LPF, HPF and amp velocity switches and the velocity curve, which used to sit in Filter, HP Filter, Env (Amplifier) and Globals. The aftertouch curve moved from Globals to Aftertouch for the same reason.
- **LED columns** replace three selectors, as the concept draws the LFO shape: LFO Shape (with waveforms) and the LPF and HPF key amounts (Off / Half / Full). Every other choice is still a selector (see Known gaps).
- **Footer strip**: Glide (switch, rate, mode) and Voice (unison, unison mode, key mode, pan spread) are footer groups with small titles and no plates, under the gold rule, like the concept's GLIDE knob and UNISON switch. The 7-segment read-out (#53) follows them, where the concept has its displays.
- Rows 4–6 hold the sections the hardware concept lacks (arpeggiator, sequencer, effects, vintage, chord memory, globals, master) as the same gold-outlined plates, so the panel reads as one instrument.
- `Place::newRow` in the table starts each row, so a section added to a row cannot silently push the rest down; a row that overflows still wraps (and the size test then fails).

**No hidden parameters.** Every one of the 103 parameters has exactly one control (tested). There is deliberately no "hidden" list: the non-automatable parameters (Chord Learn, Sequencer Record, Rest/Tie, Step Back and the stored chord) are exactly the ones whose only interface is this panel, so they must be shown (#54 review).

**Accessibility.** Every control is accessible, its title is its parameter's name (as the host shows it) and its description is "<Section>: <Caption>", e.g. "Velocity: HP Filter". Roles: knobs are sliders, switches toggle buttons, selectors and LED columns combo boxes. Switches and selectors announce through JUCE's own handlers; knobs and LED columns through their own, which also report value changes.

## Editor scope

The editor lays out every parameter in `PanelSections.h` order, in the rows above. Other issues append parameters to `src/state/ParameterSchema.h` in parallel. So that such a parameter is never left without a control, the editor adds any schema parameter the table does not list to trailing **More** sections (each at most one row wide), captioned with the parameter's name. Giving it a proper place in the table is a later, reviewed visual change. It is fully operable: each control has an `AudioProcessorValueTreeState` attachment, and its component ID is the parameter ID. A knob's or selector's caption label has the ID `<parameter ID>.caption`; switches draw their caption from the button text. These later issues are **out of scope** here: the preset browser (#55), and MIDI learn, undo/redo, resizing and Retina scaling (#56).

## Tests (`tests/integration/test_gui_editor.cpp`, in `nocturne_plugin_tests`)

1. **Every control drives a real parameter.** The test walks the editor's component tree. For every slider, button and selector, it checks that the component ID is a parameter in the processor's layout and is used only once. It moves the control and checks that the parameter follows, then sets the parameter (as automation would) and checks that the control follows. Finally it checks that every parameter in the layout has a control, and that every control and caption lies fully inside the editor.
2. **The section table** names only schema parameters, each at most once. Schema parameters it does not list are reported as warnings.
3. **The "More" fallback**: an editor built from a deliberately incomplete table still has exactly one attached control per schema parameter, and the unlisted ones are in "More" sections with the parameter name as caption. The fallback splits them into several "More" sections, each no wider than one row (1304 px). The test checks that there is more than one and that every control is inside the editor, so a long tail of unlisted parameters cannot run off the fixed-size window.
4. **Captions**: every control shows the caption the section table gives it (button text for switches, the `.caption` label for knobs and selectors).
5. **The palette tokens** equal the MASTER_PLAN hex values.
6. **The typefaces** are the bundled ones, and default, label and script fonts resolve to them.
7. **Snapshots.** (The panel renderer's own snapshots are listed under *Panel background* above.) The editor built from the section table alone, without the "More" fallback, so that parameters appended by other issues do not change it (`tests/fixtures/gui/editor_default.png`, 1360 × 1016) and a LookAndFeel specimen (`tests/fixtures/gui/lookandfeel_specimen.png`: knobs at 0, ¼, ½, ¾ and 1 of their travel, a switch off and on, a selector) are rendered offscreen with JUCE's software renderer. The test compares them with the stored references.

8. **Gold knob** (`tests/integration/test_gui_knob.cpp`, `[gui][knob]`): simulated mouse drag (coarse, fine, mid-drag modifier change, slow drags on a stepped parameter, clamping), wheel (both directions, reversed, fine, stepped notch, trackpad accumulation), double-click reset and keyboard keys. Each must move the bound parameter by the documented amount, and a parameter listener counts exactly one begin and one end per gesture (never nested, never an end without a begin). A drag open when the knob is destroyed is ended. The tests also cover the read-out (hover, automation, drag, position inside the editor for every knob), the accessibility interface of every knob, value text (units, choices, note names) and its round trip, and that every editor knob is a GoldKnob. `gold_knob_specimen.png` pins the read-out plate (a Hz value and a note name), the focus ring and a disabled knob.

9. **7-segment display and LEDs** (`tests/integration/test_gui_display.cpp`, `[gui][display]` / `[gui][led]`, #53): the glyph table against an independent table in the test written as segment letters (every printable ASCII character must have a glyph exactly when that table lists it, including the other-case fallbacks); layout of text (right alignment, decimal points, too-long and unsupported text shown as dashes); number formatting; the display's accessibility value; LED states and accessibility; an LED bound to a switch and to each choice of a choice parameter following the parameter, also when the parameter is set from another thread (nothing changes until the message loop runs); every editor switch having its own LED bound to its parameter, following host automation (both threads) and clicks; the read-out text for each kind of parameter; and the editor read-out following the last changed parameter (automation on the message thread and from another thread, and a knob edit), with the name label and the accessible value. The test binary is built with `JUCE_MODAL_LOOPS_PERMITTED=1` so these tests can run the message loop. `seven_segment_specimen.png` (536 × 180) pins every glyph, decimal points, a display without glow, a refused text (dashes), and round and rectangular LEDs off, dim, on and on without halo.

   With #53, `editor_default.png` changed in two ways: the footer has the blank 4-digit read-out at the left, and every switch LED (31 switches) is now an `Led` component, placed 0.2 px lower than the LookAndFeel drew it. That sub-pixel move changes the edges of the 29 unlit LEDs by at most 11/255 per channel and of the two lit ones (Osc 2 Keyboard, Amp Env Velocity, with their halo) by at most 35/255. Nothing else moved.

   Fault injection (#53, listed in the pull request): 15 mutants, each killed by these tests: a wrong segment bit in '3' and in 'b', the LED rule inverted, an LED that does not show the value when bound, a read-out that is not refreshed, left-aligned text, points that never merge, too-long text accepted, unsupported characters shown blank, "-0" kept, the read-out's On/OFF swapped, the accessible text override ignored, editor LEDs bound to the wrong parameter, lit segments drawn in the unlit colour, and a dim LED drawn as on.

10. **Panel layout** (`tests/integration/test_gui_layout.cpp`, `[gui][layout]`, #54):
    - *exactly one control per parameter*: for each of the schema's parameters, the full editor has exactly one control with that ID; no control has a non-parameter ID; nothing falls through to "More".
    - *both directions*: for every parameter, moving its control twice (there and back) changes the parameter to the control's position, and setting the parameter to 0, 1 and 0.37 moves the control to the (snapped) value the parameter holds.
    - *concept order*: the sections' rows, top to bottom and left to right, are exactly the table above; rows are flush with the margins; Glide and Voice are bare footer groups below the gold rule, every other section is above it, and so is nothing else; the read-out is below it; the editor is 1360 × 1016 and fits 1920 × 1040.
    - *no overlaps*: in the full editor and in one built from a partial table (with "More" sections), no two of the controls, captions, the read-out and the logotype intersect; each control and caption is inside its section, below the title band; everything is at least 4 px inside the face; sections keep at least the section gap apart; every caption is drawn `captionInset` in from its cell's sides and fits that width in at most two lines without squeezing (`captionLines`, itself tested on short cases), its band is at least two font heights tall, and "LP FILTER" and "HP FILTER" wrap alike in every section; the "VALUE" title sits above the read-out.
    - *frame*: `frameThickness` is 20, and the rendered editor is wood at 2, 10 and 18 px from each edge and not at 22 and 25 px.
    - *plates*: each section plate's top is at least 20 levels brighter than the face just above it, and at most 0x50.
    - *accessibility*: every control is accessible; its title and its handler's title are the parameter name, its description "<Section>: <Caption>", and its role the one for its type (slider, toggle button, combo box). With the editor on the desktop (a native peer; skipped with a warning where there is no window server) every control's live `getAccessibilityHandler()` exists, is not ignored, and has that role and title. Knobs and LED columns send one value-changed notification per change of value (from the control or from automation) and none for an unchanged write.
    - *LED selector*: a click selects its row as one gesture (one begin, one end); exactly the selected LED is on; rows stack without overlap; keys (up/down and left/right) step and clamp, and pass Cmd/Ctrl/Alt + arrow on to the host; automation moves it; the accessible value reads and sets the choice by name or number (and ignores other text); press steps as one gesture; a disabled column ignores clicks, keys, accessible text and the press action; legends are cut to short capitals.

    The LED test in `test_gui_display.cpp` now allows the LED columns' LEDs (one per choice, each bound to its selector's parameter: 11) besides one LED per switch.

    Fault injection (#54, listed in the pull request): 27 mutants after the review, each killed: a switch left unbound, two controls on one parameter, a parameter dropped from the table, cells overlapping by 8 px, LED-column rows taller than the column, a 12 px frame, an LED column that ignores the parameter, one that does not write it, one whose click selects the wrong row, one that ignores left/right, one that swallows Cmd+arrow, a disabled one that still writes, knobs or LED columns that do not notify assistive technology, every selector made inaccessible, a lost accessible description, flat plates, Glide back in the rows, squeezed captions, cells not widened for their captions, a one-line caption band, switch captions drawn over the full cell width, the VALUE title over the read-out, a switch with the wrong parameter ID, the logotype over the footer controls, a cache that ignores a 1 px change of the physical size, and a `paint()` that caches another size than `prepare()` asks for.

### Snapshot tolerance

A pixel counts as different when any ARGB channel differs by more than 24 out of 255. The test passes only when **no** pixel is different and the mean absolute channel difference is at most 0.05. The per-channel margin absorbs anti-aliasing and rounding noise. There is no fractional pixel allowance, because a one-letter caption change moves only about 20–200 pixels of the 1.4-megapixel editor image. A 0.01 % allowance let "Fine" → "Fime" and "Slop" → "Stop" through. Rendering is deterministic: CI (`macos-15`, PR #129) reproduced the references made on a local Mac with zero difference. Checked by injecting faults (listed in the NOC-GUI-001 pull request):

- these one-letter caption typos each fail the editor snapshot: "Env Amt" → "Env Ant", "Fine" → "Fime", "Slop" → "Stop", "Amp" → "Amps", "Resonance" → "Resonanse";
- a 15° knob-pointer offset fails both snapshots;
- an LED colour change fails the specimen snapshot and the palette test;
- dropping a parameter from the table fails the editor snapshot.

The caption test compares each control with the table, so a typo in the table itself is caught by the snapshot, not by the caption test.

A missing reference fails the test. On failure the test writes `actual_<name>.png` and `diff_<name>.png` (changed pixels in red) to `build/<preset>/gui-snapshots/`. On CI, the plug-in job uploads that folder as the `gui-snapshots-<sha>` artifact when a step fails.

### Updating references

After an intended visual change:

```bash
cmake --build --preset release --target nocturne_plugin_tests
NOCTURNE_UPDATE_SNAPSHOTS=1 ./build/release/nocturne_plugin_tests_artefacts/Release/nocturne_plugin_tests "[snapshot]"   # rewrites, then FAILS on purpose
./build/release/nocturne_plugin_tests_artefacts/Release/nocturne_plugin_tests "[snapshot]"                               # must pass
```

Look at the new PNGs before you commit them. A reference update is a design change, so it should be reviewed in the PR.

If the snapshots fail suddenly on CI and nothing in `src/gui` changed, the most likely cause is a change of runner image (macOS, JUCE or font rasteriser), not a code fault. Look at the uploaded `actual_`/`diff_` images first. Regenerate the references only after a visual check confirms that the difference is rendering noise and not a real change.

## Known gaps outside this issue

- **Concept geometry.** The concept's two section rows cannot hold Nocturne's 103 controls at 1360 px (see *Panel layout*), so the rows are re-flowed in the concept's order. A wider or resizable panel (#56) could bring Mixer and Filter back into the first row.
- **Corner screws and the bottom rail.** The concept shows screws in the corners of the face and a slightly heavier bottom rail; neither is drawn (all four rails are `frameThickness`).
- **Choice LEDs.** Only LFO Shape and the two key amounts are LED columns. The other choices (curves, glide and unison modes, key mode, the arpeggiator's, effect types, output, quality) stay selectors: their lists are long or their names do not shorten to four characters.
- **Program / bank display.** The concept's BANK and PROGRAM displays and its SELECT 1–8, WRITE, GLOBALS and PRESET buttons need a program slot in the plug-in state, which does not exist yet (the processor has one program). They come with the preset browser (#55); the footer has room for them between the read-out and the logotype.
- **LFO Frequency text.** The knob read-out still shows LFO Frequency as its hardware value (see the knob section); the 7-segment read-out does the same for every float parameter.

- **pluginval with the editor.** CI runs pluginval with `--skip-gui` (no window server on the runner), so on CI the editor is exercised only by the offscreen tests above. Running `./scripts/validate.sh` without `--skip-gui` on a Mac opens the editor too; that is a local check, not a CI one. Tracked in #181.
- **Font licences in release packages.** The OFL texts sit next to the fonts in the repo, and the embedded TTFs carry the OFL notice and URL in their name tables. Copying `assets/fonts/*/OFL.txt` and `THIRD_PARTY_NOTICES.md` into the release archives belongs to the packaging work (NOC-REL-003, #68). PR #179 ships each `assets/fonts/<Family>/OFL.txt` as `licenses/fonts/<Family>/OFL.txt` in every release zip.
