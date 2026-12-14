#include "SevenSegmentDisplay.h"

#include "AccessibilityEvents.h"

#include <cmath>
#include <cstdio>

#include "DesignSystem.h"

namespace nocturne::gui
{
namespace sevenseg
{
namespace
{
struct Glyph
{
    char c;
    std::uint8_t segments;
};

// The glyph table. Bits: a=1 b=2 c=4 d=8 e=16 f=32 g=64.
constexpr Glyph kGlyphs[] = {
    { '0', segA | segB | segC | segD | segE | segF },
    { '1', segB | segC },
    { '2', segA | segB | segD | segE | segG },
    { '3', segA | segB | segC | segD | segG },
    { '4', segB | segC | segF | segG },
    { '5', segA | segC | segD | segF | segG },
    { '6', segA | segC | segD | segE | segF | segG },
    { '7', segA | segB | segC },
    { '8', segA | segB | segC | segD | segE | segF | segG },
    { '9', segA | segB | segC | segD | segF | segG },
    { 'A', segA | segB | segC | segE | segF | segG },
    { 'b', segC | segD | segE | segF | segG },
    { 'C', segA | segD | segE | segF },
    { 'c', segD | segE | segG },
    { 'd', segB | segC | segD | segE | segG },
    { 'E', segA | segD | segE | segF | segG },
    { 'F', segA | segE | segF | segG },
    { 'G', segA | segC | segD | segE | segF },
    { 'H', segB | segC | segE | segF | segG },
    { 'h', segC | segE | segF | segG },
    { 'J', segB | segC | segD | segE },
    { 'L', segD | segE | segF },
    { 'n', segC | segE | segG },
    { 'o', segC | segD | segE | segG },
    { 'O', segA | segB | segC | segD | segE | segF },
    { 'P', segA | segB | segE | segF | segG },
    { 'r', segE | segG },
    { 'S', segA | segC | segD | segF | segG },
    { 't', segD | segE | segF | segG },
    { 'U', segB | segC | segD | segE | segF },
    { 'u', segC | segD | segE },
    { 'y', segB | segC | segD | segF | segG },
    { '-', segG },
    { '_', segD },
    { ' ', 0 },
};

std::optional<std::uint8_t> exactGlyph (juce::juce_wchar c) noexcept
{
    for (const auto& g : kGlyphs)
        if ((juce::juce_wchar) g.c == c)
            return g.segments;
    return std::nullopt;
}
} // namespace

std::optional<std::uint8_t> glyphFor (juce::juce_wchar c) noexcept
{
    if (auto g = exactGlyph (c))
        return g;
    if (c < 128 && juce::CharacterFunctions::isLetter (c))
    {
        const auto other = juce::CharacterFunctions::isUpperCase (c) ? juce::CharacterFunctions::toLowerCase (c)
                                                                     : juce::CharacterFunctions::toUpperCase (c);
        return exactGlyph (other);
    }
    return std::nullopt;
}

Layout layoutText (const juce::String& text, int numDigits)
{
    Layout out;
    std::vector<Cell> cells;
    for (auto p = text.getCharPointer(); ! p.isEmpty(); ++p)
    {
        const auto c = *p;
        if (c == '.')
        {
            if (! cells.empty() && ! cells.back().point)
                cells.back().point = true;
            else
                cells.push_back ({ 0, true });
            continue;
        }
        const auto g = glyphFor (c);
        if (! g.has_value())
        {
            out.status = Status::unsupported;
            break;
        }
        cells.push_back ({ *g, false });
    }

    if (out.status == Status::ok && (int) cells.size() > numDigits)
        out.status = Status::tooLong;

    if (out.status != Status::ok)
    {
        out.cells.assign ((size_t) juce::jmax (0, numDigits), Cell { segG, false });
        return out;
    }

    out.cells.assign ((size_t) (numDigits - (int) cells.size()), Cell {});
    out.cells.insert (out.cells.end(), cells.begin(), cells.end());
    return out;
}

juce::String formatNumber (double value, int numDigits, int maxDecimals)
{
    if (! std::isfinite (value))
        return {};
    for (int decimals = juce::jmax (0, maxDecimals); decimals >= 0; --decimals)
    {
        char buf[64];
        std::snprintf (buf, sizeof (buf), "%.*f", decimals, value);
        juce::String s (buf);
        if (s.startsWithChar ('-') && s.substring (1).removeCharacters ("0.").isEmpty())
            s = s.substring (1); // no "-0"
        const auto used = s.length() - (s.containsChar ('.') ? 1 : 0);
        if (used <= numDigits)
            return s;
    }
    return {};
}
} // namespace sevenseg

//==============================================================================
class SevenSegmentDisplay::ValueInterface final : public juce::AccessibilityTextValueInterface
{
public:
    explicit ValueInterface (SevenSegmentDisplay& d) : display (d) {}
    bool isReadOnly() const override { return true; }
    juce::String getCurrentValueAsString() const override { return display.getAccessibleText(); }
    void setValueAsString (const juce::String&) override {}

private:
    SevenSegmentDisplay& display;
};

SevenSegmentDisplay::SevenSegmentDisplay (int digits) : numDigits (juce::jmax (1, digits))
{
    setInterceptsMouseClicks (false, false);
    setOpaque (false);
    clear();
}

void SevenSegmentDisplay::apply (const sevenseg::Layout& layout, const juce::String& newText)
{
    // valueChanged only for a real change (#232): the preset strip and the
    // parameter read-out re-set their displays on every editor refresh (15 Hz),
    // almost always to what they already show.
    const bool shownChanged = layout.cells != cells || layout.status != status;
    const bool textChanged = newText != text;
    text = newText;
    cells = layout.cells;
    status = layout.status;
    if (shownChanged)
        repaint();
    if (shownChanged || textChanged)
        a11y::notify (*this, juce::AccessibilityEvent::valueChanged);
}

bool SevenSegmentDisplay::setText (const juce::String& t)
{
    apply (sevenseg::layoutText (t, numDigits), t);
    return status == sevenseg::Status::ok;
}

bool SevenSegmentDisplay::setValue (double value, int maxDecimals)
{
    const auto s = sevenseg::formatNumber (value, numDigits, maxDecimals);
    if (s.isEmpty())
    {
        apply ({ std::vector<sevenseg::Cell> ((size_t) numDigits, { sevenseg::segG, false }), sevenseg::Status::tooLong },
               juce::String (value));
        return false;
    }
    return setText (s);
}

void SevenSegmentDisplay::clear()
{
    apply ({ std::vector<sevenseg::Cell> ((size_t) numDigits), sevenseg::Status::ok }, {});
}

void SevenSegmentDisplay::setAccessibleText (const juce::String& t)
{
    if (t == accessibleText)
        return; // the same text: nothing to tell (#232)
    accessibleText = t;
    a11y::notify (*this, juce::AccessibilityEvent::valueChanged);
}

juce::String SevenSegmentDisplay::getAccessibleText() const
{
    return accessibleText.isNotEmpty() ? accessibleText : text.trim();
}

void SevenSegmentDisplay::setGlow (bool g)
{
    if (g != glow)
    {
        glow = g;
        repaint();
    }
}

std::unique_ptr<juce::AccessibilityHandler> SevenSegmentDisplay::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler> (
        *this, juce::AccessibilityRole::label, juce::AccessibilityActions {},
        juce::AccessibilityHandler::Interfaces { std::make_unique<ValueInterface> (*this) });
}

//==============================================================================
void SevenSegmentDisplay::resized()
{
    segmentPaths.assign ((size_t) numDigits, {});
    pointAreas.assign ((size_t) numDigits, {});

    const auto area = getLocalBounds().toFloat();
    const auto slant = metrics::segmentSlant;
    // A cell is W wide (W = H/2), plus the slant, the point and a gap.
    constexpr float widthPerHeight = 0.5f + metrics::segmentSlant + 0.20f + 0.12f;
    const auto padY = area.getHeight() * 0.18f;
    auto H = area.getHeight() - 2.0f * padY;
    const auto padX = area.getHeight() * 0.18f;
    const auto pitchLimit = (area.getWidth() - 2.0f * padX) / (float) numDigits;
    H = juce::jmax (4.0f, juce::jmin (H, pitchLimit / widthPerHeight));
    const auto W = H * 0.5f;
    const auto pitch = H * widthPerHeight;
    const auto t = H * 0.12f; // segment thickness
    segmentThickness = t;
    const auto x0 = area.getCentreX() - pitch * (float) numDigits * 0.5f + H * 0.06f;
    const auto bottom = area.getCentreY() + H * 0.5f;
    const auto top = bottom - H;

    const auto slanted = juce::AffineTransform (1.0f, -slant, slant * bottom, 0.0f, 1.0f, 0.0f); // x += slant*(bottom-y)
    const auto inset = t * 0.5f, gap = t * 0.18f;

    const auto horizontal = [&] (float l, float r, float y)
    {
        juce::Path p;
        const auto h = t * 0.5f;
        l += gap;
        r -= gap;
        p.startNewSubPath (l, y);
        p.lineTo (l + h, y - h);
        p.lineTo (r - h, y - h);
        p.lineTo (r, y);
        p.lineTo (r - h, y + h);
        p.lineTo (l + h, y + h);
        p.closeSubPath();
        return p;
    };
    const auto vertical = [&] (float x, float tp, float bt)
    {
        juce::Path p;
        const auto h = t * 0.5f;
        tp += gap;
        bt -= gap;
        p.startNewSubPath (x, tp);
        p.lineTo (x + h, tp + h);
        p.lineTo (x + h, bt - h);
        p.lineTo (x, bt);
        p.lineTo (x - h, bt - h);
        p.lineTo (x - h, tp + h);
        p.closeSubPath();
        return p;
    };

    for (int i = 0; i < numDigits; ++i)
    {
        const auto l = x0 + pitch * (float) i + inset, r = l + W - 2.0f * inset;
        const auto yt = top + inset, yb = bottom - inset, ym = (yt + yb) * 0.5f;
        auto& s = segmentPaths[(size_t) i];
        s[0] = horizontal (l, r, yt);  // a
        s[1] = vertical (r, yt, ym);   // b
        s[2] = vertical (r, ym, yb);   // c
        s[3] = horizontal (l, r, yb);  // d
        s[4] = vertical (l, ym, yb);   // e
        s[5] = vertical (l, yt, ym);   // f
        s[6] = horizontal (l, r, ym);  // g
        for (auto& p : s)
            p.applyTransform (slanted);
        const auto d = t * 1.15f;
        pointAreas[(size_t) i] = juce::Rectangle<float> (d, d).withCentre ({ r + t * 1.25f, yb + t * 0.05f });
    }
}

void SevenSegmentDisplay::paint (juce::Graphics& g)
{
    const auto window = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (palette::displayBg);
    g.fillRoundedRectangle (window, metrics::sectionCornerRadius);
    g.setColour (palette::darkGold.withAlpha (0.45f));
    g.drawRoundedRectangle (window, metrics::sectionCornerRadius, metrics::lineThickness);

    if (segmentPaths.size() != cells.size())
        return; // not laid out yet

    juce::Path lit, unlit;
    for (size_t i = 0; i < cells.size(); ++i)
    {
        for (int s = 0; s < 7; ++s)
            ((cells[i].segments >> s) & 1 ? lit : unlit).addPath (segmentPaths[i][(size_t) s]);
        (cells[i].point ? lit : unlit).addEllipse (pointAreas[i]);
    }

    g.setColour (palette::segmentOff());
    g.fillPath (unlit);
    if (lit.isEmpty())
        return;
    if (glow) // cheap: one soft stroke under the lit segments
    {
        g.setColour (palette::ledRed.withAlpha (0.22f));
        g.strokePath (lit, juce::PathStrokeType (segmentThickness * 0.9f, juce::PathStrokeType::curved));
    }
    g.setColour (palette::ledRed);
    g.fillPath (lit);
}
} // namespace nocturne::gui
