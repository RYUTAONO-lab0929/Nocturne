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

    void drawGroupComponentOutline (juce::Graphics&, int width, int height, const juce::String& text,
                                    const juce::Justification&, juce::GroupComponent&) override;

    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown, int buttonX, int buttonY,
                       int buttonW, int buttonH, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getPopupMenuFont() override;
    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;

    /** Draws one LED (used by switches; later by the panel's status LEDs). */
    static void drawLed (juce::Graphics&, juce::Rectangle<float> area, bool lit);

private:
    juce::Typeface::Ptr labelTypeface, scriptTypeface;
};
} // namespace nocturne::gui
