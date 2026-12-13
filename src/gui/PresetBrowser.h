// The preset browser (NOC-GUI-006, #55): an overlay over the panel, opened by
// clicking the preset name in the footer. A piano-black veil covers the panel
// and a gold-outlined plate holds:
//   - BANKS: every bank (Factory..., User...), and PRESETS: the presets of the
//     selected bank, numbered, with the current one marked by a red LED;
//   - a status line (what happened, or why not, in red; files that could not
//     be read are counted here);
//   - NAME: the text field for Save As and Rename;
//   - Load, Save, Save As, Rename, Delete and Close.
// Factory banks are read-only (Rename and Delete are disabled there; Save As
// then saves into the "User" bank). Delete asks once more: the first press
// arms it ("Confirm Delete"), the second deletes the file; anything else
// disarms it.
//
// Keyboard: Tab / Shift+Tab move between the lists, the field and the
// buttons; up / down move in a list; Return (or a double-click) on a preset
// loads it; Delete / Backspace on a preset asks to delete it; Escape closes.
// Every part has a component ID, a title and a description; the lists name
// their rows for assistive technology.
//
// It is a child component of the panel (no window of its own), so it scales
// with the editor and can be drawn offscreen (the snapshot test does).
#pragma once

#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

#include "NocturneLookAndFeel.h"
#include "state/PresetLibrary.h"

namespace nocturne
{
class PresetManager;
}

namespace nocturne::gui
{
class PresetBrowser final : public juce::Component
{
public:
    static constexpr const char* bankListId = "browser.banks";
    static constexpr const char* presetListId = "browser.presets";
    static constexpr const char* nameFieldId = "browser.name";
    static constexpr const char* messageId = "browser.message";
    static constexpr const char* loadId = "browser.load";
    static constexpr const char* saveId = "browser.save";
    static constexpr const char* saveAsId = "browser.saveAs";
    static constexpr const char* renameId = "browser.rename";
    static constexpr const char* deleteId = "browser.delete";
    static constexpr const char* closeId = "browser.close";

    PresetBrowser (PresetManager&, NocturneLookAndFeel&);
    ~PresetBrowser() override;

    /** Rescans the folders, selects the current preset and shows the browser. */
    void open();
    /** Hides it (onClose is called). */
    void close();
    std::function<void()> onClose;
    /** Called after an action changed the preset slot or the library. */
    std::function<void()> onPresetChanged;

    // State and parts, for tests and the panel.
    int getSelectedBank() const noexcept { return selectedBank; }
    int getSelectedProgram() const;
    void selectBank (int bank);
    void selectProgram (int program);
    juce::ListBox& getBankList() noexcept { return bankList; }
    juce::ListBox& getPresetList() noexcept { return presetList; }
    juce::TextEditor& getNameField() noexcept { return nameField; }
    juce::Label& getMessage() noexcept { return message; }
    bool isMessageError() const noexcept { return messageIsError; }
    juce::TextButton& getButton (const juce::String& id);
    bool isDeleteArmed() const noexcept { return deleteArmed.valid(); }
    /** The plate, in this component's coordinates. */
    juce::Rectangle<int> getPlateBounds() const;

    /** Re-reads the lists when the slot changed elsewhere (the footer's arrows). */
    void refreshIfChanged();

    // Actions (what the buttons do).
    void loadSelected();
    void saveCurrent();
    void saveAsNew();
    void renameSelected();
    void deleteSelected();

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    class BankModel;
    class PresetModel;

    void reloadLists (state::PresetRef select);
    void setMessage (const juce::String&, bool error);
    void updateButtons();
    void disarmDelete();
    state::PresetRef selectedRef() const;
    /** manager.currentRef(), looked up once per manager revision (rows paint often). */
    state::PresetRef currentRefCached();
    /** Keeps the name field within kMaxNameBytes of UTF-8 (whole characters). */
    void limitNameBytes();
    const state::PresetBank* currentBank() const;

    PresetManager& manager;
    NocturneLookAndFeel& lnf;
    std::unique_ptr<BankModel> bankModel;
    std::unique_ptr<PresetModel> presetModel;
    juce::Label banksTitle, presetsTitle, nameTitle, message;
    juce::ListBox bankList, presetList;
    juce::TextEditor nameField;
    juce::TextButton loadButton { "Load" }, saveButton { "Save" }, saveAsButton { "Save As" }, renameButton { "Rename" },
        deleteButton { "Delete" }, closeButton { "Close" };
    int selectedBank = -1;
    state::PresetRef deleteArmed;
    bool messageIsError = false;
    std::uint32_t seenRevision = 0;
    state::PresetRef cachedCurrent;
    std::uint32_t cachedRevision = 0;
    bool cacheValid = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetBrowser)
};
} // namespace nocturne::gui
