// Gold knob tests (NOC-GUI-003, #52): simulated drag, fine drag, wheel,
// double-click and keyboard edits move the bound parameter by the documented
// amounts inside exactly one host gesture each; the value read-out and the
// accessibility interface show the parameter's formatted text; every knob in
// the editor is a GoldKnob that edits its parameter.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "gui/GoldKnob.h"
#include "gui/NocturneEditor.h"
#include "gui/NocturnePanel.h"
#include "gui/NocturneLookAndFeel.h"
#include "plugin/ParameterText.h"
#include "plugin/PluginProcessor.h"

using namespace nocturne;
using gui::GoldKnob;
using Catch::Approx;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

/** Counts the begin/end gesture notifications a host would receive. */
struct GestureCounter final : juce::AudioProcessorParameter::Listener
{
    explicit GestureCounter (juce::AudioProcessorParameter& p) : param (p) { param.addListener (this); }
    ~GestureCounter() override { param.removeListener (this); }
    void parameterValueChanged (int, float) override { ++changes; }
    void parameterGestureChanged (int, bool starting) override
    {
        if (starting)
        {
            ++begins;
            CHECK_FALSE (open); // gestures never nest
            open = true;
        }
        else
        {
            ++ends;
            CHECK (open); // never an end without a begin
            open = false;
        }
    }
    void reset() { begins = ends = changes = 0; }

    juce::AudioProcessorParameter& param;
    int begins = 0, ends = 0, changes = 0;
    bool open = false;
};

juce::MouseEvent mouse (juce::Component& c, juce::Point<float> pos, juce::ModifierKeys mods = {}, int clicks = 1,
                        bool dragged = false)
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos, mods,
                             juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                             juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                             juce::MouseInputSource::defaultTiltY, &c, &c, now, { 29.0f, 29.0f }, now, clicks, dragged);
}

/** Press at y0, drag through each y in `path`, release. */
void drag (GoldKnob& k, float y0, std::initializer_list<float> path, juce::ModifierKeys mods = {})
{
    k.mouseDown (mouse (k, { 29.0f, y0 }, mods.withFlags (juce::ModifierKeys::leftButtonModifier)));
    float last = y0;
    for (auto y : path)
    {
        k.mouseDrag (mouse (k, { 29.0f, y }, mods.withFlags (juce::ModifierKeys::leftButtonModifier), 1, true));
        last = y;
    }
    k.mouseUp (mouse (k, { 29.0f, last }, mods, 1, path.size() > 0));
}

void wheel (GoldKnob& k, float deltaY, bool reversed = false, bool smooth = false, juce::ModifierKeys mods = {},
            float deltaX = 0.0f)
{
    juce::MouseWheelDetails w {};
    w.deltaX = deltaX;
    w.deltaY = deltaY;
    w.isReversed = reversed;
    w.isSmooth = smooth;
    w.isInertial = false;
    k.mouseWheelMove (mouse (k, { 29.0f, 29.0f }, mods), w);
}

juce::RangedAudioParameter& paramOf (NocturneProcessor& p, const char* id)
{
    auto* param = p.getState().getParameter (id);
    REQUIRE (param != nullptr);
    return *param;
}

void setNormalised (juce::RangedAudioParameter& p, float v) { p.setValueNotifyingHost (v); }

constexpr float kDrag = GoldKnob::dragPixelsForFullRange;

void collectKnobs (juce::Component& root, std::vector<GoldKnob*>& out)
{
    for (auto* child : root.getChildren())
    {
        if (auto* k = dynamic_cast<GoldKnob*> (child))
            out.push_back (k);
        collectKnobs (*child, out);
    }
}

void collectSliders (juce::Component& root, int& n)
{
    for (auto* child : root.getChildren())
    {
        if (dynamic_cast<juce::Slider*> (child) != nullptr)
            ++n;
        collectSliders (*child, n);
    }
}
} // namespace

TEST_CASE ("Gold knob: vertical drag moves the parameter by distance / travel in one gesture", "[gui][knob]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& param = paramOf (p, pid::lpfRes); // continuous 0..255
    setNormalised (param, 0.5f);
    GoldKnob k (param);
    k.setBounds (0, 0, 58, 58);
    GestureCounter g (param);

    // 50 px up in three events = +50/200 of the range.
    drag (k, 40.0f, { 30.0f, 15.0f, -10.0f });
    CHECK (param.getValue() == Approx (0.5f + 50.0f / kDrag).margin (1e-5));
    CHECK (k.getNormalisedValue() == Approx (param.getValue()).margin (1e-6));
    CHECK (g.begins == 1);
    CHECK (g.ends == 1);
    CHECK (g.changes == 3);
    CHECK_FALSE (k.isDragging());

    // Down is less, and the travel clamps at the ends.
    g.reset();
    drag (k, 0.0f, { 400.0f });
    CHECK (param.getValue() == Approx (0.0f).margin (1e-6));
    CHECK (g.begins == 1);
    CHECK (g.ends == 1);

    // A click without movement is no gesture at all.
    g.reset();
    drag (k, 10.0f, {});
    CHECK (g.begins == 0);
    CHECK (g.ends == 0);
    CHECK (g.changes == 0);
}

TEST_CASE ("Gold knob: Shift or Cmd drags fine, without a jump when the modifier changes", "[gui][knob]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& param = paramOf (p, pid::lpfRes);
    setNormalised (param, 0.5f);
    GoldKnob k (param);
    k.setBounds (0, 0, 58, 58);
    GestureCounter g (param);

    drag (k, 100.0f, { 75.0f, 50.0f }, juce::ModifierKeys::shiftModifier);
    CHECK (param.getValue() == Approx (0.5f + 50.0f / kDrag * GoldKnob::fineFactor).margin (1e-5));
    CHECK (g.begins == 1);
    CHECK (g.ends == 1);

    setNormalised (param, 0.5f);
    drag (k, 100.0f, { 50.0f }, juce::ModifierKeys::commandModifier);
    CHECK (param.getValue() == Approx (0.5f + 50.0f / kDrag * GoldKnob::fineFactor).margin (1e-5));

    // Coarse 20 px, then fine 20 px in the same drag: 20/200 + 20/2000.
    setNormalised (param, 0.25f);
    g.reset();
    const auto down = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    k.mouseDown (mouse (k, { 29.0f, 100.0f }, down));
    k.mouseDrag (mouse (k, { 29.0f, 80.0f }, down, 1, true));
    k.mouseDrag (mouse (k, { 29.0f, 60.0f }, down.withFlags (juce::ModifierKeys::shiftModifier), 1, true));
    k.mouseUp (mouse (k, { 29.0f, 60.0f }, {}, 1, true));
    CHECK (param.getValue() == Approx (0.25f + 20.0f / kDrag + 20.0f / kDrag * GoldKnob::fineFactor).margin (1e-5));
    CHECK (g.begins == 1);
    CHECK (g.ends == 1);
}

TEST_CASE ("Gold knob: slow drags still move a stepped parameter", "[gui][knob]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& param = paramOf (p, pid::osc1Freq); // stepped 0..60
    setNormalised (param, 0.0f);
    GoldKnob k (param);
    k.setBounds (0, 0, 58, 58);
    GestureCounter g (param);

    // 20 one-pixel moves = 0.1 of the range = 6 steps; each move alone is < 1 step.
    const auto down = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    k.mouseDown (mouse (k, { 29.0f, 100.0f }, down));
    for (int i = 1; i <= 20; ++i)
        k.mouseDrag (mouse (k, { 29.0f, 100.0f - (float) i }, down, 1, true));
    k.mouseUp (mouse (k, { 29.0f, 80.0f }, {}, 1, true));
    CHECK (param.convertFrom0to1 (param.getValue()) == Approx (6.0f));
    CHECK (g.begins == 1);
    CHECK (g.ends == 1);
}

TEST_CASE ("Gold knob: the mouse wheel steps the parameter, one complete gesture per notch", "[gui][knob]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& param = paramOf (p, pid::lpfRes);
    setNormalised (param, 0.5f);
    GoldKnob k (param);
    k.setBounds (0, 0, 58, 58);
    GestureCounter g (param);

    wheel (k, 0.5f);
    CHECK (param.getValue() == Approx (0.5f + 0.5f * GoldKnob::wheelSensitivity).margin (1e-5));
    CHECK (g.begins == 1);
    CHECK (g.ends == 1);

    wheel (k, -0.5f);
    CHECK (param.getValue() == Approx (0.5f).margin (1e-5));
    CHECK (g.begins == 2);
    CHECK (g.ends == 2);

    // "Natural" (reversed) scrolling: the wheel moves the other way.
    wheel (k, 0.5f, true);
    CHECK (param.getValue() == Approx (0.5f - 0.5f * GoldKnob::wheelSensitivity).margin (1e-5));

    // Fine with Shift; macOS turns Shift+wheel into a horizontal delta.
    setNormalised (param, 0.5f);
    wheel (k, 0.0f, false, false, juce::ModifierKeys::shiftModifier, -0.5f);
    CHECK (param.getValue() == Approx (0.5f + 0.5f * GoldKnob::wheelSensitivity * GoldKnob::fineFactor).margin (1e-5));
    CHECK (g.begins == g.ends);

    // A stepped parameter moves at least one step per notch.
    auto& stepped = paramOf (p, pid::osc1Freq);
    setNormalised (stepped, 0.0f);
    GoldKnob ks (stepped);
    GestureCounter gs (stepped);
    wheel (ks, 0.01f);
    CHECK (stepped.convertFrom0to1 (stepped.getValue()) == Approx (1.0f));
    wheel (ks, -0.01f);
    CHECK (stepped.convertFrom0to1 (stepped.getValue()) == Approx (0.0f));
    CHECK (gs.begins == 2);
    CHECK (gs.ends == 2);

    // Smooth (trackpad) scrolling accumulates small deltas into whole steps.
    for (int i = 0; i < 4; ++i)
        wheel (ks, 0.04f, false, true); // 4 x 0.006 = 0.024 of the range = 1.44 steps
    CHECK (stepped.convertFrom0to1 (stepped.getValue()) == Approx (1.0f));
}

TEST_CASE ("Gold knob: double-click resets to the parameter default in one gesture", "[gui][knob]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& param = paramOf (p, pid::lpfCutoff); // default 164 = fully open
    REQUIRE (param.getDefaultValue() == Approx (1.0f));
    setNormalised (param, 0.3f);
    GoldKnob k (param);
    k.setBounds (0, 0, 58, 58);
    GestureCounter g (param);

    // The full click sequence: down, up, down (2 clicks), double-click, up.
    const auto down = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    k.mouseDown (mouse (k, { 29.0f, 29.0f }, down));
    k.mouseUp (mouse (k, { 29.0f, 29.0f }));
    k.mouseDown (mouse (k, { 29.0f, 29.0f }, down, 2));
    k.mouseDoubleClick (mouse (k, { 29.0f, 29.0f }, {}, 2));
    k.mouseUp (mouse (k, { 29.0f, 29.0f }, {}, 2));
    CHECK (param.getValue() == Approx (param.getDefaultValue()).margin (1e-6));
    CHECK (g.begins == 1);
    CHECK (g.ends == 1);

    // A pixel of jitter on the second press (JUCE 9 order: the double-click comes
    // after the second mouse-up) neither moves the value nor sends a second gesture.
    auto& res = paramOf (p, pid::lpfRes); // default 0
    setNormalised (res, 0.9f);
    GoldKnob kr (res);
    GestureCounter gr (res);
    kr.mouseDown (mouse (kr, { 29.0f, 29.0f }, down));
    kr.mouseUp (mouse (kr, { 29.0f, 29.0f }));
    kr.mouseDown (mouse (kr, { 29.0f, 29.0f }, down, 2));
    kr.mouseDrag (mouse (kr, { 29.0f, 28.0f }, down, 2, false)); // under JUCE's 4 px drag threshold
    kr.mouseUp (mouse (kr, { 29.0f, 28.0f }, {}, 2, false));
    kr.mouseDoubleClick (mouse (kr, { 29.0f, 28.0f }, {}, 2));
    CHECK (res.getValue() == Approx (0.0f).margin (1e-6));
    CHECK (gr.begins == 1);
    CHECK (gr.ends == 1);

    // Should a double-click arrive while the button is still down, the reset is not
    // undone by movement during the rest of that press.
    setNormalised (res, 0.9f);
    gr.reset();
    kr.mouseDown (mouse (kr, { 29.0f, 29.0f }, down));
    kr.mouseDoubleClick (mouse (kr, { 29.0f, 29.0f }, down, 2));
    kr.mouseDrag (mouse (kr, { 29.0f, 28.0f }, down, 2, true));
    kr.mouseDrag (mouse (kr, { 29.0f, 10.0f }, down, 2, true));
    kr.mouseUp (mouse (kr, { 29.0f, 10.0f }, {}, 2, true));
    CHECK (res.getValue() == Approx (0.0f).margin (1e-6));
    CHECK (gr.begins == 1);
    CHECK (gr.ends == 1);

    // A quick second stroke after a drag (JUCE counts it as click 2) still drags once
    // it passes the threshold, from where it is then: 0.2 -> +20 px -> 0.3 -> +20 px past it -> 0.4.
    setNormalised (res, 0.2f);
    gr.reset();
    drag (kr, 100.0f, { 80.0f });
    CHECK (res.getValue() == Approx (0.3f).margin (1e-5));
    kr.mouseDown (mouse (kr, { 29.0f, 100.0f }, down, 2));
    kr.mouseDrag (mouse (kr, { 29.0f, 98.0f }, down, 2, false)); // jitter: ignored
    kr.mouseDrag (mouse (kr, { 29.0f, 94.0f }, down, 2, true));  // threshold passed: start here
    kr.mouseDrag (mouse (kr, { 29.0f, 74.0f }, down, 2, true));  // +20 px
    kr.mouseUp (mouse (kr, { 29.0f, 74.0f }, {}, 2, true));
    CHECK (res.getValue() == Approx (0.4f).margin (1e-5));
    CHECK (gr.begins == 2);
    CHECK (gr.ends == 2);

    // Another parameter whose default is mid-range.
    auto& fine = paramOf (p, pid::osc1Fine); // default 127 of 0..254
    setNormalised (fine, 0.0f);
    GoldKnob kf (fine);
    kf.mouseDoubleClick (mouse (kf, { 29.0f, 29.0f }, {}, 2));
    CHECK (fine.convertFrom0to1 (fine.getValue()) == Approx (127.0f).margin (1e-3));
}

TEST_CASE ("Gold knob: key, accessibility and wheel edits during a drag stay in its one gesture", "[gui][knob]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& param = paramOf (p, pid::lpfRes); // 0..255
    setNormalised (param, 0.5f);
    GoldKnob k (param);
    k.setBounds (0, 0, 58, 58);
    auto handler = k.createAccessibilityHandler();
    auto* value = handler->getValueInterface();
    GestureCounter g (param); // fails on a nested begin or an unmatched end

    const auto down = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    k.mouseDown (mouse (k, { 29.0f, 100.0f }, down));
    k.mouseDrag (mouse (k, { 29.0f, 80.0f }, down, 1, true)); // +0.1
    CHECK (param.getValue() == Approx (0.6f).margin (1e-5));

    k.keyPressed (juce::KeyPress (juce::KeyPress::upKey)); // +0.01, joins the drag's gesture
    CHECK (param.getValue() == Approx (0.61f).margin (1e-5));
    value->setValue (0.3);
    CHECK (param.getValue() == Approx (0.3f).margin (1e-5));
    value->setValueAsString ("100");
    CHECK (param.convertFrom0to1 (param.getValue()) == Approx (100.0f).margin (1e-3));
    const auto beforeWheel = param.getValue();
    wheel (k, 1.0f); // ignored while the button is down
    CHECK (param.getValue() == beforeWheel);
    CHECK (g.begins == 1);
    CHECK (g.ends == 0);

    // The drag continues from the edited value, not from where it was.
    k.mouseDrag (mouse (k, { 29.0f, 60.0f }, down, 1, true)); // +0.1
    CHECK (param.getValue() == Approx (beforeWheel + 0.1f).margin (1e-5));
    k.mouseUp (mouse (k, { 29.0f, 60.0f }, {}, 1, true));
    CHECK (g.begins == 1);
    CHECK (g.ends == 1);
    CHECK_FALSE (g.open);

    // After the drag the same edits are complete gestures of their own.
    k.keyPressed (juce::KeyPress (juce::KeyPress::upKey));
    value->setValue (0.2);
    wheel (k, 0.5f);
    CHECK (g.begins == 4);
    CHECK (g.ends == 4);
}

TEST_CASE ("Gold knob: typed text that does not parse leaves the value alone", "[gui][knob][text]")
{
    JuceSession s;
    NocturneProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> editorOwner (p.createEditor());
    auto* editor = &dynamic_cast<gui::NocturneEditor&> (*editorOwner).getPanel(); // the scaled content (#56)
    std::vector<GoldKnob*> knobs;
    collectKnobs (*editor, knobs);
    for (auto* k : knobs)
    {
        INFO (k->getComponentID());
        auto& param = k->getParameter();
        const auto before = param.getValue();
        GestureCounter g (param);
        for (const char* junk : { "", "abc", "H2", "kHz" })
            CHECK_FALSE (k->setFromText (junk));
        CHECK (param.getValue() == before);
        CHECK (g.begins == 0);
        CHECK (g.ends == 0);
    }

    CHECK_FALSE (parseValueText (ValueUnit::midiNote, "xyz").has_value());
    CHECK_FALSE (parseValueText (ValueUnit::hertz, "k").has_value());
    CHECK_FALSE (parseValueText (ValueUnit::bipolarPercent, "H2").has_value());
    CHECK (parseValueText (ValueUnit::bipolarPercent, "-50 %") == Approx (63.5f));
    CHECK (parseValueText (ValueUnit::envTime, ".5 s").has_value());
    CHECK (parseValueText (ValueUnit::glideTime, "Off") == 0.0f);
    CHECK (parseValueText (ValueUnit::midiNote, "E3") == 52.0f);
    // The host must get a number: the documented fallbacks.
    CHECK (textToValue (ValueUnit::midiNote, "xyz") == 60.0f);
    CHECK (textToValue (ValueUnit::raw, "xyz") == 0.0f);
}

TEST_CASE ("Gold knob: a drag still open when the knob goes away is ended", "[gui][knob]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& param = paramOf (p, pid::lpfRes);
    GestureCounter g (param);
    {
        GoldKnob k (param);
        const auto down = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
        k.mouseDown (mouse (k, { 29.0f, 50.0f }, down));
        k.mouseDrag (mouse (k, { 29.0f, 40.0f }, down, 1, true));
        CHECK (g.begins == 1);
        CHECK (g.ends == 0);
    }
    CHECK (g.ends == 1);
}

TEST_CASE ("Gold knob: keyboard steps (arrows, Shift, Page, Home/End), one gesture per key", "[gui][knob]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& param = paramOf (p, pid::lpfRes);
    setNormalised (param, 0.5f);
    GoldKnob k (param);
    GestureCounter g (param);
    using KP = juce::KeyPress;

    CHECK (k.keyPressed (KP (KP::upKey)));
    CHECK (param.getValue() == Approx (0.5f + GoldKnob::continuousKeyStep).margin (1e-5));
    CHECK (k.keyPressed (KP (KP::leftKey)));
    CHECK (param.getValue() == Approx (0.5f).margin (1e-5));
    CHECK (k.keyPressed (KP (KP::rightKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK (param.getValue() == Approx (0.5f + GoldKnob::continuousKeyStep * GoldKnob::fineFactor).margin (1e-5));
    CHECK (k.keyPressed (KP (KP::pageDownKey)));
    CHECK (param.getValue()
           == Approx (0.5f + GoldKnob::continuousKeyStep * GoldKnob::fineFactor - GoldKnob::pageKeyStep).margin (1e-5));
    CHECK (k.keyPressed (KP (KP::endKey)));
    CHECK (param.getValue() == Approx (1.0f));
    CHECK (k.keyPressed (KP (KP::upKey))); // clamped, unchanged: no gesture
    CHECK (k.keyPressed (KP (KP::homeKey)));
    CHECK (param.getValue() == Approx (0.0f));
    CHECK (g.begins == 6); // up, left, Shift+right, Page Down, End, Home
    CHECK (g.ends == 6);
    CHECK_FALSE (k.keyPressed (KP ('a'))); // other keys are left to the host

    // Stepped: one arrow = one step; Page = the nearest whole number of steps to 10 %.
    auto& stepped = paramOf (p, pid::osc1Freq); // 0..60
    setNormalised (stepped, 0.0f);
    GoldKnob ks (stepped);
    ks.keyPressed (KP (KP::upKey));
    CHECK (stepped.convertFrom0to1 (stepped.getValue()) == Approx (1.0f));
    ks.keyPressed (KP (KP::pageUpKey));
    CHECK (stepped.convertFrom0to1 (stepped.getValue()) == Approx (7.0f));

    // A disabled knob ignores everything.
    k.setEnabled (false);
    CHECK_FALSE (k.keyPressed (KP (KP::upKey)));
    wheel (k, 1.0f);
    drag (k, 50.0f, { 0.0f });
    CHECK (param.getValue() == Approx (0.0f));
}

TEST_CASE ("Gold knob: accessibility exposes a slider with title, description and formatted value", "[gui][knob]")
{
    JuceSession s;
    NocturneProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> editorOwner (p.createEditor());
    auto* editor = &dynamic_cast<gui::NocturneEditor&> (*editorOwner).getPanel(); // the scaled content (#56)
    std::vector<GoldKnob*> knobs;
    collectKnobs (*editor, knobs);
    REQUIRE_FALSE (knobs.empty());

    GoldKnob* cutoff = nullptr;
    for (auto* k : knobs)
        if (k->getComponentID() == pid::lpfCutoff)
            cutoff = k;
    REQUIRE (cutoff != nullptr);
    auto& param = cutoff->getParameter();

    auto handler = cutoff->createAccessibilityHandler();
    REQUIRE (handler != nullptr);
    CHECK (handler->getRole() == juce::AccessibilityRole::slider);
    CHECK (handler->getTitle() == "LPF Cutoff");
    CHECK (handler->getDescription() == "Filter: Cutoff");
    CHECK (handler->getHelp().isNotEmpty());
    CHECK (cutoff->getWantsKeyboardFocus());

    auto* value = handler->getValueInterface();
    REQUIRE (value != nullptr);
    CHECK_FALSE (value->isReadOnly());
    CHECK (value->getCurrentValueAsString() == "20.0 kHz");
    CHECK (value->getRange().getInterval() == Approx (GoldKnob::continuousKeyStep));

    GestureCounter g (param);
    value->setValue (0.5);
    CHECK (param.getValue() == Approx (0.5f).margin (1e-6));
    CHECK (value->getCurrentValueAsString() == cutoff->getValueText());
    value->setValueAsString ("1 kHz");
    CHECK (param.convertFrom0to1 (param.getValue()) == Approx (164.0f + 12.0f * std::log2 (1000.0f / 20000.0f)).margin (1e-3));
    CHECK (value->getCurrentValueAsString() == "1.00 kHz");
    CHECK (g.begins == 2);
    CHECK (g.ends == 2);

    // Every knob in the editor is accessible with its parameter name as title.
    for (auto* k : knobs)
    {
        INFO (k->getComponentID());
        auto h = k->createAccessibilityHandler();
        CHECK (h->getTitle() == k->getParameter().getName (64));
        CHECK (h->getDescription().isNotEmpty());
        CHECK (h->getValueInterface()->getCurrentValueAsString() == k->getValueText());
    }
}

TEST_CASE ("Gold knob: the read-out shows the value while hovered or dragged, inside the editor", "[gui][knob]")
{
    JuceSession s;
    NocturneProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> editorOwner (p.createEditor());
    auto* editor = &dynamic_cast<gui::NocturneEditor&> (*editorOwner).getPanel(); // the scaled content (#56)
    std::vector<GoldKnob*> knobs;
    collectKnobs (*editor, knobs);
    GoldKnob* attack = nullptr;
    for (auto* k : knobs)
        if (k->getComponentID() == pid::aenvA)
            attack = k;
    REQUIRE (attack != nullptr);

    CHECK_FALSE (attack->isReadoutShowing());
    attack->mouseEnter (mouse (*attack, { 29.0f, 29.0f }));
    REQUIRE (attack->isReadoutShowing());
    CHECK (attack->getReadoutText() == attack->getValueText());
    CHECK (attack->getReadoutText().endsWith (" ms"));

    // It sits under the knob, over the caption, inside the editor.
    const auto* r = attack->getReadout();
    CHECK (r->getParentComponent() == editor); // the panel, so it scales with it (#56)
    const auto knobArea = editor->getLocalArea (attack, attack->getLocalBounds());
    CHECK (editor->getLocalBounds().contains (r->getBounds()));
    CHECK (std::abs (r->getBounds().getCentreX() - knobArea.getCentreX()) <= 1);
    CHECK (r->getY() >= knobArea.getBottom() - 4);

    // Automation updates it.
    attack->getParameter().setValueNotifyingHost (1.0f);
    CHECK (attack->getReadoutText() == "20.0 s");

    // While dragging it follows the value and stays when the pointer leaves the knob.
    const auto down = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    attack->mouseDown (mouse (*attack, { 29.0f, 29.0f }, down));
    attack->mouseDrag (mouse (*attack, { 29.0f, 129.0f }, down, 1, true));
    attack->mouseExit (mouse (*attack, { 29.0f, 129.0f }, down, 1, true));
    CHECK (attack->isReadoutShowing());
    CHECK (attack->getReadoutText() == attack->getValueText());
    CHECK (attack->getNormalisedValue() == Approx (0.5f).margin (1e-5));
    attack->mouseUp (mouse (*attack, { 29.0f, 129.0f }, {}, 1, true));
    CHECK_FALSE (attack->isReadoutShowing());

    // A knob at the panel edge keeps its read-out inside the editor.
    for (auto* k : knobs)
    {
        k->mouseEnter (mouse (*k, { 29.0f, 29.0f }));
        INFO (k->getComponentID());
        REQUIRE (k->isReadoutShowing());
        CHECK (editor->getLocalBounds().contains (k->getReadout()->getBounds()));
        k->mouseExit (mouse (*k, { 29.0f, 29.0f }));
        CHECK_FALSE (k->isReadoutShowing());
    }
}

TEST_CASE ("Gold knob value text: units, choice names and MIDI note names", "[gui][knob][text]")
{
    JuceSession s;
    NocturneProcessor p;
    auto text = [&] (const char* id, float value) {
        auto& param = paramOf (p, id);
        return gui::parameterValueText (param, param.convertTo0to1 (value));
    };

    CHECK (text (pid::lpfCutoff, 164.0f) == "20.0 kHz");
    CHECK (text (pid::lpfCutoff, 164.0f - 12.0f * std::log2 (20000.0f / 440.0f)) == "440 Hz");
    CHECK (text (pid::lpfCutoff, 100.0f) == "496 Hz"); // 496.06 Hz, three digits
    CHECK (text (pid::aenvD, 101.0f).length() <= 7);
    CHECK (text (pid::hpfCutoff, 0.0f) == "1.54 Hz"); // 20 kHz * 2^(-164/12)
    CHECK (text (pid::aenvA, 0.0f) == "0.50 ms");
    CHECK (text (pid::aenvR, 127.0f) == "20.0 s");
    CHECK (text (pid::glideRate, 0.0f) == "Off");
    CHECK (text (pid::osc1Fine, 254.0f) == "+50 ct");
    CHECK (text (pid::osc1Fine, 127.0f) == "0 ct");
    CHECK (text (pid::osc1Freq, 36.0f) == "+12 st");
    CHECK (text (pid::osc1Freq, 0.0f) == "-24 st");
    CHECK (text (pid::pbendRange, 2.0f) == "2 st");
    CHECK (text (pid::lpfEnvAmt, 0.0f) == "-100 %");
    CHECK (text (pid::pmOsc2Amt, 127.0f) == "0 %");
    CHECK (text (pid::masterVolume, 0.75f) == "75 %");
    CHECK (text (pid::osc1Level, 64.0f) == "64");
    CHECK (text (pid::osc1Shape, 63.5f) == "63.5");
    CHECK (text (pid::lfoShape, 3.0f) == "Square");     // choice: its label
    CHECK (text (pid::lpfKeyTrack, 1.0f) == "Half");

    CHECK (midiNoteName (60) == "C4");
    CHECK (midiNoteName (61) == "C#4");
    CHECK (midiNoteName (69) == "A4");
    CHECK (midiNoteName (0) == "C-1");
    CHECK (midiNoteName (127) == "G9");
    CHECK (midiNoteName (200) == "G9");
    CHECK (midiNoteFromText ("C4") == 60);
    CHECK (midiNoteFromText ("c#4") == 61);
    CHECK (midiNoteFromText ("Db4") == 61);
    CHECK (midiNoteFromText ("C-1") == 0);
    CHECK (midiNoteFromText ("G9") == 127);
    CHECK (midiNoteFromText ("64") == 64);
    CHECK (midiNoteFromText ("H2") == -1);
    CHECK (midiNoteFromText ("C") == -1);

    // The chord-memory note knobs (0-127 note numbers) show note names, through the
    // parameter's own text: the editor needs no per-knob formatter for them.
    CHECK (text (pid::chordNote1, 60.0f) == "C4");
    CHECK (text (pid::chordNote6, 70.0f) == "A#4");
    std::unique_ptr<juce::AudioProcessorEditor> editorOwner (p.createEditor());
    auto* editor = &dynamic_cast<gui::NocturneEditor&> (*editorOwner).getPanel(); // the scaled content (#56)
    std::vector<GoldKnob*> knobs;
    collectKnobs (*editor, knobs);
    int noteKnobs = 0;
    for (auto* k : knobs)
        for (const char* id : pid::chordNotes)
            if (k->getComponentID() == id)
            {
                ++noteKnobs;
                INFO (id);
                CHECK (k->getValueText() == "C4"); // default note 60
                k->keyPressed (juce::KeyPress (juce::KeyPress::upKey));
                CHECK (k->getValueText() == "C#4");
                k->mouseEnter (mouse (*k, { 29.0f, 29.0f }));
                CHECK (k->getReadoutText() == "C#4");
                k->mouseExit (mouse (*k, { 29.0f, 29.0f }));
                auto h = k->createAccessibilityHandler();
                CHECK (h->getValueInterface()->getCurrentValueAsString() == "C#4");
                h->getValueInterface()->setValueAsString ("E3");
                CHECK (k->getValue() == Approx (52.0f));
            }
    CHECK (noteKnobs == 6);

    // A Formatter set on a knob overrides the parameter text.
    auto& level = paramOf (p, pid::osc1Level);
    GoldKnob k (level);
    level.setValueNotifyingHost (level.convertTo0to1 (60.0f));
    CHECK (k.getValueText() == "60");
    k.setFormatter ([&level] (float n) { return midiNoteName (juce::roundToInt (level.convertFrom0to1 (n))); });
    CHECK (k.getValueText() == "C4");
    k.setFormatter ({});
    CHECK (k.getValueText() == "60");
}

TEST_CASE ("Parameter text converts back to the value it shows", "[gui][knob][text]")
{
    JuceSession s;
    NocturneProcessor p;
    for (auto* base : p.getParameters())
    {
        if (dynamic_cast<juce::AudioParameterFloat*> (base) == nullptr)
            continue;
        auto* param = dynamic_cast<juce::RangedAudioParameter*> (base);
        const auto& range = param->getNormalisableRange();
        for (float n : { 0.0f, 0.13f, 0.5f, 0.77f, 1.0f })
        {
            const auto v = range.snapToLegalValue (range.convertFrom0to1 (n));
            const auto t = param->getText (range.convertTo0to1 (v), 0);
            const auto back = range.snapToLegalValue (range.convertFrom0to1 (param->getValueForText (t)));
            INFO (param->paramID << " value " << v << " text '" << t << "' -> " << back);
            // Stepped values come back exactly. Continuous text is rounded (3 significant
            // digits, or 1 decimal), which must stay within 0.5 % of the range.
            const auto tolerance = range.interval > 0.0f ? 1.0e-4f : 0.005f * (range.end - range.start);
            CHECK (std::abs (back - v) <= tolerance);
        }
    }
}

TEST_CASE ("Every editor knob is a GoldKnob that edits its parameter in one gesture", "[gui][knob]")
{
    JuceSession s;
    NocturneProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> editorOwner (p.createEditor());
    auto* editor = &dynamic_cast<gui::NocturneEditor&> (*editorOwner).getPanel(); // the scaled content (#56)
    int sliders = 0;
    collectSliders (*editor, sliders);
    CHECK (sliders == 0); // no plain juce::Slider left
    std::vector<GoldKnob*> knobs;
    collectKnobs (*editor, knobs);

    int expected = 0;
    for (const auto& spec : state::kParams)
        if (spec.kind == state::Kind::continuous || spec.kind == state::Kind::stepped)
            ++expected;
    CHECK ((int) knobs.size() == expected);

    for (auto* k : knobs)
    {
        INFO (k->getComponentID());
        auto& param = k->getParameter();
        CHECK (&param == p.getState().getParameter (k->getComponentID()));
        param.setValueNotifyingHost (0.5f);
        GestureCounter g (param);
        drag (*k, 100.0f, { 80.0f });
        CHECK (param.getValue() > 0.5f);
        wheel (*k, -1.0f);
        CHECK (param.getValue() < 0.5f + 20.0f / kDrag);
        CHECK (g.begins == 2);
        CHECK (g.ends == 2);
    }
}
