// The sequencer's step display and editor on the panel (#205 item 5): it shows
// the saved sequence, its length and the step playing; clicks, keys, the menu
// and accessibility edit the sequence through the processor (the lock-free
// hand-over a load uses), which then plays, saves and marks the project.
#include <catch2/catch_test_macros.hpp>

#include <set>

#include "LiveAccessibility.h"
#include "dsp/sequencing/SequenceEdit.h"
#include "gui/DesignSystem.h"
#include "gui/NocturnePanel.h"
#include "gui/PanelSections.h"
#include "gui/StepEditor.h"
#include "plugin/PluginProcessor.h"

using namespace nocturne;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

dsp::SeqStep chord (std::initializer_list<int> ns, int vel = 90)
{
    dsp::SeqStep s;
    for (int n : ns)
        REQUIRE (s.addNote (n, vel));
    return s;
}

dsp::SeqPattern demo()
{
    dsp::SeqPattern p;
    p.length = 5;
    p.steps[0] = chord ({ 60, 64, 67 });
    p.steps[1] = dsp::SeqStep::makeTie();
    p.steps[2] = dsp::SeqStep::makeRest();
    p.steps[3] = chord ({ 62 });
    p.steps[4] = chord ({ 49 });
    return p;
}

juce::MouseEvent mouseAt (juce::Component& c, juce::Point<int> pos, juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier,
                          int clicks = 1)
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(), mods, 1.0f, 0.0f, 0.0f,
                             0.0f, 0.0f, &c, &c, now, pos.toFloat(), now, clicks, false);
}

struct Rig
{
    JuceSession s;
    NocturneProcessor p;
    gui::NocturnePanel panel { p, p.getState() };
    gui::StepEditor& steps;

    Rig() : steps (*panel.getStepEditor())
    {
        p.setPlayConfigDetails (0, 2, 48000.0, 6000);
        p.prepareToPlay (48000.0, 6000);
        p.setSequence (demo());
        steps.refresh();
    }
    ~Rig() { p.releaseResources(); }

    void block (int n)
    {
        juce::AudioBuffer<float> buf (2, n);
        juce::MidiBuffer midi;
        p.processBlock (buf, midi);
    }
    void set (const char* id, float v)
    {
        auto* prm = p.getState().getParameter (id);
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    }
    bool key (int code, juce::ModifierKeys mods = {}, juce::juce_wchar ch = 0)
    {
        return steps.keyPressed (juce::KeyPress (code, mods, ch));
    }
};
} // namespace

TEST_CASE ("Step editor: in the Sequencer section, beside its switches, overlapping nothing (#205)", "[gui][steps][layout]")
{
    Rig r;
    auto& steps = r.steps;
    CHECK (steps.getComponentID() == gui::NocturnePanel::stepEditorId);
    CHECK (state::indexOf (steps.getComponentID().toStdString()) == std::nullopt); // not a parameter
    auto* group = dynamic_cast<juce::GroupComponent*> (steps.getParentComponent());
    REQUIRE (group != nullptr);
    CHECK (group->getText() == "Sequencer");
    CHECK (group->getLocalBounds().withTrimmedTop (gui::metrics::sectionTitleBand).contains (steps.getBounds()));
    for (const char* id : { pid::seqOn, pid::seqRecord, pid::seqRestTie, pid::seqStepBack })
    {
        auto* sw = r.panel.findControl (id);
        REQUIRE (sw != nullptr);
        CHECK (sw->getParentComponent() == group);
        CHECK_FALSE (sw->getBounds().intersects (steps.getBounds()));
        CHECK (sw->getX() < steps.getX()); // the switches first, then the steps
    }
    // 64 cells in 4 rows of 16, inside the editor, none overlapping, all over the caption.
    for (int i = 0; i < dsp::kSeqMaxSteps; ++i)
    {
        INFO ("step " << i + 1);
        const auto c = steps.cellArea (i);
        CHECK (steps.getLocalBounds().contains (c));
        CHECK (c.getBottom() <= steps.captionArea().getY());
        CHECK (steps.getStepComponent (i).getBounds() == c);
        CHECK (c.getWidth() >= 20);
        if (i % gui::StepEditor::columns != 0)
            CHECK (c.getX() >= steps.cellArea (i - 1).getRight());
        if (i >= gui::StepEditor::columns)
            CHECK (c.getY() >= steps.cellArea (i - gui::StepEditor::columns).getBottom());
        CHECK (steps.stepAt (c.getCentre()) == i);
    }
    CHECK (steps.captionArea().getBottom() <= steps.getHeight());
    CHECK (steps.stepAt (steps.captionArea().getCentre()) == -1);
    // A note name fits its cell in the panel's font.
    const auto font = r.panel.getNocturneLookAndFeel().labelFont (gui::type::legendHeight, 0.0f);
    CHECK (juce::GlyphArrangement::getStringWidth (font, "C#-1") < (float) steps.cellArea (0).getWidth() - 2.0f);
}

TEST_CASE ("Step editor: shows the sequence, its length and the step playing (#205)", "[gui][steps]")
{
    Rig r;
    auto& steps = r.steps;
    CHECK (steps.getShownPattern() == demo());
    CHECK (steps.captionText() == "STEPS: LENGTH 5");
    CHECK (gui::StepEditor::cellText (demo(), 0) == "C4");
    CHECK (gui::StepEditor::cellText (demo(), 1).isEmpty());
    CHECK (gui::StepEditor::cellText (demo(), 4) == "C#3");
    CHECK (gui::StepEditor::describeStep (demo(), 0) == "C4 E4 G4");
    CHECK (gui::StepEditor::describeStep (demo(), 1) == "Tie");
    CHECK (gui::StepEditor::describeStep (demo(), 2) == "Rest");
    CHECK (gui::StepEditor::describeStep (demo(), 3) == "D4");
    CHECK (gui::StepEditor::describeStep (demo(), 5) == "Not in the sequence");
    CHECK (gui::StepEditor::describeStep (demo(), 63) == "Not in the sequence");

    // A change from elsewhere (a recording, NRPN, a load) shows at the next poll.
    auto other = demo();
    other.length = 2;
    for (int i = 2; i < dsp::kSeqMaxSteps; ++i)
        other.steps[(size_t) i] = {};
    r.p.setSequence (other);
    CHECK (steps.getShownPattern() == demo());
    steps.refresh();
    CHECK (steps.getShownPattern() == other);
    CHECK (steps.captionText() == "STEPS: LENGTH 2");
    r.p.setSequence ({});
    steps.refresh();
    CHECK (steps.captionText() == "STEPS: EMPTY");
    r.p.setSequence (demo());
    steps.refresh();

    // The playing step: none while Play is off, then each step in turn
    // (free-running at 120 BPM, 16ths: a step every 6000 samples at 48 kHz).
    r.block (64);
    steps.refresh();
    CHECK (steps.getShownPlayingStep() == -1);
    r.set (pid::seqOn, 1.0f);
    std::vector<int> seen;
    for (int b = 0; b < 7; ++b)
    {
        r.block (6000);
        steps.refresh();
        seen.push_back (steps.getShownPlayingStep());
    }
    CHECK (seen == std::vector<int> { 0, 1, 2, 3, 4, 0, 1 });
    r.set (pid::seqOn, 0.0f);
    r.block (64);
    steps.refresh();
    CHECK (steps.getShownPlayingStep() == -1);
}

TEST_CASE ("Step editor: keys, clicks, the wheel and the menu edit the sequence the processor plays (#205)", "[gui][steps][edit]")
{
    Rig r;
    auto& steps = r.steps;
    auto want = demo();
    const auto shownAndSaved = [&] {
        CHECK (steps.getShownPattern() == want);
        CHECK (r.p.getSequence() == want);
    };

    // Keys: select step 3 (a rest), make it a note (the nearest note before it: C4), move it.
    REQUIRE (steps.getSelectedStep() == 0);
    CHECK (r.key (juce::KeyPress::rightKey));
    CHECK (r.key (juce::KeyPress::rightKey));
    CHECK (steps.getSelectedStep() == 2);
    CHECK (r.key (juce::KeyPress::returnKey));
    want.steps[2] = chord ({ 60 }, dsp::seqedit::kEditVelocity);
    shownAndSaved();
    CHECK (r.key (juce::KeyPress::upKey));
    CHECK (r.key (juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier));
    want.steps[2] = chord ({ 73 }, dsp::seqedit::kEditVelocity);
    shownAndSaved();
    CHECK (r.key (juce::KeyPress::downKey));
    want.steps[2] = chord ({ 72 }, dsp::seqedit::kEditVelocity);
    shownAndSaved();
    CHECK (r.key ('t', {}, 't'));
    want.steps[2] = dsp::SeqStep::makeTie();
    shownAndSaved();
    CHECK (r.key (juce::KeyPress::deleteKey));
    want.steps[2] = dsp::SeqStep::makeRest();
    shownAndSaved();
    // L ends the sequence at the selected step; End selects the last step.
    CHECK (r.key ('l', {}, 'l'));
    want.length = 3;
    want.steps[3] = want.steps[4] = {};
    shownAndSaved();
    CHECK (r.key (juce::KeyPress::homeKey));
    CHECK (steps.getSelectedStep() == 0);
    CHECK (r.key (juce::KeyPress::endKey));
    CHECK (steps.getSelectedStep() == 2);
    CHECK (r.key (juce::KeyPress::leftKey));
    CHECK (steps.getSelectedStep() == 1);
    // Cmd / Ctrl keys go on to the editor and the host (undo, ...).
    CHECK_FALSE (r.key ('z', juce::ModifierKeys::commandModifier, 'z'));
    CHECK_FALSE (r.key (juce::KeyPress::backspaceKey, juce::ModifierKeys::ctrlModifier));

    // Mouse: a click selects; a double-click past the end makes a note step there (lengthening).
    steps.mouseDown (mouseAt (steps, steps.cellArea (6).getCentre()));
    CHECK (steps.getSelectedStep() == 6);
    CHECK (r.p.getSequence() == want); // a click alone changes nothing
    steps.mouseDoubleClick (mouseAt (steps, steps.cellArea (6).getCentre(), juce::ModifierKeys::leftButtonModifier, 2));
    want.length = 7;
    want.steps[3] = want.steps[4] = want.steps[5] = dsp::SeqStep::makeRest();
    want.steps[6] = chord ({ 60 }, dsp::seqedit::kEditVelocity); // C4: step 1's first note, the nearest note step before
    shownAndSaved();
    // The wheel moves its notes; a double-click on a note step makes it a rest.
    steps.mouseWheelMove (mouseAt (steps, steps.cellArea (6).getCentre()), juce::MouseWheelDetails { 0.0f, 0.5f, false, false, false });
    want.steps[6].notes[0] = 61;
    shownAndSaved();
    steps.mouseDoubleClick (mouseAt (steps, steps.cellArea (6).getCentre(), juce::ModifierKeys::leftButtonModifier, 2));
    want.steps[6] = dsp::SeqStep::makeRest();
    shownAndSaved();

    // The menu: a right-click opens it for that step; Note sets one note, Add / Remove builds a chord.
    juce::PopupMenu got;
    int menus = 0;
    steps.onStepMenu = [&] (juce::PopupMenu m) {
        got = std::move (m);
        ++menus;
    };
    steps.mouseDown (mouseAt (steps, steps.cellArea (0).getCentre(), juce::ModifierKeys::rightButtonModifier));
    CHECK (menus == 1);
    CHECK (steps.getSelectedStep() == 0);
    std::set<int> ids;
    for (juce::PopupMenu::MenuItemIterator it (got, true); it.next();)
        if (it.getItem().itemID != 0)
            ids.insert (it.getItem().itemID);
    for (int id : { (int) gui::StepEditor::restItem, (int) gui::StepEditor::tieItem, (int) gui::StepEditor::endHereItem,
                    gui::StepEditor::firstNoteItem + 0, gui::StepEditor::firstNoteItem + 127,
                    gui::StepEditor::firstToggleItem + 0, gui::StepEditor::firstToggleItem + 127 })
        CHECK (ids.count (id) == 1);
    CHECK (ids.size() == 3 + 2 * 128);
    steps.handleStepMenu (gui::StepEditor::firstNoteItem + 48);
    want.steps[0] = chord ({ 48 });
    shownAndSaved();
    steps.handleStepMenu (gui::StepEditor::firstToggleItem + 55);
    steps.handleStepMenu (gui::StepEditor::firstToggleItem + 63);
    want.steps[0] = chord ({ 48, 55, 63 });
    shownAndSaved();
    steps.handleStepMenu (gui::StepEditor::firstToggleItem + 55);
    want.steps[0] = chord ({ 48, 63 });
    shownAndSaved();
    steps.handleStepMenu (gui::StepEditor::tieItem);
    want.steps[0] = dsp::SeqStep::makeTie();
    shownAndSaved();
    steps.handleStepMenu (gui::StepEditor::restItem);
    want.steps[0] = dsp::SeqStep::makeRest();
    shownAndSaved();

    // What plays: step 1 set to D5 from the menu sounds D5 when Play goes on.
    steps.selectStep (0);
    steps.handleStepMenu (gui::StepEditor::firstNoteItem + 74);
    r.set (pid::seqOn, 1.0f);
    r.block (64);
    std::set<int> gated;
    for (int v = 0; v < dsp::SynthEngine::kNumVoices; ++v)
        if (r.p.getEngine().getVoice (v).isGateOn())
            gated.insert (r.p.getEngine().getVoice (v).getNote());
    CHECK (gated == std::set<int> { 74 });
}

TEST_CASE ("Step editor: refuses edits while step entry owns the sequence, and says so (#205)", "[gui][steps][edit][record]")
{
    Rig r;
    auto& steps = r.steps;
    r.set (pid::seqRecord, 1.0f);
    steps.refresh();
    CHECK_FALSE (steps.isEditable());
    CHECK (r.key (juce::KeyPress::deleteKey)); // taken, but nothing changes
    CHECK_FALSE (steps.makeRest());
    CHECK_FALSE (steps.setNote (70));
    CHECK (r.p.getSequence() == demo());
    // The menu's edits are disabled.
    const auto menu = steps.createStepMenu();
    for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
        if (it.getItem().itemID != 0)
        {
            INFO ("item " << it.getItem().itemID);
            CHECK_FALSE (it.getItem().isEnabled);
        }
    r.set (pid::seqRecord, 0.0f);
    steps.refresh();
    CHECK (steps.isEditable());
    CHECK (steps.makeRest());
}

TEST_CASE ("Step editor: an edit marks the project as changed and survives a save and load (#205)", "[gui][steps][edit][dirty][state]")
{
    struct Listener final : juce::AudioProcessorListener
    {
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override
        {
            if (d.nonParameterStateChanged)
                ++changes;
        }
        int changes = 0;
    } listener;
    Rig r;
    r.block (64);
    r.p.getMessageTimer().timerCallback();
    r.p.addListener (&listener);
    r.steps.selectStep (1);
    CHECK (r.steps.setNote (65));
    r.p.getMessageTimer().timerCallback();
    CHECK (listener.changes == 1);
    r.p.getMessageTimer().timerCallback();
    CHECK (listener.changes == 1);
    CHECK_FALSE (r.steps.setNote (65)); // the same again: nothing to tell
    r.p.getMessageTimer().timerCallback();
    CHECK (listener.changes == 1);

    juce::MemoryBlock mb;
    r.p.getStateInformation (mb);
    r.p.removeListener (&listener);
    NocturneProcessor restored;
    restored.setStateInformation (mb.getData(), (int) mb.getSize());
    auto want = demo();
    want.steps[1] = chord ({ 65 }, dsp::seqedit::kEditVelocity);
    CHECK (restored.getSequence() == want);
    gui::NocturnePanel panel (restored, restored.getState());
    REQUIRE (panel.getStepEditor() != nullptr);
    CHECK (panel.getStepEditor()->getShownPattern() == want);
}

TEST_CASE ("Step editor: every step is announced with its notes; the editor is one focus stop (#205)", "[gui][steps][a11y]")
{
    Rig r;
    auto& steps = r.steps;
    testing::OnDesktop onDesktop (r.panel);
    const bool live = onDesktop.liveOrWarn();

    CHECK (steps.getWantsKeyboardFocus());
    CHECK (steps.getTitle() == "Sequence Steps");
    CHECK (steps.getDescription() == "Sequencer: Steps");
    CHECK (steps.getHelpText().isNotEmpty());
    auto handler = steps.createAccessibilityHandler();
    REQUIRE (handler != nullptr);
    CHECK (handler->getRole() == juce::AccessibilityRole::list);
    REQUIRE (handler->getValueInterface() != nullptr);
    CHECK (handler->getValueInterface()->getCurrentValueAsString() == "Step 1 of 5: C4 E4 G4");
    steps.selectStep (2);
    CHECK (handler->getValueInterface()->getCurrentValueAsString() == "Step 3 of 5: Rest");

    for (int i = 0; i < dsp::kSeqMaxSteps; ++i)
    {
        INFO ("step " << i + 1);
        auto& cell = steps.getStepComponent (i);
        CHECK (cell.getTitle() == "Step " + juce::String (i + 1));
        CHECK_FALSE (cell.getWantsKeyboardFocus()); // one focus stop: the arrows move inside
        CHECK (cell.isAccessible());
        auto h = cell.createAccessibilityHandler();
        REQUIRE (h != nullptr);
        CHECK (h->getRole() == juce::AccessibilityRole::listItem);
        REQUIRE (h->getValueInterface() != nullptr);
        CHECK (h->getValueInterface()->isReadOnly());
        CHECK (h->getValueInterface()->getCurrentValueAsString() == gui::StepEditor::describeStep (demo(), i));
        if (live)
        {
            auto* lh = cell.getAccessibilityHandler();
            REQUIRE (lh != nullptr);
            CHECK (lh->getTitle() == "Step " + juce::String (i + 1));
            CHECK_FALSE (lh->isIgnored());
        }
    }
    // A press selects the step; the menu action opens its menu.
    auto h4 = steps.getStepComponent (3).createAccessibilityHandler();
    REQUIRE (h4->getActions().invoke (juce::AccessibilityActionType::press));
    CHECK (steps.getSelectedStep() == 3);
    int menus = 0;
    steps.onStepMenu = [&] (juce::PopupMenu) { ++menus; };
    auto h5 = steps.getStepComponent (4).createAccessibilityHandler();
    REQUIRE (h5->getActions().invoke (juce::AccessibilityActionType::showMenu));
    CHECK (steps.getSelectedStep() == 4);
    CHECK (menus == 1);
    // The playing step says so.
    r.set (pid::seqOn, 1.0f);
    r.block (6000);
    steps.refresh();
    CHECK (steps.getStepComponent (0).createAccessibilityHandler()->getValueInterface()->getCurrentValueAsString()
           == "C4 E4 G4, playing");
}
