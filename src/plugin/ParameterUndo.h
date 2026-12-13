// Nocturne — undo / redo of parameter gestures (NOC-GUI-007, #56).
//
// Every control on the panel edits its parameter inside a change gesture
// (juce::ParameterAttachment: a drag, a click, a wheel notch, a key press, a
// menu choice). This listener watches every parameter's gestures and turns
// each completed gesture that changed the value into one undo step: one
// transaction in a juce::UndoManager holding the value before and after.
//
// Why not the APVTS's own undo manager: the APVTS writes parameter values
// into its ValueTree on a timer (flushParameterValuesToValueTree), with the
// undo manager, whatever changed them. Host automation and received MIDI
// (which open no gesture, NOC-MIDI-001) would then be appended to the
// transaction of the last user gesture, and undoing that gesture would also
// rewind them; a gesture flushed after the next one began would land in the
// wrong step. Listening to gestures records exactly the user's edits.
//
// - Only gestures on the message thread are recorded (the panel's controls);
//   gestures from other threads are ignored.
// - Nested gestures on one parameter count as one (the outermost).
// - A gesture that ends on the value it started from records nothing.
// - Undo and redo write the value inside a gesture of their own (so a host in
//   Touch / Latch mode sees an edit) that is not recorded again. They do
//   nothing while a gesture is open, so gestures never nest.
// - The history keeps at most maxSteps steps; the oldest are dropped.
// - A state restore (a session or preset load) clears the history: its steps
//   refer to values that no longer exist. A gesture open across the restore is
//   forgotten, so it records nothing.
// - Every gesture is its own step, also repeated wheel notches or arrow keys
//   on one knob (each is a complete gesture, GoldKnob): merging them by time
//   would make "one step per gesture" depend on timing.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <vector>

namespace nocturne
{
class ParameterUndo final : private juce::AudioProcessorParameter::Listener
{
public:
    static constexpr int maxSteps = 100;

    explicit ParameterUndo (juce::AudioProcessor&);
    ~ParameterUndo() override;

    juce::UndoManager& getUndoManager() noexcept { return undoManager; }

    bool canUndo() const { return undoManager.canUndo(); }
    bool canRedo() const { return undoManager.canRedo(); }
    /** Undo / redo one step; false (and nothing done) with nothing to do or
        while a gesture is open on any parameter. */
    bool undo();
    bool redo();
    /** Clears the history and forgets any open gesture (state restore). */
    void clear();
    /** True while a recorded gesture is open (a control is held). */
    bool gestureOpen() const;
    /** How many steps can be undone now (walks the history; message thread). */
    int countUndoSteps();

private:
    class Step;

    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int index, bool starting) override;

    juce::AudioProcessor& processor;
    juce::UndoManager undoManager { 0, maxSteps }; // 0 units: keep exactly maxSteps transactions
    std::vector<float> startValue; // per parameter, normalised, while a gesture is open
    std::vector<int> openGestures; // per parameter: nesting depth
    bool applying = false;          // undo / redo is writing: do not record

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ParameterUndo)
};
} // namespace nocturne
