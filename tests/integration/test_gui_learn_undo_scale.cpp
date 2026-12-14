// Integration tests: MIDI learn, undo / redo, resizing and Retina (NOC-GUI-007, #56).
// The processor, its editor and its state, driven the way a host and a user
// would: MIDI through processBlock, controls through their own events, the
// editor's menus through the same handlers the popups call.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <thread>
#include <tuple>
#include <vector>

#include "gui/GoldKnob.h"
#include "gui/LedSelector.h"
#include "gui/NocturneLookAndFeel.h"
#include "gui/NocturneEditor.h"
#include "gui/NocturnePanel.h"
#include "gui/PanelRenderer.h"
#include "gui/PanelSections.h"
#include "midi/MidiLearn.h"
#include "plugin/PluginProcessor.h"
#include "state/ParameterSchema.h"
#include "state/StateFormat.h"

using namespace nocturne;
using gui::NocturneEditor;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

int idx (const char* id) { return (int) *state::indexOf (id); }

float hostValue (NocturneProcessor& p, const char* id) { return p.getState().getRawParameterValue (id)->load(); }

juce::RangedAudioParameter& paramOf (NocturneProcessor& p, const char* id) { return *p.getState().getParameter (id); }

void prepare (NocturneProcessor& p)
{
    p.setPlayConfigDetails (0, 2, 48000.0, 256);
    p.prepareToPlay (48000.0, 256);
}

/** One block with these CCs (channel, number, value), one per sample. */
void ccBlock (NocturneProcessor& p, std::initializer_list<std::array<int, 3>> ccs)
{
    juce::AudioBuffer<float> buf (2, 256);
    buf.clear();
    juce::MidiBuffer midi;
    int pos = 0;
    for (const auto& c : ccs)
        midi.addEvent (juce::MidiMessage::controllerEvent (c[0], c[1], c[2]), pos++);
    p.processBlock (buf, midi);
}

void tick (NocturneProcessor& p) { p.getMessageTimer().timerCallback(); }

std::unique_ptr<NocturneEditor> makeEditor (NocturneProcessor& p)
{
    std::unique_ptr<juce::AudioProcessorEditor> e (p.createEditor());
    auto* ed = dynamic_cast<NocturneEditor*> (e.get());
    REQUIRE (ed != nullptr);
    e.release();
    return std::unique_ptr<NocturneEditor> (ed);
}

juce::MouseEvent mouse (juce::Component& c, juce::Point<float> pos, juce::ModifierKeys mods, bool dragged = false)
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos, mods,
                             juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                             juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                             juce::MouseInputSource::defaultTiltY, &c, &c, now, pos, now, 1, dragged);
}

const juce::ModifierKeys leftButton { juce::ModifierKeys::leftButtonModifier };
const juce::ModifierKeys rightButton { juce::ModifierKeys::rightButtonModifier };
const juce::ModifierKeys ctrlClick { juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::ctrlModifier };

/** A drag on a knob: press, several moves, release (one gesture). */
void dragKnob (gui::GoldKnob& k, std::initializer_list<float> ys)
{
    k.mouseDown (mouse (k, { 29.0f, 100.0f }, leftButton));
    float last = 100.0f;
    for (float y : ys)
        k.mouseDrag (mouse (k, { 29.0f, last = y }, leftButton, true));
    k.mouseUp (mouse (k, { 29.0f, last }, {}, true));
}

const juce::KeyPress cmdZ ('z', juce::ModifierKeys::commandModifier, 0);
const juce::KeyPress cmdShiftZ ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0);

// ---- snapshot helpers (same tolerance as test_gui_editor.cpp, GUI_DESIGN_SYSTEM.md)
juce::Image renderOffscreen (juce::Component& c, float scale = 1.0f)
{
    juce::Image img (juce::Image::ARGB, juce::roundToInt ((float) c.getWidth() * scale),
                     juce::roundToInt ((float) c.getHeight() * scale), true, juce::SoftwareImageType {});
    juce::Graphics g (img);
    g.addTransform (juce::AffineTransform::scale (scale));
    c.paintEntireComponent (g, false);
    return img;
}

void writePng (const juce::Image& img, const juce::File& f)
{
    f.getParentDirectory().createDirectory();
    f.deleteFile();
    juce::FileOutputStream out (f);
    REQUIRE (out.openedOk());
    REQUIRE (juce::PNGImageFormat().writeImageToStream (img, out));
}

void checkSnapshot (const juce::Image& actualIn, const char* name)
{
    const auto actual = actualIn.convertedToFormat (juce::Image::ARGB);
    const auto ref = juce::File (NOCTURNE_SOURCE_DIR).getChildFile ("tests/fixtures/gui").getChildFile (name);
    if (juce::SystemStats::getEnvironmentVariable ("NOCTURNE_UPDATE_SNAPSHOTS", {}) == "1")
    {
        writePng (actual, ref);
        FAIL ("Reference rewritten: " << ref.getFullPathName() << " (re-run without NOCTURNE_UPDATE_SNAPSHOTS)");
    }
    REQUIRE (ref.existsAsFile());
    const auto expected = juce::ImageFileFormat::loadFrom (ref).convertedToFormat (juce::Image::ARGB);
    REQUIRE (expected.getBounds() == actual.getBounds());
    double sum = 0.0;
    long over = 0;
    juce::Image diff (juce::Image::ARGB, actual.getWidth(), actual.getHeight(), true, juce::SoftwareImageType {});
    for (int y = 0; y < actual.getHeight(); ++y)
        for (int x = 0; x < actual.getWidth(); ++x)
        {
            const auto a = actual.getPixelAt (x, y), b = expected.getPixelAt (x, y);
            const int d[] = { std::abs (a.getRed() - b.getRed()), std::abs (a.getGreen() - b.getGreen()),
                              std::abs (a.getBlue() - b.getBlue()), std::abs (a.getAlpha() - b.getAlpha()) };
            sum += d[0] + d[1] + d[2] + d[3];
            if (*std::max_element (std::begin (d), std::end (d)) > 24)
            {
                ++over;
                diff.setPixelAt (x, y, juce::Colours::red);
            }
        }
    const double meanAbs = sum / (4.0 * actual.getWidth() * actual.getHeight());
    INFO ("snapshot " << name << ": mean |diff| " << meanAbs << ", pixels over threshold " << over);
    if (over > 0 || meanAbs > 0.05)
    {
        const juce::File dir (NOCTURNE_TEST_OUTPUT_DIR);
        writePng (actual, dir.getChildFile (juce::String ("actual_") + name));
        writePng (diff, dir.getChildFile (juce::String ("diff_") + name));
    }
    CHECK (over == 0);
    CHECK (meanAbs <= 0.05);
}

juce::MemoryBlock saveState (NocturneProcessor& p)
{
    juce::MemoryBlock mb;
    p.getStateInformation (mb);
    return mb;
}

void loadState (NocturneProcessor& p, const juce::MemoryBlock& mb) { p.setStateInformation (mb.getData(), (int) mb.getSize()); }

/** Counts the host notifications that the saved state changed outside the parameters. */
struct HostListener final : juce::AudioProcessorListener
{
    int nonParameterChanges = 0;
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override
    {
        nonParameterChanges += d.nonParameterStateChanged ? 1 : 0;
    }
};
} // namespace

// ============================================================== MIDI learn

TEST_CASE ("MIDI learn: the editor's menu arms learning, the next CC is assigned and the control glows meanwhile", "[gui][learn]")
{
    JuceSession s;
    NocturneProcessor p;
    prepare (p);
    auto editor = makeEditor (p);
    auto& panel = editor->getPanel();

    // The control menu offers learn; forget and cancel are disabled with nothing to do.
    {
        const auto menu = editor->createControlMenu (pid::lpfCutoff);
        bool learnEnabled = false, forgetEnabled = true, cancelEnabled = true;
        for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        {
            const auto& item = it.getItem();
            if (item.itemID == NocturneEditor::learnItem)
                learnEnabled = item.isEnabled;
            if (item.itemID == NocturneEditor::forgetItem)
                forgetEnabled = item.isEnabled;
            if (item.itemID == NocturneEditor::cancelLearnItem)
                cancelEnabled = item.isEnabled;
        }
        CHECK (learnEnabled);
        CHECK_FALSE (forgetEnabled);
        CHECK_FALSE (cancelEnabled);
    }

    CHECK (panel.getLearningParameter().isEmpty());
    editor->handleControlMenu (pid::lpfCutoff, NocturneEditor::learnItem);
    CHECK (p.getMidiLearn().learnTarget() == idx (pid::lpfCutoff));
    CHECK (panel.getLearningParameter() == pid::lpfCutoff); // the glow is on

    // The glow is really drawn: red appears around the knob, nowhere else changes much.
    auto* knob = panel.findControl (pid::lpfCutoff);
    REQUIRE (knob != nullptr);
    const auto glowing = renderOffscreen (panel);
    panel.setLearningParameter ({});
    const auto plain = renderOffscreen (panel);
    panel.setLearningParameter (pid::lpfCutoff);
    const auto ring = panel.learnGlowArea (*knob).expanded (2.0f);
    int redder = 0;
    for (float a = 0.0f; a < 6.28f; a += 0.2f)
    {
        const auto pt = ring.getCentre() + juce::Point<float> (std::cos (a), std::sin (a)) * (ring.getWidth() * 0.5f);
        const auto g = glowing.getPixelAt ((int) pt.x, (int) pt.y), q = plain.getPixelAt ((int) pt.x, (int) pt.y);
        redder += g.getRed() > q.getRed() + 20 && g.getRed() > g.getGreen() + 40 ? 1 : 0;
    }
    CHECK (redder >= 25); // of 32 points around the ring

    // A reserved CC (mod wheel) does not complete learning; CC 20 does.
    ccBlock (p, { { { 1, 1, 100 } } });
    CHECK (p.getMidiLearn().learnTarget() == idx (pid::lpfCutoff));
    ccBlock (p, { { { 3, 20, 127 } } }); // any channel
    CHECK (p.getMidiLearn().learnTarget() == -1);
    CHECK (p.getMidiLearn().ccFor (idx (pid::lpfCutoff)) == 20);

    editor->refresh(); // the editor's timer
    CHECK (panel.getLearningParameter().isEmpty());

    const auto menu = editor->createControlMenu (pid::lpfCutoff);
    bool forgetShowsCc = false;
    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        if (it.getItem().itemID == NocturneEditor::forgetItem)
            forgetShowsCc = it.getItem().isEnabled && it.getItem().text.contains ("CC 20");
    CHECK (forgetShowsCc);

    // Cancel: arm, cancel, and the next CC assigns nothing.
    editor->handleControlMenu (pid::lpfRes, NocturneEditor::learnItem);
    CHECK (panel.getLearningParameter() == pid::lpfRes);
    editor->handleControlMenu (pid::lpfRes, NocturneEditor::cancelLearnItem);
    CHECK (panel.getLearningParameter().isEmpty());
    ccBlock (p, { { { 1, 21, 5 } } });
    CHECK (p.getMidiLearn().ccFor (idx (pid::lpfRes)) == -1);

    // Actions cannot be learned (menu item disabled, handler refuses).
    editor->handleControlMenu (pid::chordLearn, NocturneEditor::learnItem);
    CHECK (p.getMidiLearn().learnTarget() == -1);
}

TEST_CASE ("MIDI learn: a right-click or Ctrl-click on any control type asks for the menu and edits nothing", "[gui][learn]")
{
    JuceSession s;
    NocturneProcessor p;
    auto editor = makeEditor (p);
    auto& panel = editor->getPanel();
    juce::String asked;
    panel.onControlMenu = [&] (const juce::String& id, juce::Component&) { asked = id; }; // no popup window in tests

    for (const char* id : { pid::lpfCutoff, pid::osc1Sync, pid::lfoShape, pid::velCurve })
       #if JUCE_MAC
        for (auto mods : { rightButton, ctrlClick }) // Ctrl-click is the context click on macOS only
       #else
        for (auto mods : { rightButton })
       #endif
        {
            INFO (id << (mods.isRightButtonDown() ? " right-click" : " ctrl-click"));
            auto* c = panel.findControl (id);
            REQUIRE (c != nullptr);
            asked = {};
            const float before = paramOf (p, id).getValue();
            const auto centre = c->getLocalBounds().getCentre().toFloat();
            c->mouseDown (mouse (*c, centre, mods));
            c->mouseDrag (mouse (*c, centre - juce::Point<float> (0.0f, 40.0f), mods, true));
            c->mouseUp (mouse (*c, centre - juce::Point<float> (0.0f, 40.0f), mods, true));
            CHECK (asked == id);
            CHECK (paramOf (p, id).getValue() == before);
        }
    // Covers every kind of control on the panel.
    CHECK (dynamic_cast<gui::GoldKnob*> (panel.findControl (pid::lpfCutoff)) != nullptr);
    CHECK (dynamic_cast<juce::ToggleButton*> (panel.findControl (pid::osc1Sync)) != nullptr);
    CHECK (dynamic_cast<gui::LedSelector*> (panel.findControl (pid::lfoShape)) != nullptr);
    CHECK (dynamic_cast<juce::ComboBox*> (panel.findControl (pid::velCurve)) != nullptr);

    // A right-click on the panel itself asks for the background menu.
    bool background = false;
    panel.onBackgroundMenu = [&] (const juce::MouseEvent&) { background = true; };
    panel.mouseDown (mouse (panel, { 5.0f, 5.0f }, rightButton));
    CHECK (background);
    background = false;
    panel.mouseDown (mouse (panel, { 5.0f, 5.0f }, leftButton));
    CHECK_FALSE (background);
}

TEST_CASE ("MIDI learn: a learned CC drives its parameter on the audio thread, overriding the fixed CC map", "[gui][learn][midi]")
{
    JuceSession s;
    NocturneProcessor p;
    prepare (p);
    auto& learn = p.getMidiLearn();
    const auto& res = state::kParams[(size_t) idx (pid::lpfRes)];

    // CC 20 has no fixed row: learned for Resonance, it plays at once (no message loop).
    REQUIRE (learn.startLearn (idx (pid::lpfRes)));
    ccBlock (p, { { { 1, 20, 0 } } });
    CHECK (p.getLiveValue (pid::lpfRes) == res.min);
    ccBlock (p, { { { 1, 20, 127 } } });
    CHECK (p.getLiveValue (pid::lpfRes) == res.max);
    CHECK (hostValue (p, pid::lpfRes) != res.max); // the host value follows on the message thread
    tick (p);
    CHECK (hostValue (p, pid::lpfRes) == res.max);

    // Collision: CC 102 is LPF Cutoff in the fixed map. Learned for Resonance,
    // it drives Resonance and no longer Cutoff.
    const float cutoffBefore = p.getLiveValue (pid::lpfCutoff);
    REQUIRE (learn.startLearn (idx (pid::lpfRes)));
    ccBlock (p, { { { 1, 102, 0 } } });
    CHECK (learn.ccFor (idx (pid::lpfRes)) == 102);
    CHECK (learn.paramFor (20) == -1); // one CC per parameter
    CHECK (p.getLiveValue (pid::lpfRes) == res.min);
    ccBlock (p, { { { 1, 102, 127 } } });
    CHECK (p.getLiveValue (pid::lpfRes) == res.max);
    CHECK (p.getLiveValue (pid::lpfCutoff) == cutoffBefore);
    // The fixed row of another CC for the same parameter still works (CC 103 = Resonance).
    ccBlock (p, { { { 1, 103, 0 } } });
    CHECK (p.getLiveValue (pid::lpfRes) == res.min);
    // NRPNs are untouched: NRPN 45 (cutoff) through CC 99/98/6/38.
    ccBlock (p, { { { 1, 99, 0 } }, { { 1, 98, 45 } }, { { 1, 6, 0 } }, { { 1, 38, 77 } } });
    CHECK (p.getLiveValue (pid::lpfCutoff) == 77.0f);

    // Forget: CC 102 is Cutoff again.
    REQUIRE (learn.forget (idx (pid::lpfRes)));
    ccBlock (p, { { { 1, 102, 127 } } });
    CHECK (p.getLiveValue (pid::lpfCutoff) == state::kParams[(size_t) idx (pid::lpfCutoff)].max);
    CHECK (p.getLiveValue (pid::lpfRes) == res.min);
}

TEST_CASE ("MIDI learn: Forget removes the mapping through the editor", "[gui][learn]")
{
    JuceSession s;
    NocturneProcessor p;
    prepare (p);
    auto editor = makeEditor (p);
    REQUIRE (p.getMidiLearn().assign (20, idx (pid::lpfRes)));
    ccBlock (p, { { { 1, 20, 127 } } });
    CHECK (p.getLiveValue (pid::lpfRes) == state::kParams[(size_t) idx (pid::lpfRes)].max);

    editor->handleControlMenu (pid::lpfRes, NocturneEditor::forgetItem);
    CHECK (p.getMidiLearn().ccFor (idx (pid::lpfRes)) == -1);
    ccBlock (p, { { { 1, 20, 0 } } });
    CHECK (p.getLiveValue (pid::lpfRes) == state::kParams[(size_t) idx (pid::lpfRes)].max); // unchanged
}

TEST_CASE ("MIDI learn: mappings survive a state round-trip, tell the host, and old state loads without any", "[gui][learn][state]")
{
    JuceSession s;
    NocturneProcessor a;
    HostListener host;
    a.addListener (&host);
    tick (a);
    const int notifiedBefore = host.nonParameterChanges;
    REQUIRE (a.getMidiLearn().assign (20, idx (pid::lpfCutoff)));
    REQUIRE (a.getMidiLearn().assign (102, idx (pid::lpfRes)));
    tick (a); // the message timer tells the host the saved state changed
    CHECK (host.nonParameterChanges == notifiedBefore + 1);
    tick (a);
    CHECK (host.nonParameterChanges == notifiedBefore + 1); // once per change
    a.removeListener (&host);

    const auto saved = saveState (a);
    const auto xml = juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize());
    REQUIRE (xml != nullptr);
    CHECK (xml->getIntAttribute ("stateVersion") == state::kCurrentVersion); // no version bump needed
    REQUIRE (xml->getChildByName ("MIDI_LEARN") != nullptr);
    CHECK (xml->getChildByName ("MIDI_LEARN")->getNumChildElements() == 2);
    // Pinned: the permanent parameter ID and the CC number, as text (not an index).
    auto* firstMap = xml->getChildByName ("MIDI_LEARN")->getChildByName ("MAP");
    REQUIRE (firstMap != nullptr);
    CHECK (firstMap->getStringAttribute ("cc") == "20");
    CHECK (firstMap->getStringAttribute ("param") == "lpf_cutoff");

    NocturneProcessor b;
    REQUIRE (b.getMidiLearn().assign (30, idx (pid::osc1Level))); // replaced by the restore
    loadState (b, saved);
    CHECK (b.getMidiLearn().ccFor (idx (pid::lpfCutoff)) == 20);
    CHECK (b.getMidiLearn().ccFor (idx (pid::lpfRes)) == 102);
    CHECK (b.getMidiLearn().ccFor (idx (pid::osc1Level)) == -1);
    prepare (b);
    ccBlock (b, { { { 1, 102, 127 } } }); // restored override is live on the audio thread
    CHECK (b.getLiveValue (pid::lpfRes) == state::kParams[(size_t) idx (pid::lpfRes)].max);

    // An old session (no MIDI_LEARN, no EDITOR) loads, with no mappings and its parameters.
    auto old = std::make_unique<juce::XmlElement> (*xml);
    old->deleteAllChildElementsWithTagName ("MIDI_LEARN");
    old->deleteAllChildElementsWithTagName ("EDITOR");
    old->deleteAllChildElementsWithTagName ("SEQUENCE");
    for (auto* prm : old->getChildWithTagNameIterator ("PARAM"))
        if (prm->getStringAttribute ("id") == pid::lpfCutoff)
            prm->setAttribute ("value", 50.0);
    juce::MemoryBlock oldState;
    juce::AudioProcessor::copyXmlToBinary (*old, oldState);
    loadState (b, oldState);
    for (int cc = 0; cc < 128; ++cc)
        CHECK (b.getMidiLearn().paramFor (cc) == -1);
    CHECK (hostValue (b, pid::lpfCutoff) == 50.0f);

    // Rows that do not name a learnable CC and a known automatable parameter are skipped.
    auto bad = std::make_unique<juce::XmlElement> (*xml);
    auto* learnXml = bad->getChildByName ("MIDI_LEARN");
    learnXml->deleteAllChildElements();
    const char* rows[][2] = { { "64", pid::lpfCutoff }, { "200", pid::lpfCutoff }, { "x", pid::lpfCutoff },
                              { "21", "no_such_param" },  { "22", pid::chordLearn }, { "23", pid::osc2Level } };
    for (auto& r : rows)
    {
        auto* m = learnXml->createNewChildElement ("MAP");
        m->setAttribute ("cc", r[0]);
        m->setAttribute ("param", r[1]);
    }
    juce::MemoryBlock badState;
    juce::AudioProcessor::copyXmlToBinary (*bad, badState);
    loadState (b, badState);
    int mapped = 0;
    for (int cc = 0; cc < 128; ++cc)
        mapped += b.getMidiLearn().paramFor (cc) >= 0 ? 1 : 0;
    CHECK (mapped == 1);
    CHECK (b.getMidiLearn().ccFor (idx (pid::osc2Level)) == 23);
}

// ============================================================== undo / redo

TEST_CASE ("Undo / redo: each gesture on each kind of control is one step, Cmd+Z / Cmd+Shift+Z", "[gui][undo]")
{
    JuceSession s;
    NocturneProcessor p;
    auto editor = makeEditor (p);
    auto& panel = editor->getPanel();
    auto& undo = p.getParameterUndo();
    CHECK_FALSE (undo.canUndo());
    CHECK_FALSE (editor->keyPressed (cmdZ)); // nothing to undo: the host may have it

    // Knob: one drag with many moves = one step.
    auto* knob = dynamic_cast<gui::GoldKnob*> (panel.findControl (pid::lpfCutoff));
    REQUIRE (knob != nullptr);
    const float cutoff0 = paramOf (p, pid::lpfCutoff).getValue();
    dragKnob (*knob, { 110.0f, 120.0f, 130.0f, 140.0f }); // down: the default is the top
    const float cutoff1 = paramOf (p, pid::lpfCutoff).getValue();
    REQUIRE (cutoff1 != cutoff0);
    CHECK (undo.countUndoSteps() == 1);

    // Switch, LED column, selector: one step each.
    auto* sync = dynamic_cast<juce::ToggleButton*> (panel.findControl (pid::osc1Sync));
    REQUIRE (sync != nullptr);
    sync->setToggleState (true, juce::sendNotificationSync);
    auto* shape = dynamic_cast<gui::LedSelector*> (panel.findControl (pid::lfoShape));
    REQUIRE (shape != nullptr);
    const float shape0 = paramOf (p, pid::lfoShape).getValue();
    shape->mouseDown (mouse (*shape, shape->rowArea (shape->getSelectedIndex() == 0 ? 2 : 0).getCentre().toFloat(), leftButton));
    auto* curve = dynamic_cast<juce::ComboBox*> (panel.findControl (pid::velCurve));
    REQUIRE (curve != nullptr);
    const float curve0 = paramOf (p, pid::velCurve).getValue();
    curve->setSelectedItemIndex (curve->getSelectedItemIndex() == 0 ? 3 : 0, juce::sendNotificationSync);
    CHECK (undo.countUndoSteps() == 4);

    // Host automation and received MIDI are not undo steps.
    paramOf (p, pid::lpfRes).setValueNotifyingHost (0.9f);
    prepare (p);
    ccBlock (p, { { { 1, 103, 10 } } });
    tick (p);
    CHECK (undo.countUndoSteps() == 4);

    // Cmd+Z undoes one gesture at a time, newest first.
    CHECK (editor->keyPressed (cmdZ));
    CHECK (paramOf (p, pid::velCurve).getValue() == curve0);
    CHECK (paramOf (p, pid::lfoShape).getValue() != shape0);
    CHECK (editor->keyPressed (cmdZ));
    CHECK (paramOf (p, pid::lfoShape).getValue() == shape0);
    CHECK (editor->keyPressed (cmdZ));
    CHECK (paramOf (p, pid::osc1Sync).getValue() == 0.0f);
    CHECK (sync->getToggleState() == false); // the control follows
    CHECK (editor->keyPressed (cmdZ));
    CHECK (paramOf (p, pid::lpfCutoff).getValue() == cutoff0);
    CHECK_FALSE (editor->keyPressed (cmdZ)); // history exhausted: passed on

    // Cmd+Shift+Z redoes, oldest first; undoing wrote nothing new to the history.
    CHECK (editor->keyPressed (cmdShiftZ));
    CHECK (paramOf (p, pid::lpfCutoff).getValue() == cutoff1);
    CHECK (editor->keyPressed (cmdShiftZ));
    CHECK (paramOf (p, pid::osc1Sync).getValue() == 1.0f);
    CHECK (undo.countUndoSteps() == 2);

    // The background menu does the same.
    editor->handleBackgroundMenu (NocturneEditor::undoItem);
    CHECK (paramOf (p, pid::osc1Sync).getValue() == 0.0f);
    editor->handleBackgroundMenu (NocturneEditor::redoItem);
    CHECK (paramOf (p, pid::osc1Sync).getValue() == 1.0f);

    // A new gesture drops the redo branch.
    CHECK (editor->keyPressed (cmdZ));
    CHECK (undo.canRedo());
    knob->keyPressed (juce::KeyPress (juce::KeyPress::homeKey));
    CHECK_FALSE (undo.canRedo());

    // A gesture that ends where it began records nothing.
    const int steps = undo.countUndoSteps();
    knob->mouseDown (mouse (*knob, { 29.0f, 100.0f }, leftButton));
    knob->mouseDrag (mouse (*knob, { 29.0f, 90.0f }, leftButton, true));
    knob->mouseDrag (mouse (*knob, { 29.0f, 100.0f }, leftButton, true));
    knob->mouseUp (mouse (*knob, { 29.0f, 100.0f }, {}, true));
    CHECK (undo.countUndoSteps() == steps);

    // A state restore clears the history.
    loadState (p, saveState (p));
    CHECK_FALSE (editor->keyPressed (cmdZ));
    CHECK_FALSE (undo.canUndo());
}

TEST_CASE ("Undo / redo: other keys go on to the host", "[gui][undo]")
{
    JuceSession s;
    NocturneProcessor p;
    auto editor = makeEditor (p);
    paramOf (p, pid::lpfCutoff).beginChangeGesture();
    paramOf (p, pid::lpfCutoff).setValueNotifyingHost (0.2f);
    paramOf (p, pid::lpfCutoff).endChangeGesture();
    const float edited = paramOf (p, pid::lpfCutoff).getValue();
    REQUIRE (p.getParameterUndo().canUndo());
    for (const auto& key : { juce::KeyPress (' '), juce::KeyPress ('z'),                                 // plain Z
                             juce::KeyPress ('z', juce::ModifierKeys::altModifier | juce::ModifierKeys::commandModifier, 0),
                             juce::KeyPress ('s', juce::ModifierKeys::commandModifier, 0),
                             juce::KeyPress ('y', juce::ModifierKeys::commandModifier, 0),
                             juce::KeyPress (juce::KeyPress::returnKey), juce::KeyPress (juce::KeyPress::leftKey) })
    {
        INFO (key.getTextDescription());
        CHECK_FALSE (editor->keyPressed (key));
    }
    CHECK (paramOf (p, pid::lpfCutoff).getValue() == edited); // nothing was undone
    // The keys reach the editor from a focused control: the knob passes them on.
    auto* knob = dynamic_cast<gui::GoldKnob*> (editor->getPanel().findControl (pid::lpfRes));
    REQUIRE (knob != nullptr);
    CHECK_FALSE (knob->keyPressed (cmdZ));
    CHECK (editor->getWantsKeyboardFocus());

    // While a control is held, Cmd+Z / Cmd+Shift+Z are consumed (the host must
    // not undo mid-drag) and change nothing.
    auto& res = paramOf (p, pid::lpfRes);
    res.beginChangeGesture();
    CHECK (editor->keyPressed (cmdZ));
    CHECK (paramOf (p, pid::lpfCutoff).getValue() == edited);
    CHECK (editor->keyPressed (cmdShiftZ));
    CHECK (paramOf (p, pid::lpfCutoff).getValue() == edited);
    res.endChangeGesture();
    CHECK (p.getParameterUndo().canUndo()); // nothing was used up
    CHECK (editor->keyPressed (cmdZ));      // released: undoes
    CHECK (paramOf (p, pid::lpfCutoff).getValue() != edited);
}

TEST_CASE ("Undo / redo: the history keeps the newest 100 gestures", "[gui][undo]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& undo = p.getParameterUndo();
    auto& cutoff = paramOf (p, pid::lpfCutoff);
    std::vector<float> values { cutoff.getValue() };
    for (int i = 1; i <= 150; ++i)
    {
        cutoff.beginChangeGesture();
        cutoff.setValueNotifyingHost ((float) i / 200.0f);
        cutoff.endChangeGesture();
        values.push_back (cutoff.getValue());
    }
    CHECK (gui::metrics::maxEditorScale > 0.0f); // (keeps the gui header used)
    CHECK (ParameterUndo::maxSteps == 100);
    CHECK (undo.countUndoSteps() == 100);
    int undone = 0;
    while (p.undoParameterChange())
        ++undone;
    CHECK (undone == 100);
    CHECK (cutoff.getValue() == values[50]); // the 50 oldest steps were dropped
    int redone = 0;
    while (p.redoParameterChange())
        ++redone;
    CHECK (redone == 100);
    CHECK (cutoff.getValue() == values[150]);
}

// ============================================================== size and Retina

TEST_CASE ("Resize: fixed aspect ratio, 75-200 %, the panel layout unchanged", "[gui][scale]")
{
    JuceSession s;
    NocturneProcessor p;
    auto editor = makeEditor (p);
    auto& panel = editor->getPanel();
    CHECK (editor->getWidth() == 1360);
    CHECK (editor->getHeight() == 1016);
    CHECK (editor->getScale() == 1.0f);
    CHECK (editor->isResizable());

    const auto check = [&] (float expected, int w, int h) {
        INFO ("scale " << expected);
        CHECK (editor->getScale() == expected);
        CHECK (editor->getWidth() == w);
        CHECK (editor->getHeight() == h);
        CHECK (panel.getWidth() == 1360); // the layout never sees the scale
        CHECK (panel.getHeight() == 1016);
        CHECK (panel.getTransform().mat00 == expected);
        CHECK (panel.getTransform().mat11 == expected);
        // The scaled panel exactly covers the editor.
        CHECK (editor->getLocalArea (&panel, panel.getLocalBounds()) == editor->getLocalBounds());
        CHECK (p.getEditorScale() == expected);
    };
    editor->setScale (1.5f);
    check (1.5f, 2040, 1524);
    editor->setScale (5.0f); // clamped
    check (2.0f, 2720, 2032);
    editor->setScale (0.1f);
    check (0.75f, 1020, 762);
    editor->setScale (std::nanf (""));
    check (0.75f, 1020, 762);

    // The background menu's presets.
    int k = 0;
    for (float preset : gui::metrics::editorScalePresets)
    {
        editor->handleBackgroundMenu (NocturneEditor::firstScaleItem + k++);
        check (preset, juce::roundToInt (1360.0f * preset), juce::roundToInt (1016.0f * preset));
    }

    // A host resize goes through the constrainer: aspect kept, limits applied.
    for (auto r : { juce::Rectangle<int> (0, 0, 3000, 1000), juce::Rectangle<int> (0, 0, 1500, 2000),
                    juce::Rectangle<int> (0, 0, 500, 400), juce::Rectangle<int> (0, 0, 5000, 4000),
                    juce::Rectangle<int> (0, 0, 1700, 1270) })
    {
        INFO ("host asks for " << r.toString());
        editor->setBoundsConstrained (r);
        const double ratio = (double) editor->getWidth() / editor->getHeight();
        CHECK (std::abs (ratio - 1360.0 / 1016.0) < 2.0 / editor->getHeight());
        CHECK (editor->getWidth() >= 1020);
        CHECK (editor->getWidth() <= 2720);
        CHECK (editor->getHeight() >= 762);
        CHECK (editor->getHeight() <= 2032);
        const float sc = editor->getScale();
        CHECK (sc >= 0.75f);
        CHECK (sc <= 2.0f);
        // The panel fits inside the editor and fills it to within a pixel.
        const auto covered = editor->getLocalArea (&panel, panel.getLocalBounds().toFloat());
        CHECK (covered.getRight() <= (float) editor->getWidth() + 0.01f);
        CHECK (covered.getBottom() <= (float) editor->getHeight() + 0.01f);
        CHECK (covered.getRight() >= (float) editor->getWidth() - 1.5f);
        CHECK (covered.getBottom() >= (float) editor->getHeight() - 1.5f);
        CHECK (p.getEditorScale() == sc);
    }
    editor->setBoundsConstrained ({ 0, 0, 1700, 1270 });
    CHECK (editor->getScale() == 1.25f);

    // A size set past the constrainer (off the ratio): the panel scales to fit
    // the smaller side, undistorted, and stays inside the editor.
    for (auto [w, h, expected] : { std::tuple { 3000, 1016, 1.0f }, std::tuple { 1360, 3000, 1.0f },
                                   std::tuple { 2040, 1100, 1100.0f / 1016.0f } })
    {
        INFO ("setSize " << w << " x " << h);
        editor->setSize (w, h);
        CHECK (std::abs (editor->getScale() - expected) < 1.0e-6f);
        CHECK (panel.getTransform().mat00 == panel.getTransform().mat11);
        const auto covered = editor->getLocalArea (&panel, panel.getLocalBounds().toFloat());
        CHECK (covered.getRight() <= (float) w + 0.01f);
        CHECK (covered.getBottom() <= (float) h + 0.01f);
    }

    // A size set past the constrainer's limits (#240): the scale stays clamped to
    // 75-200 %, uniform, and is what gets saved. 500 x 1500 is also off the ratio
    // (width 37 %, height 148 %): the aspect must hold below the limit too.
    for (auto [w, h, expected] : { std::tuple { 4000, 3000, 2.0f }, std::tuple { 500, 400, 0.75f },
                                   std::tuple { 500, 1500, 0.75f } })
    {
        INFO ("setSize " << w << " x " << h << " (past the limits)");
        editor->setSize (w, h);
        CHECK (editor->getScale() == expected);
        CHECK (panel.getTransform().mat00 == expected);
        CHECK (panel.getTransform().mat11 == expected);
        CHECK (panel.getWidth() == 1360);
        CHECK (panel.getHeight() == 1016);
        CHECK (p.getEditorScale() == expected);
    }
}

TEST_CASE ("Resize: the size is saved with the state and restored", "[gui][scale][state]")
{
    JuceSession s;
    NocturneProcessor a;
    {
        auto editor = makeEditor (a);
        editor->setScale (1.25f);
    } // closing the editor keeps the size
    CHECK (a.getEditorScale() == 1.25f);
    const auto saved = saveState (a);

    NocturneProcessor b;
    loadState (b, saved);
    CHECK (b.getEditorScale() == 1.25f);
    auto editor = makeEditor (b);
    CHECK (editor->getWidth() == 1700);
    CHECK (editor->getHeight() == 1270);

    // A restore while the editor is open resizes it at the next refresh.
    NocturneProcessor c;
    c.setEditorScale (2.0f);
    loadState (b, saveState (c));
    editor->refresh();
    CHECK (editor->getWidth() == 2720);
    // A session without a size (older versions) keeps the current one.
    auto xml = juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize());
    xml->deleteAllChildElementsWithTagName ("EDITOR");
    juce::MemoryBlock noSize;
    juce::AudioProcessor::copyXmlToBinary (*xml, noSize);
    loadState (b, noSize);
    CHECK (b.getEditorScale() == 2.0f);
    // A size out of range is clamped, junk is ignored.
    xml->createNewChildElement ("EDITOR")->setAttribute ("scale", "9");
    juce::AudioProcessor::copyXmlToBinary (*xml, noSize);
    loadState (b, noSize);
    CHECK (b.getEditorScale() == 2.0f);
    xml->getChildByName ("EDITOR")->setAttribute ("scale", "0.5");
    juce::AudioProcessor::copyXmlToBinary (*xml, noSize);
    loadState (b, noSize);
    CHECK (b.getEditorScale() == 0.75f);
    b.setEditorScale (1.5f);
    for (const char* junk : { "big", "-", "+", "1.2x", "", ".", "e5", "nan", "inf" })
    {
        INFO ("scale=\"" << junk << "\"");
        xml->getChildByName ("EDITOR")->setAttribute ("scale", junk);
        juce::AudioProcessor::copyXmlToBinary (*xml, noSize);
        loadState (b, noSize);
        CHECK (b.getEditorScale() == 1.5f); // ignored, not read as 0
    }
    xml->getChildByName ("EDITOR")->setAttribute ("scale", "1.25");
    juce::AudioProcessor::copyXmlToBinary (*xml, noSize);
    loadState (b, noSize);
    CHECK (b.getEditorScale() == 1.25f);
}

TEST_CASE ("MIDI learn: loading a state does not mark the project modified; a real change does", "[gui][learn][state]")
{
    JuceSession s;
    NocturneProcessor src;
    REQUIRE (src.getMidiLearn().assign (20, idx (pid::lpfCutoff)));
    const auto withMappings = saveState (src);
    NocturneProcessor plain;
    const auto withoutMappings = saveState (plain);

    NocturneProcessor p;
    HostListener host;
    p.addListener (&host);
    tick (p);
    host.nonParameterChanges = 0;
    for (const auto* state : { &withMappings, &withoutMappings, &withMappings })
    {
        loadState (p, *state);
        tick (p);
        tick (p);
    }
    CHECK (host.nonParameterChanges == 0);

    // A restore on another thread (some hosts) is adopted the same way.
    std::thread restorer ([&] { loadState (p, withoutMappings); });
    restorer.join();
    tick (p);
    CHECK (host.nonParameterChanges == 0);

    // A real learn, assign or forget after a load still tells the host once.
    REQUIRE (p.getMidiLearn().assign (21, idx (pid::lpfRes)));
    tick (p);
    CHECK (host.nonParameterChanges == 1);
    prepare (p);
    REQUIRE (p.getMidiLearn().startLearn (idx (pid::osc1Level)));
    ccBlock (p, { { { 1, 22, 64 } } });
    tick (p);
    CHECK (host.nonParameterChanges == 2);
    REQUIRE (p.getMidiLearn().forget (idx (pid::lpfRes)));
    tick (p);
    CHECK (host.nonParameterChanges == 3);
    // A change made after a restore but before the timer runs is reported too.
    loadState (p, withMappings);
    REQUIRE (p.getMidiLearn().assign (23, idx (pid::lpfRes)));
    tick (p);
    CHECK (host.nonParameterChanges == 4);
    p.removeListener (&host);
}

TEST_CASE ("Undo / redo: write inside one gesture of their own, never nested in an open one", "[gui][undo]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& cutoff = paramOf (p, pid::lpfCutoff);
    cutoff.beginChangeGesture();
    cutoff.setValueNotifyingHost (0.3f);
    cutoff.endChangeGesture();
    const float edited = cutoff.getValue();

    struct Gestures final : juce::AudioProcessorParameter::Listener
    {
        int begins = 0, ends = 0, depth = 0, maxDepth = 0, valuesInside = 0, valuesOutside = 0;
        void parameterValueChanged (int, float) override { ++(depth > 0 ? valuesInside : valuesOutside); }
        void parameterGestureChanged (int, bool starting) override
        {
            ++(starting ? begins : ends);
            depth += starting ? 1 : -1;
            maxDepth = std::max (maxDepth, depth);
        }
    } g;
    cutoff.addListener (&g);
    REQUIRE (p.undoParameterChange());
    CHECK (g.begins == 1);
    CHECK (g.ends == 1);
    CHECK (g.valuesInside == 1);
    CHECK (g.valuesOutside == 0);
    REQUIRE (p.redoParameterChange());
    CHECK (g.begins == 2);
    CHECK (g.ends == 2);
    CHECK (g.valuesInside == 2);
    CHECK (cutoff.getValue() == edited);

    // While a control is held (any parameter), undo and redo do nothing.
    auto& res = paramOf (p, pid::lpfRes);
    res.beginChangeGesture();
    CHECK (p.getParameterUndo().gestureOpen());
    CHECK_FALSE (p.undoParameterChange());
    CHECK (cutoff.getValue() == edited);
    cutoff.beginChangeGesture(); // the user holds cutoff itself too
    CHECK_FALSE (p.undoParameterChange());
    CHECK (g.maxDepth == 1);     // never nested
    cutoff.endChangeGesture();
    res.endChangeGesture();
    CHECK_FALSE (p.getParameterUndo().gestureOpen());
    CHECK (p.undoParameterChange()); // released: works again
    const float undone = cutoff.getValue();
    res.beginChangeGesture(); // held again: redo waits too
    CHECK_FALSE (p.redoParameterChange());
    CHECK (cutoff.getValue() == undone);
    res.endChangeGesture();
    CHECK (p.redoParameterChange());
    CHECK (cutoff.getValue() == edited);
    CHECK (g.maxDepth == 1);
    cutoff.removeListener (&g);
}

TEST_CASE ("Undo / redo: gestures from another thread and across a state restore record nothing", "[gui][undo]")
{
    JuceSession s;
    NocturneProcessor p;
    auto& undo = p.getParameterUndo();
    auto& cutoff = paramOf (p, pid::lpfCutoff);

    std::thread other ([&] {
        cutoff.beginChangeGesture();
        cutoff.setValueNotifyingHost (0.25f);
        cutoff.endChangeGesture();
    });
    other.join();
    CHECK (cutoff.getValue() != 1.0f);
    CHECK_FALSE (undo.canUndo());
    CHECK_FALSE (undo.gestureOpen());

    // A gesture open while a session loads (message thread): no step from the
    // old value to the restored one, and undo is not blocked afterwards.
    const auto saved = saveState (p);
    cutoff.beginChangeGesture();
    cutoff.setValueNotifyingHost (0.6f);
    loadState (p, saved);
    cutoff.endChangeGesture();
    CHECK_FALSE (undo.canUndo());
    CHECK_FALSE (undo.gestureOpen());

    // The same with the restore on another thread: the history (here one
    // step) is cleared at the next timer tick, not before.
    cutoff.beginChangeGesture();
    cutoff.setValueNotifyingHost (0.4f);
    cutoff.endChangeGesture();
    REQUIRE (undo.canUndo());
    std::thread clearer ([&] { loadState (p, saved); });
    clearer.join();
    CHECK (undo.canUndo()); // the history is message-thread only: untouched by that thread
    tick (p);
    CHECK_FALSE (undo.canUndo());
    // A gesture held across an off-thread restore (ending on a new value) records nothing.
    cutoff.beginChangeGesture();
    cutoff.setValueNotifyingHost (0.7f);
    std::thread restorer ([&] { loadState (p, saved); });
    restorer.join();
    tick (p);
    cutoff.setValueNotifyingHost (0.8f);
    cutoff.endChangeGesture();
    CHECK_FALSE (undo.canUndo());

    // Ordinary gestures still record afterwards.
    cutoff.beginChangeGesture();
    cutoff.setValueNotifyingHost (0.1f);
    cutoff.endChangeGesture();
    CHECK (undo.canUndo());
}

TEST_CASE ("Retina: the panel cache is rendered at most at 4x", "[gui][scale][panel]")
{
    JuceSession s;
    CHECK (gui::PanelRenderer::maxRenderScale == 4.0f);
    CHECK (gui::PanelRenderer::sanitiseScale (6.0f) == 4.0f);
    CHECK (gui::PanelRenderer::sanitiseScale (4.0f) == 4.0f);
    CHECK (gui::PanelRenderer::sanitiseScale (3.0f) == 3.0f);
    gui::NocturneLookAndFeel lnf;
    gui::PanelRenderer renderer ({ lnf.scriptFont (gui::type::logoHeight) });
    juce::Image img (juce::Image::ARGB, 600, 480, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (6.0f));
        renderer.draw (g, { 0, 0, 100, 80 });
    }
    CHECK (renderer.getCachedScale() == 4.0f);
    // The 4x image still covers the whole area: the bottom-right corner is wood.
    const auto c = img.getPixelAt (596, 476);
    CHECK (c.getRed() > c.getBlue());
    CHECK (c.getAlpha() == 255);
}

TEST_CASE ("Retina: the panel cache re-renders at every editor and display scale and is blitted 1:1", "[gui][scale][panel]")
{
    JuceSession s;
    NocturneProcessor p;
    auto editor = makeEditor (p);
    auto& renderer = editor->getPanel().getPanelRenderer();

    struct Case
    {
        float editorScale, displayScale;
    };
    int renders = renderer.getRenderCount();
    for (auto c : { Case { 1.0f, 1.0f }, Case { 1.5f, 1.0f }, Case { 1.5f, 2.0f }, Case { 0.75f, 2.0f },
                    Case { 2.0f, 2.0f }, Case { 1.25f, 1.0f } })
    {
        INFO ("editor " << c.editorScale << " x display " << c.displayScale);
        editor->setScale (c.editorScale);
        const auto shot = renderOffscreen (*editor, c.displayScale);
        const float physical = c.editorScale * c.displayScale;
        CHECK (renderer.getRenderCount() == renders + 1); // a new physical size: one render
        renders = renderer.getRenderCount();
        renderOffscreen (*editor, c.displayScale);
        CHECK (renderer.getRenderCount() == renders); // a repaint reuses it
        CHECK (std::abs (renderer.getCachedScale() - physical) < 1.0e-4f);
        const auto& cached = renderer.prepare (1360, 1016, renderer.getCachedScale());
        CHECK (renderer.getRenderCount() == renders);
        CHECK (cached.getWidth() == juce::roundToInt (1360.0f * physical));
        CHECK (cached.getHeight() == juce::roundToInt (1016.0f * physical));
        CHECK (cached.getBounds() == shot.getBounds());
        // Frame pixels (no child draws there) are the cached pixels: no blurry, resampled blit.
        const int t = (int) std::floor ((float) gui::metrics::frameThickness * physical) - 1;
        int compared = 0, equal = 0;
        for (int x = 0; x < shot.getWidth() - 1; x += 5)
            for (int y : { 1, t / 2, t - 1, shot.getHeight() - 2 })
            {
                ++compared;
                equal += cached.getPixelAt (x, y) == shot.getPixelAt (x, y) ? 1 : 0;
            }
        CHECK (equal == compared);
    }
}

TEST_CASE ("Snapshots: the MIDI-learn glow on a knob", "[gui][snapshot][learn]")
{
    JuceSession s;
    NocturneProcessor p;
    {
        // The panel from the section table alone (as editor_default.png), so
        // parameters appended later do not move it; the Filter section with
        // Cutoff waiting for a CC.
        gui::NocturnePanel panel (p, p.getState(), gui::kPanelSections, false);
        panel.setLearningParameter (pid::lpfCutoff);
        const auto full = renderOffscreen (panel);
        juce::Rectangle<int> area;
        for (auto* c : panel.getChildren())
            if (auto* g = dynamic_cast<juce::GroupComponent*> (c); g != nullptr && g->getText() == "Filter")
                area = g->getBounds().expanded (12);
        REQUIRE_FALSE (area.isEmpty());
        checkSnapshot (full.getClippedImage (area).createCopy(), "midi_learn_glow.png");
    }
}

TEST_CASE ("Snapshots: the editor's corner at 150 %", "[gui][snapshot][scale]")
{
    JuceSession s;
    NocturneProcessor p;
    {
        // The top-left corner of the editor at 150 % (frame, Poly Mod), sharp at 1x display.
        auto editor = makeEditor (p);
        editor->setScale (1.5f);
        const auto full = renderOffscreen (*editor);
        REQUIRE (full.getWidth() == 2040);
        checkSnapshot (full.getClippedImage ({ 0, 0, 640, 400 }).createCopy(), "editor_scale_150_corner.png");
    }
}
