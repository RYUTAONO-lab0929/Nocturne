#include "AccessibilityEvents.h"

namespace nocturne::gui::a11y
{
namespace
{
ScopedEventRecorder* activeRecorder = nullptr; // message thread only
}

void notify (juce::Component& component, juce::AccessibilityEvent event)
{
    JUCE_ASSERT_MESSAGE_THREAD // activeRecorder is a plain global
    if (auto* handler = component.getAccessibilityHandler())
    {
        if (activeRecorder != nullptr)
        {
            // What the handler reports now, before the event goes out (#235).
            const auto* valueInterface = handler->getValueInterface();
            activeRecorder->sent.push_back ({ &component,
                                              handler,
                                              event,
                                              valueInterface != nullptr ? valueInterface->getCurrentValueAsString()
                                                                        : juce::String() });
        }
        handler->notifyAccessibilityEvent (event);
    }
}

ScopedEventRecorder::ScopedEventRecorder() : previous (activeRecorder)
{
    JUCE_ASSERT_MESSAGE_THREAD
    activeRecorder = this;
}

ScopedEventRecorder::~ScopedEventRecorder()
{
    jassert (activeRecorder == this);
    activeRecorder = previous;
}

int ScopedEventRecorder::count (juce::Component& component, juce::AccessibilityEvent event) const
{
    const auto* live = component.getAccessibilityHandler();
    int n = 0;
    for (const auto& s : sent)
        if (s.component == &component && s.handler == live && live != nullptr && s.event == event)
            ++n;
    return n;
}

juce::String ScopedEventRecorder::lastValue (juce::Component& component) const
{
    const auto* live = component.getAccessibilityHandler();
    for (auto it = sent.rbegin(); it != sent.rend(); ++it)
        if (it->component == &component && it->handler == live && live != nullptr)
            return it->value;
    return {};
}
} // namespace nocturne::gui::a11y
