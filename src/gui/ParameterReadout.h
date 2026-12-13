// The editor's value read-out (NOC-GUI-004, #53): a red 7-segment display
// that shows the value of the parameter that changed last, with that
// parameter's name beside it in gold. "Changed" means any change: a control
// on the panel, host automation, MIDI or a state load (the last one wins).
//
// It holds one juce::ParameterAttachment per parameter, so it is updated on the
// message thread only: at once for a change made there, posted from any other
// thread (automation on the audio thread). The audio thread never touches it.
//
// Display text (displayTextFor): switches "On" / "OFF"; choices their 1-based
// number; float parameters their hardware value (the value the panel knob
// sets, see plugin/ParameterText.h), as an integer, or with up to two
// decimals for ranges no wider than 10. The full value text with units
// (ParameterText via parameterValueText) is the display's accessible value.
#pragma once

#include <memory>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "SevenSegmentDisplay.h"

namespace nocturne::gui
{
class ParameterReadout final : public juce::Component
{
public:
    static constexpr int numDigits = 4;
    /** Component IDs of the parts (for tests and accessibility tools). */
    static constexpr const char* displayId = "readout.display";
    static constexpr const char* nameId = "readout.name";

    explicit ParameterReadout (juce::AudioProcessor&);
    ~ParameterReadout() override;

    /** Shows `param`'s current value and name. */
    void showParameter (juce::RangedAudioParameter& param);
    juce::RangedAudioParameter* getShownParameter() const noexcept { return shown; }

    SevenSegmentDisplay& getDisplay() noexcept { return display; }
    juce::Label& getNameLabel() noexcept { return name; }

    /** The 7-segment text for `param` at normalised value `normalised`. */
    static juce::String displayTextFor (const juce::RangedAudioParameter&, float normalised);

    void resized() override;

private:
    SevenSegmentDisplay display { numDigits };
    juce::Label name;
    juce::RangedAudioParameter* shown = nullptr;
    std::vector<std::unique_ptr<juce::ParameterAttachment>> attachments; // last: callbacks use the members above

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ParameterReadout)
};
} // namespace nocturne::gui
