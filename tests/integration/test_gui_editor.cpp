// GUI tests (NOC-GUI-001): every editor control is attached to a real parameter,
// the design tokens and bundled fonts are the ones documented, and the editor
// still renders like the stored reference image.
//
// Snapshot references live in tests/fixtures/gui/. To regenerate them after an
// intended visual change run the test binary with NOCTURNE_UPDATE_SNAPSHOTS=1:
// it rewrites the references and FAILS, so an update run can never pass a build.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdlib>
#include <set>

#include "gui/DesignSystem.h"
#include "gui/GoldKnob.h"
#include "gui/Led.h"
#include "gui/LedSelector.h"
#include "gui/SevenSegmentDisplay.h"
#include "gui/StepEditor.h"
#include "gui/NocturneEditor.h"
#include "gui/NocturnePanel.h"
#include "gui/PanelRenderer.h"
#include "gui/PanelSections.h"
#include "plugin/PluginProcessor.h"

using namespace nocturne;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

bool isControl (juce::Component& c)
{
    return dynamic_cast<gui::GoldKnob*> (&c) != nullptr || dynamic_cast<juce::Slider*> (&c) != nullptr
           || dynamic_cast<juce::Button*> (&c) != nullptr
           || dynamic_cast<juce::ComboBox*> (&c) != nullptr || dynamic_cast<gui::LedSelector*> (&c) != nullptr;
}

/** Every slider, button and combo box under `root`, not looking inside those controls. */
void collectControls (juce::Component& root, std::vector<juce::Component*>& out)
{
    for (auto* child : root.getChildren())
    {
        // The preset strip and browser (#55) drive the preset library, not a
        // parameter: test_gui_presets.cpp checks that each does its action.
        // The Tap Tempo button (#202) is no parameter either; it sets bpm
        // through taps (test_gui_layout.cpp, "Tap Tempo").
        if (dynamic_cast<gui::PresetBar*> (child) != nullptr || dynamic_cast<gui::PresetBrowser*> (child) != nullptr
            || dynamic_cast<gui::TapTempoButton*> (child) != nullptr)
            continue;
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

/** Every control and its caption label lies fully inside the editor, so it can be reached. */
void checkControlsInside (juce::Component& editor)
{
    const auto bounds = editor.getLocalBounds();
    for (auto* c : controlsOf (editor))
    {
        INFO ("control '" << c->getComponentID() << "' at " << editor.getLocalArea (c->getParentComponent(), c->getBounds()).toString()
                          << " in editor " << bounds.toString());
        CHECK (! c->getBounds().isEmpty());
        CHECK (bounds.contains (editor.getLocalArea (c->getParentComponent(), c->getBounds())));
        if (auto* caption = c->getParentComponent()->findChildWithID (c->getComponentID()
                                                                       + gui::NocturnePanel::captionIdSuffix))
            CHECK (bounds.contains (editor.getLocalArea (caption->getParentComponent(), caption->getBounds())));
    }
}

/** Moves the control to a different legal position, as a user would. */
void moveControl (juce::Component& c)
{
    if (auto* k = dynamic_cast<gui::GoldKnob*> (&c)) // Home / End on the focused knob
        k->keyPressed (juce::KeyPress (k->getNormalisedValue() > 0.5f ? juce::KeyPress::homeKey : juce::KeyPress::endKey));
    else if (auto* s = dynamic_cast<juce::Slider*> (&c))
        s->setValue (s->getValue() > (s->getMinimum() + s->getMaximum()) * 0.5 ? s->getMinimum() : s->getMaximum(),
                     juce::sendNotificationSync);
    else if (auto* b = dynamic_cast<juce::Button*> (&c))
        b->setToggleState (! b->getToggleState(), juce::sendNotificationSync);
    else if (auto* cb = dynamic_cast<juce::ComboBox*> (&c))
        cb->setSelectedItemIndex (cb->getSelectedItemIndex() == 0 ? cb->getNumItems() - 1 : 0,
                                  juce::sendNotificationSync);
    else if (auto* sel = dynamic_cast<gui::LedSelector*> (&c)) // a click on the first or last row
    {
        const auto row = sel->rowArea (sel->getSelectedIndex() == 0 ? sel->getNumChoices() - 1 : 0);
        const auto now = juce::Time::getCurrentTime();
        sel->mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), row.getCentre().toFloat(),
                                          juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, sel,
                                          sel, now, row.getCentre().toFloat(), now, 1, false));
    }
}

/** The control's position, normalised 0..1, for comparison with the parameter. */
float controlValue01 (juce::Component& c)
{
    if (auto* k = dynamic_cast<gui::GoldKnob*> (&c))
        return k->getNormalisedValue();
    if (auto* s = dynamic_cast<juce::Slider*> (&c))
        return (float) ((s->getValue() - s->getMinimum()) / (s->getMaximum() - s->getMinimum()));
    if (auto* b = dynamic_cast<juce::Button*> (&c))
        return b->getToggleState() ? 1.0f : 0.0f;
    if (auto* cb = dynamic_cast<juce::ComboBox*> (&c))
        return (float) cb->getSelectedItemIndex() / (float) juce::jmax (1, cb->getNumItems() - 1);
    if (auto* sel = dynamic_cast<gui::LedSelector*> (&c))
        return sel->getNormalisedValue();
    return -1.0f;
}

juce::Image renderOffscreen (juce::Component& c)
{
    // Software renderer: deterministic, no GPU or window server involved.
    juce::Image img (juce::Image::ARGB, c.getWidth(), c.getHeight(), true, juce::SoftwareImageType {});
    juce::Graphics g (img);
    c.paintEntireComponent (g, false);
    return img;
}

juce::File referenceFile (const char* name)
{
    return juce::File (NOCTURNE_SOURCE_DIR).getChildFile ("tests/fixtures/gui").getChildFile (name);
}

juce::File outputFile (const char* name) { return juce::File (NOCTURNE_TEST_OUTPUT_DIR).getChildFile (name); }

void writePng (const juce::Image& img, const juce::File& f)
{
    f.getParentDirectory().createDirectory();
    f.deleteFile();
    juce::FileOutputStream out (f);
    REQUIRE (out.openedOk());
    REQUIRE (juce::PNGImageFormat().writeImageToStream (img, out));
}

struct ImageDiff
{
    double meanAbs = 0.0;           // mean |difference| over all channels, 0..255
    double fractionOver = 0.0;      // fraction of pixels whose worst channel differs by > threshold
    bool sizeMatches = false;
};

ImageDiff compare (const juce::Image& a, const juce::Image& b, int threshold, juce::Image* diffOut)
{
    ImageDiff d;
    d.sizeMatches = a.getBounds() == b.getBounds();
    if (! d.sizeMatches)
        return d;
    const juce::Image::BitmapData da (a, juce::Image::BitmapData::readOnly);
    const juce::Image::BitmapData db (b, juce::Image::BitmapData::readOnly);
    if (diffOut != nullptr)
        *diffOut = juce::Image (juce::Image::ARGB, a.getWidth(), a.getHeight(), true, juce::SoftwareImageType {});
    double sum = 0.0;
    long over = 0;
    for (int y = 0; y < a.getHeight(); ++y)
        for (int x = 0; x < a.getWidth(); ++x)
        {
            const auto p = da.getPixelColour (x, y), q = db.getPixelColour (x, y);
            const int dr = std::abs ((int) p.getRed() - (int) q.getRed());
            const int dg = std::abs ((int) p.getGreen() - (int) q.getGreen());
            const int dbl = std::abs ((int) p.getBlue() - (int) q.getBlue());
            const int dal = std::abs ((int) p.getAlpha() - (int) q.getAlpha());
            sum += dr + dg + dbl + dal;
            const int worst = std::max ({ dr, dg, dbl, dal });
            if (worst > threshold)
            {
                ++over;
                if (diffOut != nullptr)
                    diffOut->setPixelAt (x, y, juce::Colours::red);
            }
        }
    const double n = (double) a.getWidth() * a.getHeight();
    d.meanAbs = sum / (4.0 * n);
    d.fractionOver = (double) over / n;
    return d;
}

// Tolerances (documented in docs/architecture/GUI_DESIGN_SYSTEM.md): absorb
// anti-aliasing and float rounding differences between machines, but catch any
// changed colour, font, layout or knob angle (each moves far more pixels).
// CI (macos-15) reproduces the local references with zero difference, so the
// limits are tight; captions are additionally checked structurally below.
// No pixel may move by more than kPixelThreshold: a one-letter caption change
// moves only ~20-200 pixels of a 1.4 Mpx image, so any fractional allowance
// would let it through.
constexpr int kPixelThreshold = 24;     // per channel, 0..255
constexpr double kMaxFractionOver = 0;  // no pixel over the threshold
constexpr double kMaxMeanAbs = 0.05;    // 0..255; catches broad faint shifts (e.g. a slightly
                                        // changed fill) that stay under kPixelThreshold everywhere

void checkSnapshot (const juce::Image& actual, const char* name)
{
    const auto ref = referenceFile (name);
    if (juce::SystemStats::getEnvironmentVariable ("NOCTURNE_UPDATE_SNAPSHOTS", {}) == "1")
    {
        writePng (actual, ref);
        FAIL ("Reference rewritten: " << ref.getFullPathName() << " (re-run without NOCTURNE_UPDATE_SNAPSHOTS)");
    }

    REQUIRE (ref.existsAsFile()); // a missing reference is a failure, never a pass
    const auto expected = juce::ImageFileFormat::loadFrom (ref).convertedToFormat (juce::Image::ARGB);
    REQUIRE (expected.isValid());

    juce::Image diffImage;
    const auto d = compare (actual.convertedToFormat (juce::Image::ARGB), expected, kPixelThreshold, &diffImage);
    INFO ("snapshot " << name << ": mean |diff| " << d.meanAbs << ", pixels over threshold " << d.fractionOver * 100.0
                      << " %");
    const bool ok = d.sizeMatches && d.fractionOver <= kMaxFractionOver && d.meanAbs <= kMaxMeanAbs;
    if (! ok)
    {
        writePng (actual, outputFile ((juce::String ("actual_") + name).toRawUTF8()));
        if (diffImage.isValid())
            writePng (diffImage, outputFile ((juce::String ("diff_") + name).toRawUTF8()));
        UNSCOPED_INFO ("actual and diff images written to " << NOCTURNE_TEST_OUTPUT_DIR);
    }
    CHECK (d.sizeMatches);
    CHECK (d.fractionOver <= kMaxFractionOver);
    CHECK (d.meanAbs <= kMaxMeanAbs);
}
} // namespace

TEST_CASE ("Every editor control is attached to a real parameter, and every parameter has one", "[gui]")
{
    JuceSession s;
    NocturneProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> editorOwner (p.createEditor());
    REQUIRE (dynamic_cast<gui::NocturneEditor*> (editorOwner.get()) != nullptr);
    auto* editor = &dynamic_cast<gui::NocturneEditor&> (*editorOwner).getPanel(); // the scaled content (#56)

    auto& apvts = p.getState();
    const auto controls = controlsOf (*editor);
    REQUIRE_FALSE (controls.empty());
    checkControlsInside (*editor);

    std::set<juce::String> seen;
    for (auto* c : controls)
    {
        const auto id = c->getComponentID();
        INFO ("control '" << id << "'");
        auto* param = apvts.getParameter (id);
        REQUIRE (param != nullptr);             // a real parameter ID from the layout
        CHECK (seen.insert (id).second);        // one control per parameter

        // Control -> parameter: moving the control changes the parameter.
        const auto before = param->getValue();
        moveControl (*c);
        const auto after = param->getValue();
        CHECK (after != before);
        CHECK (std::abs (after - controlValue01 (*c)) < 1.0e-3f);

        // Parameter -> control: automation moves the control.
        const auto target = after > 0.5f ? 0.0f : 1.0f;
        param->setValueNotifyingHost (target);
        CHECK (std::abs (controlValue01 (*c) - target) < 1.0e-3f);
    }

    // Nothing in the layout is left without a control (no inoperable parameters).
    for (auto* param : p.getParameters())
        if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (param))
        {
            INFO ("parameter " << withId->paramID);
            CHECK (seen.count (withId->paramID) == 1);
        }
    CHECK (seen.size() == state::kParamCount);
}

TEST_CASE ("Panel section table names only schema parameters, each at most once", "[gui]")
{
    std::multiset<std::string> ids;
    for (const auto& section : gui::kPanelSections)
        for (const auto& c : section.controls)
        {
            INFO (c.paramId);
            CHECK (state::indexOf (c.paramId).has_value());
            ids.insert (c.paramId);
        }
    for (const auto& id : ids)
    {
        INFO (id);
        CHECK (ids.count (id) == 1);
    }
    // Parameters appended to the schema later (other issues) still get a control
    // via the "More" section, which the binding test above covers; flag them here
    // so the next GUI change gives them a proper place.
    for (const auto& spec : state::kParams)
        if (ids.count (spec.id) == 0)
            WARN ("parameter " << spec.id << " is not in PanelSections.h yet; it is shown in the 'More' section");
}

TEST_CASE ("Parameters missing from the section table still get an attached control", "[gui]")
{
    // A deliberately incomplete layout stands in for parameters that other
    // issues append to the schema without touching PanelSections.h.
    JuceSession s;
    NocturneProcessor p;
    const std::vector<gui::PanelSection> partial = { { "Mixer", { { pid::osc1Level, "Osc 1" } } } };
    gui::NocturnePanel editor (p, p.getState(), partial);

    const auto controls = controlsOf (editor);
    std::set<juce::String> ids;
    for (auto* c : controls)
        ids.insert (c->getComponentID());
    CHECK (controls.size() == state::kParamCount);
    CHECK (ids.size() == state::kParamCount);
    // ~85 unlisted controls cannot fit one row: they must wrap, not run off the editor.
    checkControlsInside (editor);

    // The unlisted ones sit in the "More" section, captioned with the parameter name.
    std::vector<juce::GroupComponent*> mores;
    for (auto* child : editor.getChildren())
        if (auto* g = dynamic_cast<juce::GroupComponent*> (child); g != nullptr && g->getText() == "More")
            mores.push_back (g);
    CHECK (mores.size() > 1); // split into several row-wide sections
    REQUIRE_FALSE (mores.empty());
    auto* more = mores.front();
    auto* knob = dynamic_cast<gui::GoldKnob*> (more->findChildWithID (pid::osc2Level));
    REQUIRE (knob != nullptr);
    auto* caption = dynamic_cast<juce::Label*> (
        more->findChildWithID (juce::String (pid::osc2Level) + gui::NocturnePanel::captionIdSuffix));
    REQUIRE (caption != nullptr);
    CHECK (caption->getText() == juce::String ("Osc 2 Level").toUpperCase());
    CHECK (more->findChildWithID (pid::osc1Level) == nullptr); // listed, so not repeated

    // Without the fallback only the listed parameter is shown.
    gui::NocturnePanel bare (p, p.getState(), partial, false);
    CHECK (controlsOf (bare).size() == 1);
}

TEST_CASE ("Every editor control shows the caption from the section table", "[gui]")
{
    JuceSession s;
    NocturneProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> editorOwner (p.createEditor());
    auto* editor = &dynamic_cast<gui::NocturneEditor&> (*editorOwner).getPanel(); // the scaled content (#56)
    for (const auto& section : gui::kPanelSections)
        for (const auto& c : section.controls)
        {
            INFO ("parameter " << c.paramId);
            auto* control = editor->findChildWithID (c.paramId);
            if (control == nullptr) // controls live inside their section group
                for (auto* child : editor->getChildren())
                    if ((control = child->findChildWithID (c.paramId)) != nullptr)
                        break;
            REQUIRE (control != nullptr);
            const auto expected = juce::String (c.caption);
            if (auto* b = dynamic_cast<juce::Button*> (control))
            {
                CHECK (b->getButtonText() == expected);
            }
            else
            {
                auto* caption = dynamic_cast<juce::Label*> (control->getParentComponent()->findChildWithID (
                    juce::String (c.paramId) + gui::NocturnePanel::captionIdSuffix));
                REQUIRE (caption != nullptr);
                CHECK (caption->getText() == expected.toUpperCase());
                CHECK (caption->isVisible());
            }
        }
}

TEST_CASE ("Design tokens match the approved palette", "[gui]")
{
    using namespace gui::palette;
    CHECK (pianoBlack.getARGB() == 0xff080808u);
    CHECK (panelBlack.getARGB() == 0xff111110u);
    CHECK (brassGold.getARGB() == 0xffc5a15cu);
    CHECK (highlightGold.getARGB() == 0xfff1d28bu);
    CHECK (darkGold.getARGB() == 0xff715022u);
    CHECK (walnut.getARGB() == 0xff4b281au);
    CHECK (walnutHighlight.getARGB() == 0xff825233u);
    CHECK (ledRed.getARGB() == 0xffe62e27u);
    CHECK (displayBg.getARGB() == 0xff130504u);
    CHECK (walnutDark.getARGB() == 0xff26120bu); // #51, added for the frame grain
}

TEST_CASE ("LookAndFeel uses the bundled OFL typefaces, never a system fallback", "[gui]")
{
    JuceSession s;
    gui::NocturneLookAndFeel lnf;
    REQUIRE (lnf.getLabelTypeface() != nullptr);
    REQUIRE (lnf.getScriptTypeface() != nullptr);
    CHECK (lnf.getLabelTypeface()->getName() == gui::type::labelFamily);
    CHECK (lnf.getScriptTypeface()->getName() == gui::type::scriptFamily);

    // Fonts the editor and JUCE widgets ask for resolve to the bundled faces.
    CHECK (lnf.getTypefaceForFont (juce::Font (juce::FontOptions {}.withHeight (12.0f))) == lnf.getLabelTypeface());
    CHECK (lnf.getTypefaceForFont (juce::Font (juce::FontOptions { gui::type::scriptFamily, 20.0f, 0 }))
           == lnf.getScriptTypeface());
    juce::Label label;
    CHECK (lnf.getLabelFont (label).getTypefacePtr() == lnf.getLabelTypeface());
    CHECK (lnf.scriptFont (30.0f).getTypefacePtr() == lnf.getScriptTypeface());
}

TEST_CASE ("Editor renders like the stored reference image", "[gui][snapshot]")
{
    JuceSession s;
    NocturneProcessor p; // default parameter values: a stable, documented state
    // The section table only, without the "More" fallback: parameters appended
    // to the schema by other issues do not move this image until they are given
    // a place in PanelSections.h (which is a reviewed visual change).
    gui::NocturnePanel editor (p, p.getState(), gui::kPanelSections, false);
    REQUIRE (editor.getWidth() > 0);
    checkSnapshot (renderOffscreen (editor), "editor_default.png");
}

TEST_CASE ("LookAndFeel specimen renders like the stored reference image", "[gui][snapshot]")
{
    // Knobs at the ends and middle of their travel, switches off/on, a selector:
    // catches pointer-angle and LED-state rendering the default editor might not show.
    JuceSession s;
    gui::NocturneLookAndFeel lnf;
    juce::Component sheet;
    sheet.setLookAndFeel (&lnf);
    struct ResetLookAndFeel // runs even when a REQUIRE below throws
    {
        juce::Component& c;
        ~ResetLookAndFeel() { c.setLookAndFeel (nullptr); }
    } resetLookAndFeel { sheet };
    sheet.setSize (5 * 72 + 2 * 66 + 112, 92);

    std::vector<std::unique_ptr<juce::Component>> parts;
    int x = 0;
    for (double v : { 0.0, 0.25, 0.5, 0.75, 1.0 })
    {
        auto k = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox);
        k->setRotaryParameters (juce::MathConstants<float>::pi * 1.2f, juce::MathConstants<float>::pi * 2.8f, true);
        k->setRange (0.0, 1.0);
        k->setValue (v, juce::dontSendNotification);
        k->setBounds (x + 7, 4, 58, 58);
        x += 72;
        parts.push_back (std::move (k));
    }
    for (bool on : { false, true })
    {
        auto b = std::make_unique<juce::ToggleButton> (on ? "On" : "Off");
        b->setToggleState (on, juce::dontSendNotification);
        b->setBounds (x, 0, 66, 92);
        x += 66;
        parts.push_back (std::move (b));
    }
    auto box = std::make_unique<juce::ComboBox>();
    box->addItemList ({ "Triangle", "Square" }, 1);
    box->setSelectedId (1, juce::dontSendNotification);
    box->setBounds (x + 5, 22, 102, 22);
    parts.push_back (std::move (box));

    for (auto& part : parts)
        sheet.addAndMakeVisible (*part);

    juce::Image img (juce::Image::ARGB, sheet.getWidth(), sheet.getHeight(), true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        g.fillAll (gui::palette::panelBlack);
        sheet.paintEntireComponent (g, false);
    }
    checkSnapshot (img, "lookandfeel_specimen.png");
}

TEST_CASE ("Gold knob specimen renders like the stored reference image", "[gui][snapshot]")
{
    // NOC-GUI-003: the value read-out (a unit value and a chord note name), the
    // keyboard-focus ring and a disabled knob, which the default editor never shows.
    JuceSession s;
    NocturneProcessor p;
    auto& apvts = p.getState();
    gui::NocturneLookAndFeel lnf;
    juce::Component sheet;
    sheet.setLookAndFeel (&lnf);
    struct ResetLookAndFeel
    {
        juce::Component& c;
        ~ResetLookAndFeel() { c.setLookAndFeel (nullptr); }
    } resetLookAndFeel { sheet };
    sheet.setSize (4 * 72, 92);

    apvts.getParameter (pid::lpfCutoff)->setValueNotifyingHost (apvts.getParameter (pid::lpfCutoff)->convertTo0to1 (100.0f));
    std::vector<std::unique_ptr<gui::GoldKnob>> knobs;
    int x = 0;
    for (const char* id : { pid::lpfCutoff, pid::chordNote1, pid::lpfRes, pid::osc1Level })
    {
        auto k = std::make_unique<gui::GoldKnob> (*apvts.getParameter (id));
        k->setBounds (x + 7, 4, 58, 58);
        sheet.addAndMakeVisible (*k);
        knobs.push_back (std::move (k));
        x += 72;
    }
    knobs[3]->setEnabled (false);
    for (int i : { 0, 1 }) // hovered: read-outs over the caption band
    {
        auto& k = *knobs[(size_t) i];
        const auto now = juce::Time::getCurrentTime();
        k.mouseEnter (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { 29.0f, 29.0f }, {},
                                        1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &k, &k, now, {}, now, 0, false));
        REQUIRE (k.isReadoutShowing());
    }

    juce::Image img (juce::Image::ARGB, sheet.getWidth(), sheet.getHeight(), true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        g.fillAll (gui::palette::panelBlack);
        sheet.paintEntireComponent (g, false);
        // Keyboard focus needs a native window, so draw the ring where the third knob is.
        gui::NocturneLookAndFeel::drawKnobFocusRing (g, knobs[2]->getBounds().toFloat());
    }
    checkSnapshot (img, "gold_knob_specimen.png");
}

TEST_CASE ("7-segment and LED specimen renders like the stored reference image", "[gui][snapshot][display][led]")
{
    // NOC-GUI-004 (#53): every glyph, decimal points, a refused text (dashes), a
    // display without glow, and LEDs round and rectangular in each state.
    JuceSession s;
    gui::NocturneLookAndFeel lnf;
    juce::Component sheet;
    sheet.setLookAndFeel (&lnf);
    struct ResetLookAndFeel
    {
        juce::Component& c;
        ~ResetLookAndFeel() { c.setLookAndFeel (nullptr); }
    } resetLookAndFeel { sheet };

    constexpr int digits = 10, w = digits * gui::metrics::displayDigitWidth + 16, h = gui::metrics::displayHeight;
    sheet.setSize (2 * w + 3 * 8, 3 * (h + 8) + 8 + 34);

    std::vector<std::unique_ptr<juce::Component>> parts;
    const char* texts[] = { "0123456789", "AbCcdEFGHh", "JLnoOPrStU", "uy-_ .1.2.3.", "P-06 b-1", "12345678901" };
    for (int i = 0; i < 6; ++i)
    {
        auto d = std::make_unique<gui::SevenSegmentDisplay> (digits);
        const bool accepted = d->setText (texts[i]);
        CHECK (accepted == (i != 5)); // the last one is too long: dashes
        if (i == 4)
            d->setGlow (false);
        d->setBounds (8 + (i % 2) * (w + 8), 8 + (i / 2) * (h + 8), w, h);
        parts.push_back (std::move (d));
    }

    using L = gui::Led;
    int x = 12;
    const int y = 3 * (h + 8) + 8;
    for (auto shape : { L::Shape::round, L::Shape::rectangular })
        for (auto state : { L::State::off, L::State::dim, L::State::on, L::State::on })
        {
            auto led = std::make_unique<L> (shape);
            led->setState (state);
            const bool lastOfShape = x == 12 + 3 * 40 || x == 12 + 7 * 40;
            led->setGlow (! lastOfShape); // the fourth of each shape: lit without glow
            if (shape == L::Shape::round)
                led->setLampSize (8.0f, 8.0f);
            else
                led->setLampSize (16.0f, 7.0f);
            led->setBounds (x, y, 34, 26);
            parts.push_back (std::move (led));
            x += 40;
        }

    for (auto& part : parts)
        sheet.addAndMakeVisible (*part);

    juce::Image img (juce::Image::ARGB, sheet.getWidth(), sheet.getHeight(), true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        g.fillAll (gui::palette::panelBlack);
        sheet.paintEntireComponent (g, false);
    }
    checkSnapshot (img, "seven_segment_specimen.png");
}

TEST_CASE ("Panel renderer renders like the stored reference images at 1x and 2x", "[gui][snapshot][panel]")
{
    // NOC-GUI-002 (#51): the walnut frame, the glossy piano-black face, the footer
    // rule and the logotype, from the renderer's cache, at 1x and at Retina 2x
    // (two sections, so an update run rewrites both references).
    JuceSession s;
    gui::NocturneLookAndFeel lnf;
    gui::PanelRenderer renderer ({ lnf.scriptFont (gui::type::logoHeight) });
    SECTION ("1x")
    {
        const auto one = renderer.prepare (480, 300, 1.0f).convertedToFormat (juce::Image::ARGB);
        REQUIRE (one.getWidth() == 480);
        REQUIRE (one.getHeight() == 300);
        checkSnapshot (one, "panel_renderer_1x.png");
    }
    SECTION ("2x")
    {
        const auto two = renderer.prepare (480, 300, 2.0f).convertedToFormat (juce::Image::ARGB);
        REQUIRE (two.getWidth() == 960);
        REQUIRE (two.getHeight() == 600);
        checkSnapshot (two, "panel_renderer_2x.png");
    }
}

TEST_CASE ("Step editor specimen renders like the stored reference image (#205)", "[gui][snapshot][steps]")
{
    // What the default editor (an empty sequence) never shows: note names, a
    // chord's dots, ties, rests, the step playing, the selected step and the
    // dark steps past the length; then the same read-only (Record on).
    JuceSession s;
    gui::NocturneLookAndFeel lnf;
    dsp::SeqPattern p;
    p.length = 20;
    const auto add = [&p] (int i, std::initializer_list<int> ns) {
        for (int n : ns)
            p.steps[(size_t) i].addNote (n, 100);
    };
    add (0, { 60, 64, 67 });
    p.steps[1] = dsp::SeqStep::makeTie();
    add (3, { 61 });
    add (4, { 43, 50 });
    add (6, { 72, 76, 79, 83, 86, 89 });
    p.steps[7] = dsp::SeqStep::makeTie();
    p.steps[8] = dsp::SeqStep::makeTie();
    add (12, { 0 });
    add (16, { 127 });
    add (19, { 70 });
    bool editable = true;
    juce::Image img (juce::Image::ARGB, 2 * gui::metrics::stepEditorCellWidth, 2 * 2 * gui::metrics::cellHeight, true,
                     juce::SoftwareImageType {});
    juce::Graphics g (img);
    g.fillAll (gui::palette::panelBlack);
    g.addTransform (juce::AffineTransform::scale (2.0f));
    for (int row = 0; row < 2; ++row)
    {
        gui::StepEditor::Source src;
        src.read = [&p] { return p; };
        src.edit = [] (const std::function<void (dsp::SeqPattern&)>&, dsp::SeqLengthRule) { return false; };
        src.playingStep = [] { return 3; };
        src.editable = [&editable] { return editable; };
        editable = row == 0;
        gui::StepEditor steps (src);
        steps.setLookAndFeel (&lnf);
        steps.setSize (gui::metrics::stepEditorCellWidth, gui::metrics::cellHeight);
        steps.refresh();
        steps.selectStep (5);
        juce::Graphics::ScopedSaveState save (g);
        g.setOrigin (0, row * gui::metrics::cellHeight);
        steps.paintEntireComponent (g, false);
        steps.setLookAndFeel (nullptr);
    }
    checkSnapshot (img, "step_editor_specimen.png");
}
