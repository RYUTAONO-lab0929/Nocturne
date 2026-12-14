#pragma once
// Test support (#211): puts a component on the desktop so that
// Component::getAccessibilityHandler() returns its live handler, as in a host.
// The component gets a native peer but is never shown.
//
// Without a window server there is no peer and no live handler. Locally the
// live checks are then skipped with a warning; on CI (CI=true) that is a
// failure, because the macOS runner has a window server and a skipped check
// would hide a regression.
#include <catch2/catch_test_macros.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

namespace nocturne::testing
{
inline bool runningOnCi()
{
    return juce::SystemStats::getEnvironmentVariable ("CI", {}).equalsIgnoreCase ("true");
}

class OnDesktop
{
public:
    explicit OnDesktop (juce::Component& c) : component (c) { component.addToDesktop (0); }
    ~OnDesktop() { component.removeFromDesktop(); }

    bool isLive() const { return component.getPeer() != nullptr; }

    /** False (with a warning) when there is no peer and this is not CI; fails on CI. */
    bool liveOrWarn() const
    {
        if (isLive())
            return true;
        if (runningOnCi())
            FAIL ("CI=true but no native peer: the live accessibility checks cannot run");
        WARN ("no native peer: the live accessibility checks are skipped");
        return false;
    }

private:
    juce::Component& component;
    JUCE_DECLARE_NON_COPYABLE (OnDesktop)
};
} // namespace nocturne::testing
