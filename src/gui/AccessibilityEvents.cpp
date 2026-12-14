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
            activeRecorder->sent.push_back ({ &component, handler, event });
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
} // namespace nocturne::gui::a11y
