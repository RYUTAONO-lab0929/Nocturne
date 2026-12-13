// 7-segment display, LED and value read-out tests (NOC-GUI-004, #53).
//
// The glyph table is checked against an independent table written here as
// segment letters ("abcdef" for 0), so a wrong bit in the source fails. The
// LEDs and the read-out are checked against the real processor's parameters,
// including changes from another thread (host automation), which must reach
// them only through the message thread.
#include <catch2/catch_test_macros.hpp>

#include <functional>

#include <limits>
#include <map>
#include <string>
#include <thread>

#include "gui/Led.h"
#include "gui/LedSelector.h"
#include "gui/NocturneEditor.h"
#include "gui/NocturnePanel.h"
#include "gui/ParameterReadout.h"
#include "gui/SevenSegmentDisplay.h"
#include "plugin/PluginProcessor.h"

using namespace nocturne;
using gui::Led;
using gui::SevenSegmentDisplay;
namespace ss = gui::sevenseg;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

/** Segment letters -> bits, independent of the source's enum values. */
std::uint8_t bits (const std::string& letters)
{
    std::uint8_t b = 0;
    for (char c : letters)
        b = (std::uint8_t) (b | (1u << (c - 'a')));
    return b;
}

// The expected glyphs, written as the lit segments of each character.
const std::map<char, std::string> kExpected = {
    { '0', "abcdef" }, { '1', "bc" },     { '2', "abdeg" },  { '3', "abcdg" },  { '4', "bcfg" },
    { '5', "acdfg" },  { '6', "acdefg" }, { '7', "abc" },    { '8', "abcdefg" }, { '9', "abcdfg" },
    { 'A', "abcefg" }, { 'b', "cdefg" },  { 'C', "adef" },   { 'c', "deg" },    { 'd', "bcdeg" },
    { 'E', "adefg" },  { 'F', "aefg" },   { 'G', "acdef" },  { 'H', "bcefg" },  { 'h', "cefg" },
    { 'J', "bcde" },   { 'L', "def" },    { 'n', "ceg" },    { 'o', "cdeg" },   { 'O', "abcdef" },
    { 'P', "abefg" },  { 'r', "eg" },     { 'S', "acdfg" },  { 't', "defg" },   { 'U', "bcdef" },
    { 'u', "cde" },    { 'y', "bcdfg" },  { '-', "g" },      { '_', "d" },      { ' ', "" },
};

// Letters that have no glyph of their own but borrow the other case's.
const std::map<char, char> kOtherCase = {
    { 'a', 'A' }, { 'B', 'b' }, { 'D', 'd' }, { 'e', 'E' }, { 'f', 'F' }, { 'g', 'G' }, { 'j', 'J' },
    { 'l', 'L' }, { 'N', 'n' }, { 'p', 'P' }, { 'R', 'r' }, { 's', 'S' }, { 'T', 't' }, { 'Y', 'y' },
};

std::vector<ss::Cell> cellsOf (std::initializer_list<std::pair<const char*, bool>> spec)
{
    std::vector<ss::Cell> v;
    for (const auto& [letters, point] : spec)
        v.push_back ({ bits (letters), point });
    return v;
}

juce::RangedAudioParameter& paramOf (NocturneProcessor& p, const char* id)
{
    auto* param = p.getState().getParameter (id);
    REQUIRE (param != nullptr);
    return *param;
}

/** Pumps the message loop until `done()` holds or a generous deadline passes.
    An update posted from another thread is delivered asynchronously; a fixed
    50 ms pump is too short on a loaded CI runner (#214). The caller still
    CHECKs the expected state afterwards, so a control that never follows fails. */
template <typename Pred>
void pumpUntil (Pred done, int timeoutMs = 2000)
{
    const auto start = juce::Time::getMillisecondCounter();
    while (! done() && juce::Time::getMillisecondCounter() - start < (juce::uint32) timeoutMs)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
}

/** Sets a parameter from another thread, as a host's automation would. */
void automateFromOtherThread (juce::RangedAudioParameter& p, float normalised)
{
    std::thread t ([&] { p.setValueNotifyingHost (normalised); });
    t.join();
}

void collect (juce::Component& root, std::vector<juce::ToggleButton*>& buttons)
{
    for (auto* child : root.getChildren())
    {
        if (auto* b = dynamic_cast<juce::ToggleButton*> (child))
            buttons.push_back (b);
        collect (*child, buttons);
    }
}

void collectLeds (juce::Component& root, std::vector<Led*>& leds)
{
    for (auto* child : root.getChildren())
    {
        if (auto* l = dynamic_cast<Led*> (child))
            leds.push_back (l);
        collectLeds (*child, leds);
    }
}
} // namespace

//==============================================================================
TEST_CASE ("7-segment glyph table matches the independent table for every supported character", "[gui][display]")
{
    for (const auto& [c, letters] : kExpected)
    {
        INFO ("character '" << c << "'");
        const auto g = ss::glyphFor ((juce::juce_wchar) c);
        REQUIRE (g.has_value());
        CHECK ((int) *g == (int) bits (letters));
    }
    for (const auto& [c, base] : kOtherCase)
    {
        INFO ("character '" << c << "' borrows '" << base << "'");
        const auto g = ss::glyphFor ((juce::juce_wchar) c);
        REQUIRE (g.has_value());
        CHECK ((int) *g == (int) bits (kExpected.at (base)));
    }

    // Every printable ASCII character: a glyph exactly when one of the tables lists it.
    for (int c = 32; c < 127; ++c)
    {
        INFO ("character '" << (char) c << "' (" << c << ")");
        const bool expected = kExpected.count ((char) c) == 1 || kOtherCase.count ((char) c) == 1;
        CHECK (ss::glyphFor ((juce::juce_wchar) c).has_value() == expected);
    }
    CHECK_FALSE (ss::glyphFor (0x00e9).has_value()); // é
    CHECK_FALSE (ss::glyphFor ('.').has_value());    // the point is not a glyph

    // The documented list is the table's own characters.
    for (auto p = juce::CharPointer_UTF8 (ss::supportedCharacters); ! p.isEmpty(); ++p)
        CHECK (kExpected.count ((char) *p) == 1);
    CHECK (juce::String (ss::supportedCharacters).length() == (int) kExpected.size());
}

TEST_CASE ("7-segment layout: right-aligned text, decimal points, refusals", "[gui][display]")
{
    using S = ss::Status;
    auto l = ss::layoutText ("P", 4);
    CHECK (l.status == S::ok);
    CHECK (l.cells == cellsOf ({ { "", false }, { "", false }, { "", false }, { "abefg", false } }));

    l = ss::layoutText ("1.5", 4);
    CHECK (l.status == S::ok);
    CHECK (l.cells == cellsOf ({ { "", false }, { "", false }, { "bc", true }, { "acdfg", false } }));

    l = ss::layoutText (".5", 3); // a leading point takes a blank cell
    CHECK (l.cells == cellsOf ({ { "", false }, { "", true }, { "acdfg", false } }));

    l = ss::layoutText ("1..2", 4); // a second point in a row too
    CHECK (l.status == S::ok);
    CHECK (l.cells == cellsOf ({ { "", false }, { "bc", true }, { "", true }, { "abdeg", false } }));

    l = ss::layoutText ("8.8.8.8.", 4); // points do not take cells of their own
    CHECK (l.status == S::ok);
    CHECK (l.cells == cellsOf ({ { "abcdefg", true }, { "abcdefg", true }, { "abcdefg", true }, { "abcdefg", true } }));

    l = ss::layoutText ("b-o-", 4);
    CHECK (l.cells == cellsOf ({ { "cdefg", false }, { "g", false }, { "cdeg", false }, { "g", false } }));

    l = ss::layoutText ("", 2);
    CHECK (l.status == S::ok);
    CHECK (l.cells == cellsOf ({ { "", false }, { "", false } }));

    // Too long: dashes in every cell.
    l = ss::layoutText ("12345", 4);
    CHECK (l.status == S::tooLong);
    CHECK (l.cells == cellsOf ({ { "g", false }, { "g", false }, { "g", false }, { "g", false } }));
    CHECK (ss::layoutText ("1234.5", 4).status == S::tooLong);

    // Unsupported character: dashes, even when short.
    for (const char* bad : { "K", "1M", "W", "3/4", "X1" })
    {
        INFO (bad);
        l = ss::layoutText (bad, 4);
        CHECK (l.status == S::unsupported);
        CHECK (l.cells == cellsOf ({ { "g", false }, { "g", false }, { "g", false }, { "g", false } }));
    }
}

TEST_CASE ("7-segment number formatting fits the digits", "[gui][display]")
{
    CHECK (ss::formatNumber (127.0, 4, 0) == "127");
    CHECK (ss::formatNumber (127.46, 4, 1) == "127.5");
    CHECK (ss::formatNumber (1023.5, 4, 1) == "1024"); // fewer decimals rather than overflow
    CHECK (ss::formatNumber (0.5, 4, 2) == "0.50");
    CHECK (ss::formatNumber (-12.34, 4, 2) == "-12.3");
    CHECK (ss::formatNumber (-0.2, 4, 0) == "0"); // never "-0"
    CHECK (ss::formatNumber (12345.0, 4, 0).isEmpty());
    CHECK (ss::formatNumber (std::numeric_limits<double>::quiet_NaN(), 4, 0).isEmpty());
}

TEST_CASE ("7-segment display: text, values, refusals and accessibility", "[gui][display]")
{
    JuceSession s;
    SevenSegmentDisplay d (3);
    d.setSize (90, 38);
    CHECK (d.getNumDigits() == 3);
    CHECK (d.getCells() == cellsOf ({ { "", false }, { "", false }, { "", false } }));

    CHECK (d.setText ("006"));
    CHECK (d.getStatus() == ss::Status::ok);
    CHECK (d.getCells() == cellsOf ({ { "abcdef", false }, { "abcdef", false }, { "acdefg", false } }));

    CHECK_FALSE (d.setText ("1234"));
    CHECK (d.getStatus() == ss::Status::tooLong);
    CHECK (d.getText() == "1234"); // kept: it is still the accessible value
    CHECK (d.getCells() == cellsOf ({ { "g", false }, { "g", false }, { "g", false } }));

    CHECK_FALSE (d.setText ("WX"));
    CHECK (d.getStatus() == ss::Status::unsupported);

    CHECK (d.setValue (42.0));
    CHECK (d.getText() == "42");
    CHECK_FALSE (d.setValue (4200.0));
    CHECK (d.getStatus() == ss::Status::tooLong);

    // Accessibility: a read-only label whose value is the text (or the override).
    d.setTitle ("Program");
    d.setText (" 6");
    auto handler = d.createAccessibilityHandler();
    REQUIRE (handler != nullptr);
    CHECK (handler->getRole() == juce::AccessibilityRole::label);
    auto* value = handler->getValueInterface();
    REQUIRE (value != nullptr);
    CHECK (value->isReadOnly());
    CHECK (value->getCurrentValueAsString() == "6");
    d.setAccessibleText ("Program 6");
    CHECK (value->getCurrentValueAsString() == "Program 6");
    value->setValueAsString ("9"); // read-only: ignored
    CHECK (d.getText() == " 6");
}

//==============================================================================
TEST_CASE ("LED states, shapes and accessibility", "[gui][led]")
{
    JuceSession s;
    Led led (Led::Shape::rectangular);
    CHECK (led.getState() == Led::State::off);
    CHECK (led.getShape() == Led::Shape::rectangular);
    led.setState (Led::State::dim);
    CHECK (led.getState() == Led::State::dim);

    auto handler = led.createAccessibilityHandler();
    REQUIRE (handler != nullptr);
    REQUIRE (handler->getValueInterface() != nullptr);
    CHECK (handler->getValueInterface()->getCurrentValueAsString() == "Dim");
    led.setState (Led::State::on);
    CHECK (handler->getValueInterface()->getCurrentValueAsString() == "On");
    led.setState (Led::State::off);
    CHECK (handler->getValueInterface()->getCurrentValueAsString() == "Off");
}

TEST_CASE ("LED bound to a parameter follows it, including host automation from another thread", "[gui][led]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& unison = paramOf (p, pid::unisonOn);
    unison.setValueNotifyingHost (0.0f);

    Led led;
    led.bindToParameter (unison); // whenOn()
    CHECK (led.getBoundParameter() == &unison);
    CHECK (led.getState() == Led::State::off);

    unison.setValueNotifyingHost (1.0f); // message thread: at once
    CHECK (led.getState() == Led::State::on);
    unison.setValueNotifyingHost (0.0f);
    CHECK (led.getState() == Led::State::off);

    // From another thread: nothing touches the LED there; it follows on the message thread.
    automateFromOtherThread (unison, 1.0f);
    CHECK (led.getState() == Led::State::off);
    pumpUntil ([&] { return led.getState() == Led::State::on; });
    CHECK (led.getState() == Led::State::on);

    // A choice: one LED per choice, lit only for the selected one.
    auto& shape = paramOf (p, pid::lfoShape);
    auto* choice = dynamic_cast<juce::AudioParameterChoice*> (&shape);
    REQUIRE (choice != nullptr);
    std::vector<std::unique_ptr<Led>> leds;
    for (int i = 0; i < choice->choices.size(); ++i)
    {
        leds.push_back (std::make_unique<Led>());
        leds.back()->bindToParameter (shape, Led::whenChoice (i));
    }
    for (int sel = 0; sel < choice->choices.size(); ++sel)
    {
        shape.setValueNotifyingHost (shape.convertTo0to1 ((float) sel));
        for (int i = 0; i < (int) leds.size(); ++i)
        {
            INFO ("selected " << sel << ", LED " << i);
            CHECK ((leds[(size_t) i]->getState() == Led::State::on) == (i == sel));
        }
    }

    led.unbind();
    unison.setValueNotifyingHost (0.0f);
    CHECK (led.getState() == Led::State::on); // no longer follows

    // Binding shows the parameter's current value at once.
    unison.setValueNotifyingHost (1.0f);
    Led late;
    late.bindToParameter (unison);
    CHECK (late.getState() == Led::State::on);
}

TEST_CASE ("Every editor switch has an LED that follows its parameter", "[gui][led]")
{
    JuceSession s;
    NocturneProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    auto* editor = &dynamic_cast<gui::NocturneEditor&> (*ed).getPanel(); // the scaled content (#56)
    REQUIRE (editor != nullptr);

    std::vector<juce::ToggleButton*> buttons;
    collect (*editor, buttons);
    std::vector<Led*> leds;
    collectLeds (*editor, leds);
    REQUIRE_FALSE (buttons.empty());
    // No LED without a switch, except the LED columns of the LED selectors (#54):
    // one LED per choice, each bound to the selector's parameter.
    size_t selectorLeds = 0;
    for (auto* led : leds)
        if (auto* sel = dynamic_cast<gui::LedSelector*> (led->getParentComponent()))
        {
            ++selectorLeds;
            CHECK (led->getBoundParameter() == &sel->getParameter());
        }
    size_t choices = 0;
    std::function<void (juce::Component&)> countChoices = [&] (juce::Component& c)
    {
        for (auto* child : c.getChildren())
        {
            if (auto* sel = dynamic_cast<gui::LedSelector*> (child))
                choices += (size_t) sel->getNumChoices();
            countChoices (*child);
        }
    };
    countChoices (*editor);
    CHECK (selectorLeds == choices);
    CHECK (choices == 3 + 3 + 5); // LPF and HPF key amount, LFO shape
    CHECK (leds.size() - selectorLeds == buttons.size());

    for (auto* b : buttons)
    {
        const auto id = b->getComponentID();
        INFO ("switch " << id);
        auto& param = paramOf (p, id.toRawUTF8());
        auto* led = dynamic_cast<Led*> (b->findChildWithID (id + gui::NocturnePanel::ledIdSuffix));
        REQUIRE (led != nullptr);
        CHECK (led->getBoundParameter() == &param);
        CHECK (b->getProperties()[gui::NocturneLookAndFeel::externalLedProperty]); // not drawn twice
        CHECK (b->getLocalBounds().contains (led->getBounds()));

        // Host automation (message thread) and a click on the switch.
        param.setValueNotifyingHost (1.0f);
        CHECK (led->getState() == Led::State::on);
        param.setValueNotifyingHost (0.0f);
        CHECK (led->getState() == Led::State::off);
        b->setToggleState (true, juce::sendNotificationSync);
        CHECK (param.getValue() == 1.0f);
        CHECK (led->getState() == Led::State::on);

        // Host automation from another thread.
        automateFromOtherThread (param, 0.0f);
        pumpUntil ([&] { return led->getState() == Led::State::off; });
        CHECK (led->getState() == Led::State::off);
    }
}

//==============================================================================
TEST_CASE ("Read-out text for each kind of parameter", "[gui][display]")
{
    JuceSession s;
    NocturneProcessor p;
    using R = gui::ParameterReadout;
    auto& unison = paramOf (p, pid::unisonOn);
    CHECK (R::displayTextFor (unison, 1.0f) == "On");
    CHECK (R::displayTextFor (unison, 0.0f) == "OFF");

    auto& shape = paramOf (p, pid::lfoShape);
    CHECK (R::displayTextFor (shape, shape.convertTo0to1 (0.0f)) == "1");
    CHECK (R::displayTextFor (shape, shape.convertTo0to1 (3.0f)) == "4");

    auto& freq = paramOf (p, pid::osc1Freq); // stepped 0..60
    CHECK (R::displayTextFor (freq, freq.convertTo0to1 (24.0f)) == "24");

    auto& cutoff = paramOf (p, pid::lpfCutoff); // continuous 0..164
    CHECK (R::displayTextFor (cutoff, cutoff.convertTo0to1 (100.4f)) == "100");

    auto& vol = paramOf (p, pid::masterVolume); // 0..1: two decimals
    CHECK (R::displayTextFor (vol, 0.5f) == "0.50");

    // Every parameter's text fits the display at both ends and in the middle.
    for (auto* param : p.getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (param))
            for (float v : { 0.0f, 0.5f, 1.0f })
            {
                INFO (r->getName (64) << " at " << v);
                CHECK (ss::layoutText (R::displayTextFor (*r, v), R::numDigits).status == ss::Status::ok);
            }
}

TEST_CASE ("Editor read-out shows the parameter that changed last and follows automation", "[gui][display]")
{
    JuceSession s;
    NocturneProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    auto* editor = &dynamic_cast<gui::NocturneEditor&> (*ed).getPanel(); // the scaled content (#56)
    REQUIRE (editor != nullptr);
    auto& readout = editor->getReadout();
    auto& display = readout.getDisplay();

    // Inside the editor, below the sections, and blank until something changes.
    CHECK (editor->getLocalBounds().contains (readout.getBoundsInParent()));
    CHECK (readout.getShownParameter() == nullptr);
    CHECK (display.getText().isEmpty());

    auto& cutoff = paramOf (p, pid::lpfCutoff);
    cutoff.setValueNotifyingHost (cutoff.convertTo0to1 (100.0f)); // automation on the message thread
    CHECK (readout.getShownParameter() == &cutoff);
    CHECK (display.getText() == "100");
    CHECK (display.getStatus() == ss::Status::ok);
    CHECK (readout.getNameLabel().getText() == cutoff.getName (64).toUpperCase());
    // Accessible value: the name and the full value text with units (ParameterText).
    CHECK (display.getAccessibleText() == cutoff.getName (64) + ": " + gui::parameterValueText (cutoff, cutoff.getValue()));
    CHECK (display.getAccessibleText().contains ("Hz"));

    cutoff.setValueNotifyingHost (cutoff.convertTo0to1 (37.0f));
    CHECK (display.getText() == "37");

    // Another parameter takes over.
    auto& unison = paramOf (p, pid::unisonOn);
    unison.setValueNotifyingHost (1.0f);
    CHECK (readout.getShownParameter() == &unison);
    CHECK (display.getText() == "On");

    // Automation from another thread reaches the read-out via the message thread only.
    automateFromOtherThread (cutoff, cutoff.convertTo0to1 (64.0f));
    CHECK (display.getText() == "On");
    pumpUntil ([&] { return display.getText() == "64"; });
    CHECK (readout.getShownParameter() == &cutoff);
    CHECK (display.getText() == "64");

    // A control on the panel drives it too.
    auto* knob = dynamic_cast<gui::GoldKnob*> (editor->findChildWithID (pid::lpfRes));
    if (knob == nullptr)
        for (auto* c : editor->getChildren())
            if ((knob = dynamic_cast<gui::GoldKnob*> (c->findChildWithID (pid::lpfRes))) != nullptr)
                break;
    REQUIRE (knob != nullptr);
    knob->keyPressed (juce::KeyPress (juce::KeyPress::endKey));
    CHECK (readout.getShownParameter() == &paramOf (p, pid::lpfRes));
    CHECK (display.getText() == gui::ParameterReadout::displayTextFor (paramOf (p, pid::lpfRes), 1.0f));
}
