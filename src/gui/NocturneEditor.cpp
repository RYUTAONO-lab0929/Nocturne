#include "NocturneEditor.h"

#include "plugin/PluginProcessor.h"
#include "state/ParameterSchema.h"

#include <cmath>

namespace nocturne::gui
{
NocturneEditor::NocturneEditor (NocturneProcessor& p)
    : juce::AudioProcessorEditor (p),
      processor (p),
      panel (p, p.getState())
{
    const float saved = p.getEditorScale(); // before anything below resizes the editor
    addAndMakeVisible (panel);
    panel.setTopLeftPosition (0, 0);
    panel.onControlMenu = [this] (const juce::String& id, juce::Component& control) {
        showMenu (createControlMenu (id), control, [this, id] (int r) { handleControlMenu (id, r); });
    };
    panel.onBackgroundMenu = [this] (const juce::MouseEvent&) {
        showMenu (createBackgroundMenu(), panel, [this] (int r) { handleBackgroundMenu (r); });
    };

    // Keys reach the editor from any focused control (they bubble up); a click
    // on the panel's background focuses the editor itself.
    setWantsKeyboardFocus (true);
    setOpaque (true);

    // Fixed aspect ratio, 75-200 % of the logical size, resizable by the host.
    const auto logical = getLogicalBounds();
    const auto sizeAt = [logical] (float f) {
        return juce::Point<int> (juce::roundToInt ((float) logical.getWidth() * f), juce::roundToInt ((float) logical.getHeight() * f));
    };
    const auto lo = sizeAt (metrics::minEditorScale), hi = sizeAt (metrics::maxEditorScale);
    constructing = true;
    setResizable (true, false);
    setResizeLimits (lo.x, lo.y, hi.x, hi.y);
    getConstrainer()->setFixedAspectRatio ((double) logical.getWidth() / (double) logical.getHeight());
    setScale (saved);
    constructing = false;

    refresh();
    startTimerHz (15);
}

NocturneEditor::~NocturneEditor()
{
    stopTimer();
}

void NocturneEditor::setScale (float factor)
{
    if (! std::isfinite (factor))
        return;
    factor = juce::jlimit (metrics::minEditorScale, metrics::maxEditorScale, factor);
    const auto logical = getLogicalBounds();
    setSize (juce::roundToInt ((float) logical.getWidth() * factor), juce::roundToInt ((float) logical.getHeight() * factor));
    resized(); // also when the size did not change (the transform may have)
}

void NocturneEditor::paint (juce::Graphics& g)
{
    // Only shows where the host gave a size off the aspect ratio: the panel covers the rest.
    g.fillAll (palette::pianoBlack);
}

void NocturneEditor::resized()
{
    const auto logical = getLogicalBounds();
    if (logical.isEmpty())
        return;
    const float fit = std::min ((float) getWidth() / (float) logical.getWidth(), (float) getHeight() / (float) logical.getHeight());
    scale = juce::jlimit (metrics::minEditorScale, metrics::maxEditorScale, fit);
    panel.setTransform (juce::AffineTransform::scale (scale));
    if (! constructing)
        processor.setEditorScale (scale); // saved with the state
}

bool NocturneEditor::keyPressed (const juce::KeyPress& key)
{
    // Cmd+Z / Cmd+Shift+Z (Ctrl on Windows / Linux). Consumed when there was
    // something to undo / redo, and while a control is held (the press is
    // ignored: the host must not run its own undo in the middle of a drag);
    // every other key goes on to the host.
    const auto mods = key.getModifiers();
    const auto code = key.getKeyCode();
    // Shift+F10, the usual context-menu key: opens the background menu (MPE,
    // window size, ...) without a mouse; the arrow keys and Return move
    // through it. While the preset browser is open the key is consumed and
    // ignored: the menu would open over the browser (#222).
    if (code == juce::KeyPress::F10Key && mods.isShiftDown() && ! mods.isCommandDown() && ! mods.isAltDown())
    {
        if (! isPresetBrowserOpen())
            showMenuAt (createBackgroundMenu(), keyboardMenuArea (juce::Component::getCurrentlyFocusedComponent()),
                        [this] (int r) { handleBackgroundMenu (r); });
        return true;
    }
    if ((code == 'Z' || code == 'z') && mods.isCommandDown() && ! mods.isAltDown())
    {
        if (processor.getParameterUndo().gestureOpen())
            return true;
        return mods.isShiftDown() ? processor.redoParameterChange() : processor.undoParameterChange();
    }
    return false;
}

juce::PopupMenu NocturneEditor::createControlMenu (const juce::String& paramId) const
{
    const auto index = state::indexOf (paramId.toStdString());
    const int param = index.has_value() ? (int) *index : -1;
    const auto& learn = processor.getMidiLearn();
    const bool learnable = midi::MidiLearn::learnableParam (param);
    const bool waiting = param >= 0 && learn.learnTarget() == param;
    const int cc = learn.ccFor (param);

    juce::PopupMenu menu;
    menu.addItem (learnItem, waiting ? "MIDI Learn: move a controller..." : "MIDI Learn", learnable && ! waiting, waiting);
    menu.addItem (forgetItem, cc >= 0 ? "Forget MIDI Mapping (CC " + juce::String (cc) + ")" : juce::String ("Forget MIDI Mapping"), cc >= 0);
    menu.addItem (cancelLearnItem, "Cancel MIDI Learn", learn.learnTarget() >= 0);
    return menu;
}

void NocturneEditor::handleControlMenu (const juce::String& paramId, int result)
{
    const auto index = state::indexOf (paramId.toStdString());
    if (! index.has_value())
        return;
    auto& learn = processor.getMidiLearn();
    switch (result)
    {
        case learnItem: learn.startLearn ((int) *index); break;
        case forgetItem: learn.forget ((int) *index); break;
        case cancelLearnItem: learn.cancelLearn(); break;
        default: return;
    }
    refresh();
}

juce::PopupMenu NocturneEditor::createBackgroundMenu() const
{
    auto& undo = processor.getParameterUndo();
    auto& um = undo.getUndoManager();
    juce::PopupMenu menu;
    menu.addItem (undoItem, undo.canUndo() ? "Undo " + um.getUndoDescription() : juce::String ("Undo"), undo.canUndo());
    menu.addItem (redoItem, undo.canRedo() ? "Redo " + um.getRedoDescription() : juce::String ("Redo"), undo.canRedo());
    menu.addSeparator();
    juce::PopupMenu sizes;
    int k = 0;
    for (float preset : metrics::editorScalePresets)
        sizes.addItem (firstScaleItem + k++, juce::String (juce::roundToInt (preset * 100.0f)) + " %", true,
                       std::abs (preset - scale) < 0.001f);
    menu.addSubMenu ("Size", sizes);

    // MPE (#58): the hardware's MIDI Channel = mpe and Globals page 3 (ADD p.2-4).
    const auto mpe = processor.getMpeConfig();
    juce::PopupMenu mpeMenu;
    // The zone the audio thread uses now: channels 2-16 unless a sender's MPE
    // Configuration Message narrowed it (src/midi/Mpe.h).
    mpeMenu.addItem (mpeOnItem, "MPE On (master channel 1, note channels 2-" + juce::String (1 + processor.getMpeZoneMembers()) + ")",
                     true, mpe.on);
    mpeMenu.addSeparator();
    auto ranges = [] (int first, int current) {
        juce::PopupMenu m;
        bool listed = false;
        for (int r : mpeMenuRanges)
        {
            if (! listed && current < r)
            {
                m.addItem (first + current, juce::String (current) + " semitones", true, true);
                listed = true;
            }
            listed = listed || r == current;
            m.addItem (first + r, juce::String (r) + (r == 1 ? " semitone" : " semitones"), true, r == current);
        }
        return m;
    };
    mpeMenu.addSubMenu ("Master Bend Range", ranges (firstMpeMasterRangeItem, mpe.masterBendRange));
    mpeMenu.addSubMenu ("Per-Note Bend Range", ranges (firstMpeNoteRangeItem, mpe.noteBendRange));
    juce::PopupMenu yDest;
    const char* yNames[] = { "LPF Cutoff", "Pulse Width 1", "Pulse Width 2", "Pulse Width 1+2" };
    for (int d = 0; d < 4; ++d)
        yDest.addItem (firstMpeYDestItem + d, yNames[d], true, mpe.yDest == d);
    mpeMenu.addSubMenu ("Y Axis (CC 74) Destination", yDest);
    juce::PopupMenu yMode;
    yMode.addItem (mpeYUniItem, "Unipolar (adds 0 to 127)", true, ! mpe.yBipolar);
    yMode.addItem (mpeYBiItem, "Bipolar (64 = no change)", true, mpe.yBipolar);
    mpeMenu.addSubMenu ("Y Axis Mode", yMode);
    menu.addSubMenu ("MPE", mpeMenu);

    // MIDI (#193): the hardware's MIDI Channel and Param Rcv (OM p.13-14).
    const auto midiSettings = processor.getMidiSettings();
    juce::PopupMenu midiMenu, channels, rcv;
    channels.addItem (firstMidiChannelItem, "All channels", true, midiSettings.channel == midi::MidiSettings::kAllChannels);
    for (int ch = 1; ch <= 16; ++ch)
        channels.addItem (firstMidiChannelItem + ch, "Channel " + juce::String (ch), true, midiSettings.channel == ch);
    midiMenu.addSubMenu (mpe.on ? "Channel (MPE on: the zone decides)" : "Channel", channels);
    using Mode = midi::ParamReceiver::Mode;
    const std::pair<Mode, const char*> modes[] = { { Mode::off, "Off" }, { Mode::cc, "CC" }, { Mode::nrpn, "NRPN" },
                                                   { Mode::all, "CC + NRPN" } };
    for (const auto& [mode, name] : modes)
        rcv.addItem (firstParamRcvItem + (int) mode, name, true, midiSettings.paramRcv == mode);
    midiMenu.addSubMenu ("Param Rcv", rcv);
    menu.addSubMenu ("MIDI", midiMenu);
    return menu;
}

void NocturneEditor::handleBackgroundMenu (int result)
{
    constexpr int numPresets = (int) std::size (metrics::editorScalePresets);
    if (result == undoItem)
        processor.undoParameterChange();
    else if (result == redoItem)
        processor.redoParameterChange();
    else if (result >= firstScaleItem && result < firstScaleItem + numPresets)
        setScale (metrics::editorScalePresets[result - firstScaleItem]);
    else if (result >= firstMidiChannelItem && result <= firstMidiChannelItem + 16)
    {
        auto m = processor.getMidiSettings();
        m.channel = result - firstMidiChannelItem;
        processor.setMidiSettings (m);
    }
    else if (result >= firstParamRcvItem && result <= firstParamRcvItem + (int) midi::ParamReceiver::Mode::all)
    {
        auto m = processor.getMidiSettings();
        m.paramRcv = static_cast<midi::ParamReceiver::Mode> (result - firstParamRcvItem);
        processor.setMidiSettings (m);
    }
    else
    {
        auto mpe = processor.getMpeConfig();
        using C = midi::MpeConfig;
        if (result == mpeOnItem)
            mpe.on = ! mpe.on;
        else if (result >= firstMpeYDestItem && result <= (int) firstMpeYDestItem + (int) C::yPwAll)
            mpe.yDest = result - firstMpeYDestItem;
        else if (result == mpeYUniItem || result == mpeYBiItem)
            mpe.yBipolar = result == mpeYBiItem;
        else if (result > firstMpeMasterRangeItem && result <= firstMpeMasterRangeItem + C::kMaxRange)
            mpe.masterBendRange = result - firstMpeMasterRangeItem;
        else if (result > firstMpeNoteRangeItem && result <= firstMpeNoteRangeItem + C::kMaxRange)
            mpe.noteBendRange = result - firstMpeNoteRangeItem;
        else
            return;
        processor.setMpeConfig (mpe);
    }
}

void NocturneEditor::refresh()
{
    const int target = processor.getMidiLearn().learnTarget();
    panel.setLearningParameter (target >= 0 ? juce::String (state::kParams[(std::size_t) target].id) : juce::String());
    panel.refreshPresets(); // the footer's BANK / PROGRAM / name and the "modified" point (#55)
    // A state restored while the editor is open brings its size along.
    const float wanted = processor.getEditorScale();
    if (std::abs (wanted - scale) > 1.0e-4f)
        setScale (wanted);
}

bool NocturneEditor::isPresetBrowserOpen() noexcept
{
    const auto* browser = panel.getPresetBrowser();
    return browser != nullptr && browser->isVisible();
}

juce::Rectangle<int> NocturneEditor::keyboardMenuArea (const juce::Component* focused) const
{
    // The focused control, when it is one of the panel's; else a point at the
    // panel's centre (the editor itself, or nothing, has the focus). The menu
    // opens next to the area, so it never hangs off the panel's edge.
    if (focused != nullptr && panel.isParentOf (focused))
        return focused->getScreenBounds();
    return juce::Rectangle<int> (1, 1).withCentre (panel.getScreenBounds().getCentre());
}

void NocturneEditor::showMenu (juce::PopupMenu menu, juce::Component& target, std::function<void (int)> handler)
{
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target),
                        [safe = juce::Component::SafePointer<NocturneEditor> (this), handler] (int result) {
                            if (safe != nullptr && result != 0)
                                handler (result);
                        });
}

void NocturneEditor::showMenuAt (juce::PopupMenu menu, juce::Rectangle<int> screenArea, std::function<void (int)> handler)
{
    if (onKeyboardMenu)
    {
        onKeyboardMenu (screenArea);
        return;
    }
    // The panel stays the target (look and feel, scale); the area places it.
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&panel).withTargetScreenArea (screenArea),
                        [safe = juce::Component::SafePointer<NocturneEditor> (this), handler] (int result) {
                            if (safe != nullptr && result != 0)
                                handler (result);
                        });
}
} // namespace nocturne::gui
