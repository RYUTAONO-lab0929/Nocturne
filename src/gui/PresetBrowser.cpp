#include "PresetBrowser.h"

#include "plugin/PresetManager.h"

namespace nocturne::gui
{
namespace
{
juce::String fromStd (const std::string& s) { return juce::String::fromUTF8 (s.data(), (int) s.size()); }

void styleTitle (juce::Label& l, NocturneLookAndFeel& lnf, const juce::String& text, float height)
{
    l.setText (text, juce::dontSendNotification);
    l.setFont (lnf.labelFont (height, type::sectionTitleTracking));
    l.setColour (juce::Label::textColourId, palette::brassGold);
    l.setJustificationType (juce::Justification::centredLeft);
    l.setBorderSize ({});
    l.setInterceptsMouseClicks (false, false);
    l.setAccessible (false); // the lists and the field carry the titles
}
} // namespace

class PresetBrowser::BankModel final : public juce::ListBoxModel
{
public:
    BankModel (PresetBrowser& b) : owner (b) {}

    int getNumRows() override { return (int) owner.manager.getLibrary().banks().size(); }

    juce::String getNameForRow (int row) override
    {
        const auto* b = owner.manager.getLibrary().bank (row);
        if (b == nullptr)
            return {};
        return fromStd (b->name) + ", " + juce::String ((int) b->presets.size()) + " presets"
               + (b->isUser() ? juce::String() : juce::String (", read-only"));
    }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        const auto* b = owner.manager.getLibrary().bank (row);
        if (b == nullptr)
            return;
        if (selected)
        {
            g.setColour (palette::darkGold.withAlpha (0.55f));
            g.fillRect (0, 0, width, height);
        }
        g.setFont (owner.lnf.labelFont (type::valueHeight, type::controlLabelTracking));
        g.setColour (selected ? palette::highlightGold : palette::brassGold);
        g.drawFittedText (fromStd (b->name), 10, 0, width - 60, height, juce::Justification::centredLeft, 1, 0.85f);
        g.setColour (palette::brassGold.withAlpha (0.6f));
        g.drawText (juce::String ((int) b->presets.size()), width - 48, 0, 38, height, juce::Justification::centredRight);
    }

    void selectedRowsChanged (int row) override
    {
        if (row != owner.selectedBank)
        {
            owner.selectedBank = row;
            owner.disarmDelete();
            owner.presetList.deselectAllRows();
            owner.presetList.updateContent();
            owner.presetList.repaint();
            owner.updateButtons();
        }
    }

private:
    PresetBrowser& owner;
};

class PresetBrowser::PresetModel final : public juce::ListBoxModel
{
public:
    PresetModel (PresetBrowser& b) : owner (b) {}

    int getNumRows() override
    {
        const auto* b = owner.currentBank();
        return b != nullptr ? (int) b->presets.size() : 0;
    }

    juce::String getNameForRow (int row) override
    {
        const auto* b = owner.currentBank();
        if (b == nullptr || row < 0 || row >= (int) b->presets.size())
            return {};
        const bool current = owner.currentRefCached() == state::PresetRef { owner.selectedBank, row };
        return juce::String (row + 1) + " " + fromStd (b->presets[(std::size_t) row].name) + (current ? ", current" : "");
    }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        const auto* b = owner.currentBank();
        if (b == nullptr || row < 0 || row >= (int) b->presets.size())
            return;
        if (selected)
        {
            g.setColour (palette::darkGold.withAlpha (0.55f));
            g.fillRect (0, 0, width, height);
        }
        const bool current = owner.currentRefCached() == state::PresetRef { owner.selectedBank, row };
        if (current) // the loaded preset: a lit red LED
            NocturneLookAndFeel::drawLed (g, juce::Rectangle<float> (8.0f, (float) height * 0.5f - 3.5f, 7.0f, 7.0f),
                                          NocturneLookAndFeel::LedLevel::on, false, palette::ledRed, true);
        g.setFont (owner.lnf.labelFont (type::valueHeight, type::controlLabelTracking));
        g.setColour (palette::brassGold.withAlpha (0.6f));
        g.drawText (juce::String (row + 1), 20, 0, 34, height, juce::Justification::centredRight);
        g.setColour (selected || current ? palette::highlightGold : palette::brassGold);
        g.drawFittedText (fromStd (b->presets[(std::size_t) row].name), 64, 0, width - 72, height,
                          juce::Justification::centredLeft, 1, 0.85f);
    }

    void selectedRowsChanged (int row) override
    {
        owner.disarmDelete();
        if (const auto* b = owner.currentBank(); b != nullptr && row >= 0 && row < (int) b->presets.size())
            owner.nameField.setText (fromStd (b->presets[(std::size_t) row].name), juce::dontSendNotification);
        owner.updateButtons();
    }

    void returnKeyPressed (int) override { owner.loadSelected(); }
    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override { owner.loadSelected(); }
    void deleteKeyPressed (int) override { owner.deleteSelected(); }

private:
    PresetBrowser& owner;
};

PresetBrowser::PresetBrowser (PresetManager& m, NocturneLookAndFeel& l) : manager (m), lnf (l)
{
    setTitle ("Preset browser");
    setDescription ("Banks and presets: load, save, save as, rename and delete");
    setWantsKeyboardFocus (false);
    setInterceptsMouseClicks (true, true);

    styleTitle (banksTitle, lnf, "BANKS", type::footerTitleHeight);
    styleTitle (presetsTitle, lnf, "PRESETS", type::footerTitleHeight);
    styleTitle (nameTitle, lnf, "NAME", type::footerTitleHeight);
    for (auto* t : { &banksTitle, &presetsTitle, &nameTitle })
        addAndMakeVisible (*t);

    bankModel = std::make_unique<BankModel> (*this);
    presetModel = std::make_unique<PresetModel> (*this);
    bankList.setModel (bankModel.get());
    presetList.setModel (presetModel.get());
    bankList.setComponentID (bankListId);
    presetList.setComponentID (presetListId);
    bankList.setTitle ("Banks");
    bankList.setDescription ("Preset banks: factory banks are read-only");
    presetList.setTitle ("Presets");
    presetList.setDescription ("Presets of the selected bank: Return loads, Delete deletes a user preset");
    for (auto* list : { &bankList, &presetList })
    {
        list->setRowHeight (metrics::browserRowHeight);
        list->setOutlineThickness (1);
        list->setWantsKeyboardFocus (true);
        addAndMakeVisible (*list);
    }

    message.setComponentID (messageId);
    message.setFont (lnf.labelFont (type::valueHeight));
    message.setJustificationType (juce::Justification::centredLeft);
    message.setBorderSize ({ 0, 2, 0, 2 });
    message.setMinimumHorizontalScale (0.8f);
    message.setTitle ("Status");
    addAndMakeVisible (message);

    nameField.setComponentID (nameFieldId);
    nameField.setTitle ("Preset name");
    nameField.setDescription ("Name for Save As and Rename");
    nameField.setFont (lnf.labelFont (type::valueHeight + 1.0f));
    nameField.setIndents (8, 6);
    nameField.onTextChange = [this] {
        limitNameBytes();
        updateButtons();
    };
    nameField.onReturnKey = [this] { saveAsNew(); };
    nameField.onEscapeKey = [this] { close(); };
    addAndMakeVisible (nameField);

    const std::pair<juce::TextButton*, const char*> buttons[] = {
        { &loadButton, loadId }, { &saveButton, saveId }, { &saveAsButton, saveAsId },
        { &renameButton, renameId }, { &deleteButton, deleteId }, { &closeButton, closeId },
    };
    for (auto [b, id] : buttons)
    {
        b->setComponentID (id);
        b->setWantsKeyboardFocus (true);
        addAndMakeVisible (*b);
    }
    loadButton.setDescription ("Loads the selected preset");
    saveButton.setDescription ("Saves the sound over the current user preset, or as a new user preset");
    saveAsButton.setDescription ("Saves the sound as a new user preset with the name in the field");
    renameButton.setDescription ("Renames the selected user preset to the name in the field");
    deleteButton.setDescription ("Deletes the selected user preset (press twice)");
    closeButton.setDescription ("Closes the browser");
    loadButton.onClick = [this] { loadSelected(); };
    saveButton.onClick = [this] { saveCurrent(); };
    saveAsButton.onClick = [this] { saveAsNew(); };
    renameButton.onClick = [this] { renameSelected(); };
    deleteButton.onClick = [this] { deleteSelected(); };
    closeButton.onClick = [this] { close(); };

    setFocusContainerType (FocusContainerType::keyboardFocusContainer);
    int order = 1;
    for (juce::Component* c : std::initializer_list<juce::Component*> { &bankList, &presetList, &nameField, &loadButton, &saveButton,
                                                                         &saveAsButton, &renameButton, &deleteButton, &closeButton })
        c->setExplicitFocusOrder (order++);
    updateButtons();
}

PresetBrowser::~PresetBrowser()
{
    bankList.setModel (nullptr);
    presetList.setModel (nullptr);
}

juce::TextButton& PresetBrowser::getButton (const juce::String& id)
{
    for (auto* b : { &loadButton, &saveButton, &saveAsButton, &renameButton, &deleteButton, &closeButton })
        if (b->getComponentID() == id)
            return *b;
    jassertfalse;
    return closeButton;
}

const state::PresetBank* PresetBrowser::currentBank() const { return manager.getLibrary().bank (selectedBank); }

int PresetBrowser::getSelectedProgram() const
{
    const int row = presetList.getSelectedRow();
    const auto* b = currentBank();
    return b != nullptr && row >= 0 && row < (int) b->presets.size() ? row : -1;
}

state::PresetRef PresetBrowser::selectedRef() const
{
    const int program = getSelectedProgram();
    return program >= 0 ? state::PresetRef { selectedBank, program } : state::PresetRef {};
}

void PresetBrowser::selectBank (int bank)
{
    if (manager.getLibrary().bank (bank) == nullptr)
        return;
    bankList.selectRow (bank); // BankModel::selectedRowsChanged follows
    if (selectedBank != bank) // already selected: nothing was called
        bankModel->selectedRowsChanged (bank);
}

void PresetBrowser::selectProgram (int program)
{
    if (const auto* b = currentBank(); b != nullptr && program >= 0 && program < (int) b->presets.size())
        presetList.selectRow (program);
    else
        presetList.deselectAllRows();
}

void PresetBrowser::reloadLists (state::PresetRef select)
{
    selectedBank = -1;
    bankList.updateContent();
    presetList.updateContent();
    auto& lib = manager.getLibrary();
    int bank = select.bank;
    if (lib.bank (bank) == nullptr)
        bank = lib.userRootBank() >= 0 ? lib.userRootBank() : (lib.banks().empty() ? -1 : 0);
    bankList.deselectAllRows();
    if (bank >= 0)
    {
        selectBank (bank);
        if (select.bank == bank)
            selectProgram (select.program);
        presetList.scrollToEnsureRowIsOnscreen (juce::jmax (0, select.program));
    }
    bankList.repaint();
    presetList.repaint();
    seenRevision = manager.getRevision();
    updateButtons();
}

void PresetBrowser::open()
{
    manager.rescan();
    disarmDelete();
    const auto current = manager.currentRef();
    reloadLists (current);
    const auto status = manager.getStatus();
    nameField.setText (status.hasPreset ? status.name : juce::String(), juce::dontSendNotification);
    const auto& issues = manager.getLibrary().issues();
    if (! issues.empty())
        setMessage (juce::String ((int) issues.size()) + (issues.size() == 1 ? " file" : " files")
                        + " could not be read: " + fromStd (issues.front().error),
                    true);
    else
        setMessage (juce::String (manager.getLibrary().numPresets()) + " presets", false);
    updateButtons();
    setVisible (true);
    toFront (false);
    if (isShowing())
        presetList.grabKeyboardFocus();
}

state::PresetRef PresetBrowser::currentRefCached()
{
    const auto rev = manager.getRevision();
    if (! cacheValid || rev != cachedRevision)
    {
        cachedCurrent = manager.currentRef();
        cachedRevision = rev;
        cacheValid = true;
    }
    return cachedCurrent;
}

void PresetBrowser::limitNameBytes()
{
    const auto text = nameField.getText();
    if (text.getNumBytesAsUTF8() <= state::kMaxNameBytes)
        return;
    // Drop whole characters from the end until it fits (the rule is bytes, not characters).
    auto cut = text;
    while (cut.getNumBytesAsUTF8() > state::kMaxNameBytes)
        cut = cut.dropLastCharacters (1);
    nameField.setText (cut, juce::dontSendNotification);
    nameField.moveCaretToEnd();
    setMessage ("Names are at most " + juce::String ((int) state::kMaxNameBytes) + " bytes", true);
}

void PresetBrowser::close()
{
    disarmDelete();
    setVisible (false);
    if (onClose)
        onClose();
}

void PresetBrowser::refreshIfChanged()
{
    if (isVisible() && manager.getRevision() != seenRevision)
    {
        const auto keep = selectedRef();
        reloadLists (keep.valid() ? keep : manager.currentRef());
    }
}

void PresetBrowser::setMessage (const juce::String& text, bool error)
{
    messageIsError = error;
    message.setText (text, juce::dontSendNotification);
    message.setColour (juce::Label::textColourId, error ? palette::ledRed : palette::brassGold);
    message.setDescription (text);
}

void PresetBrowser::updateButtons()
{
    const auto* b = currentBank();
    const bool selected = selectedRef().valid();
    const bool userPreset = selected && b != nullptr && b->isUser();
    const bool haveName = nameField.getText().trim().isNotEmpty();
    loadButton.setEnabled (selected);
    saveButton.setEnabled (true);
    saveAsButton.setEnabled (haveName);
    renameButton.setEnabled (userPreset && haveName);
    deleteButton.setEnabled (userPreset);
    deleteButton.setButtonText (deleteArmed.valid() ? "Confirm Delete" : "Delete");
}

void PresetBrowser::disarmDelete()
{
    if (deleteArmed.valid())
    {
        deleteArmed = {};
        updateButtons();
    }
}

void PresetBrowser::loadSelected()
{
    disarmDelete();
    const auto ref = selectedRef();
    if (! ref.valid())
        return;
    const auto r = manager.load (ref);
    setMessage (r.message, ! r.ok);
    reloadLists (ref);
    if (onPresetChanged)
        onPresetChanged();
}

void PresetBrowser::saveCurrent()
{
    disarmDelete();
    const auto r = manager.save();
    setMessage (r.message, ! r.ok);
    reloadLists (r.ok ? manager.currentRef() : selectedRef());
    if (onPresetChanged)
        onPresetChanged();
}

void PresetBrowser::saveAsNew()
{
    disarmDelete();
    const auto* b = currentBank();
    const int bank = b != nullptr && b->isUser() ? selectedBank : -1; // factory bank: into "User"
    const auto r = manager.saveAs (nameField.getText(), bank);
    setMessage (r.message, ! r.ok);
    reloadLists (r.ok ? manager.currentRef() : selectedRef());
    if (onPresetChanged)
        onPresetChanged();
}

void PresetBrowser::renameSelected()
{
    disarmDelete();
    const auto ref = selectedRef();
    if (! ref.valid())
        return;
    const auto newName = nameField.getText();
    const auto r = manager.rename (ref, newName);
    setMessage (r.message, ! r.ok);
    auto select = ref;
    if (r.ok) // find it again under its new name, in the same bank
        select = manager.getLibrary().findByName (newName.trim().toStdString(), ref.bank);
    reloadLists (select);
    if (onPresetChanged)
        onPresetChanged();
}

void PresetBrowser::deleteSelected()
{
    const auto ref = selectedRef();
    const auto* b = currentBank();
    if (! ref.valid() || b == nullptr || ! b->isUser())
        return;
    if (deleteArmed != ref)
    {
        deleteArmed = ref;
        setMessage ("Delete \"" + fromStd (b->presets[(std::size_t) ref.program].name)
                        + "\"? The file is deleted for good. Press Confirm Delete to go ahead.",
                    true);
        updateButtons();
        return;
    }
    deleteArmed = {};
    const auto r = manager.remove (ref);
    setMessage (r.message, ! r.ok);
    const auto* after = manager.getLibrary().bank (ref.bank); // an emptied sub-bank is no longer listed
    reloadLists (after != nullptr ? state::PresetRef { ref.bank, juce::jmin (ref.program, (int) after->presets.size() - 1) }
                                  : manager.currentRef());
    if (onPresetChanged)
        onPresetChanged();
}

juce::Rectangle<int> PresetBrowser::getPlateBounds() const
{
    return getLocalBounds().withSizeKeepingCentre (juce::jmin (metrics::browserWidth, getWidth() - 2 * metrics::panelMargin),
                                                   juce::jmin (metrics::browserHeight, getHeight() - 2 * metrics::panelMargin));
}

void PresetBrowser::paint (juce::Graphics& g)
{
    g.fillAll (palette::pianoBlack.withAlpha (metrics::browserBackdropAlpha));
    const auto plate = getPlateBounds().toFloat();
    juce::ColourGradient fill (palette::panelBlack.brighter (metrics::sectionPlateLift), 0.0f, plate.getY(),
                               palette::panelBlack, 0.0f, plate.getY() + 80.0f, false);
    g.setGradientFill (fill);
    g.fillRoundedRectangle (plate, metrics::sectionCornerRadius);
    g.setColour (palette::brassGold.withAlpha (metrics::sectionOutlineAlpha));
    g.drawRoundedRectangle (plate.reduced (0.5f), metrics::sectionCornerRadius, metrics::lineThickness);
    g.setColour (palette::brassGold);
    g.setFont (lnf.labelFont (type::sectionTitleHeight, type::sectionTitleTracking));
    g.drawText ("PRESET BROWSER", plate.reduced (20.0f, 0.0f).withY (plate.getY() + 20.0f).withHeight (26.0f),
                juce::Justification::centredLeft, false);
}

void PresetBrowser::resized()
{
    const auto plate = getPlateBounds();
    auto r = plate.reduced (20);
    r.removeFromTop (26); // the title, drawn by paint()
    r.removeFromTop (8);

    auto buttonsRow = r.removeFromBottom (metrics::browserButtonHeight);
    r.removeFromBottom (12);
    auto nameRow = r.removeFromBottom (28);
    r.removeFromBottom (8);
    message.setBounds (r.removeFromBottom (22));
    r.removeFromBottom (8);

    auto banksCol = r.removeFromLeft (metrics::browserBankListWidth);
    r.removeFromLeft (16);
    banksTitle.setBounds (banksCol.removeFromTop (metrics::footerTitleBand));
    banksCol.removeFromTop (4);
    bankList.setBounds (banksCol);
    presetsTitle.setBounds (r.removeFromTop (metrics::footerTitleBand));
    r.removeFromTop (4);
    presetList.setBounds (r);

    nameTitle.setBounds (nameRow.removeFromLeft (60));
    nameField.setBounds (nameRow);

    juce::TextButton* buttons[] = { &loadButton, &saveButton, &saveAsButton, &renameButton, &deleteButton, &closeButton };
    const int gap = 10;
    const int w = (buttonsRow.getWidth() - gap * 5) / 6;
    for (auto* b : buttons)
    {
        b->setBounds (buttonsRow.removeFromLeft (w));
        buttonsRow.removeFromLeft (gap);
    }
}

bool PresetBrowser::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        close();
        return true;
    }
    return false;
}

void PresetBrowser::mouseDown (const juce::MouseEvent& e)
{
    // A click on the veil outside the plate closes the browser.
    if (! getPlateBounds().contains (e.getPosition()))
        close();
}
} // namespace nocturne::gui
