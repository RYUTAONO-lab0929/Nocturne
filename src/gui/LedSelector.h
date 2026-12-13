// LED selector (NOC-GUI-005, #54): a choice parameter shown as a column of red
// LEDs, one per choice, each with a small legend beside it, like the approved
// concept's LFO shape column. The LED of the selected choice is lit.
//
// Clicking a row selects that choice; ↑/↓ (or ←/→) step through the choices and
// Home/End go to the first/last. Every edit is one complete host gesture made
// through a juce::ParameterAttachment, so automation and the host's undo see it
// like any other control, and the column follows the parameter on the message
// thread only. Each LED is an Led component bound to the parameter with
// Led::whenChoice (k) (component ID <parameter ID>.led<k>).
//
// Accessibility: a combo-box role whose title is the parameter name, whose
// value is the selected choice's name (settable by name or 1-based number) and
// whose press action steps to the next choice.
#pragma once

#include <functional>

#include <memory>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "Led.h"

namespace nocturne::gui
{
class LedSelector final : public juce::Component
{
public:
    /** What is drawn beside each LED. */
    enum class Legend
    {
        text,    // the choice name (upper case), shortened to fit
        lfoWaves // a small waveform per choice: triangle, saw, reverse saw, square, random
    };

    /** `param` must be a juce::AudioParameterChoice (its choices give the rows). */
    explicit LedSelector (juce::RangedAudioParameter& param, juce::UndoManager* = nullptr, Legend = Legend::text);
    ~LedSelector() override;

    int getNumChoices() const noexcept { return (int) leds.size(); }
    int getSelectedIndex() const noexcept { return selected; }
    /** The selected index as 0..1 over the choices (0 for the first, 1 for the last). */
    float getNormalisedValue() const noexcept;

    /** How many times the selector has told assistive technology that its value
        changed (AccessibilityEvent::valueChanged): once per change of selection. */
    int getAccessibleValueNotifications() const noexcept { return accessibleValueNotifications; }

    /** Selects choice `index` (clamped) as the user would: one complete gesture.
        Nothing happens while the selector is disabled. */
    void selectIndex (int index);

    juce::RangedAudioParameter& getParameter() const noexcept { return param; }
    Led& getLed (int index) noexcept { return *leds[(size_t) index]; }
    /** The row of choice `index` (local coordinates): its LED and legend. */
    juce::Rectangle<int> rowArea (int index) const;

    /** Legend text for a choice name: upper case, at most 4 characters ("Half" -> "HALF"). */
    static juce::String shortLegend (const juce::String& choiceName);

    static constexpr const char* ledIdInfix = ".led";

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    /** Called for a context-menu click (right-click, Ctrl-click; #56), which selects nothing. */
    std::function<void()> onPopupMenu;
    bool keyPressed (const juce::KeyPress&) override;
    void focusGained (FocusChangeType) override;
    void focusLost (FocusChangeType) override;

    // Public so tests can inspect it offscreen (see GoldKnob).
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    class ValueInterface;

    void drawWave (juce::Graphics&, juce::Rectangle<float>, int index) const;

    juce::RangedAudioParameter& param;
    Legend legend;
    juce::StringArray names;
    int selected = 0;
    bool keyboardFocusShown = false;
    int accessibleValueNotifications = 0;
    std::vector<std::unique_ptr<Led>> leds;
    juce::ParameterAttachment attachment; // last: its callback uses the members above

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LedSelector)
};
} // namespace nocturne::gui
