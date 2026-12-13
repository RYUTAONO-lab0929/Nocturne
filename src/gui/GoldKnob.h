// Gold knob component (NOC-GUI-003, #52): the panel's rotary control, bound to
// one plug-in parameter.
//
// Behaviour (all edits go to the parameter inside a host gesture):
//   - vertical drag: dragPixelsForFullRange px of travel sweep the whole range
//     (up = more); Shift or Cmd (Ctrl on Windows/Linux) = fine, fineFactor of that;
//   - mouse wheel: wheelSensitivity of the range per unit of wheel delta (fine with
//     the same modifiers); a stepped parameter moves at least one step per notch;
//   - double-click: back to the parameter's default value;
//   - keyboard (when focused): arrows = one step (Shift = fine), Page Up/Down = a
//     big step, Home/End = minimum/maximum;
//   - right-click / Ctrl-click: onPopupMenu (the panel's MIDI-learn menu, #56),
//     never an edit;
//   - a value read-out appears under the knob while it is hovered or dragged.
//     Its text comes from the parameter's own text function (units, choice names,
//     MIDI note names; see plugin/ParameterText.h) unless a Formatter is set.
//   - accessibility: slider role, title/description/help from the component, a
//     value interface that reads and sets the value with the same formatted text.
// A drag is one gesture (begin on the first movement, end on mouse-up); a wheel
// notch, a key press, a reset and an accessibility edit are each a complete gesture.
// Gestures never nest: a key or accessibility edit during a drag joins the drag's
// gesture, the wheel is ignored while the button is down, and a press counted as
// a second click drags only once it passes JUCE's drag threshold.
#pragma once

#include <functional>
#include <optional>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace nocturne::gui
{
/** The parameter's text for `normalised`, with its unit label if it has one. */
juce::String parameterValueText (const juce::RangedAudioParameter&, float normalised);

class GoldKnob final : public juce::Component
{
public:
    /** Text for a normalised (0..1) value of the bound parameter. */
    using Formatter = std::function<juce::String (float normalised)>;
    /** Typed text -> denormalised value; nullopt for text that does not parse. */
    using TextParser = std::function<std::optional<float> (const juce::String&)>;

    /** A parent with this property hosts the read-out (NocturnePanel, #56). */
    static constexpr const char* readoutHostProperty = "nocturneReadoutHost";

    static constexpr float dragPixelsForFullRange = 200.0f;
    static constexpr float fineFactor = 0.1f;
    static constexpr float wheelSensitivity = 0.15f;
    static constexpr float continuousKeyStep = 0.01f; // of the range, per arrow key
    static constexpr float pageKeyStep = 0.1f;        // of the range, per Page Up/Down
    static constexpr float rotaryStartAngle = juce::MathConstants<float>::pi * 1.2f;
    static constexpr float rotaryEndAngle = juce::MathConstants<float>::pi * 2.8f;

    explicit GoldKnob (juce::RangedAudioParameter&, juce::UndoManager* = nullptr);
    ~GoldKnob() override;

    juce::RangedAudioParameter& getParameter() const noexcept { return param; }

    /** The parameter's value as the knob last saw it (denormalised / 0..1). */
    float getValue() const noexcept { return value; }
    float getNormalisedValue() const noexcept { return param.convertTo0to1 (value); }

    void setFormatter (Formatter);
    juce::String getTextForNormalised (float normalised) const;

    /** How typed text (accessibility) becomes a value. Without one, any non-empty
        text goes through the parameter's getValueForText. */
    void setTextParser (TextParser);
    /** Sets the value from typed text; false (and no change) if it does not parse. */
    bool setFromText (const juce::String&);
    juce::String getValueText() const { return getTextForNormalised (getNormalisedValue()); }

    /** One arrow-key step, normalised: one interval for stepped parameters. */
    float keyStep (bool fine) const noexcept;
    float pageStep() const noexcept;

    /** The read-out shown while hovering or dragging (null until first shown). */
    const juce::Component* getReadout() const noexcept;
    bool isReadoutShowing() const noexcept;
    juce::String getReadoutText() const;

    /** How many times the knob has told assistive technology that its value
        changed (AccessibilityEvent::valueChanged): once per change of value, from
        any source (#54 review). */
    int getAccessibleValueNotifications() const noexcept { return accessibleValueNotifications; }

    /** Called for a context-menu click (right-click, Ctrl-click; #56). Such a
        click never edits the knob: no drag, no reset. */
    std::function<void()> onPopupMenu;

    /** True while a drag gesture is open on the parameter. */
    bool isDragging() const noexcept { return dragGestureOpen; }

    // Public so tests can inspect the accessibility interface of an offscreen knob
    // (Component::getAccessibilityHandler() needs a native window).
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    // Component
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void focusGained (FocusChangeType) override;
    void focusLost (FocusChangeType) override;
    void enablementChanged() override;
    void moved() override;

private:
    class Readout;
    class ValueInterface;

    static bool isFine (const juce::ModifierKeys&) noexcept;
    /** One edit (key, reset, accessibility): a complete gesture, or part
        of the open drag gesture if there is one. */
    void applyEdit (float normalised);
    void parameterChanged (float newValue);
    void endDragGesture();
    void updateReadout();

    juce::RangedAudioParameter& param;
    float value = 0.0f; // denormalised
    Formatter formatter;
    TextParser textParser;

    bool hovering = false;
    bool dragGestureOpen = false;
    bool mouseIsDown = false;
    bool ignoreRestOfPress = false;     // a reset arrived while the button was down
    bool awaitingDragThreshold = false; // second-click press: no drag until it moves significantly
    bool keyboardFocusShown = false;
    float dragNormalised = 0.0f; // unsnapped drag position, so slow drags still move stepped values
    float lastDragY = 0.0f;
    float wheelResidual = 0.0f; // smooth-scroll remainder below one step of a stepped parameter
    int accessibleValueNotifications = 0;

    std::unique_ptr<Readout> readout;
    juce::ParameterAttachment attachment; // last: its callback uses the members above

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GoldKnob)
};
} // namespace nocturne::gui
