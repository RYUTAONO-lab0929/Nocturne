// Nocturne — the sequencer's step display and editor (#205 item 5, panel #54).
//
// Shows the step sequence as 64 cells in 4 rows of 16 (the hardware's 64
// steps, OM p.41): each step of the sequence shows its first note's name
// (a dot per further note of a chord), a small dim dot for a rest or a line
// from the previous step for a tie;
// the cells past the sequence's length are dark; the step playing now is lit
// red. The caption under the cells gives the length.
//
// Editing (INFERRED: the hardware enters steps from the keys only, OM p.42-44,
// and has no on-screen editor; the rules are in dsp/sequencing/SequenceEdit.h
// and docs/specs/SEQUENCER.md "Step editor"):
//   click             selects a step (and takes the keyboard focus)
//   double-click      a note step becomes a rest; any other step a note step
//                     (the note of the nearest note step before it, else C4)
//   mouse wheel       moves the notes of the step under the pointer (which it
//                     selects) a semitone per notch; trackpad movement
//                     accumulates, a semitone per kWheelStep, and its inertia
//                     is ignored
//   right-click       the step's menu: Note, Add / Remove Note, Rest, Tie,
//                     End Sequence Here
//   keys              Left / Right select; Up / Down move the notes a
//                     semitone (Shift: an octave); Return makes a note step;
//                     Delete / Backspace a rest; T a tie; L ends the sequence
//                     at the selected step; Home / End select the first / last step
// Editing a step past the end lengthens the sequence to it. While step entry
// owns the sequence (Record on, Play off) the editor refuses edits.
//
// Threads: the editor runs on the message thread only. It reads the saved
// sequence and the playing step (an atomic the audio thread writes) through
// its Source, polled by its own timer, and edits through Source::edit, which
// in the plug-in is NocturneProcessor::editSequence (a lock-free hand-over
// that the audio thread merges into the sequence it plays; the host is told
// by the processor's timer).
//
// Accessibility: the editor is one keyboard focus stop (a list); each step is
// a list item titled "Step N" whose value is its notes ("C4 E4 G4"), "Rest",
// "Tie" or "Not in the sequence", with "playing" added while it plays; a
// press on a step selects it, and its menu action opens the step menu.
#pragma once

#include <functional>
#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "dsp/sequencing/Sequencer.h"

namespace nocturne::gui
{
class StepEditor final : public juce::Component, private juce::Timer
{
public:
    struct Source
    {
        std::function<dsp::SeqPattern()> read;                                       // the saved sequence
        std::function<bool (const std::function<void (dsp::SeqPattern&)>&, dsp::SeqLengthRule)> edit; // true when it changed
        std::function<int()> playingStep;                                            // -1: not playing
        std::function<bool()> editable;                                              // false: edits are refused
    };

    explicit StepEditor (Source);
    ~StepEditor() override;

    static constexpr int columns = 16;
    static constexpr int rows = dsp::kSeqMaxSteps / columns;

    /** Polls the source (the timer calls it; tests call it directly). */
    void refresh();

    const dsp::SeqPattern& getShownPattern() const noexcept { return shown; }
    int getShownPlayingStep() const noexcept { return shownPlaying; }
    int getSelectedStep() const noexcept { return selected; }
    void selectStep (int step);
    bool isEditable() const;

    /** Applies an edit to the sequence through the source; true when it changed. */
    bool edit (const std::function<void (dsp::SeqPattern&)>&, dsp::SeqLengthRule = dsp::SeqLengthRule::atLeast);

    // The edits of the selected step (what the keys and the menu do).
    bool makeRest();
    bool makeTie();
    bool makeNoteStep(); // a note step with the suggested note, if it is not one
    bool setNote (int note);
    bool toggleNote (int note);
    bool transpose (int semitones);
    bool endHere();

    /** The step menu (public so tests can build and answer it without a popup). */
    enum MenuItem
    {
        restItem = 1,
        tieItem,
        endHereItem,
        firstNoteItem = 1000,  // + MIDI note: the step plays that note alone
        firstToggleItem = 2000 // + MIDI note: add or remove it
    };
    juce::PopupMenu createStepMenu() const;
    void handleStepMenu (int result);

    /** What a step shows and announces: "C4 E4 G4", "Rest", "Tie" or "Not in the sequence". */
    static juce::String describeStep (const dsp::SeqPattern&, int step);
    /** The short text drawn in a step's cell: its first note's name; empty otherwise. */
    static juce::String cellText (const dsp::SeqPattern&, int step);
    /** The font of a cell's note name (the widest, "C#-1", fits a cell at 1x). */
    juce::Font cellFont();
    /** The caption under the cells. */
    juce::String captionText() const;

    /** A step's cell, in local coordinates. */
    juce::Rectangle<int> cellArea (int step) const;
    /** The caption band under the cells. */
    juce::Rectangle<int> captionArea() const;
    /** The step under a local point, or -1. */
    int stepAt (juce::Point<int>) const;
    /** A step's accessibility element (a child component, no mouse, no focus). */
    juce::Component& getStepComponent (int step) noexcept;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;
    /** Trackpad (smooth) travel per semitone, in JUCE's deltaY units. */
    static constexpr float kWheelStep = 0.25f;
    void focusGained (FocusChangeType) override;
    void focusLost (FocusChangeType) override;
    void enablementChanged() override { repaint(); }

    /** Tests: when set, takes the step menu instead of a popup window opening. */
    std::function<void (juce::PopupMenu)> onStepMenu;
    void showStepMenu();

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    class StepCell;
    class GridValue;

    void timerCallback() override { refresh(); }
    void repaintStep (int step);
    void announce();

    Source source;
    dsp::SeqPattern shown;
    int shownPlaying = -1;
    bool shownEditable = true;
    int selected = 0;
    bool keyboardFocusShown = false;
    float wheelTravel = 0.0f; // wheel / trackpad movement not yet turned into semitones
    int wheelStep = -1;       // the step it was gathered on
    std::vector<std::unique_ptr<StepCell>> cells;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StepEditor)
};
} // namespace nocturne::gui
