// Nocturne GUI design system (NOC-GUI-001): the one place for colours, type
// and spacing. Components and the LookAndFeel read these tokens; nothing in
// src/gui hard-codes a colour or a font size. See docs/architecture/GUI_DESIGN_SYSTEM.md.
#pragma once

#include <juce_graphics/juce_graphics.h>

namespace nocturne::gui
{
/** Palette from docs/MASTER_PLAN.md §8 (approved concept). ARGB, fully opaque. */
namespace palette
{
inline const juce::Colour pianoBlack { 0xff080808 };    // window / deepest background
inline const juce::Colour panelBlack { 0xff111110 };    // panel surface, section fill
inline const juce::Colour brassGold { 0xffc5a15c };     // knobs, lines, lettering
inline const juce::Colour highlightGold { 0xfff1d28b }; // knob highlights, hovered text
inline const juce::Colour darkGold { 0xff715022 };      // knob shading, ticks, borders
inline const juce::Colour walnut { 0xff4b281a };        // frame
inline const juce::Colour walnutHighlight { 0xff825233 };
inline const juce::Colour ledRed { 0xffe62e27 };        // LEDs and 7-segment digits
inline const juce::Colour displayBg { 0xff130504 };     // 7-segment display window
inline const juce::Colour walnutDark { 0xff26120b };    // frame: late-wood grain lines, shadowed edges (#51)

/** Unlit LED: the LED red at low brightness, so off and on read as one part. */
inline juce::Colour ledOff() { return ledRed.withMultipliedBrightness (0.28f).withMultipliedSaturation (0.7f); }
/** Dim LED (#53): between off and on, for a secondary state. */
inline juce::Colour ledDim() { return ledRed.withMultipliedBrightness (0.6f); }
/** An unlit 7-segment segment (#53): the digit red, faint over displayBg. */
inline juce::Colour segmentOff() { return displayBg.interpolatedWith (ledRed, 0.12f); }
} // namespace palette

/** Typography. Both faces are SIL OFL 1.1, bundled from assets/fonts/. */
namespace type
{
inline constexpr const char* labelFamily = "Tenor Sans";   // panel lettering, values, menus
inline constexpr const char* scriptFamily = "Pinyon Script"; // the "Nocturne" logotype only

inline constexpr float sectionTitleHeight = 13.0f; // section names, upper case
inline constexpr float sectionTitleTracking = 0.14f;
inline constexpr float controlLabelHeight = 10.5f; // knob / switch captions, upper case
inline constexpr float controlLabelTracking = 0.08f;
inline constexpr float valueHeight = 12.0f; // combo boxes, menus, value read-outs
inline constexpr float logoHeight = 50.0f; // #54: closer to the concept's large script
inline constexpr float legendHeight = 9.0f;      // LED-column legends (#54)
inline constexpr float footerTitleHeight = 11.5f; // titles of the footer groups (#54), like the concept's BANK
} // namespace type

/** Layout grid, in logical pixels at scale 1. */
namespace metrics
{
inline constexpr int knobCellWidth = 72;
inline constexpr int switchCellWidth = 54;      // #54: narrower than the knob, like the concept's switches
inline constexpr int choiceCellWidth = 104;
inline constexpr int ledColumnCellWidth = 56;   // a choice as a column of LEDs (#54)
inline constexpr int cellHeight = 92;
// The sequencer's step editor (#205): 4 rows of 16 step cells, in groups of 4,
// over a caption band, in one panel cell of this width.
inline constexpr int stepCellWidth = 23;
inline constexpr int stepCellHeight = 16;
inline constexpr int stepGroupGap = 4;
inline constexpr int stepEditorCellWidth = 392;
inline constexpr int knobDiameter = 46;
inline constexpr int labelHeight = 26; // two lines of caption
inline constexpr int captionInset = 5; // a caption keeps this clear of its cell's sides (#54)
inline constexpr int readoutHeight = 18; // knob value read-out plate (over the caption)
inline constexpr int sectionTitleBand = 26;
inline constexpr int sectionPadding = 8;
inline constexpr int sectionGap = 10;   // between sections in a row
inline constexpr int rowGap = 14;       // between rows (#54)
inline constexpr int panelMargin = 28;  // frameThickness of walnut + 8 px of face around the sections (#54)
inline constexpr int editorWidth = 1360;
inline constexpr int footerHeight = 162; // from the end of the section rows to the bottom edge (#54)
inline constexpr int footerTitleBand = 18; // a footer group's title above its cells (#54)
inline constexpr int footerGroupInset = 4; // a footer group's top below the gold rule (#54)
inline constexpr int footerGroupGap = 24;  // between the footer groups and the read-out (#54)
inline constexpr int maxRowWidth = editorWidth - 2 * panelMargin; // 1304: sections wrap to a new row beyond this
inline constexpr int displayHeight = 38; // footer 7-segment display window (#53)
inline constexpr int displayDigitWidth = 24; // one digit cell of that display, with its point
inline constexpr int displayNameWidth = 240; // the parameter name next to it
inline constexpr float segmentSlant = 0.08f;    // italic lean of the digits (x per unit of height)
inline constexpr float switchLedDiameter = 7.0f;
inline constexpr float sectionCornerRadius = 3.0f;
inline constexpr float lineThickness = 1.0f;

// Panel renderer (#51). The walnut frame sits inside panelMargin, so the
// sections keep their place; frameThickness < panelMargin leaves a strip of
// piano-black face between the wood and the section outlines.
inline constexpr int frameThickness = 20;       // walnut on all four sides, as in the concept (#54)
inline constexpr float faceShadowDepth = 5.0f;  // the frame's shadow falling on the face
inline constexpr float faceGlossAlpha = 0.07f;  // strongest white of the face's gloss
inline constexpr float sectionFillAlpha = 0.85f; // section fill over the face, so its gloss shows through
inline constexpr float sectionPlateLift = 0.45f; // section plate top: panelBlack.brighter (this), fading down
inline constexpr float sectionPlateEdgeAlpha = 0.08f; // faint lit top edge inside a section outline
inline constexpr float sectionOutlineAlpha = 0.85f;   // the gold section outline (#54)
inline constexpr int footerDividerInset = 12;   // gold rule below the top of the footer

// MIDI learn, undo and scaling (#56).
inline constexpr float learnGlowRadius = 7.0f;  // the soft LED-red halo around a control waiting for a CC
inline constexpr float minEditorScale = 0.75f;  // the editor's size: 75 % ... 200 % of the logical panel
inline constexpr float maxEditorScale = 2.0f;
inline constexpr float editorScalePresets[] = { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f };

// Preset strip and browser (#55).
inline constexpr int presetGap = 10;            // between the BANK and PROGRAM displays and the arrows
inline constexpr int presetButtonWidth = 28;    // previous / next
inline constexpr int presetButtonHeight = 24;
inline constexpr int presetNameHeight = 22;     // the name, in the caption band under the displays
inline constexpr int browserWidth = 860;        // the browser plate over the panel
inline constexpr int browserHeight = 560;
inline constexpr int browserBankListWidth = 300;
inline constexpr int browserRowHeight = 24;
inline constexpr int browserButtonHeight = 28;
inline constexpr float browserBackdropAlpha = 0.72f; // piano black over the panel behind the plate
} // namespace metrics
} // namespace nocturne::gui
