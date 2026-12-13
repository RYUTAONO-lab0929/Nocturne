// The footer's preset strip (NOC-GUI-006, #55), after the concept's BANK and
// PROGRAM displays: two red 7-segment read-outs (bank number, 2 digits;
// program number within the bank, 3 digits) under small gold titles,
// previous / next buttons, and the preset's name in gold below them. The
// program display's last decimal point lights while the sound differs from
// the preset (and the name gets " *"), as hardware programs show an edit.
// Clicking the name opens the preset browser (onOpenBrowser).
//
// Without a preset: "--" and "---" and the name "No Preset". A failed action
// (a file that changed on disk and no longer reads) shows its message in red
// in place of the name for about three seconds.
//
// Every part has a component ID (for tests and tools), a title and a
// description; the buttons are keyboard-focusable buttons (Space / Return).
// refresh() polls the PresetManager (the editor's 15 Hz timer calls it).
#pragma once

#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

#include "NocturneLookAndFeel.h"
#include "SevenSegmentDisplay.h"

namespace nocturne
{
class PresetManager;
}

namespace nocturne::gui
{
class PresetBar final : public juce::Component
{
public:
    static constexpr int bankDigits = 2;
    static constexpr int programDigits = 3;

    static constexpr const char* bankTitleId = "preset.bankTitle";
    static constexpr const char* bankId = "preset.bank";
    static constexpr const char* programTitleId = "preset.programTitle";
    static constexpr const char* programId = "preset.program";
    static constexpr const char* prevId = "preset.prev";
    static constexpr const char* nextId = "preset.next";
    static constexpr const char* nameId = "preset.name";

    /** `manager` may be null (a processor without presets): everything is disabled. */
    PresetBar (PresetManager*, NocturneLookAndFeel&);
    ~PresetBar() override;

    std::function<void()> onOpenBrowser;

    /** Reads the manager's slot and shows it. */
    void refresh();
    /** The editor's timer: counts down a shown error (errorRefreshes ticks), then refreshes. */
    void timerTick();
    static constexpr int errorRefreshes = 45; // about 3 s at the editor's 15 Hz
    /** Shows `message` in red in place of the name for about three seconds. */
    void showError (const juce::String& message);

    /** The width this strip needs (its height is the footer group's). */
    static int preferredWidth();

    SevenSegmentDisplay& getBankDisplay() noexcept { return bank; }
    SevenSegmentDisplay& getProgramDisplay() noexcept { return program; }
    juce::Button& getPrevButton() noexcept;
    juce::Button& getNextButton() noexcept;
    juce::Button& getNameButton() noexcept;
    juce::Label& getBankTitle() noexcept { return bankTitle; }
    juce::Label& getProgramTitle() noexcept { return programTitle; }
    /** The name text as shown (with " *" when modified, or the error). */
    juce::String getShownName() const;

    void resized() override;

private:
    class ArrowButton;
    class NameButton;
    void step (bool forward);

    PresetManager* manager;
    juce::Label bankTitle, programTitle;
    SevenSegmentDisplay bank { bankDigits }, program { programDigits };
    std::unique_ptr<ArrowButton> prev, next;
    std::unique_ptr<NameButton> name;
    juce::String error;
    int errorTicks = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetBar)
};
} // namespace nocturne::gui
