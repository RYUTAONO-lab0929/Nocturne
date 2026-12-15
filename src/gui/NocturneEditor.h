// Nocturne plug-in editor (NOC-GUI-007, #56): the panel (NocturnePanel, every
// parameter after the approved concept) scaled to the window, with MIDI
// learn and undo / redo.
//
// - Size: the panel keeps its logical size (1360 x 1016) and layout; the
//   editor scales it with an AffineTransform (JUCE's advice: transform a
//   child, never the editor, whose transform belongs to the host). The size is
//   a factor of the logical size, 75-200 % (metrics::minEditorScale ..
//   maxEditorScale): the presets 75/100/125/150/200 % in the background
//   menu, or any size in between by resizing the host window (the aspect
//   ratio is fixed). The factor is saved with the plug-in state.
// - Retina: the panel's background cache is keyed on its physical pixel size,
//   which includes this transform and the display's scale, so it is
//   re-rendered at e.g. 1.5 x 2 = 3 physical pixels per logical one and
//   blitted 1:1 (PanelRenderer).
// - MIDI learn: right-click (or Ctrl-click) a control: "MIDI Learn",
//   "Forget MIDI Mapping" and "Cancel MIDI Learn". The control glows until a
//   CC arrives (the processor's audio thread assigns it, midi/MidiLearn.h).
// - Undo / redo: Cmd+Z and Cmd+Shift+Z (Ctrl on Windows / Linux), or the
//   background menu. Each gesture on a control is one step (ParameterUndo).
//   Every other key goes on to the host, and so do these two when there is
//   nothing to undo / redo. While a control is held they are consumed and
//   ignored, so the host does not undo in the middle of a drag.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "NocturnePanel.h"

namespace nocturne
{
class NocturneProcessor;
}

namespace nocturne::gui
{
class NocturneEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit NocturneEditor (NocturneProcessor&);
    ~NocturneEditor() override;

    NocturnePanel& getPanel() noexcept { return panel; }

    /** The logical (unscaled) panel size. */
    juce::Rectangle<int> getLogicalBounds() const noexcept { return { panel.getWidth(), panel.getHeight() }; }
    /** The current scale (editor size / logical size). */
    float getScale() const noexcept { return scale; }
    /** Resizes the editor to `factor` x the logical size, clamped to 75-200 %. */
    void setScale (float factor);

    // Context menus (public so tests can build and answer them without a popup window).
    enum MenuItem
    {
        learnItem = 1,
        forgetItem,
        cancelLearnItem,
        undoItem = 10,
        redoItem,
        firstScaleItem = 20, // + index into metrics::editorScalePresets
        // MPE submenu (#58; the hardware's Globals page 3, ADD p.2-4)
        mpeOnItem = 40,
        firstMpeYDestItem = 41, // + midi::MpeConfig::YDest (41-44)
        mpeYUniItem = 45,
        mpeYBiItem = 46,
        // MIDI submenu, Param Rcv (#193 item 3; OM p.14)
        firstParamRcvItem = 50, // + midi::ParamReceiver::Mode (50-53)
        // MPE submenu, bend ranges
        firstMpeMasterRangeItem = 100, // + semitones (101-196)
        firstMpeNoteRangeItem = 200,   // + semitones (201-296)
        // MIDI submenu, MIDI Channel (#193 item 3; OM p.13)
        firstMidiChannelItem = 300 // + channel, 0 = All (300-316)
    };
    /** Bend ranges the MPE menu lists (the current one is added if it is not here). */
    static constexpr int mpeMenuRanges[] = { 1, 2, 3, 4, 5, 7, 12, 24, 36, 48, 60, 72, 84, 96 };
    /** The menu of a control: MIDI learn, forget, cancel. */
    juce::PopupMenu createControlMenu (const juce::String& paramId) const;
    void handleControlMenu (const juce::String& paramId, int result);
    /** The menu of the panel background: undo, redo, size, MPE, MIDI. */
    juce::PopupMenu createBackgroundMenu() const;
    void handleBackgroundMenu (int result);

    /** True while the preset browser is shown: Shift+F10 is then ignored (#222). */
    bool isPresetBrowserOpen() noexcept;
    /** Screen area the keyboard-opened (Shift+F10) background menu opens at:
        the focused control's bounds if it is on the panel, else a point at the
        panel's centre (#222). */
    juce::Rectangle<int> keyboardMenuArea (const juce::Component* focused) const;
    /** Tests: when set, takes the keyboard-opened menu's screen area instead of
        a popup window opening. */
    std::function<void (juce::Rectangle<int>)> onKeyboardMenu;

    /** Polls the processor (learn state, a restored size); the timer calls it. */
    void refresh();

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void timerCallback() override { refresh(); }
    void showMenu (juce::PopupMenu, juce::Component& target, std::function<void (int)>);
    void showMenuAt (juce::PopupMenu, juce::Rectangle<int> screenArea, std::function<void (int)>);

    NocturneProcessor& processor;
    NocturnePanel panel;
    float scale = 1.0f;
    bool constructing = false; // the saved scale is not overwritten while the editor sets itself up

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NocturneEditor)
};
} // namespace nocturne::gui
