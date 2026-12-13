#include "ParameterReadout.h"

#include "DesignSystem.h"
#include "GoldKnob.h"

namespace nocturne::gui
{
ParameterReadout::ParameterReadout (juce::AudioProcessor& processor)
{
    display.setComponentID (displayId);
    display.setTitle ("Value");
    display.setDescription ("Value of the parameter that changed last");
    addAndMakeVisible (display);

    name.setComponentID (nameId);
    name.setJustificationType (juce::Justification::centredLeft);
    name.setInterceptsMouseClicks (false, false);
    name.setMinimumHorizontalScale (0.85f);
    addAndMakeVisible (name);

    for (auto* p : processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
            attachments.push_back (std::make_unique<juce::ParameterAttachment> (
                *ranged, [this, ranged] (float) { showParameter (*ranged); }, nullptr));
}

ParameterReadout::~ParameterReadout() = default;

juce::String ParameterReadout::displayTextFor (const juce::RangedAudioParameter& p, float normalised)
{
    normalised = juce::jlimit (0.0f, 1.0f, normalised);
    if (dynamic_cast<const juce::AudioParameterBool*> (&p) != nullptr)
        return normalised >= 0.5f ? "On" : "OFF";
    if (auto* choice = dynamic_cast<const juce::AudioParameterChoice*> (&p))
        return juce::String (juce::roundToInt (choice->convertFrom0to1 (normalised)) + 1);

    const auto& range = p.getNormalisableRange();
    const auto value = (double) p.convertFrom0to1 (normalised);
    const bool stepped = range.interval >= 1.0f;
    const int decimals = stepped || range.end - range.start > 10.0f ? 0 : 2;
    return sevenseg::formatNumber (value, numDigits, decimals);
}

void ParameterReadout::showParameter (juce::RangedAudioParameter& p)
{
    shown = &p;
    const auto v = p.getValue();
    display.setText (displayTextFor (p, v));
    const auto paramName = p.getName (64);
    display.setAccessibleText (paramName + ": " + parameterValueText (p, v));
    name.setText (paramName.toUpperCase(), juce::dontSendNotification);
}

void ParameterReadout::resized()
{
    auto r = getLocalBounds();
    display.setBounds (r.removeFromLeft (numDigits * metrics::displayDigitWidth + 16));
    r.removeFromLeft (12);
    name.setBounds (r);
}
} // namespace nocturne::gui
