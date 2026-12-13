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
inline constexpr float logoHeight = 40.0f;
} // namespace type

/** Layout grid, in logical pixels at scale 1. */
namespace metrics
{
inline constexpr int knobCellWidth = 72;
inline constexpr int switchCellWidth = 66;
inline constexpr int choiceCellWidth = 112;
inline constexpr int cellHeight = 92;
inline constexpr int knobDiameter = 46;
inline constexpr int labelHeight = 26; // two lines of caption
inline constexpr int readoutHeight = 18; // knob value read-out plate (over the caption)
inline constexpr int sectionTitleBand = 26;
inline constexpr int sectionPadding = 8;
inline constexpr int sectionGap = 10;
inline constexpr int panelMargin = 16;
inline constexpr int footerHeight = 58;
inline constexpr int maxRowWidth = 1328; // sections wrap to a new row beyond this
inline constexpr int displayHeight = 38; // footer 7-segment display window (#53)
inline constexpr int displayDigitWidth = 24; // one digit cell of that display, with its point
inline constexpr int displayNameWidth = 260; // the parameter name next to it
inline constexpr float segmentSlant = 0.08f;    // italic lean of the digits (x per unit of height)
inline constexpr float switchLedDiameter = 7.0f;
inline constexpr float sectionCornerRadius = 3.0f;
inline constexpr float lineThickness = 1.0f;

// Panel renderer (#51). The walnut frame sits inside panelMargin, so the
// sections keep their place; frameThickness < panelMargin leaves a strip of
// piano-black face between the wood and the section outlines.
inline constexpr int frameThickness = 10;       // walnut on all four sides
inline constexpr float faceShadowDepth = 5.0f;  // the frame's shadow falling on the face
inline constexpr float faceGlossAlpha = 0.07f;  // strongest white of the face's gloss
inline constexpr float sectionFillAlpha = 0.75f; // section fill over the face, so its gloss shows through
inline constexpr float sectionPlateLift = 0.3f; // section plate top: panelBlack.brighter (this), fading down
inline constexpr float sectionPlateEdgeAlpha = 0.06f; // faint lit top edge inside a section outline
inline constexpr int footerDividerInset = 6;    // gold rule below the top of the footer
} // namespace metrics
} // namespace nocturne::gui
