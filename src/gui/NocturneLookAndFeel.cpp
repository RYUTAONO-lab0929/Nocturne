#include "NocturneLookAndFeel.h"

#include <NocturneFonts.h>

namespace nocturne::gui
{
namespace
{
juce::Typeface::Ptr loadTypeface (const char* data, int size)
{
    auto tf = juce::Typeface::createSystemTypefaceFor (data, (size_t) size);
    jassert (tf != nullptr); // the bundled font must always load
    return tf;
}

/** Switch cap greys, derived from the panel black so they stay in the palette family. */
juce::Colour switchTop() { return palette::panelBlack.brighter (0.7f); }
juce::Colour switchBottom() { return palette::pianoBlack; }
} // namespace

NocturneLookAndFeel::NocturneLookAndFeel()
    : labelTypeface (loadTypeface (NocturneFonts::TenorSansRegular_ttf, NocturneFonts::TenorSansRegular_ttfSize)),
      scriptTypeface (loadTypeface (NocturneFonts::PinyonScriptRegular_ttf, NocturneFonts::PinyonScriptRegular_ttfSize))
{
    using namespace palette;
    setDefaultSansSerifTypeface (labelTypeface);

    setColour (juce::ResizableWindow::backgroundColourId, pianoBlack);
    setColour (juce::Label::textColourId, brassGold);
    setColour (juce::GroupComponent::outlineColourId, brassGold);
    setColour (juce::GroupComponent::textColourId, brassGold);
    setColour (juce::Slider::rotarySliderFillColourId, brassGold);
    setColour (juce::Slider::rotarySliderOutlineColourId, darkGold);
    setColour (juce::Slider::thumbColourId, highlightGold);
    setColour (juce::ToggleButton::textColourId, brassGold);
    setColour (juce::ComboBox::backgroundColourId, pianoBlack);
    setColour (juce::ComboBox::textColourId, brassGold);
    setColour (juce::ComboBox::outlineColourId, darkGold);
    setColour (juce::ComboBox::arrowColourId, brassGold);
    setColour (juce::ComboBox::focusedOutlineColourId, brassGold);
    setColour (juce::PopupMenu::backgroundColourId, pianoBlack);
    setColour (juce::PopupMenu::textColourId, brassGold);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, darkGold);
    setColour (juce::PopupMenu::highlightedTextColourId, highlightGold);
    // Preset browser (#55): buttons, lists and the name field.
    setColour (juce::TextButton::buttonColourId, pianoBlack);
    setColour (juce::TextButton::buttonOnColourId, darkGold);
    setColour (juce::TextButton::textColourOffId, brassGold);
    setColour (juce::TextButton::textColourOnId, highlightGold);
    setColour (juce::ListBox::backgroundColourId, pianoBlack);
    setColour (juce::ListBox::outlineColourId, darkGold);
    setColour (juce::ListBox::textColourId, brassGold);
    setColour (juce::TextEditor::backgroundColourId, pianoBlack);
    setColour (juce::TextEditor::textColourId, brassGold);
    setColour (juce::TextEditor::outlineColourId, darkGold);
    setColour (juce::TextEditor::focusedOutlineColourId, brassGold);
    setColour (juce::TextEditor::highlightColourId, darkGold);
    setColour (juce::TextEditor::highlightedTextColourId, highlightGold);
    setColour (juce::CaretComponent::caretColourId, highlightGold);
    setColour (juce::ScrollBar::thumbColourId, darkGold);
}

juce::Font NocturneLookAndFeel::labelFont (float height, float tracking) const
{
    return juce::Font (juce::FontOptions {}.withTypeface (labelTypeface).withHeight (height).withKerningFactor (tracking));
}

juce::Font NocturneLookAndFeel::scriptFont (float height) const
{
    return juce::Font (juce::FontOptions {}.withTypeface (scriptTypeface).withHeight (height));
}

juce::Typeface::Ptr NocturneLookAndFeel::getTypefaceForFont (const juce::Font& f)
{
    // Every font the panel asks for resolves to a bundled face: no system fallback,
    // so the panel looks (and renders, see the snapshot test) the same everywhere.
    if (f.getTypefaceName() == type::scriptFamily)
        return scriptTypeface;
    return labelTypeface;
}

//==============================================================================
void NocturneLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                                            float startAngle, float endAngle, juce::Slider& slider)
{
    drawGoldKnob (g, juce::Rectangle<int> (x, y, width, height).toFloat(), sliderPos, startAngle, endAngle,
                  slider.isEnabled());
}

void NocturneLookAndFeel::drawGoldKnob (juce::Graphics& g, juce::Rectangle<float> area, float sliderPos,
                                        float startAngle, float endAngle, bool enabled)
{
    using namespace palette;
    const auto r = knobRadius (area);
    const auto c = area.getCentre();
    const float alpha = enabled ? 1.0f : 0.4f;

    // Scale: eleven small gold dots just outside the skirt.
    for (int i = 0; i <= 10; ++i)
    {
        const auto a = startAngle + (endAngle - startAngle) * (float) i / 10.0f;
        const auto p = c.getPointOnCircumference (r + 4.5f, a);
        g.setColour (brassGold.withAlpha (0.55f * alpha));
        g.fillEllipse (juce::Rectangle<float> (2.0f, 2.0f).withCentre (p));
    }

    // Soft contact shadow below the knob.
    {
        juce::ColourGradient shadow (juce::Colours::black.withAlpha (0.65f * alpha), c.translated (0.0f, r * 0.18f),
                                     juce::Colours::transparentBlack, c.translated (r * 1.25f, r * 0.18f), true);
        g.setGradientFill (shadow);
        g.fillEllipse (juce::Rectangle<float> (r * 2.5f, r * 2.5f).withCentre (c.translated (0.0f, r * 0.18f)));
    }

    // Knurled skirt.
    const auto skirt = juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c);
    g.setGradientFill (juce::ColourGradient (brassGold.withAlpha (alpha), skirt.getTopLeft(), darkGold.withAlpha (alpha),
                                             skirt.getBottomRight(), false));
    g.fillEllipse (skirt);
    g.setColour (darkGold.darker (0.5f).withAlpha (0.7f * alpha));
    for (int i = 0; i < 48; ++i)
    {
        const auto a = juce::MathConstants<float>::twoPi * (float) i / 48.0f;
        g.drawLine (juce::Line<float> (c.getPointOnCircumference (r * 0.86f, a), c.getPointOnCircumference (r - 0.5f, a)),
                    0.8f);
    }

    // Domed cap with a highlight towards the upper left.
    const auto capR = r * 0.80f;
    const auto cap = juce::Rectangle<float> (capR * 2.0f, capR * 2.0f).withCentre (c);
    juce::ColourGradient dome (highlightGold.withAlpha (alpha), c.translated (-capR * 0.35f, -capR * 0.45f),
                               darkGold.withAlpha (alpha), c.translated (capR * 0.9f, capR * 0.9f), true);
    dome.addColour (0.45, brassGold.withAlpha (alpha));
    g.setGradientFill (dome);
    g.fillEllipse (cap);
    g.setColour (darkGold.darker (0.3f).withAlpha (0.9f * alpha));
    g.drawEllipse (cap, 1.0f);

    // Pointer.
    const auto angle = startAngle + sliderPos * (endAngle - startAngle);
    juce::Path pointer;
    pointer.startNewSubPath (c.getPointOnCircumference (capR * 0.25f, angle));
    pointer.lineTo (c.getPointOnCircumference (capR * 0.92f, angle));
    g.setColour (pianoBlack.withAlpha (0.9f * alpha));
    g.strokePath (pointer, juce::PathStrokeType (juce::jmax (2.0f, r * 0.09f), juce::PathStrokeType::curved,
                                                 juce::PathStrokeType::rounded));
}

float NocturneLookAndFeel::knobRadius (juce::Rectangle<float> area) noexcept
{
    return juce::jmax (4.0f, juce::jmin (area.getWidth(), area.getHeight()) * 0.5f - 6.0f);
}

void NocturneLookAndFeel::drawKnobFocusRing (juce::Graphics& g, juce::Rectangle<float> area)
{
    // A thin highlight-gold ring just outside the scale dots: shown only for
    // keyboard focus, so mouse users never see it.
    const auto r = knobRadius (area) + 8.0f;
    g.setColour (palette::highlightGold.withAlpha (0.85f));
    g.drawEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (area.getCentre()), 1.0f);
}

juce::Font NocturneLookAndFeel::readoutFont() const { return labelFont (type::valueHeight); }

void NocturneLookAndFeel::drawValueReadout (juce::Graphics& g, juce::Rectangle<float> area, const juce::String& text)
{
    // Black plate with a dark-gold border and highlight-gold text: the knob's
    // value while it is hovered or dragged, over its caption.
    g.setColour (palette::pianoBlack.withAlpha (0.95f));
    g.fillRoundedRectangle (area, metrics::sectionCornerRadius);
    g.setColour (palette::darkGold);
    g.drawRoundedRectangle (area.reduced (0.5f), metrics::sectionCornerRadius, metrics::lineThickness);
    g.setColour (palette::highlightGold);
    g.setFont (readoutFont());
    g.drawText (text, area.reduced (4.0f, 0.0f), juce::Justification::centred, false);
}

//==============================================================================
void NocturneLookAndFeel::drawLed (juce::Graphics& g, juce::Rectangle<float> area, bool lit)
{
    drawLed (g, area, lit ? LedLevel::on : LedLevel::off, false, palette::ledRed, true);
}

void NocturneLookAndFeel::drawLed (juce::Graphics& g, juce::Rectangle<float> area, LedLevel level, bool rectangular,
                                   juce::Colour colour, bool glow)
{
    const auto c = area.getCentre();
    const auto d = juce::jmin (area.getWidth(), area.getHeight());
    const auto haloSize = rectangular ? juce::jmax (area.getWidth(), area.getHeight()) * 2.2f : d * 2.6f;
    if (glow && level != LedLevel::off)
    {
        const auto a = level == LedLevel::on ? 0.45f : 0.18f;
        g.setGradientFill (juce::ColourGradient (colour.withAlpha (a), c, colour.withAlpha (0.0f),
                                                 c.translated (haloSize * 0.5f, 0.0f), true));
        g.fillEllipse (juce::Rectangle<float> (haloSize, haloSize).withCentre (c));
    }

    // Unlit = the LED colour at low brightness (palette::ledOff() for red), dim between.
    const auto body = level == LedLevel::on    ? colour
                      : level == LedLevel::dim ? colour.withMultipliedBrightness (0.6f)
                                               : colour.withMultipliedBrightness (0.28f).withMultipliedSaturation (0.7f);
    const auto shine = level == LedLevel::on ? 0.55f : level == LedLevel::dim ? 0.3f : 0.12f;
    g.setColour (body);
    if (rectangular)
    {
        g.fillRoundedRectangle (area, 1.0f);
        g.setColour (juce::Colours::white.withAlpha (shine * 0.8f));
        g.fillRoundedRectangle (area.reduced (area.getWidth() * 0.18f, 0.0f)
                                    .withTrimmedTop (area.getHeight() * 0.18f)
                                    .withHeight (juce::jmax (1.0f, area.getHeight() * 0.22f)),
                                0.5f);
        return;
    }
    const auto led = juce::Rectangle<float> (d, d).withCentre (c);
    g.fillEllipse (led);
    g.setColour (juce::Colours::white.withAlpha (shine));
    g.fillEllipse (juce::Rectangle<float> (d * 0.35f, d * 0.35f).withCentre (c.translated (-d * 0.15f, -d * 0.15f)));
}

juce::Rectangle<float> NocturneLookAndFeel::switchLedArea (juce::Rectangle<float> bounds) noexcept
{
    // Layout matches a knob cell: control in the top band, caption in the bottom band.
    const auto band = bounds.withBottom (bounds.getBottom() - (float) metrics::labelHeight);
    return juce::Rectangle<float> (metrics::switchLedDiameter, metrics::switchLedDiameter)
        .withCentre ({ bounds.getCentreX(), band.getY() + band.getHeight() * 0.30f });
}

juce::Rectangle<float> NocturneLookAndFeel::switchCaptionArea (juce::Rectangle<float> bounds) noexcept
{
    // The caption band, less captionInset either side: the same width the editor's
    // caption labels wrap in, so switch and knob captions wrap by one rule (#54).
    return bounds.withTop (bounds.getBottom() - (float) metrics::labelHeight).reduced ((float) metrics::captionInset, 0.0f);
}

void NocturneLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool highlighted, bool down)
{
    drawSwitch (g, b, ! (bool) b.getProperties().getWithDefault (externalLedProperty, false), highlighted, down);
}

void NocturneLookAndFeel::drawSwitch (juce::Graphics& g, juce::Button& b, bool drawOwnLed, bool highlighted, bool down)
{
    using namespace palette;
    const auto bounds = b.getLocalBounds().toFloat();
    const float alpha = b.isEnabled() ? 1.0f : 0.4f;
    const auto cx = bounds.getCentreX();

    // Layout matches a knob cell: control in the top band, caption in the bottom band.
    const auto captionTop = bounds.getBottom() - (float) metrics::labelHeight;
    const auto band = bounds.withBottom (captionTop);

    if (drawOwnLed)
        drawLed (g, switchLedArea (bounds), b.getToggleState());

    auto cap = juce::Rectangle<float> (26.0f, 14.0f).withCentre ({ cx, band.getY() + band.getHeight() * 0.62f });
    if (down)
        cap = cap.translated (0.0f, 1.0f);
    g.setGradientFill (juce::ColourGradient (switchTop().withAlpha (alpha), cap.getTopLeft(),
                                             switchBottom().withAlpha (alpha), cap.getBottomLeft(), false));
    g.fillRoundedRectangle (cap, 2.0f);
    g.setColour ((highlighted ? brassGold.withAlpha (0.6f) : juce::Colours::black).withAlpha (alpha));
    g.drawRoundedRectangle (cap, 2.0f, 1.0f);
    g.setColour (juce::Colours::white.withAlpha (0.10f * alpha));
    g.drawHorizontalLine ((int) cap.getY() + 1, cap.getX() + 2.0f, cap.getRight() - 2.0f);

    g.setColour (findColour (juce::ToggleButton::textColourId).withMultipliedAlpha (alpha));
    g.setFont (labelFont (type::controlLabelHeight, type::controlLabelTracking));
    g.drawFittedText (b.getButtonText().toUpperCase(), switchCaptionArea (bounds).toNearestInt(),
                      juce::Justification::centredTop, 2, 1.0f); // wrap, never squeeze
}

//==============================================================================
void NocturneLookAndFeel::drawGroupComponentOutline (juce::Graphics& g, int width, int height, const juce::String& text,
                                                     const juce::Justification&, juce::GroupComponent& group)
{
    if ((bool) group.getProperties().getWithDefault (bareSectionProperty, false))
    {
        // A footer group (#54): no plate and no outline, only a small title above
        // its controls, like the concept's BANK / PROGRAM / SELECT headings.
        g.setColour (group.findColour (juce::GroupComponent::textColourId));
        g.setFont (labelFont (type::footerTitleHeight, type::sectionTitleTracking));
        g.drawText (text.toUpperCase(), juce::Rectangle<int> (metrics::sectionPadding, 0, width - 2 * metrics::sectionPadding,
                                                              metrics::footerTitleBand),
                    juce::Justification::centredLeft, true);
        return;
    }

    const auto box = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
    // A raised plate: lighter at the top, translucent so the face's gloss
    // shows through (#51), with a faint lit top edge inside the outline.
    g.setGradientFill (juce::ColourGradient (palette::panelBlack.brighter (metrics::sectionPlateLift)
                                                 .withAlpha (metrics::sectionFillAlpha),
                                             0.0f, box.getY(), palette::panelBlack.withAlpha (metrics::sectionFillAlpha),
                                             0.0f, box.getBottom(), false));
    g.fillRoundedRectangle (box, metrics::sectionCornerRadius);
    g.setColour (juce::Colours::white.withAlpha (metrics::sectionPlateEdgeAlpha));
    g.fillRect (box.reduced (metrics::sectionCornerRadius, 0.0f).withY (box.getY() + 1.0f).withHeight (1.0f));
    g.setColour (group.findColour (juce::GroupComponent::outlineColourId).withAlpha (metrics::sectionOutlineAlpha));
    g.drawRoundedRectangle (box, metrics::sectionCornerRadius, metrics::lineThickness);

    g.setColour (group.findColour (juce::GroupComponent::textColourId));
    g.setFont (labelFont (type::sectionTitleHeight, type::sectionTitleTracking));
    g.drawText (text.toUpperCase(),
                juce::Rectangle<int> (metrics::sectionPadding + 6, 4, width - 2 * metrics::sectionPadding,
                                      metrics::sectionTitleBand - 6),
                juce::Justification::centredLeft, true);
}

//==============================================================================
void NocturneLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int,
                                        juce::ComboBox& box)
{
    const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (r, 2.0f);
    g.setColour (box.findColour (box.hasKeyboardFocus (true) ? juce::ComboBox::focusedOutlineColourId
                                                              : juce::ComboBox::outlineColourId));
    g.drawRoundedRectangle (r, 2.0f, 1.0f);

    juce::Path arrow;
    const auto ax = (float) width - 12.0f, ay = (float) height * 0.5f;
    arrow.addTriangle (ax - 4.0f, ay - 2.0f, ax + 4.0f, ay - 2.0f, ax, ay + 3.0f);
    g.setColour (box.findColour (juce::ComboBox::arrowColourId).withAlpha (box.isEnabled() ? 1.0f : 0.4f));
    g.fillPath (arrow);
}

juce::Font NocturneLookAndFeel::getComboBoxFont (juce::ComboBox&) { return labelFont (type::valueHeight); }

void NocturneLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (2, 1, box.getWidth() - 22, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

juce::Font NocturneLookAndFeel::getLabelFont (juce::Label&)
{
    return labelFont (type::controlLabelHeight, type::controlLabelTracking);
}

juce::Font NocturneLookAndFeel::getTextButtonFont (juce::TextButton&, int)
{
    return labelFont (type::valueHeight, type::controlLabelTracking);
}

juce::Font NocturneLookAndFeel::getPopupMenuFont() { return labelFont (type::valueHeight + 1.0f); }

void NocturneLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    g.fillAll (findColour (juce::PopupMenu::backgroundColourId));
    g.setColour (palette::darkGold);
    g.drawRect (0, 0, width, height, 1);
}
} // namespace nocturne::gui
