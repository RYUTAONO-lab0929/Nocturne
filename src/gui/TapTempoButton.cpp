#include "TapTempoButton.h"

#include "NocturneLookAndFeel.h"

namespace nocturne::gui
{
TapTempoButton::TapTempoButton (juce::RangedAudioParameter& bpm) : juce::Button ("Tap"), param (bpm)
{
    setTriggeredOnMouseDown (true); // a tap counts when the button goes down, not up
    setWantsKeyboardFocus (true);
}

bool TapTempoButton::tapAt (double ms)
{
    const double bpm = taps.tap (ms);
    if (! (bpm > 0.0))
        return false;
    param.beginChangeGesture();
    param.setValueNotifyingHost (param.convertTo0to1 ((float) bpm));
    param.endChangeGesture();
    return true;
}

void TapTempoButton::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu()) // a context-menu click is no tap
        juce::Button::mouseDown (e);
}

void TapTempoButton::clicked()
{
    tapAt (juce::Time::getMillisecondCounterHiRes());
}

void TapTempoButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    if (auto* lnf = dynamic_cast<NocturneLookAndFeel*> (&getLookAndFeel()))
        lnf->drawSwitch (g, *this, true, highlighted, down); // LED dark: toggle state is always off
    else
        getLookAndFeel().drawButtonBackground (g, *this, findColour (juce::TextButton::buttonColourId), highlighted, down);
}
} // namespace nocturne::gui
