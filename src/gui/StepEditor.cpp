#include "StepEditor.h"

#include <algorithm>

#include "AccessibilityEvents.h"
#include "DesignSystem.h"
#include "NocturneLookAndFeel.h"
#include "dsp/sequencing/SequenceEdit.h"
#include "plugin/ParameterText.h"

namespace nocturne::gui
{
namespace
{
constexpr int kTimerHz = 30;
constexpr int kGridWidth = StepEditor::columns * metrics::stepCellWidth + (StepEditor::columns / 4 - 1) * metrics::stepGroupGap;
constexpr int kGridHeight = StepEditor::rows * metrics::stepCellHeight;
constexpr int kGridTop = 2;

bool inSequence (const dsp::SeqPattern& p, int step) { return step >= 0 && step < p.length; }
} // namespace

//==============================================================================
/** One step, for assistive technology: no painting, no mouse, no focus (the
    editor draws the cells and takes the keys). */
class StepEditor::StepCell final : public juce::Component
{
public:
    StepCell (StepEditor& e, int i) : editor (e), index (i)
    {
        setInterceptsMouseClicks (false, false);
        setWantsKeyboardFocus (false);
        setTitle ("Step " + juce::String (i + 1));
    }

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        class Value final : public juce::AccessibilityTextValueInterface
        {
        public:
            explicit Value (StepCell& c) : cell (c) {}
            bool isReadOnly() const override { return true; }
            juce::String getCurrentValueAsString() const override { return cell.valueText(); }
            void setValueAsString (const juce::String&) override {}

        private:
            StepCell& cell;
        };
        return std::make_unique<juce::AccessibilityHandler> (
            *this, juce::AccessibilityRole::listItem,
            juce::AccessibilityActions()
                .addAction (juce::AccessibilityActionType::press,
                            [this] {
                                editor.selectStep (index);
                                editor.grabKeyboardFocus();
                            })
                .addAction (juce::AccessibilityActionType::showMenu,
                            [this] {
                                editor.selectStep (index);
                                editor.showStepMenu();
                            }),
            juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
    }

    juce::String valueText() const
    {
        auto text = describeStep (editor.shown, index);
        if (index == editor.shownPlaying)
            text << ", playing";
        return text;
    }

private:
    StepEditor& editor;
    const int index;
};

//==============================================================================
/** The editor's value for assistive technology: the selected step. */
class StepEditor::GridValue final : public juce::AccessibilityTextValueInterface
{
public:
    explicit GridValue (StepEditor& e) : editor (e) {}
    bool isReadOnly() const override { return true; }
    juce::String getCurrentValueAsString() const override
    {
        const int len = editor.shown.length;
        const auto step = "Step " + juce::String (editor.selected + 1);
        const auto where = len == 0 ? juce::String (" (the sequence is empty)")
                         : editor.selected < len ? " of " + juce::String (len)
                                                 : " (sequence length " + juce::String (len) + ")";
        return step + where + ": " + editor.cells[(size_t) editor.selected]->valueText();
    }
    void setValueAsString (const juce::String&) override {}

private:
    StepEditor& editor;
};

//==============================================================================
StepEditor::StepEditor (Source s) : source (std::move (s))
{
    setWantsKeyboardFocus (true);
    setTitle ("Sequence Steps");
    setHelpText ("Left / Right select a step. Up / Down move its notes a semitone (Shift: an octave). "
                 "Return: a note; Delete: a rest; T: a tie; L: end the sequence here. "
                 "Double-click toggles note and rest; right-click for every note.");
    for (int i = 0; i < dsp::kSeqMaxSteps; ++i)
    {
        cells.push_back (std::make_unique<StepCell> (*this, i));
        addAndMakeVisible (*cells.back());
    }
    refresh();
    startTimerHz (kTimerHz);
}

StepEditor::~StepEditor()
{
    stopTimer();
}

bool StepEditor::isEditable() const
{
    return isEnabled() && source.edit != nullptr && (source.editable == nullptr || source.editable());
}

void StepEditor::refresh()
{
    const auto pattern = source.read != nullptr ? source.read() : dsp::SeqPattern {};
    const int playing = source.playingStep != nullptr ? source.playingStep() : -1;
    const bool editable = isEditable();
    if (pattern == shown && playing == shownPlaying && editable == shownEditable)
        return;
    const bool patternChanged = ! (pattern == shown);
    const bool contentChanged = patternChanged || editable != shownEditable;
    const int wasPlaying = shownPlaying;
    shown = pattern;
    shownPlaying = playing;
    shownEditable = editable;
    if (contentChanged)
        repaint();
    else
    {
        // Only the playing step moved: repaint its old and new cell.
        repaintStep (wasPlaying);
        repaintStep (playing);
    }
    if (patternChanged)
        announce(); // screen readers hear a change made elsewhere (recording, NRPN, a load)
}

void StepEditor::announce()
{
    a11y::notify (*this, juce::AccessibilityEvent::valueChanged);
}

void StepEditor::repaintStep (int step)
{
    if (step >= 0 && step < dsp::kSeqMaxSteps)
        repaint (cellArea (step).expanded (2));
}

void StepEditor::selectStep (int step)
{
    step = juce::jlimit (0, dsp::kSeqMaxSteps - 1, step);
    if (step == selected)
        return;
    selected = step;
    repaint();
    announce();
}

bool StepEditor::edit (const std::function<void (dsp::SeqPattern&)>& change, dsp::SeqLengthRule lengthRule)
{
    if (! isEditable())
        return false;
    const bool changed = source.edit (change, lengthRule);
    refresh();
    return changed;
}

bool StepEditor::makeRest()
{
    const int i = selected;
    return edit ([i] (dsp::SeqPattern& p) { dsp::seqedit::setRest (p, i); });
}

bool StepEditor::makeTie()
{
    const int i = selected;
    return edit ([i] (dsp::SeqPattern& p) { dsp::seqedit::setTie (p, i); });
}

bool StepEditor::makeNoteStep()
{
    const int i = selected;
    return edit ([i] (dsp::SeqPattern& p) {
        if (! inSequence (p, i) || p.steps[(size_t) i].kind != dsp::SeqStepKind::note)
            dsp::seqedit::setNote (p, i, dsp::seqedit::suggestedNote (p, i));
    });
}

bool StepEditor::setNote (int note)
{
    const int i = selected;
    return edit ([i, note] (dsp::SeqPattern& p) { dsp::seqedit::setNote (p, i, note); });
}

bool StepEditor::toggleNote (int note)
{
    const int i = selected;
    return edit ([i, note] (dsp::SeqPattern& p) { dsp::seqedit::toggleNote (p, i, note); });
}

bool StepEditor::transpose (int semitones)
{
    const int i = selected;
    return edit ([i, semitones] (dsp::SeqPattern& p) { dsp::seqedit::transpose (p, i, semitones); });
}

bool StepEditor::endHere()
{
    const int i = selected;
    return edit ([i] (dsp::SeqPattern& p) { dsp::seqedit::setLength (p, i + 1); }, dsp::SeqLengthRule::exact);
}

juce::PopupMenu StepEditor::createStepMenu() const
{
    const bool can = isEditable();
    const auto& step = shown.steps[(size_t) selected];
    const bool in = inSequence (shown, selected);
    const auto plays = [&] (int note) {
        if (! in || step.kind != dsp::SeqStepKind::note)
            return false;
        for (int k = 0; k < step.count; ++k)
            if (step.notes[(size_t) k] == note)
                return true;
        return false;
    };
    juce::PopupMenu menu;
    menu.addSectionHeader ("Step " + juce::String (selected + 1));
    juce::PopupMenu notes, toggles;
    for (int octave = -1; octave <= 9; ++octave)
    {
        juce::PopupMenu one, other;
        for (int pc = 0; pc < 12; ++pc)
        {
            const int note = (octave + 1) * 12 + pc;
            if (note > 127)
                break;
            const auto name = midiNoteName (note);
            const bool alone = plays (note) && step.count == 1;
            one.addItem (firstNoteItem + note, name, can, alone);
            other.addItem (firstToggleItem + note, name, can && (plays (note) || ! in || step.kind != dsp::SeqStepKind::note || step.count < dsp::kSeqMaxNotes), plays (note));
        }
        const auto title = "Octave " + juce::String (octave);
        notes.addSubMenu (title, one, can);
        toggles.addSubMenu (title, other, can);
    }
    menu.addSubMenu ("Note", notes, can);
    menu.addSubMenu ("Add / Remove Note", toggles, can);
    menu.addItem (restItem, "Rest", can, in && step.kind == dsp::SeqStepKind::rest);
    menu.addItem (tieItem, "Tie", can, in && step.kind == dsp::SeqStepKind::tie);
    menu.addSeparator();
    menu.addItem (endHereItem, "End Sequence Here", can && selected + 1 != shown.length);
    return menu;
}

void StepEditor::handleStepMenu (int result)
{
    if (result == restItem)
        makeRest();
    else if (result == tieItem)
        makeTie();
    else if (result == endHereItem)
        endHere();
    else if (result >= firstNoteItem && result < firstNoteItem + 128)
        setNote (result - firstNoteItem);
    else if (result >= firstToggleItem && result < firstToggleItem + 128)
        toggleNote (result - firstToggleItem);
}

void StepEditor::showStepMenu()
{
    auto menu = createStepMenu();
    if (onStepMenu)
    {
        onStepMenu (std::move (menu));
        return;
    }
    juce::Component::SafePointer<StepEditor> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options()
                            .withTargetComponent (this)
                            .withTargetScreenArea (localAreaToGlobal (cellArea (selected))),
                        [safe] (int result) {
                            if (safe != nullptr && result != 0)
                                safe->handleStepMenu (result);
                        });
}

juce::String StepEditor::describeStep (const dsp::SeqPattern& p, int step)
{
    if (! inSequence (p, step))
        return "Not in the sequence";
    const auto& s = p.steps[(size_t) step];
    switch (s.kind)
    {
        case dsp::SeqStepKind::rest: return "Rest";
        case dsp::SeqStepKind::tie: return "Tie";
        case dsp::SeqStepKind::note: break;
    }
    juce::StringArray names;
    for (int k = 0; k < s.count; ++k)
        names.add (midiNoteName (s.notes[(size_t) k]));
    return names.joinIntoString (" ");
}

juce::String StepEditor::cellText (const dsp::SeqPattern& p, int step)
{
    if (! inSequence (p, step))
        return {};
    const auto& s = p.steps[(size_t) step];
    return s.kind == dsp::SeqStepKind::note && s.count > 0 ? midiNoteName (s.notes[0]) : juce::String();
}

juce::String StepEditor::captionText() const
{
    return shown.length == 0 ? juce::String ("STEPS: EMPTY") : "STEPS: LENGTH " + juce::String (shown.length);
}

juce::Rectangle<int> StepEditor::cellArea (int step) const
{
    const int col = step % columns, row = step / columns;
    const int x0 = (getWidth() - kGridWidth) / 2;
    return { x0 + col * metrics::stepCellWidth + (col / 4) * metrics::stepGroupGap, kGridTop + row * metrics::stepCellHeight,
             metrics::stepCellWidth, metrics::stepCellHeight };
}

juce::Rectangle<int> StepEditor::captionArea() const
{
    return getLocalBounds().withTop (kGridTop + kGridHeight).reduced (metrics::captionInset, 0);
}

int StepEditor::stepAt (juce::Point<int> pos) const
{
    for (int i = 0; i < dsp::kSeqMaxSteps; ++i)
        if (cellArea (i).contains (pos))
            return i;
    return -1;
}

juce::Component& StepEditor::getStepComponent (int step) noexcept
{
    return *cells[(size_t) juce::jlimit (0, dsp::kSeqMaxSteps - 1, step)];
}

void StepEditor::resized()
{
    for (int i = 0; i < dsp::kSeqMaxSteps; ++i)
        cells[(size_t) i]->setBounds (cellArea (i));
}

juce::Font StepEditor::cellFont()
{
    auto* lnf = dynamic_cast<NocturneLookAndFeel*> (&getLookAndFeel());
    return lnf != nullptr ? lnf->labelFont (type::legendHeight, 0.0f) : juce::Font (juce::FontOptions {}.withHeight (type::legendHeight));
}

void StepEditor::paint (juce::Graphics& g)
{
    const float alpha = shownEditable ? 1.0f : 0.55f;
    auto* lnf = dynamic_cast<NocturneLookAndFeel*> (&getLookAndFeel());
    const auto font = [lnf] (float h, float tracking) {
        return lnf != nullptr ? lnf->labelFont (h, tracking) : juce::Font (juce::FontOptions {}.withHeight (h));
    };
    const auto noteFont = cellFont();
    for (int i = 0; i < dsp::kSeqMaxSteps; ++i)
    {
        const auto r = cellArea (i).toFloat().reduced (1.0f);
        const bool in = inSequence (shown, i);
        const auto& s = shown.steps[(size_t) i];
        if (i == shownPlaying)
        {
            g.setColour (palette::ledRed.withAlpha (0.45f));
            g.fillRoundedRectangle (r, 2.0f);
        }
        else
        {
            g.setColour ((in ? juce::Colour (0xff1d1b18) : palette::pianoBlack).withAlpha (alpha));
            g.fillRoundedRectangle (r, 2.0f);
        }
        g.setColour ((in ? palette::darkGold : palette::darkGold.withAlpha (0.35f)).withMultipliedAlpha (alpha));
        g.drawRoundedRectangle (r, 2.0f, 1.0f);
        if (! in)
            continue;
        g.setColour (palette::brassGold.withAlpha (alpha));
        switch (s.kind)
        {
            case dsp::SeqStepKind::rest: // a small dim dot: nothing plays
                g.setColour (palette::brassGold.withAlpha (0.5f * alpha));
                g.fillEllipse (juce::Rectangle<float> (3.0f, 3.0f).withCentre (r.getCentre()));
                break;
            case dsp::SeqStepKind::tie:
                // A line from the cell's left edge: the previous step goes on.
                g.fillRect (juce::Rectangle<float> (r.getX() - 1.0f, r.getCentreY() - 0.75f, r.getWidth() * 0.7f, 1.5f));
                break;
            case dsp::SeqStepKind::note:
            {
                g.setFont (noteFont);
                g.drawText (cellText (shown, i), r.toNearestInt().withTrimmedTop (1), juce::Justification::centred, false);
                for (int k = 1; k < s.count; ++k) // a dot per further note of the chord
                    g.fillEllipse (r.getRight() - 3.0f - 2.6f * (float) (k - 1), r.getY() + 1.5f, 1.6f, 1.6f);
                break;
            }
        }
    }
    // The selected step: a gold ring (brighter while the editor has the focus).
    g.setColour (hasKeyboardFocus (false) ? palette::highlightGold : palette::brassGold.withAlpha (0.6f * alpha));
    g.drawRoundedRectangle (cellArea (selected).toFloat().reduced (0.5f), 2.5f, keyboardFocusShown ? 1.6f : 1.0f);

    g.setColour (palette::brassGold.withAlpha (alpha));
    g.setFont (font (type::controlLabelHeight, type::controlLabelTracking));
    g.drawText (captionText(), captionArea(), juce::Justification::centred, false);
}

void StepEditor::mouseDown (const juce::MouseEvent& e)
{
    const int step = stepAt (e.getPosition());
    if (step < 0)
        return;
    selectStep (step);
    if (e.mods.isPopupMenu())
    {
        showStepMenu();
        return;
    }
    grabKeyboardFocus();
}

void StepEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int step = stepAt (e.getPosition());
    if (step < 0 || e.mods.isPopupMenu())
        return;
    selectStep (step);
    if (inSequence (shown, step) && shown.steps[(size_t) step].kind == dsp::SeqStepKind::note)
        makeRest();
    else
        makeNoteStep();
}

void StepEditor::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const int step = stepAt (e.getPosition());
    if (step < 0 || wheel.isInertial) // a trackpad's coasting would run on by itself
        return;
    auto delta = wheel.isReversed ? -wheel.deltaY : wheel.deltaY;
    if (delta == 0.0f)
        return;
    if (step != wheelStep)
        wheelTravel = 0.0f; // travel gathered on another step does not carry over
    wheelStep = step;
    selectStep (step);
    int semitones = 0;
    if (! wheel.isSmooth)
    {
        semitones = delta > 0.0f ? 1 : -1; // a mouse notch: one semitone
        wheelTravel = 0.0f;
    }
    else
    {
        if ((wheelTravel > 0.0f) != (delta > 0.0f))
            wheelTravel = 0.0f; // a change of direction starts again
        wheelTravel += delta;
        semitones = (int) (wheelTravel / kWheelStep);
        wheelTravel -= (float) semitones * kWheelStep;
    }
    // Near the ends of 0-127 a swipe worth several semitones moves as far as
    // there is room (a transposition past the range would move nothing).
    const auto& st = shown.steps[(size_t) step];
    if (semitones != 0 && inSequence (shown, step) && st.kind == dsp::SeqStepKind::note && st.count > 0)
    {
        int lo = 127, hi = 0;
        for (int k = 0; k < st.count; ++k)
        {
            lo = std::min (lo, (int) st.notes[(size_t) k]);
            hi = std::max (hi, (int) st.notes[(size_t) k]);
        }
        semitones = juce::jlimit (-lo, 127 - hi, semitones);
    }
    if (semitones != 0)
        transpose (semitones);
}

bool StepEditor::keyPressed (const juce::KeyPress& key)
{
    // Cmd/Ctrl/Alt belong to the host and the editor (undo, the menu).
    const auto mods = key.getModifiers();
    if (mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown())
        return false;
    const auto code = key.getKeyCode();
    const auto ch = juce::CharacterFunctions::toLowerCase (key.getTextCharacter());
    if (code == juce::KeyPress::leftKey)
        selectStep (selected - 1);
    else if (code == juce::KeyPress::rightKey)
        selectStep (selected + 1);
    else if (code == juce::KeyPress::homeKey)
        selectStep (0);
    else if (code == juce::KeyPress::endKey)
        selectStep (juce::jmax (0, shown.length - 1));
    else if (code == juce::KeyPress::upKey || code == juce::KeyPress::downKey)
        transpose ((code == juce::KeyPress::upKey ? 1 : -1) * (mods.isShiftDown() ? 12 : 1));
    else if (code == juce::KeyPress::returnKey)
        makeNoteStep();
    else if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
        makeRest();
    else if (ch == 't')
        makeTie();
    else if (ch == 'l')
        endHere();
    else
        return false;
    return true;
}

void StepEditor::focusGained (FocusChangeType cause)
{
    keyboardFocusShown = cause != focusChangedByMouseClick;
    repaint();
}

void StepEditor::focusLost (FocusChangeType)
{
    keyboardFocusShown = false;
    repaint();
}

std::unique_ptr<juce::AccessibilityHandler> StepEditor::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler> (
        *this, juce::AccessibilityRole::list,
        juce::AccessibilityActions().addAction (juce::AccessibilityActionType::showMenu, [this] { showStepMenu(); }),
        juce::AccessibilityHandler::Interfaces { std::make_unique<GridValue> (*this) });
}
} // namespace nocturne::gui
