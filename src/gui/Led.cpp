#include "Led.h"

#include <cmath>

#include "NocturneLookAndFeel.h"

namespace nocturne::gui
{
Led::Rule Led::whenOn()
{
    return [] (float v) { return v >= 0.5f ? State::on : State::off; };
}

Led::Rule Led::whenChoice (int index)
{
    return [index] (float v) { return (int) std::lround (v) == index ? State::on : State::off; };
}

const char* Led::stateName (State s) noexcept
{
    switch (s)
    {
        case State::on: return "On";
        case State::dim: return "Dim";
        case State::off: break;
    }
    return "Off";
}

//==============================================================================
class Led::ValueInterface final : public juce::AccessibilityTextValueInterface
{
public:
    explicit ValueInterface (Led& l) : led (l) {}
    bool isReadOnly() const override { return true; }
    juce::String getCurrentValueAsString() const override { return stateName (led.getState()); }
    void setValueAsString (const juce::String&) override {}

private:
    Led& led;
};

Led::Led (Shape s, juce::Colour c) : shape (s), colour (c)
{
    setInterceptsMouseClicks (false, false);
}

Led::~Led() = default;

void Led::setState (State s)
{
    if (s == state)
        return;
    state = s;
    repaint();
    if (auto* h = getAccessibilityHandler())
        h->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
}

void Led::setShape (Shape s)
{
    if (s != shape)
    {
        shape = s;
        repaint();
    }
}

void Led::setLedColour (juce::Colour c)
{
    if (c != colour)
    {
        colour = c;
        repaint();
    }
}

void Led::setGlow (bool g)
{
    if (g != glow)
    {
        glow = g;
        repaint();
    }
}

void Led::setLampSize (float w, float h)
{
    lampW = w;
    lampH = h;
    repaint();
}

void Led::bindToParameter (juce::RangedAudioParameter& param, Rule r)
{
    attachment.reset();
    boundParam = &param;
    rule = r != nullptr ? std::move (r) : whenOn();
    attachment = std::make_unique<juce::ParameterAttachment> (
        param, [this] (float value) { setState (rule (value)); }, nullptr);
    attachment->sendInitialUpdate();
}

void Led::unbind()
{
    attachment.reset();
    boundParam = nullptr;
    rule = nullptr;
}

std::unique_ptr<juce::AccessibilityHandler> Led::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler> (
        *this, juce::AccessibilityRole::label, juce::AccessibilityActions {},
        juce::AccessibilityHandler::Interfaces { std::make_unique<ValueInterface> (*this) });
}

void Led::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    auto lamp = bounds;
    if (lampW > 0.0f && lampH > 0.0f)
        lamp = bounds.withSizeKeepingCentre (lampW, lampH);
    const auto level = state == State::on ? NocturneLookAndFeel::LedLevel::on
                       : state == State::dim ? NocturneLookAndFeel::LedLevel::dim
                                             : NocturneLookAndFeel::LedLevel::off;
    NocturneLookAndFeel::drawLed (g, lamp, level, shape == Shape::rectangular, colour, glow);
}
} // namespace nocturne::gui
