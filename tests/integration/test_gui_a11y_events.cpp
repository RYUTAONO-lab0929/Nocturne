// Value-change notifications to assistive technology (#54 review, #211).
//
// As JUCE's Slider and ComboBox do, each control sends
// AccessibilityEvent::valueChanged through its live accessibility handler once
// per change of value, whatever the source: the control itself (mouse, keys,
// typed text), automation on the message thread, or host automation from
// another thread. A write of the same value sends nothing (knob, LED selector,
// LED, 7-segment display: the preset strip re-sets its displays at 15 Hz, #232).
//
// Each event also carries the value the handler reported when it was sent, and
// that must already be the new value: a control updates its state, then
// notifies (#235). A screen reader that reads the value on the event must not
// hear the old one.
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
#include "gui/NocturneLookAndFeel.h"
#include "gui/PresetBar.h"
#include "gui/SevenSegmentDisplay.h"
#include "plugin/PluginProcessor.h"
#include "state/ParameterSchema.h"
#include "state/PresetLibrary.h"
#include "state/StateFormat.h"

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
/** What `c`'s live handler reports as its value right now. */
juce::String liveValue (juce::Component& c)
{
    auto* handler = c.getAccessibilityHandler();
    REQUIRE (handler != nullptr);
    auto* value = handler->getValueInterface();
    REQUIRE (value != nullptr);
    return value->getCurrentValueAsString();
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
    const auto atHome = liveValue (knob);
    CHECK (events.lastValue (knob) == atHome); // told after the change, not before (#235)
    REQUIRE (knob.setFromText ("1000")); // the user, by typed text
    CHECK (events.count (knob, valueChanged) == 2);
    CHECK (liveValue (knob) != atHome);
    CHECK (events.lastValue (knob) == liveValue (knob));

    cutoff.setValueNotifyingHost (0.5f); // automation on the message thread
    CHECK (events.count (knob, valueChanged) == 3);
    CHECK (events.lastValue (knob) == liveValue (knob));
    cutoff.setValueNotifyingHost (0.5f); // the same value: nothing to tell
    CHECK (events.count (knob, valueChanged) == 3);

    automateFromOtherThread (cutoff, 0.25f); // host automation: told on the message thread
    pumpUntil ([&] { return events.count (knob, valueChanged) == 4; });
    CHECK (events.count (knob, valueChanged) == 4);
    CHECK (events.lastValue (knob) == liveValue (knob));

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
    const auto before = liveValue (sel);
    sel.selectIndex (2); // the user
    CHECK (events.count (sel, valueChanged) == 1);
    CHECK (liveValue (sel) != before);
    CHECK (events.lastValue (sel) == liveValue (sel)); // told after the change (#235)
    sel.selectIndex (2); // the same choice
    CHECK (events.count (sel, valueChanged) == 1);

    shape.setValueNotifyingHost (shape.convertTo0to1 (4.0f)); // automation on the message thread
    CHECK (events.count (sel, valueChanged) == 2);
    CHECK (events.lastValue (sel) == liveValue (sel));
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
    const auto before = liveValue (led);
    led.setState (gui::Led::State::dim); // set directly
    CHECK (events.count (led, valueChanged) == 1);
    CHECK (liveValue (led) != before);
    CHECK (events.lastValue (led) == liveValue (led)); // told after the change (#235)
    led.setState (gui::Led::State::dim); // the same state
    CHECK (events.count (led, valueChanged) == 1);

    unison.setValueNotifyingHost (1.0f); // its parameter, on the message thread
    CHECK (led.getState() == gui::Led::State::on);
    CHECK (events.count (led, valueChanged) == 2);
    CHECK (events.lastValue (led) == liveValue (led));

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
    CHECK (events.lastValue (d) == "42"); // told after the text changed, not before (#235)
    d.setValue (7.0);
    CHECK (events.count (d, valueChanged) == 2);
    CHECK (events.lastValue (d) == "7");
    d.setAccessibleText ("Program 7"); // the spoken value
    CHECK (events.count (d, valueChanged) == 3);
    CHECK (events.lastValue (d) == "Program 7");
    d.clear();
    CHECK (events.count (d, valueChanged) == 4);
    CHECK (events.events().size() == 4);
}

TEST_CASE ("7-segment displays send nothing for a write of the same text, and one event per change (#232)",
           "[gui][a11y][display]")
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
    // The first write after construction: the display starts blank (no text), so
    // a blank write tells nothing and the first real text is announced.
    d.setText ("");
    d.clear();
    CHECK (events.count (d, valueChanged) == 0);
    d.setText ("42");
    CHECK (events.count (d, valueChanged) == 1);
    d.setText ("42"); // the same text
    d.setValue (42.0); // the same text, by number
    CHECK (events.count (d, valueChanged) == 1);
    d.setText ("43"); // a change
    CHECK (events.count (d, valueChanged) == 2);
    CHECK (events.lastValue (d) == "43");
    d.setText ("43.");
    CHECK (events.count (d, valueChanged) == 3);

    // Text that does not fit: dashes either way, but the text (the spoken value) differs.
    d.setText ("xyz");
    CHECK (events.count (d, valueChanged) == 4);
    d.setText ("xyz");
    CHECK (events.count (d, valueChanged) == 4);
    d.setText ("xyw");
    CHECK (events.count (d, valueChanged) == 5);
    d.setValue (12345.0); // too long to show
    CHECK (events.count (d, valueChanged) == 6);
    CHECK (events.lastValue (d) == "12345");
    d.setValue (12345.0);
    CHECK (events.count (d, valueChanged) == 6);

    // The accessible text on its own.
    d.setAccessibleText ("");
    CHECK (events.count (d, valueChanged) == 6); // it starts empty
    d.setAccessibleText ("Program 7");
    CHECK (events.count (d, valueChanged) == 7);
    d.setAccessibleText ("Program 7"); // the same
    CHECK (events.count (d, valueChanged) == 7);
    d.setAccessibleText ("Program 8");
    CHECK (events.count (d, valueChanged) == 8);
    CHECK (events.lastValue (d) == "Program 8");
    d.setAccessibleText ({}); // back to the text itself
    CHECK (events.count (d, valueChanged) == 9);
    CHECK (events.lastValue (d) == "12345");

    // Many refreshes with nothing new: nothing.
    for (int i = 0; i < 30; ++i)
    {
        d.setValue (12345.0);
        d.setAccessibleText ({});
    }
    CHECK (events.count (d, valueChanged) == 9);
    CHECK (events.events().size() == 9);
}

TEST_CASE ("7-segment clear() after text sends one event and leaves nothing to read (#235)", "[gui][a11y][display]")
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
    REQUIRE (events.count (d, valueChanged) == 1);
    REQUIRE (d.getAccessibleText() == "42");

    d.clear();
    CHECK (events.count (d, valueChanged) == 2); // exactly one more
    CHECK (d.getText().isEmpty());
    CHECK (d.getAccessibleText().isEmpty());
    CHECK (events.events().size() == 2);
    CHECK (events.events().back().value.isEmpty()); // told after the text went
    for (const auto& cell : d.getCells())
        CHECK (cell == gui::sevenseg::Cell {});

    d.clear(); // already blank: nothing more
    CHECK (events.count (d, valueChanged) == 2);
}

TEST_CASE ("The preset strip's displays stay quiet on editor refreshes until the preset or its edit state changes (#232)",
           "[gui][a11y][display][preset]")
{
    JuceSession s;
    // A preset library of its own, deleted at the end (never the user's folder).
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getNonexistentChildFile ("nocturne-a11y-test", "", false);
    struct Cleanup
    {
        juce::File d;
        ~Cleanup() { d.deleteRecursively(); }
    } cleanup { dir };
    const auto factory = dir.getChildFile ("factory"), user = dir.getChildFile ("user");
    for (auto [stem, cutoff] : { std::pair { "amber", 40.0f }, std::pair { "breeze", 60.0f } })
    {
        auto v = state::defaults();
        v[*state::indexOf (pid::lpfCutoff)] = cutoff;
        factory.createDirectory();
        const auto file = factory.getChildFile (juce::String (stem) + juce::String (std::string (state::kPresetExtension)));
        REQUIRE (file.replaceWithText (juce::String (state::writePresetText (v, stem))));
    }
    user.createDirectory();

    NocturneProcessor p;
    auto& manager = p.getPresetManager();
    manager.setRoots (factory, user);
    gui::NocturneLookAndFeel lnf;
    gui::PresetBar bar (&manager, lnf);
    bar.setBounds (0, 0, gui::PresetBar::preferredWidth(), 120);
    Window window (bar);
    window.setSize (bar.getWidth(), 200);
    testing::OnDesktop onDesktop (window);
    if (! onDesktop.liveOrWarn())
        return;
    auto& bank = bar.getBankDisplay();
    auto& program = bar.getProgramDisplay();
    REQUIRE (bank.getAccessibilityHandler() != nullptr);
    REQUIRE (program.getAccessibilityHandler() != nullptr);

    gui::a11y::ScopedEventRecorder events;
    const auto ticks = [&] (int n) {
        for (int i = 0; i < n; ++i)
            bar.timerTick(); // the editor's 15 Hz timer
    };
    ticks (30); // two seconds, no preset: nothing new
    CHECK (events.events().empty());

    REQUIRE (manager.next().ok); // the first preset: bank and program change
    ticks (1);
    const auto bankAfterLoad = events.count (bank, valueChanged);
    const auto programAfterLoad = events.count (program, valueChanged);
    CHECK (bankAfterLoad >= 1);
    CHECK (programAfterLoad >= 1);
    ticks (30);
    CHECK (events.count (bank, valueChanged) == bankAfterLoad);
    CHECK (events.count (program, valueChanged) == programAfterLoad);

    paramOf (p, pid::lpfCutoff).setValueNotifyingHost (0.3f); // an edit: the program shows it
    ticks (1);
    CHECK (bar.getProgramDisplay().getAccessibleText() == "1, edited");
    CHECK (events.count (bank, valueChanged) == bankAfterLoad);
    const auto programAfterEdit = events.count (program, valueChanged);
    CHECK (programAfterEdit > programAfterLoad);
    ticks (30);
    CHECK (events.count (program, valueChanged) == programAfterEdit);

    REQUIRE (manager.next().ok); // the next program in the same bank
    ticks (30);
    CHECK (bar.getProgramDisplay().getAccessibleText() == "2");
    CHECK (events.count (bank, valueChanged) == bankAfterLoad);
    CHECK (events.count (program, valueChanged) > programAfterEdit);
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
