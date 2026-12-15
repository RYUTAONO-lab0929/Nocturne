// Nocturne custom LookAndFeel (NOC-GUI-001): gold knobs, LED switches, thin
// gold section outlines and the bundled OFL typefaces, all drawn as vectors
// from the tokens in DesignSystem.h.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "DesignSystem.h"

namespace nocturne::gui
{
class NocturneLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    NocturneLookAndFeel();

    /** The bundled typefaces (never a system fallback). */
    juce::Typeface::Ptr getLabelTypeface() const noexcept { return labelTypeface; }
    juce::Typeface::Ptr getScriptTypeface() const noexcept { return scriptTypeface; }

    juce::Font labelFont (float height, float tracking = 0.0f) const;
    juce::Font scriptFont (float height) const;

    // LookAndFeel overrides
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;

    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;
    /** A panel switch: cap, caption and (with drawOwnLed) its LED, lit by the
        button's toggle state. drawToggleButton and the Tap Tempo button (#202) use it. */
    void drawSwitch (juce::Graphics&, juce::Button&, bool drawOwnLed, bool highlighted, bool down);

    void drawGroupComponentOutline (juce::Graphics&, int width, int height, const juce::String& text,
                                    const juce::Justification&, juce::GroupComponent&) override;

    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown, int buttonX, int buttonY,
                       int buttonW, int buttonH, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getPopupMenuFont() override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;

    /** The gold knob (scale dots, shadow, knurled skirt, domed cap, pointer) in `area`.
        `sliderPos` is 0..1 along the travel from startAngle to endAngle. Shared by
        drawRotarySlider and GoldKnob. */
    static void drawGoldKnob (juce::Graphics&, juce::Rectangle<float> area, float sliderPos, float startAngle,
                              float endAngle, bool enabled);
    /** Radius of the knob skirt drawn in `area`. */
    static float knobRadius (juce::Rectangle<float> area) noexcept;
    /** Keyboard-focus ring around a knob drawn in `area`. */
    static void drawKnobFocusRing (juce::Graphics&, juce::Rectangle<float> area);

    /** The value read-out plate a knob shows while hovered or dragged. */
    void drawValueReadout (juce::Graphics&, juce::Rectangle<float> area, const juce::String& text);
    juce::Font readoutFont() const;

    /** Draws one round red LED, off or on (used by the specimen and by switches
        without an Led component). */
    static void drawLed (juce::Graphics&, juce::Rectangle<float> area, bool lit);

    enum class LedLevel
    {
        off,
        dim,
        on
    };
    /** The LED lamp in `area` (#53): round (diameter = the shorter side) or
        rectangular (the whole area), off / dim / on in `colour`, with an
        optional halo (one radial gradient fill) when not off. */
    static void drawLed (juce::Graphics&, juce::Rectangle<float> area, LedLevel, bool rectangular,
                         juce::Colour colour, bool glow);

    /** Where a switch draws its caption in a ToggleButton of `bounds`: the caption
        band less metrics::captionInset on either side. */
    static juce::Rectangle<float> switchCaptionArea (juce::Rectangle<float> bounds) noexcept;
    /** Where a switch's LED sits in a ToggleButton of `bounds` (local coordinates). */
    static juce::Rectangle<float> switchLedArea (juce::Rectangle<float> bounds) noexcept;
    /** A ToggleButton with this property set to true has an Led component of its
        own (bound to the parameter), so drawToggleButton leaves the LED out. */
    static constexpr const char* externalLedProperty = "nocturneExternalLed";
    /** A GroupComponent with this property set to true is a footer group (#54):
        drawGroupComponentOutline draws only its title, small, with no plate. */
    static constexpr const char* bareSectionProperty = "nocturneBareSection";

private:
    juce::Typeface::Ptr labelTypeface, scriptTypeface;
};
} // namespace nocturne::gui
