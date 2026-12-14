#pragma once
// One path for every accessibility event the Nocturne controls send (#211).
//
// JUCE gives no headless way to see an AccessibilityHandler::notifyAccessibilityEvent
// call: it is non-virtual, and on macOS it reaches NSAccessibility only while a
// screen reader is running. So each control sends its events through notify(),
// which passes them to the control's live handler, and a test can watch that
// path with a ScopedEventRecorder. Without a recorder (always, in the plug-in)
// notify() only adds a null check.
#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

namespace nocturne::gui::a11y
{
/** Sends `event` for `component` to assistive technology through the
    component's live accessibility handler. Does nothing while the component has
    no handler (not accessible, or not in a window). */
void notify (juce::Component& component, juce::AccessibilityEvent event);

/** Test-only: while one exists (message thread), every event that notify()
    hands to a live handler is recorded here, with that handler. The event still
    goes to the handler. Recorders nest, but only the innermost one records:
    an outer recorder sees nothing while an inner one exists. */
class ScopedEventRecorder
{
public:
    struct Sent
    {
        const juce::Component* component;
        const juce::AccessibilityHandler* handler;
        juce::AccessibilityEvent event;
    };

    ScopedEventRecorder();
    ~ScopedEventRecorder();

    const std::vector<Sent>& events() const noexcept { return sent; }
    /** How many `event`s went to `component`'s current live handler. */
    int count (juce::Component& component, juce::AccessibilityEvent event) const;
    void clear() noexcept { sent.clear(); }

private:
    friend void notify (juce::Component&, juce::AccessibilityEvent);
    std::vector<Sent> sent;
    ScopedEventRecorder* previous;

    JUCE_DECLARE_NON_COPYABLE (ScopedEventRecorder)
};
} // namespace nocturne::gui::a11y
