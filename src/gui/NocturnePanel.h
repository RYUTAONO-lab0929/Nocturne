// Nocturne panel (NOC-GUI-001; the editor's content since #56): every parameter as a gold knob
// (GoldKnob, NOC-GUI-003), LED switch or selector, grouped into gold-outlined sections and drawn by
// NocturneLookAndFeel. Each control is attached to its APVTS parameter and
// carries the parameter ID as its component ID. Switch LEDs are Led components
// bound to the switch's parameter, and the footer has a red 7-segment read-out
// of the parameter that changed last (NOC-GUI-004, #53). Behind them sits the
// cached walnut frame and piano-black face (PanelRenderer, NOC-GUI-002, #51).
// The sections are laid out in the rows of PanelSections.h, after the approved
// concept, with Glide and Voice in the footer strip under the gold rule
// (NOC-GUI-005, #54). Every control's accessible title is its parameter's name
// and its description "<Section>: <Caption>".
//
// Since NOC-GUI-007 (#56) the panel is a plain component at its logical size
// (1360 x 1016), and NocturneEditor scales it with a transform; the layout
// logic here never sees the scale. A right-click (or Ctrl-click) on a control
// calls onControlMenu instead of editing the control; one on the panel
// itself calls onBackgroundMenu. setLearningParameter draws a soft LED glow
// around the control that is waiting for a MIDI CC.
#pragma once

#include <functional>
#include <map>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "GoldKnob.h"
#include "Led.h"
#include "LedSelector.h"
#include "NocturneLookAndFeel.h"
#include "PanelRenderer.h"
#include "PanelSections.h"
#include "ParameterReadout.h"
#include "PresetBar.h"
#include "PresetBrowser.h"
#include "StepEditor.h"
#include "TapTempoButton.h"

namespace nocturne::gui
{
class NocturnePanel final : public juce::Component
{
public:
    /** Builds one control per parameter in `layout` order. With `showUnlisted`, every
        schema parameter that `layout` does not name is added to a trailing section
        titled unlistedSectionTitle (split into several such sections, each no wider
        than a row), so no parameter is ever left without a reachable control.
        The snapshot test turns it off to pin the image to `layout` alone. */
    NocturnePanel (juce::AudioProcessor&,
                    juce::AudioProcessorValueTreeState&,
                    const std::vector<PanelSection>& layout = kPanelSections,
                    bool showUnlisted = true);
    ~NocturnePanel() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    /** A context-menu click (right-click, Ctrl-click) on the control of this parameter. */
    std::function<void (const juce::String& paramId, juce::Component& control)> onControlMenu;
    /** A context-menu click on the panel outside the controls. */
    std::function<void (const juce::MouseEvent&)> onBackgroundMenu;

    /** The control of a parameter (nullptr if the panel has none). */
    juce::Component* findControl (const juce::String& paramId) const;

    /** The parameter whose control shows the MIDI-learn glow (empty: none). */
    void setLearningParameter (const juce::String& paramId);
    const juce::String& getLearningParameter() const noexcept { return learningParam; }
    /** Where the glow is drawn for a control, in panel coordinates. */
    juce::Rectangle<float> learnGlowArea (const juce::Component& control) const;

    NocturneLookAndFeel& getNocturneLookAndFeel() noexcept { return lnf; }

    /** A knob's or selector's caption label has the component ID <parameter ID> + this suffix. */
    static constexpr const char* captionIdSuffix = ".caption";

    /** A switch's LED (an Led child of the button, bound to the same parameter)
        has the component ID <parameter ID> + this suffix. */
    static constexpr const char* ledIdSuffix = ".led";

    /** The 7-segment read-out in the footer (#53). */
    ParameterReadout& getReadout() noexcept { return *readout; }
    /** The small "VALUE" title over the read-out, like the footer groups' titles. */
    juce::Label& getReadoutTitle() noexcept { return *readoutTitle; }
    static constexpr const char* readoutTitleId = "readout.title";

    /** The footer's preset strip: BANK / PROGRAM displays, arrows, name (#55). */
    PresetBar& getPresetBar() noexcept { return *presetBar; }
    /** The preset browser overlay; nullptr until first opened, or without a PresetManager. */
    PresetBrowser* getPresetBrowser() noexcept { return presetBrowser.get(); }
    /** Opens the browser over the panel (what clicking the preset name does). */
    void openPresetBrowser();
    /** Polls the preset slot (the editor's timer calls it). */
    void refreshPresets();

    /** The Tap Tempo button (#202), nullptr if the layout has none. */
    TapTempoButton* getTapTempoButton() noexcept { return tapTempo; }
    /** The sequencer's step display and editor (#205), nullptr if the layout has none. */
    StepEditor* getStepEditor() noexcept { return stepEditor; }
    /** The step editor's component ID. */
    static constexpr const char* stepEditorId = "seq.steps";

    /** The cached background (#51); paint() only blits its image. */
    PanelRenderer& getPanelRenderer() noexcept { return panel; }

    /** How many lines `caption` (upper-cased, word-wrapped, never squeezed) needs at
        `width` in `font`; INT_MAX when a single word is wider than `width`. */
    static int captionLines (const juce::Font& font, const juce::String& caption, int width);

    /** Title of the section that holds parameters missing from the layout table. */
    static constexpr const char* unlistedSectionTitle = "More";

private:
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Cell
    {
        std::unique_ptr<juce::Component> control;
        std::unique_ptr<juce::Label> caption; // knobs and selectors; switches draw their own
        std::unique_ptr<Led> led;             // switches: child of the button, follows its parameter
        int width = 0;
    };

    struct Section
    {
        std::unique_ptr<juce::GroupComponent> group;
        std::vector<Cell> cells;
        Place place = Place::next;
        int contentWidth() const;
    };

    int cellWidthFor (state::Kind, Widget, const juce::String& caption) const;
    void controlMenuRequested (const juce::String& paramId, juce::Component& control);
    void addControl (Section&, juce::AudioProcessorValueTreeState&, const PanelControl&);
    void addTapTempo (Section&, juce::AudioProcessorValueTreeState&);
    void addStepEditor (Section&, juce::AudioProcessor&);
    /** Places a section's cells in its group: `extra` spare pixels split either side, from `top`. */
    static void layoutCells (Section&, int extra, int top);

    // Declaration order matters: the LookAndFeel outlives the controls, and the
    // attachments are destroyed before the controls they observe.
    NocturneLookAndFeel lnf;
    PanelRenderer panel; // after lnf: its options take the logotype font from it
    std::vector<Section> sections;
    std::vector<std::unique_ptr<ButtonAttachment>> buttonAttachments;
    std::vector<std::unique_ptr<ComboAttachment>> comboAttachments;
    std::unique_ptr<ParameterReadout> readout;
    std::unique_ptr<juce::Label> readoutTitle;
    PresetManager* presets = nullptr; // the processor's, when it is a NocturneProcessor
    std::unique_ptr<PresetBar> presetBar;
    std::unique_ptr<PresetBrowser> presetBrowser; // last: drawn over everything else
    std::vector<std::vector<int>> rows; // section indices per row (not the footer)
    std::vector<int> footerSections;    // section indices in the footer strip
    int sectionHeight = 0;
    std::map<juce::String, juce::Component*> controlsById;
    juce::String learningParam;
    TapTempoButton* tapTempo = nullptr; // owned by its section's cell
    StepEditor* stepEditor = nullptr;   // owned by its section's cell

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NocturnePanel)
};
} // namespace nocturne::gui
