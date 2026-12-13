#include "PresetBar.h"

#include "plugin/PresetManager.h"

namespace nocturne::gui
{
namespace
{
constexpr int errorRefreshes = 45; // about 3 s at the editor's 15 Hz

int displayWidth (int digits) { return digits * metrics::displayDigitWidth + 16; }
} // namespace

/** A small plate with a gold triangle pointing left or right. */
class PresetBar::ArrowButton final : public juce::Button
{
public:
    ArrowButton (const juce::String& n, bool rightwards) : juce::Button (n), right (rightwards) {}

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (down ? palette::darkGold.withAlpha (0.6f) : palette::pianoBlack);
        g.fillRoundedRectangle (r, metrics::sectionCornerRadius);
        g.setColour ((hasKeyboardFocus (false) || over ? palette::brassGold : palette::darkGold).withMultipliedAlpha (isEnabled() ? 1.0f : 0.4f));
        g.drawRoundedRectangle (r, metrics::sectionCornerRadius, metrics::lineThickness);
        const auto c = r.getCentre();
        const float w = 5.0f, h = 6.0f;
        juce::Path tri;
        if (right)
            tri.addTriangle (c.x - w * 0.5f, c.y - h, c.x - w * 0.5f, c.y + h, c.x + w, c.y);
        else
            tri.addTriangle (c.x + w * 0.5f, c.y - h, c.x + w * 0.5f, c.y + h, c.x - w, c.y);
        g.setColour ((over ? palette::highlightGold : palette::brassGold).withMultipliedAlpha (isEnabled() ? 1.0f : 0.4f));
        g.fillPath (tri);
    }

private:
    bool right;
};

/** The preset's name in gold; a click opens the browser. */
class PresetBar::NameButton final : public juce::Button
{
public:
    explicit NameButton (NocturneLookAndFeel& l) : juce::Button ("Preset name"), lnf (l) {}

    juce::String text;
    bool isError = false;
    bool dim = false;

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        if (over || down || hasKeyboardFocus (false))
        {
            g.setColour (palette::darkGold.withAlpha (down ? 0.5f : 0.25f));
            g.fillRoundedRectangle (r, metrics::sectionCornerRadius);
        }
        g.setColour (palette::darkGold.withAlpha (0.8f));
        g.drawLine (r.getX(), r.getBottom(), r.getRight(), r.getBottom(), metrics::lineThickness); // a gold underline
        auto colour = isError ? palette::ledRed : (over ? palette::highlightGold : palette::brassGold);
        if (dim && ! isError)
            colour = colour.withMultipliedAlpha (0.6f);
        g.setColour (colour.withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f));
        g.setFont (lnf.labelFont (type::valueHeight + 1.0f, type::controlLabelTracking));
        g.drawFittedText (text, getLocalBounds().reduced (6, 0), juce::Justification::centredLeft, 1, 0.8f);
    }

private:
    NocturneLookAndFeel& lnf;
};

PresetBar::PresetBar (PresetManager* m, NocturneLookAndFeel& lnf) : manager (m)
{
    for (auto [label, text, id] : { std::tuple { &bankTitle, "BANK", bankTitleId }, std::tuple { &programTitle, "PROGRAM", programTitleId } })
    {
        label->setText (text, juce::dontSendNotification);
        label->setComponentID (id);
        label->setFont (lnf.labelFont (type::footerTitleHeight, type::sectionTitleTracking));
        label->setColour (juce::Label::textColourId, palette::brassGold);
        label->setJustificationType (juce::Justification::centredLeft);
        label->setBorderSize ({});
        label->setInterceptsMouseClicks (false, false);
        label->setAccessible (false); // the displays carry the titles
        addAndMakeVisible (*label);
    }

    bank.setComponentID (bankId);
    bank.setTitle ("Bank");
    bank.setDescription ("Number of the bank of the current preset");
    program.setComponentID (programId);
    program.setTitle ("Program");
    program.setDescription ("Number of the current preset in its bank; the point lights when the sound is edited");
    addAndMakeVisible (bank);
    addAndMakeVisible (program);

    prev = std::make_unique<ArrowButton> ("Previous preset", false);
    next = std::make_unique<ArrowButton> ("Next preset", true);
    name = std::make_unique<NameButton> (lnf);
    prev->setComponentID (prevId);
    next->setComponentID (nextId);
    name->setComponentID (nameId);
    prev->setTitle ("Previous preset");
    prev->setDescription ("Loads the previous preset (wraps around)");
    next->setTitle ("Next preset");
    next->setDescription ("Loads the next preset (wraps around)");
    name->setTitle ("Preset");
    name->setDescription ("Opens the preset browser");
    prev->onClick = [this] { step (false); };
    next->onClick = [this] { step (true); };
    name->onClick = [this] {
        if (onOpenBrowser)
            onOpenBrowser();
    };
    for (juce::Button* b : { (juce::Button*) prev.get(), (juce::Button*) next.get(), (juce::Button*) name.get() })
    {
        b->setWantsKeyboardFocus (true);
        b->setEnabled (manager != nullptr);
        addAndMakeVisible (*b);
    }
    refresh();
}

PresetBar::~PresetBar() = default;

int PresetBar::preferredWidth()
{
    return displayWidth (bankDigits) + metrics::presetGap + displayWidth (programDigits) + metrics::presetGap
           + 2 * metrics::presetButtonWidth + 4;
}

void PresetBar::step (bool forward)
{
    if (manager == nullptr)
        return;
    const auto r = forward ? manager->next() : manager->previous();
    if (r.ok)
        errorTicks = 0;
    else
        showError (r.message);
    refresh();
}

void PresetBar::showError (const juce::String& message)
{
    error = message;
    errorTicks = errorRefreshes;
    refresh();
}

juce::String PresetBar::getShownName() const { return name->text; }
juce::Button& PresetBar::getPrevButton() noexcept { return *prev; }
juce::Button& PresetBar::getNextButton() noexcept { return *next; }
juce::Button& PresetBar::getNameButton() noexcept { return *name; }

void PresetBar::refresh()
{
    PresetManager::Status s;
    bool modified = false;
    if (manager != nullptr)
    {
        s = manager->getStatus();
        modified = manager->isModified();
    }
    const auto num = [] (int n, int digits) {
        return n > 0 && juce::String (n).length() <= digits ? juce::String (n) : juce::String::repeatedString ("-", digits);
    };
    bank.setText (s.hasPreset ? num (s.bank, bankDigits) : juce::String::repeatedString ("-", bankDigits));
    program.setText ((s.hasPreset ? num (s.program, programDigits) : juce::String::repeatedString ("-", programDigits))
                     + (modified ? "." : ""));
    bank.setAccessibleText (s.hasPreset && s.bank > 0 ? juce::String (s.bank) + " (" + s.bankName + ")" : juce::String ("none"));
    program.setAccessibleText ((s.hasPreset && s.program > 0 ? juce::String (s.program) : juce::String ("none"))
                               + (modified ? ", edited" : ""));

    juce::String text = s.hasPreset ? s.name + (modified ? " *" : "") : juce::String ("No Preset");
    bool isError = false;
    if (errorTicks > 0)
    {
        --errorTicks;
        text = error;
        isError = true;
    }
    if (text != name->text || isError != name->isError || name->dim != ! s.hasPreset)
    {
        name->text = text;
        name->isError = isError;
        name->dim = ! s.hasPreset;
        name->setTitle ("Preset: " + text);
        name->repaint();
    }
}

void PresetBar::resized()
{
    // Title band, control band (displays and arrows, centred), caption band (the name).
    const int titleBand = metrics::footerTitleBand;
    const int controlBand = metrics::cellHeight - metrics::labelHeight;
    const int displayY = titleBand + (controlBand - metrics::displayHeight) / 2;
    int x = 0;
    bankTitle.setBounds (x, 0, displayWidth (bankDigits), titleBand);
    bank.setBounds (x, displayY, displayWidth (bankDigits), metrics::displayHeight);
    x += displayWidth (bankDigits) + metrics::presetGap;
    programTitle.setBounds (x, 0, displayWidth (programDigits), titleBand);
    program.setBounds (x, displayY, displayWidth (programDigits), metrics::displayHeight);
    x += displayWidth (programDigits) + metrics::presetGap;
    const int buttonY = titleBand + (controlBand - metrics::presetButtonHeight) / 2;
    prev->setBounds (x, buttonY, metrics::presetButtonWidth, metrics::presetButtonHeight);
    next->setBounds (x + metrics::presetButtonWidth + 4, buttonY, metrics::presetButtonWidth, metrics::presetButtonHeight);
    name->setBounds (0, titleBand + controlBand + 2, getWidth(), metrics::presetNameHeight);
}
} // namespace nocturne::gui
