// LED indicator (NOC-GUI-004, #53): a small round or rectangular lamp with
// off, dim and on states, drawn as vectors (NocturneLookAndFeel::drawLed).
//
// An LED can be bound to a plug-in parameter: a Rule maps the parameter's
// (denormalised) value to a state, e.g. whenOn() for a switch or whenChoice(k)
// for "choice k is selected". The binding is a juce::ParameterAttachment, so the
// LED follows host automation on the message thread only: a change made on the
// message thread updates it at once, a change from any other thread (the audio
// thread during automation) is posted to the message thread. The LED itself is
// never touched from the audio thread.
#pragma once

#include <functional>
#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "DesignSystem.h"

namespace nocturne::gui
{
class Led final : public juce::Component
{
public:
    enum class State
    {
        off,
        dim,
        on
    };

    enum class Shape
    {
        round,
        rectangular
    };

    /** Parameter value (denormalised) -> LED state. */
    using Rule = std::function<State (float value)>;

    /** On when the value is >= 0.5 (a switch / bool parameter). */
    static Rule whenOn();
    /** On when the value rounds to `index` (a choice parameter). */
    static Rule whenChoice (int index);

    explicit Led (Shape = Shape::round, juce::Colour = palette::ledRed);
    ~Led() override;

    void setState (State);
    State getState() const noexcept { return state; }

    void setShape (Shape);
    Shape getShape() const noexcept { return shape; }
    void setLedColour (juce::Colour);
    juce::Colour getLedColour() const noexcept { return colour; }
    /** Soft halo around a lit LED (one gradient fill). On by default. */
    void setGlow (bool);
    bool hasGlow() const noexcept { return glow; }

    /** Size of the lamp itself, centred in the component; the rest of the
        component is room for the glow. Zero (default) = the whole component. */
    void setLampSize (float width, float height);

    /** Follows `param` from now on (and shows its current value now). */
    void bindToParameter (juce::RangedAudioParameter& param, Rule rule = whenOn());
    void unbind();
    juce::RangedAudioParameter* getBoundParameter() const noexcept { return boundParam; }

    static const char* stateName (State) noexcept;

    // Public so tests can inspect it offscreen (see GoldKnob).
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    void paint (juce::Graphics&) override;

private:
    class ValueInterface;

    State state = State::off;
    Shape shape;
    juce::Colour colour;
    bool glow = true;
    float lampW = 0.0f, lampH = 0.0f;

    juce::RangedAudioParameter* boundParam = nullptr;
    Rule rule;
    std::unique_ptr<juce::ParameterAttachment> attachment; // last: its callback uses the members above

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Led)
};
} // namespace nocturne::gui
