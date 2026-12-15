// The sequencer's step display and editor on the panel (#205 item 5): it shows
// the saved sequence, its length and the step playing; clicks, keys, the menu
// and accessibility edit the sequence through the processor (the lock-free
// hand-over a load uses), which then plays, saves and marks the project.
#include <catch2/catch_test_macros.hpp>

#include <set>
#include <vector>

#include "LiveAccessibility.h"
#include "gui/AccessibilityEvents.h"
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

TEST_CASE ("Step editor: the wheel moves the hovered step a semitone per notch; trackpad travel accumulates (#205 review S3)", "[gui][steps][edit][wheel]")
{
    Rig r;
    auto& steps = r.steps;
    auto want = demo();
    const auto wheel = [&] (int step, float dy, bool reversed = false, bool smooth = false, bool inertial = false) {
        juce::MouseWheelDetails d {};
        d.deltaY = dy;
        d.isReversed = reversed;
        d.isSmooth = smooth;
        d.isInertial = inertial;
        steps.mouseWheelMove (mouseAt (steps, steps.cellArea (step).getCentre()), d);
    };
    const auto noteAt = [&] (int step) { return r.p.getSequence().steps[(size_t) step].notes[0]; };

    // G12: the wheel over a step that is not selected selects that step and edits it alone.
    REQUIRE (steps.getSelectedStep() == 0);
    wheel (3, 0.5f);
    CHECK (steps.getSelectedStep() == 3);
    want.steps[3] = chord ({ 63 });
    CHECK (r.p.getSequence() == want);
    // A mouse notch: one semitone whatever its size; a reversed wheel goes the other way.
    wheel (3, 1.0f);
    CHECK (noteAt (3) == 64);
    wheel (3, 0.5f, true);
    CHECK (noteAt (3) == 63);
    wheel (3, -0.5f);
    CHECK (noteAt (3) == 62);

    // A trackpad: twenty small events of 0.02 (0.4 in all) make one semitone, not twenty.
    for (int i = 0; i < 20; ++i)
        wheel (3, 0.02f, false, true);
    CHECK (noteAt (3) == 63);
    // The rest carries on: 0.15 more (0.30 of travel since the last semitone) makes another.
    for (int i = 0; i < 5; ++i)
        wheel (3, 0.03f, false, true);
    CHECK (noteAt (3) == 64);
    // A reversed trackpad (natural scrolling) goes the other way; a change of direction starts again.
    for (int i = 0; i < 10; ++i)
        wheel (3, 0.03f, true, true);
    CHECK (noteAt (3) == 63);
    // One big swipe: a semitone per 0.25.
    wheel (3, 0.76f, false, true);
    CHECK (noteAt (3) == 66);
    // A change of direction starts the travel again: back 0.1 then 0.2 more is a semitone down.
    wheel (3, 0.2f, false, true);
    wheel (3, -0.1f, false, true);
    wheel (3, -0.2f, false, true);
    CHECK (noteAt (3) == 65);
    wheel (3, 0.26f, false, true);
    CHECK (noteAt (3) == 66);
    // The coasting after a swipe (inertial events) moves nothing.
    for (int i = 0; i < 30; ++i)
        wheel (3, 0.2f, false, true, true);
    CHECK (noteAt (3) == 66);
    // Travel gathered on one step does not move another.
    wheel (3, 0.2f, false, true);
    wheel (4, 0.1f, false, true);
    CHECK (noteAt (3) == 66);
    CHECK (noteAt (4) == 49);
    CHECK (steps.getSelectedStep() == 4);
    // Outside the cells, or with no vertical travel, nothing happens.
    const auto before = r.p.getSequence();
    steps.mouseWheelMove (mouseAt (steps, { 0, steps.getHeight() - 1 }), juce::MouseWheelDetails { 0.0f, 1.0f, false, false, false });
    wheel (4, 0.0f);
    CHECK (r.p.getSequence() == before);

    // Carry-over (review nit 1): 0.2, 0.2, 0.1 on a fresh step is two semitones
    // (0.4: one, 0.15 kept; 0.25: another); without the carry it would be one.
    wheel (0, 0.2f, false, true);
    wheel (0, 0.2f, false, true);
    wheel (0, 0.1f, false, true);
    CHECK (r.p.getSequence().steps[0] == chord ({ 62, 66, 69 }));

    // At the range edge (review nit 3) a swipe worth two semitones moves as far as there is room.
    steps.selectStep (4);
    REQUIRE (steps.setNote (126));
    wheel (4, 0.6f, false, true);
    CHECK (noteAt (4) == 127);
    wheel (4, 0.3f, false, true);
    CHECK (noteAt (4) == 127);
    REQUIRE (steps.setNote (1));
    wheel (4, -0.6f, false, true);
    CHECK (noteAt (4) == 0);
    // A chord is limited by its highest note.
    steps.selectStep (0);
    REQUIRE (steps.transpose (125 - 69));
    CHECK (r.p.getSequence().steps[0] == chord ({ 62 + 56, 66 + 56, 125 }));
    wheel (0, 0.6f, false, true);
    CHECK (r.p.getSequence().steps[0] == chord ({ 62 + 58, 66 + 58, 127 }));
}

TEST_CASE ("Step editor: every menu item does what it says, and is enabled only where it can (#205 review N1)", "[gui][steps][edit][menu]")
{
    Rig r;
    auto& steps = r.steps;
    const auto itemEnabled = [&] (int id) {
        const auto menu = steps.createStepMenu();
        int found = 0;
        bool enabled = false;
        for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
            if (it.getItem().itemID == id)
            {
                ++found;
                enabled = it.getItem().isEnabled;
            }
        CHECK (found == 1);
        return enabled;
    };

    // Every Note item: the step becomes that one note (velocity kept), 0..127 alike (D4).
    steps.selectStep (0);
    for (int n = 0; n < 128; ++n)
    {
        INFO ("note " << n);
        steps.handleStepMenu (gui::StepEditor::firstNoteItem + n);
        CHECK (r.p.getSequence().steps[0] == chord ({ n }));
        CHECK (steps.getShownPattern().steps[0] == chord ({ n }));
    }
    // Every Add / Remove item: adds the note to the step, and again removes it.
    steps.selectStep (3);
    for (int n = 0; n < 128; ++n)
    {
        INFO ("note " << n);
        steps.handleStepMenu (gui::StepEditor::firstNoteItem + 62);
        steps.handleStepMenu (gui::StepEditor::firstToggleItem + n);
        if (n == 62)
        {
            CHECK (r.p.getSequence().steps[3] == dsp::SeqStep::makeRest()); // its only note removed
            r.p.setSequence (demo()); // back to the chord of velocity 90 (a rest's new note gets 100)
            steps.refresh();
            continue;
        }
        CHECK (r.p.getSequence().steps[3] == chord ({ 62, n }));
        steps.handleStepMenu (gui::StepEditor::firstToggleItem + n);
        CHECK (r.p.getSequence().steps[3] == chord ({ 62 }));
    }

    // G6: on a full chord (six notes) Add is disabled for the other notes; Remove and Note stay.
    steps.selectStep (1);
    for (int n : { 60, 62, 64, 65, 67, 69 })
        steps.handleStepMenu (gui::StepEditor::firstToggleItem + n);
    REQUIRE (r.p.getSequence().steps[1].count == dsp::kSeqMaxNotes);
    CHECK_FALSE (itemEnabled (gui::StepEditor::firstToggleItem + 71));
    CHECK_FALSE (itemEnabled (gui::StepEditor::firstToggleItem + 0));
    CHECK (itemEnabled (gui::StepEditor::firstToggleItem + 64));
    CHECK (itemEnabled (gui::StepEditor::firstNoteItem + 71));
    const auto full = r.p.getSequence();
    steps.handleStepMenu (gui::StepEditor::firstToggleItem + 71); // refused all the same
    CHECK (r.p.getSequence() == full);
    // With five notes Add is enabled again.
    steps.handleStepMenu (gui::StepEditor::firstToggleItem + 64);
    CHECK (itemEnabled (gui::StepEditor::firstToggleItem + 71));

    // G14: End Sequence Here is disabled on the step that already ends it.
    steps.selectStep (4);
    CHECK_FALSE (itemEnabled (gui::StepEditor::endHereItem));
    steps.selectStep (3);
    CHECK (itemEnabled (gui::StepEditor::endHereItem));
    steps.selectStep (9);
    CHECK (itemEnabled (gui::StepEditor::endHereItem)); // past the end: lengthens
    steps.handleStepMenu (gui::StepEditor::endHereItem);
    CHECK (r.p.getSequence().length == 10);
    CHECK_FALSE (itemEnabled (gui::StepEditor::endHereItem));
}

TEST_CASE ("Step editor: its spoken value never reads past the length, and a change made elsewhere is announced (#205 review N4, N5)", "[gui][steps][a11y]")
{
    Rig r;
    auto& steps = r.steps;
    testing::OnDesktop onDesktop (r.panel);
    const bool live = onDesktop.liveOrWarn();
    auto handler = steps.createAccessibilityHandler();
    REQUIRE (handler != nullptr);
    const auto value = [&] { return handler->getValueInterface()->getCurrentValueAsString(); };

    steps.selectStep (4);
    CHECK (value() == "Step 5 of 5: C#3");
    steps.selectStep (19);
    CHECK (value() == "Step 20 (sequence length 5): Not in the sequence");
    r.p.setSequence ({});
    steps.refresh();
    steps.selectStep (0);
    CHECK (value() == "Step 1 (the sequence is empty): Not in the sequence");

    // G13: a sequence changed elsewhere (a load, recording, an NRPN) is announced once.
    gui::a11y::ScopedEventRecorder rec;
    auto other = demo();
    other.steps[2] = chord ({ 70 });
    r.p.setSequence (other);
    steps.refresh();
    steps.refresh(); // nothing new: nothing more
    if (live)
    {
        CHECK (rec.count (steps, juce::AccessibilityEvent::valueChanged) == 1);
        CHECK (rec.lastValue (steps) == "Step 1 of 5: C4 E4 G4");
    }
    CHECK (steps.getShownPattern() == other);
    // Only the playing step moving is not a change of the sequence: not announced.
    rec.clear();
    r.set (pid::seqOn, 1.0f);
    r.block (6000);
    steps.refresh();
    CHECK (steps.getShownPlayingStep() == 0);
    if (live)
        CHECK (rec.count (steps, juce::AccessibilityEvent::valueChanged) == 0);
}

TEST_CASE ("Step editor: the widest note name fits a cell at 1x (#205 review N6)", "[gui][steps][layout]")
{
    Rig r;
    const auto font = r.steps.cellFont();
    for (const char* name : { "C#-1", "G#9", "C#4" })
    {
        INFO (name);
        juce::GlyphArrangement ga;
        ga.addLineOfText (font, name, 0.0f, 0.0f);
        CHECK (ga.getBoundingBox (0, -1, true).getWidth() <= (float) (gui::metrics::stepCellWidth - 2));
    }
    CHECK (gui::StepEditor::cellText (demo(), 4) == "C#3");
}

TEST_CASE ("Step editor: an edit while playing keeps the step playing; cutting the sequence short before it blanks it until the next step (#205 review N2)", "[gui][steps][edit][seq]")
{
    Rig r;
    r.set (pid::seqOn, 1.0f);
    for (int b = 0; b < 3; ++b)
        r.block (6000);
    r.block (100); // into step 4 (a step is 6000 samples here)
    REQUIRE (r.p.getPlayingStep() == 3);
    // An edit of another step: the position goes on (no load restarts it).
    r.steps.selectStep (0);
    REQUIRE (r.steps.setNote (59));
    r.block (64);
    CHECK (r.p.getPlayingStep() == 3);
    r.steps.refresh();
    CHECK (r.steps.getShownPlayingStep() == 3);
    // Ending the sequence before the step playing: no step plays until the next one.
    r.steps.selectStep (1);
    REQUIRE (r.steps.endHere());
    r.block (64);
    CHECK (r.p.getPlayingStep() == -1);
    r.block (6000);
    CHECK (r.p.getPlayingStep() >= 0);
    CHECK (r.p.getPlayingStep() < 2);
}

TEST_CASE ("Step editor: End Sequence Here sets the length; other edits only need it to reach the step (#205 review SF-A)", "[gui][steps][edit]")
{
    JuceSession s;
    dsp::SeqPattern p = demo();
    std::vector<dsp::SeqLengthRule> rules;
    gui::StepEditor::Source src;
    src.read = [&p] { return p; };
    src.edit = [&] (const std::function<void (dsp::SeqPattern&)>& change, dsp::SeqLengthRule rule) {
        change (p);
        rules.push_back (rule);
        return true;
    };
    src.playingStep = [] { return -1; };
    src.editable = [] { return true; };
    gui::StepEditor steps (src);
    steps.refresh();
    steps.selectStep (9);
    CHECK (steps.makeNoteStep());
    CHECK (steps.endHere());
    steps.selectStep (2);
    CHECK (steps.endHere());
    CHECK (steps.setNote (70));
    CHECK (rules == std::vector<dsp::SeqLengthRule> { dsp::SeqLengthRule::atLeast, dsp::SeqLengthRule::exact,
                                                      dsp::SeqLengthRule::exact, dsp::SeqLengthRule::atLeast });
}
