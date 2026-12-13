// Panel layout tests (NOC-GUI-005, #54): the editor follows the approved
// concept's arrangement, every one of the schema's parameters has exactly one
// bound control (or is on the justified hidden list), each control moves its
// parameter and follows it, no two controls or captions overlap, everything sits
// on the face clear of the 20 px walnut frame, every control is accessible by
// its parameter's name, and the LED selector (the concept's LFO shape column)
// behaves like the other controls.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

#include "gui/DesignSystem.h"
#include "gui/GoldKnob.h"
#include "gui/LedSelector.h"
#include "gui/NocturneEditor.h"
#include "gui/PanelRenderer.h"
#include "gui/PanelSections.h"
#include "plugin/PluginProcessor.h"

using namespace nocturne;
using Catch::Approx;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

bool isControl (juce::Component& c)
{
    return dynamic_cast<gui::GoldKnob*> (&c) != nullptr || dynamic_cast<juce::Slider*> (&c) != nullptr
           || dynamic_cast<juce::Button*> (&c) != nullptr || dynamic_cast<juce::ComboBox*> (&c) != nullptr
           || dynamic_cast<gui::LedSelector*> (&c) != nullptr;
}

void collectControls (juce::Component& root, std::vector<juce::Component*>& out)
{
    for (auto* child : root.getChildren())
    {
        if (isControl (*child))
            out.push_back (child);
        else
            collectControls (*child, out);
    }
}

std::vector<juce::Component*> controlsOf (juce::Component& editor)
{
    std::vector<juce::Component*> v;
    collectControls (editor, v);
    return v;
}

std::vector<juce::GroupComponent*> groupsOf (juce::Component& editor)
{
    std::vector<juce::GroupComponent*> v;
    for (auto* child : editor.getChildren())
        if (auto* g = dynamic_cast<juce::GroupComponent*> (child))
            v.push_back (g);
    return v;
}

juce::Rectangle<int> inEditor (juce::Component& editor, juce::Component& c)
{
    return editor.getLocalArea (c.getParentComponent(), c.getBounds());
}

juce::Label* captionOf (juce::Component& control)
{
    return dynamic_cast<juce::Label*> (control.getParentComponent()->findChildWithID (
        control.getComponentID() + gui::NocturneEditor::captionIdSuffix));
}

juce::MouseEvent mouseAt (juce::Component& c, juce::Point<int> pos)
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                             juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now,
                             pos.toFloat(), now, 1, false);
}

void moveControl (juce::Component& c)
{
    if (auto* k = dynamic_cast<gui::GoldKnob*> (&c))
        k->keyPressed (juce::KeyPress (k->getNormalisedValue() > 0.5f ? juce::KeyPress::homeKey : juce::KeyPress::endKey));
    else if (auto* b = dynamic_cast<juce::Button*> (&c))
        b->setToggleState (! b->getToggleState(), juce::sendNotificationSync);
    else if (auto* cb = dynamic_cast<juce::ComboBox*> (&c))
        cb->setSelectedItemIndex (cb->getSelectedItemIndex() == 0 ? cb->getNumItems() - 1 : 0, juce::sendNotificationSync);
    else if (auto* sel = dynamic_cast<gui::LedSelector*> (&c))
        sel->mouseDown (mouseAt (*sel, sel->rowArea (sel->getSelectedIndex() == 0 ? sel->getNumChoices() - 1 : 0).getCentre()));
}

float controlValue01 (juce::Component& c)
{
    if (auto* k = dynamic_cast<gui::GoldKnob*> (&c))
        return k->getNormalisedValue();
    if (auto* b = dynamic_cast<juce::Button*> (&c))
        return b->getToggleState() ? 1.0f : 0.0f;
    if (auto* cb = dynamic_cast<juce::ComboBox*> (&c))
        return (float) cb->getSelectedItemIndex() / (float) juce::jmax (1, cb->getNumItems() - 1);
    if (auto* sel = dynamic_cast<gui::LedSelector*> (&c))
        return sel->getNormalisedValue();
    return -1.0f;
}

bool isHidden (const char* id)
{
    for (const auto* h : gui::kHiddenParams)
        if (juce::String (h) == id)
            return true;
    return false;
}

bool inTable (const char* id)
{
    for (const auto& s : gui::kPanelSections)
        for (const auto& c : s.controls)
            if (juce::String (c.paramId) == id)
                return true;
    return false;
}

/** Walnut: a dark, warm brown (as in test_gui_panel.cpp). */
bool isWood (juce::Colour c)
{
    const int r = c.getRed(), gr = c.getGreen(), b = c.getBlue();
    return r > gr && gr >= b && r >= 0x20 && r <= 0xd0 && r - b >= 12;
}

juce::Image renderOffscreen (juce::Component& c)
{
    juce::Image img (juce::Image::ARGB, c.getWidth(), c.getHeight(), true, juce::SoftwareImageType {});
    juce::Graphics g (img);
    c.paintEntireComponent (g, false);
    return img;
}

struct GestureCounter final : juce::AudioProcessorParameter::Listener
{
    explicit GestureCounter (juce::AudioProcessorParameter& p) : param (p) { param.addListener (this); }
    ~GestureCounter() override { param.removeListener (this); }
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int, bool starting) override { (starting ? begins : ends)++; }
    juce::AudioProcessorParameter& param;
    int begins = 0, ends = 0;
};
} // namespace

TEST_CASE ("Every parameter has exactly one bound control, or is on the justified hidden list", "[gui][layout]")
{
    JuceSession s;
    NocturneProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    REQUIRE (editor != nullptr);

    std::map<juce::String, int> count;
    for (auto* c : controlsOf (*editor))
        ++count[c->getComponentID()];

    for (const auto& spec : state::kParams)
    {
        INFO ("parameter " << spec.id << " (" << spec.name << ")");
        if (isHidden (spec.id))
            CHECK (count[spec.id] == 0);
        else
            CHECK (count[spec.id] == 1);
    }
    // No control for anything that is not a parameter.
    for (const auto& [id, n] : count)
    {
        INFO ("control id " << id);
        CHECK (state::indexOf (id.toStdString()).has_value());
    }

    // The hidden list may only hold real, non-automatable parameters (program data
    // or actions) that the table does not also place, each once.
    std::set<juce::String> hidden;
    for (const auto* id : gui::kHiddenParams)
    {
        INFO ("hidden " << id);
        const auto index = state::indexOf (id);
        REQUIRE (index.has_value());
        CHECK_FALSE (state::kParams[*index].automatable);
        CHECK_FALSE (inTable (id));
        CHECK (hidden.insert (id).second);
    }

    // With the full table every parameter has its designed place: nothing falls
    // through to a "More" section.
    for (auto* g : groupsOf (*editor))
        CHECK (g->getText() != gui::NocturneEditor::unlistedSectionTitle);
}

TEST_CASE ("Moving each control changes its parameter, and changing the parameter moves the control", "[gui][layout]")
{
    JuceSession s;
    NocturneProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    auto& apvts = p.getState();

    std::map<juce::String, juce::Component*> byId;
    for (auto* c : controlsOf (*editor))
        byId[c->getComponentID()] = c;

    int checked = 0;
    for (const auto& spec : state::kParams)
    {
        if (isHidden (spec.id))
            continue;
        INFO ("parameter " << spec.id);
        auto* c = byId[spec.id];
        REQUIRE (c != nullptr);
        auto* param = apvts.getParameter (spec.id);
        REQUIRE (param != nullptr);

        // Control -> parameter, twice (there and back).
        for (int round = 0; round < 2; ++round)
        {
            const auto before = param->getValue();
            moveControl (*c);
            CHECK (param->getValue() != before);
            CHECK (param->getValue() == Approx (controlValue01 (*c)).margin (1e-3));
        }

        // Parameter -> control: the ends, and an inner value (snapped by stepped
        // and choice parameters; the control must show what the parameter holds).
        for (float target : { 0.0f, 1.0f, 0.37f })
        {
            param->setValueNotifyingHost (target);
            const auto held = param->convertTo0to1 (param->convertFrom0to1 (param->getValue())); // snapped
            CHECK (controlValue01 (*c) == Approx (held).margin (1e-3));
        }
        ++checked;
    }
    CHECK (checked == (int) (state::kParamCount - gui::kHiddenParams.size()));
}

TEST_CASE ("Sections follow the approved concept's rows, with Glide and Voice in the footer strip", "[gui][layout]")
{
    JuceSession s;
    NocturneProcessor p;
    gui::NocturneEditor editor (p, p.getState(), gui::kPanelSections, false);
    CHECK (editor.getWidth() == 1360);
    CHECK (editor.getHeight() == 1016);
    // Fits a 1920 x 1080 display with a host window's title bar (40 px) on it.
    CHECK (editor.getWidth() <= 1920);
    CHECK (editor.getHeight() <= 1080 - 40);

    // Rows: groups with the same top, left to right.
    std::map<int, std::vector<juce::GroupComponent*>> rows;
    for (auto* g : groupsOf (editor))
        rows[g->getY()].push_back (g);
    std::vector<std::vector<juce::String>> actual;
    for (auto& [y, groups] : rows)
    {
        std::sort (groups.begin(), groups.end(), [] (auto* a, auto* b) { return a->getX() < b->getX(); });
        actual.emplace_back();
        for (auto* g : groups)
            actual.back().push_back (g->getText());
    }
    const std::vector<std::vector<juce::String>> expected = {
        { "Poly Mod", "Oscillator 1", "Oscillator 2" },                   // concept row 1, left
        { "Mixer", "Filter", "HP Filter", "Velocity" },                  // concept row 1 right, HP and Vel
        { "LFO", "Env (Filter)", "Env (Amplifier)" },                    // concept row 2, left
        { "Aftertouch", "Arpeggiator", "Sequencer" },
        { "Effects", "Vintage" },
        { "Chord", "Globals", "Master" },
        { "Glide", "Voice" },                                            // footer: the concept's GLIDE / UNISON
    };
    CHECK (actual == expected);

    // Rows are flush on both sides of the face, inside the margin.
    for (auto& [y, groups] : rows)
    {
        if (groups.front()->getText() == "Glide")
            continue;
        CHECK (groups.front()->getX() == gui::metrics::panelMargin);
        CHECK (groups.back()->getRight() == editor.getWidth() - gui::metrics::panelMargin);
    }

    // The footer groups are bare (no plate) and sit below the gold rule.
    const int ruleY = editor.getHeight() - gui::metrics::footerHeight + gui::metrics::footerDividerInset;
    for (auto* g : rows.rbegin()->second)
    {
        INFO (g->getText());
        CHECK ((bool) g->getProperties().getWithDefault (gui::NocturneLookAndFeel::bareSectionProperty, false));
        CHECK (g->getY() > ruleY);
    }
    for (auto& [y, groups] : rows)
        for (auto* g : groups)
            if (y < ruleY)
            {
                CHECK (g->getBottom() < ruleY);
                CHECK_FALSE ((bool) g->getProperties().getWithDefault (gui::NocturneLookAndFeel::bareSectionProperty, false));
            }
    CHECK (editor.getReadout().getY() > ruleY);
}

TEST_CASE ("No two controls or captions overlap, and everything sits on the face clear of the frame", "[gui][layout]")
{
    JuceSession s;
    NocturneProcessor p;
    for (bool full : { true, false })
    {
        // The full editor, and one built from a partial table that sends most
        // parameters to the "More" fallback (which must not overlap either).
        const std::vector<gui::PanelSection> partial = { { "Mixer", { { pid::osc1Level, "Osc 1" } } } };
        gui::NocturneEditor editor (p, p.getState(), full ? gui::kPanelSections : partial, true);
        INFO ((full ? "full table" : "partial table"));
        const auto face = gui::PanelRenderer::faceArea (editor.getLocalBounds());
        // Clear of the frame: at least 4 px of face between the wood and anything.
        const auto inner = face.reduced (4);

        struct Item
        {
            juce::String name;
            juce::Rectangle<int> r;
        };
        std::vector<Item> items;
        const auto font = editor.getNocturneLookAndFeel().labelFont (gui::type::controlLabelHeight,
                                                                    gui::type::controlLabelTracking);
        for (auto* c : controlsOf (editor))
        {
            const auto r = inEditor (editor, *c);
            items.push_back ({ c->getComponentID(), r });
            auto* group = dynamic_cast<juce::GroupComponent*> (c->getParentComponent());
            REQUIRE (group != nullptr);
            const bool bare = (bool) group->getProperties().getWithDefault (gui::NocturneLookAndFeel::bareSectionProperty, false);
            const int titleBand = bare ? gui::metrics::footerTitleBand : gui::metrics::sectionTitleBand;
            INFO ("control " << c->getComponentID() << " at " << r.toString() << " in " << group->getText() << " "
                             << group->getBounds().toString());
            CHECK (group->getLocalBounds().withTrimmedTop (titleBand).contains (c->getBounds()));

            // The caption: inside the section too, and its text fits its cell in at
            // most two lines without squeezing, with captionInset clear either side.
            juce::String text;
            int captionWidth = 0;
            if (auto* cap = captionOf (*c))
            {
                items.push_back ({ c->getComponentID() + ".caption", inEditor (editor, *cap) });
                CHECK (group->getLocalBounds().withTrimmedTop (titleBand).contains (cap->getBounds()));
                CHECK (cap->getMinimumHorizontalScale() == 1.0f);
                text = cap->getText();
                captionWidth = cap->getWidth();
            }
            else if (auto* b = dynamic_cast<juce::Button*> (c)) // a switch draws its own caption
            {
                text = b->getButtonText();
                captionWidth = b->getWidth();
            }
            INFO ("caption '" << text << "' in " << captionWidth << " px");
            CHECK (text.isNotEmpty());
            CHECK (gui::NocturneEditor::captionLines (font, text, captionWidth - 2 * gui::metrics::captionInset) <= 2);
        }
        items.push_back ({ "readout", editor.getReadout().getBounds() });
        items.push_back ({ "logo", gui::PanelRenderer::logoArea (editor.getWidth(), editor.getHeight(),
                                                                 { editor.getNocturneLookAndFeel().scriptFont (gui::type::logoHeight) }) });

        for (size_t i = 0; i < items.size(); ++i)
        {
            INFO (items[i].name << " at " << items[i].r.toString());
            CHECK_FALSE (items[i].r.isEmpty());
            CHECK (inner.contains (items[i].r));
            for (size_t j = i + 1; j < items.size(); ++j)
            {
                INFO ("and " << items[j].name << " at " << items[j].r.toString());
                CHECK_FALSE (items[i].r.intersects (items[j].r));
            }
        }

        // Sections do not overlap one another and keep at least the section gap.
        const auto groups = groupsOf (editor);
        for (size_t i = 0; i < groups.size(); ++i)
        {
            INFO ("section " << groups[i]->getText() << " at " << groups[i]->getBounds().toString());
            CHECK (inner.contains (groups[i]->getBounds()));
            for (size_t j = i + 1; j < groups.size(); ++j)
            {
                INFO ("and " << groups[j]->getText() << " at " << groups[j]->getBounds().toString());
                CHECK_FALSE (groups[i]->getBounds().expanded (gui::metrics::sectionGap / 2 - 1).intersects (groups[j]->getBounds()));
            }
        }
    }
}

TEST_CASE ("Caption line counting wraps words and refuses a word wider than the cell", "[gui][layout]")
{
    JuceSession s;
    gui::NocturneLookAndFeel lnf;
    const auto font = lnf.labelFont (gui::type::controlLabelHeight, gui::type::controlLabelTracking);
    const auto width = [&] (const char* t) { return (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, t)); };
    CHECK (gui::NocturneEditor::captionLines (font, "Cutoff", width ("CUTOFF")) == 1);
    CHECK (gui::NocturneEditor::captionLines (font, "Pulse Width", width ("PULSE WIDTH")) == 1);
    CHECK (gui::NocturneEditor::captionLines (font, "Pulse Width", width ("PULSE WIDTH") - 10) == 2);
    CHECK (gui::NocturneEditor::captionLines (font, "Keyboard", width ("KEYBOARD") - 2) == std::numeric_limits<int>::max());
    CHECK (gui::NocturneEditor::captionLines (font, "A B C", width ("A")) == 3);
}

TEST_CASE ("The walnut frame is about 20 px wide, as in the concept", "[gui][layout][panel]")
{
    // The concept's frame is about 1.5 % of the panel width: 20 px at 1360 px.
    CHECK (gui::metrics::frameThickness == 20);
    CHECK (gui::metrics::panelMargin > gui::metrics::frameThickness);

    JuceSession s;
    NocturneProcessor p;
    gui::NocturneEditor editor (p, p.getState(), gui::kPanelSections, false);
    const auto img = renderOffscreen (editor);
    const int w = img.getWidth(), h = img.getHeight();
    for (int d : { 2, 10, 18 }) // wood across the whole 20 px on all four sides…
    {
        INFO ("depth " << d);
        CHECK (isWood (img.getPixelAt (d, h / 2)));
        CHECK (isWood (img.getPixelAt (w - 1 - d, h / 2)));
        CHECK (isWood (img.getPixelAt (w / 3, d)));
        CHECK (isWood (img.getPixelAt (w / 3, h - 1 - d)));
    }
    for (int d : { 22, 25 }) // …and none beyond it
    {
        INFO ("depth " << d);
        CHECK_FALSE (isWood (img.getPixelAt (d, h / 2)));
        CHECK_FALSE (isWood (img.getPixelAt (w - 1 - d, h / 2)));
        CHECK_FALSE (isWood (img.getPixelAt (w / 3, d)));
        CHECK_FALSE (isWood (img.getPixelAt (w / 3, h - 1 - d)));
    }
}

TEST_CASE ("Section plates stand out from the face, without washing out", "[gui][layout][panel]")
{
    JuceSession s;
    NocturneProcessor p;
    gui::NocturneEditor editor (p, p.getState(), gui::kPanelSections, false);
    const auto img = renderOffscreen (editor);
    const auto brightness = [&] (int x, int y)
    {
        const auto c = img.getPixelAt (x, y);
        return (c.getRed() + c.getGreen() + c.getBlue()) / 3;
    };
    int checkedSections = 0;
    for (auto* g : groupsOf (editor))
    {
        if ((bool) g->getProperties().getWithDefault (gui::NocturneLookAndFeel::bareSectionProperty, false))
            continue;
        const auto b = g->getBounds();
        // Top right corner of the plate (no title text there), and the face in the
        // gap just above the section.
        const int plate = brightness (b.getRight() - 8, b.getY() + 5);
        const int face = brightness (b.getRight() - 8, b.getY() - 4);
        INFO ("section " << g->getText() << ": plate " << plate << ", face above it " << face);
        CHECK (plate - face >= 20);
        CHECK (plate <= 0x50);
        ++checkedSections;
    }
    CHECK (checkedSections == 18);
}

TEST_CASE ("Every control is announced by its parameter's name and its place on the panel", "[gui][layout]")
{
    JuceSession s;
    NocturneProcessor p;
    gui::NocturneEditor editor (p, p.getState());
    auto& apvts = p.getState();
    for (const auto& section : gui::kPanelSections)
        for (const auto& ctl : section.controls)
        {
            INFO ("parameter " << ctl.paramId);
            juce::Component* c = nullptr;
            for (auto* candidate : controlsOf (editor))
                if (candidate->getComponentID() == ctl.paramId)
                    c = candidate;
            REQUIRE (c != nullptr);
            auto* param = apvts.getParameter (ctl.paramId);
            REQUIRE (param != nullptr);
            CHECK (c->getTitle() == param->getName (64));
            CHECK (c->getDescription() == juce::String (section.title) + ": " + ctl.caption);
            auto handler = c->createAccessibilityHandler();
            REQUIRE (handler != nullptr);
            CHECK (handler->getTitle() == param->getName (64));
            CHECK (handler->getDescription() == juce::String (section.title) + ": " + ctl.caption);
        }
}

TEST_CASE ("LED selector: clicks, keys and accessibility select a choice as one gesture each", "[gui][layout][led]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& param = *p.getState().getParameter (pid::lfoShape); // Triangle, Sawtooth, Reverse Sawtooth, Square, Random
    gui::LedSelector sel (param, nullptr, gui::LedSelector::Legend::lfoWaves);
    sel.setBounds (0, 0, 48, 66);
    REQUIRE (sel.getNumChoices() == 5);
    const auto index = [&] { return (int) std::lround (param.convertFrom0to1 (param.getValue())); };
    const auto lit = [&]
    {
        std::vector<int> on;
        for (int k = 0; k < sel.getNumChoices(); ++k)
            if (sel.getLed (k).getState() == gui::Led::State::on)
                on.push_back (k);
            else
                CHECK (sel.getLed (k).getState() == gui::Led::State::off);
        return on;
    };
    CHECK (lit() == std::vector<int> { 0 });

    {
        GestureCounter g (param);
        sel.mouseDown (mouseAt (sel, sel.rowArea (3).getCentre())); // Square
        CHECK (index() == 3);
        CHECK (sel.getSelectedIndex() == 3);
        CHECK (lit() == std::vector<int> { 3 });
        CHECK (g.begins == 1);
        CHECK (g.ends == 1);
    }
    // Rows do not overlap and stack top to bottom inside the component.
    for (int k = 0; k + 1 < sel.getNumChoices(); ++k)
    {
        CHECK (sel.rowArea (k).getBottom() <= sel.rowArea (k + 1).getY());
        CHECK (sel.getLocalBounds().contains (sel.rowArea (k)));
    }

    sel.keyPressed (juce::KeyPress (juce::KeyPress::downKey));
    CHECK (index() == 4);
    sel.keyPressed (juce::KeyPress (juce::KeyPress::downKey)); // clamped at the last
    CHECK (index() == 4);
    sel.keyPressed (juce::KeyPress (juce::KeyPress::homeKey));
    CHECK (index() == 0);
    sel.keyPressed (juce::KeyPress (juce::KeyPress::upKey)); // clamped at the first
    CHECK (index() == 0);
    sel.keyPressed (juce::KeyPress (juce::KeyPress::endKey));
    CHECK (index() == 4);
    CHECK_FALSE (sel.keyPressed (juce::KeyPress ('x')));

    // Automation moves the selector and its LEDs.
    param.setValueNotifyingHost (param.convertTo0to1 (1.0f));
    CHECK (sel.getSelectedIndex() == 1);
    CHECK (lit() == std::vector<int> { 1 });

    // Accessibility: combo-box role, the parameter's name, the choice name as value.
    auto handler = sel.createAccessibilityHandler();
    CHECK (handler->getRole() == juce::AccessibilityRole::comboBox);
    CHECK (handler->getTitle() == "LFO Shape");
    auto* value = handler->getValueInterface();
    REQUIRE (value != nullptr);
    CHECK (value->getCurrentValueAsString() == "Sawtooth");
    value->setValueAsString ("Random");
    CHECK (index() == 4);
    value->setValueAsString ("2"); // 1-based, as the read-out numbers choices
    CHECK (index() == 1);
    value->setValueAsString ("Wobble"); // not a choice: ignored
    CHECK (index() == 1);
    {
        GestureCounter g (param);
        handler->getActions().invoke (juce::AccessibilityActionType::press); // next choice
        CHECK (index() == 2);
        CHECK (g.begins == 1);
        CHECK (g.ends == 1);
    }

    // Disabled: clicks do nothing.
    sel.setEnabled (false);
    sel.mouseDown (mouseAt (sel, sel.rowArea (0).getCentre()));
    CHECK (index() == 2);
    CHECK (value->isReadOnly());
}

TEST_CASE ("LED selector legends are short upper-case words", "[gui][layout][led]")
{
    CHECK (gui::LedSelector::shortLegend ("Off") == "OFF");
    CHECK (gui::LedSelector::shortLegend ("Half") == "HALF");
    CHECK (gui::LedSelector::shortLegend ("Full") == "FULL");
    CHECK (gui::LedSelector::shortLegend ("1 Octave") == "1 OCT");
    CHECK (gui::LedSelector::shortLegend ("Triangle") == "TRIA");
}
