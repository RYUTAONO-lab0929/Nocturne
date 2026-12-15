// Nocturne — the panel's Tap Tempo button (#202 item 2, #205 item 6).
//
// A momentary switch, not a parameter: the hardware's Tap Tempo button has no
// CC or NRPN and is not stored (OM p.39, p.45, p.78-80). Each press (mouse
// down, the Return key while focused, or an accessibility press; juce::Button
// does not take Space) is one tap at the message thread's millisecond clock.
// A held Return auto-repeats, and each repeat is a tap (not filtered: the
// result is a tempo at the key-repeat rate, as if tapped that fast); dsp::TapTempo turns the taps into a
// tempo (at least 4 taps, INFERRED rule there), which this button writes to
// the bpm parameter as one host gesture, as if the BPM knob were moved. It is
// drawn as a panel switch whose LED stays dark: the hardware's LED flashing
// at the tempo is not modelled. A juce::Button, not a ToggleButton: it has no
// state and no parameter of its own.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "dsp/sequencing/TapTempo.h"

namespace nocturne::gui
{
class TapTempoButton final : public juce::Button
{
public:
    /** `bpm` is the bpm parameter the taps set. */
    explicit TapTempoButton (juce::RangedAudioParameter& bpm);

    /** One tap at `ms` (any monotonic millisecond clock). Sets the parameter
        and returns true once the taps give a tempo. Tests call it with
        injected times; presses call it with the current time. */
    bool tapAt (double ms);

    /** The component ID: the bpm parameter's ID + this suffix (not a parameter ID itself). */
    static constexpr const char* idSuffix = ".tap";

    void mouseDown (const juce::MouseEvent&) override;

private:
    void clicked() override;
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

    juce::RangedAudioParameter& param;
    dsp::TapTempo taps;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TapTempoButton)
};
} // namespace nocturne::gui
