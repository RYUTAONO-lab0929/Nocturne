// Red 7-segment read-out (NOC-GUI-004, #53): a fixed number of digit cells,
// each drawn as seven vector segments plus a decimal point (no font), in the
// concept's slightly slanted style. Unlit segments stay dimly visible, as on a
// real LED display. The optional glow is one extra stroke of the lit segments.
//
// Text rules (layoutText):
//   - every character becomes one cell; '.' lights the decimal point of the cell
//     before it (or takes a blank cell of its own when there is none, or when
//     that cell already has its point);
//   - supported characters are listed in sevenseg::supportedCharacters. A letter
//     not listed is tried in the other case ("a" -> "A", "N" -> "n"); 'O' is
//     the full-height O ("OFF"), 'o' the small one;
//   - text shorter than the display is right-aligned (numbers line up);
//   - text that does not fit, or holds an unsupported character, is refused: the
//     display shows a dash in every cell and getStatus() says why. The requested
//     text is still kept (getText()) and stays the accessible value.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

namespace nocturne::gui
{
namespace sevenseg
{
/** Segment bits, the usual a..g naming: a top, b upper right, c lower right,
    d bottom, e lower left, f upper left, g middle. */
enum Segment : std::uint8_t
{
    segA = 1 << 0,
    segB = 1 << 1,
    segC = 1 << 2,
    segD = 1 << 3,
    segE = 1 << 4,
    segF = 1 << 5,
    segG = 1 << 6
};

/** Every character with a glyph of its own (the other-case fallback adds more). */
inline constexpr const char* supportedCharacters = "0123456789AbCcdEFGHhJLnoOPrStUuy-_ ";

/** The segments of `c`, or nullopt if it has no glyph. '.' is not a glyph (see layoutText). */
std::optional<std::uint8_t> glyphFor (juce::juce_wchar c) noexcept;

struct Cell
{
    std::uint8_t segments = 0;
    bool point = false;
    bool operator== (const Cell&) const = default;
};

enum class Status
{
    ok,
    tooLong,    // more cells than the display has
    unsupported // a character without a glyph
};

struct Layout
{
    std::vector<Cell> cells; // exactly numDigits cells, left to right
    Status status = Status::ok;
};

Layout layoutText (const juce::String& text, int numDigits);

/** `value` with the most decimals (up to maxDecimals) that still fits numDigits
    cells; empty if even the rounded integer does not fit. Never "-0". */
juce::String formatNumber (double value, int numDigits, int maxDecimals);
} // namespace sevenseg

class SevenSegmentDisplay final : public juce::Component
{
public:
    explicit SevenSegmentDisplay (int numDigits);

    int getNumDigits() const noexcept { return numDigits; }

    /** Shows `text`; false (and dashes) if it is too long or unsupported. */
    bool setText (const juce::String& text);
    /** Shows a number (formatNumber); false (and dashes) if it does not fit. */
    bool setValue (double value, int maxDecimals = 0);
    /** All cells unlit. */
    void clear();

    const juce::String& getText() const noexcept { return text; }
    sevenseg::Status getStatus() const noexcept { return status; }
    const std::vector<sevenseg::Cell>& getCells() const noexcept { return cells; }

    /** What assistive technology reads; empty = the text itself.
        AccessibilityEvent::valueChanged goes out when this text changes, or
        when setText / setValue / clear change the text or what is shown;
        never for a write of the same value (#232). */
    void setAccessibleText (const juce::String&);
    juce::String getAccessibleText() const;

    void setGlow (bool);
    bool hasGlow() const noexcept { return glow; }

    // Public so tests can inspect it offscreen (see GoldKnob).
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class ValueInterface;
    void apply (const sevenseg::Layout&, const juce::String& newText);

    const int numDigits;
    juce::String text, accessibleText;
    sevenseg::Status status = sevenseg::Status::ok;
    std::vector<sevenseg::Cell> cells;
    bool glow = true;

    // Geometry, rebuilt in resized(): one path per segment per cell, and the point.
    std::vector<std::array<juce::Path, 7>> segmentPaths;
    std::vector<juce::Rectangle<float>> pointAreas;
    float segmentThickness = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SevenSegmentDisplay)
};
} // namespace nocturne::gui
