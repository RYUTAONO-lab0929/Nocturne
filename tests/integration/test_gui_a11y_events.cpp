// Value-change notifications to assistive technology (#54 review, #211).
//
// As JUCE's Slider and ComboBox do, each control sends
// AccessibilityEvent::valueChanged through its live accessibility handler once
// per change of value, whatever the source: the control itself (mouse, keys,
// typed text), automation on the message thread, or host automation from
// another thread. A write of the same value sends nothing (knob, LED selector,
// LED).
//
// The controls sit on the desktop (a native peer, never shown) so that they
// have live handlers, and a11y::ScopedEventRecorder sees every event that
// reaches one. JUCE itself gives no headless way to observe
// AccessibilityHandler::notifyAccessibilityEvent (see gui/AccessibilityEvents.h).
#include <catch2/catch_test_macros.hpp>

#include <thread>

#include "LiveAccessibility.h"
#include "gui/AccessibilityEvents.h"
#include "gui/GoldKnob.h"
#include "gui/Led.h"
#include "gui/LedSelector.h"
#include "gui/SevenSegmentDisplay.h"
#include "plugin/PluginProcessor.h"

using namespace nocturne;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

constexpr auto valueChanged = juce::AccessibilityEvent::valueChanged;

juce::RangedAudioParameter& paramOf (NocturneProcessor& p, const char* id)
{
    auto* param = p.getState().getParameter (id);
    REQUIRE (param != nullptr);
    return *param;
}

/** Sets a parameter from another thread, as a host's automation would. */
void automateFromOtherThread (juce::RangedAudioParameter& p, float normalised)
{
    std::thread t ([&] { p.setValueNotifyingHost (normalised); });
    t.join();
}

/** Pumps the message loop until `done()` holds or a generous deadline passes (#214). */
template <typename Pred>
void pumpUntil (Pred done, int timeoutMs = 2000)
{
    const auto start = juce::Time::getMillisecondCounter();
    while (! done() && juce::Time::getMillisecondCounter() - start < (juce::uint32) timeoutMs)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
}
/** A plain parent for a control, as the panel is in the plug-in: the control is
    never its own top-level component, so an event sent to a parent (or to the
    window) instead of the control is seen as wrong. Put this on the desktop. */
struct Window final : juce::Component
{
    explicit Window (juce::Component& control)
    {
        setBounds (0, 0, 200, 200);
        addAndMakeVisible (control);
    }
};
} // namespace

TEST_CASE ("Knobs send valueChanged to their live handler for every change of value, from any source",
           "[gui][a11y][knob]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& cutoff = paramOf (p, pid::lpfCutoff);
    gui::GoldKnob knob (cutoff);
    knob.setBounds (0, 0, 58, 58);
    Window window (knob);
    testing::OnDesktop onDesktop (window);
    if (! onDesktop.liveOrWarn())
        return;
    REQUIRE (knob.getAccessibilityHandler() != nullptr);

    gui::a11y::ScopedEventRecorder events;
    knob.keyPressed (juce::KeyPress (juce::KeyPress::homeKey)); // the user, by key
    CHECK (events.count (knob, valueChanged) == 1);
    REQUIRE (knob.setFromText ("1000")); // the user, by typed text
    CHECK (events.count (knob, valueChanged) == 2);

    cutoff.setValueNotifyingHost (0.5f); // automation on the message thread
    CHECK (events.count (knob, valueChanged) == 3);
    cutoff.setValueNotifyingHost (0.5f); // the same value: nothing to tell
    CHECK (events.count (knob, valueChanged) == 3);

    automateFromOtherThread (cutoff, 0.25f); // host automation: told on the message thread
    pumpUntil ([&] { return events.count (knob, valueChanged) == 4; });
    CHECK (events.count (knob, valueChanged) == 4);

    // Nothing but valueChanged, and only to the knob's own handler (not its parent's).
    CHECK (events.events().size() == 4);
}

TEST_CASE ("LED selectors send valueChanged to their live handler for every change of choice, from any source",
           "[gui][a11y][led]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& shape = paramOf (p, pid::lfoShape);
    gui::LedSelector sel (shape);
    sel.setBounds (0, 0, 48, 66);
    Window window (sel);
    testing::OnDesktop onDesktop (window);
    if (! onDesktop.liveOrWarn())
        return;
    REQUIRE (sel.getAccessibilityHandler() != nullptr);

    gui::a11y::ScopedEventRecorder events;
    sel.selectIndex (2); // the user
    CHECK (events.count (sel, valueChanged) == 1);
    sel.selectIndex (2); // the same choice
    CHECK (events.count (sel, valueChanged) == 1);

    shape.setValueNotifyingHost (shape.convertTo0to1 (4.0f)); // automation on the message thread
    CHECK (events.count (sel, valueChanged) == 2);
    shape.setValueNotifyingHost (shape.convertTo0to1 (4.0f)); // unchanged
    CHECK (events.count (sel, valueChanged) == 2);

    automateFromOtherThread (shape, shape.convertTo0to1 (1.0f)); // host automation
    pumpUntil ([&] { return events.count (sel, valueChanged) == 3; });
    CHECK (events.count (sel, valueChanged) == 3);

    // The selector speaks for its LEDs (they are not accessible): nothing else is sent.
    CHECK (events.events().size() == 3);
}

TEST_CASE ("LEDs send valueChanged to their live handler when their state changes, from any source",
           "[gui][a11y][led]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& unison = paramOf (p, pid::unisonOn);
    unison.setValueNotifyingHost (0.0f);
    gui::Led led;
    led.setBounds (0, 0, 12, 12);
    led.bindToParameter (unison); // whenOn()
    Window window (led);
    testing::OnDesktop onDesktop (window);
    if (! onDesktop.liveOrWarn())
        return;
    REQUIRE (led.getAccessibilityHandler() != nullptr);

    gui::a11y::ScopedEventRecorder events;
    led.setState (gui::Led::State::dim); // set directly
    CHECK (events.count (led, valueChanged) == 1);
    led.setState (gui::Led::State::dim); // the same state
    CHECK (events.count (led, valueChanged) == 1);

    unison.setValueNotifyingHost (1.0f); // its parameter, on the message thread
    CHECK (led.getState() == gui::Led::State::on);
    CHECK (events.count (led, valueChanged) == 2);

    automateFromOtherThread (unison, 0.0f); // host automation
    pumpUntil ([&] { return led.getState() == gui::Led::State::off; });
    CHECK (events.count (led, valueChanged) == 3);
    CHECK (events.events().size() == 3);
}

TEST_CASE ("7-segment displays send valueChanged to their live handler when their text changes", "[gui][a11y][display]")
{
    JuceSession s;
    gui::SevenSegmentDisplay d (3);
    d.setSize (90, 38);
    Window window (d);
    testing::OnDesktop onDesktop (window);
    if (! onDesktop.liveOrWarn())
        return;
    REQUIRE (d.getAccessibilityHandler() != nullptr);

    gui::a11y::ScopedEventRecorder events;
    d.setText ("42");
    CHECK (events.count (d, valueChanged) == 1);
    d.setValue (7.0);
    CHECK (events.count (d, valueChanged) == 2);
    d.setAccessibleText ("Program 7"); // the spoken value
    CHECK (events.count (d, valueChanged) == 3);
    d.clear();
    CHECK (events.count (d, valueChanged) == 4);
    CHECK (events.events().size() == 4);
}

TEST_CASE ("Without a live handler nothing is sent", "[gui][a11y]")
{
    // Offscreen (no peer) a control has no live handler, so there is nothing to
    // notify; and a control that is not accessible never has one, even in a window
    // (where an accessible sibling does).
    JuceSession s;
    NocturneProcessor p;
    auto& cutoff = paramOf (p, pid::lpfCutoff);
    gui::GoldKnob offscreen (cutoff);
    gui::a11y::ScopedEventRecorder events;
    cutoff.setValueNotifyingHost (0.9f);
    CHECK (events.events().empty());

    gui::Led hidden, shown;
    hidden.setAccessible (false);
    hidden.setBounds (0, 0, 12, 12);
    shown.setBounds (20, 0, 12, 12);
    Window window (hidden);
    window.addAndMakeVisible (shown);
    testing::OnDesktop onDesktop (window);
    if (! onDesktop.liveOrWarn())
        return;
    CHECK (hidden.getAccessibilityHandler() == nullptr);
    REQUIRE (shown.getAccessibilityHandler() != nullptr);
    hidden.setState (gui::Led::State::on);
    CHECK (events.events().empty());
    shown.setState (gui::Led::State::on); // the live path does record
    CHECK (events.count (shown, valueChanged) == 1);
    CHECK (events.events().size() == 1);
}
