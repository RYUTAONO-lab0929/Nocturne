// Nocturne plug-in editor (NOC-GUI-001): every parameter as a knob, LED switch
// or selector, grouped into gold-outlined sections and drawn by
// NocturneLookAndFeel. Each control is attached to its APVTS parameter and
// carries the parameter ID as its component ID. The concept-accurate panel,
// walnut frame and displays come in NOC-GUI-002..005 (#51-#54).
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "NocturneLookAndFeel.h"
#include "PanelSections.h"

namespace nocturne::gui
{
class NocturneEditor final : public juce::AudioProcessorEditor
{
public:
    /** Builds one control per parameter in `layout` order. With `showUnlisted`, every
        schema parameter that `layout` does not name is added to a trailing section
        titled unlistedSectionTitle (split into several such sections, each no wider
        than a row), so no parameter is ever left without a reachable control.
        The snapshot test turns it off to pin the image to `layout` alone. */
    NocturneEditor (juce::AudioProcessor&,
                    juce::AudioProcessorValueTreeState&,
                    const std::vector<PanelSection>& layout = kPanelSections,
                    bool showUnlisted = true);
    ~NocturneEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    NocturneLookAndFeel& getNocturneLookAndFeel() noexcept { return lnf; }

    /** A knob's or selector's caption label has the component ID <parameter ID> + this suffix. */
    static constexpr const char* captionIdSuffix = ".caption";

    /** Title of the section that holds parameters missing from the layout table. */
    static constexpr const char* unlistedSectionTitle = "More";

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Cell
    {
        std::unique_ptr<juce::Component> control;
        std::unique_ptr<juce::Label> caption; // knobs and selectors; switches draw their own
        int width = 0;
    };

    struct Section
    {
        std::unique_ptr<juce::GroupComponent> group;
        std::vector<Cell> cells;
        int contentWidth() const;
    };

    void addControl (Section&, juce::AudioProcessorValueTreeState&, const char* paramId, const char* caption);

    // Declaration order matters: the LookAndFeel outlives the controls, and the
    // attachments are destroyed before the controls they observe.
    NocturneLookAndFeel lnf;
    std::vector<Section> sections;
    std::vector<std::unique_ptr<SliderAttachment>> sliderAttachments;
    std::vector<std::unique_ptr<ButtonAttachment>> buttonAttachments;
    std::vector<std::unique_ptr<ComboAttachment>> comboAttachments;
    std::vector<std::vector<int>> rows; // section indices per row
    int sectionHeight = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NocturneEditor)
};
} // namespace nocturne::gui
