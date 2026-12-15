#include "NocturnePanel.h"

#include "plugin/ParameterText.h"
#include "plugin/PluginProcessor.h"

#include <limits>
#include <set>
#include <string>

namespace nocturne::gui
{
namespace
{
/** A switch whose context-menu click (right-click, Ctrl-click) opens the
    panel's menu instead of toggling (#56). */
class PanelSwitch final : public juce::ToggleButton
{
public:
    using juce::ToggleButton::ToggleButton;
    std::function<void()> onPopupMenu;

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            juce::ToggleButton::mouseDown (e);
        else if (onPopupMenu)
            onPopupMenu();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            juce::ToggleButton::mouseUp (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            juce::ToggleButton::mouseDrag (e);
    }
};

/** A selector whose context-menu click opens the panel's menu instead of its list (#56). */
class PanelSelector final : public juce::ComboBox
{
public:
    std::function<void()> onPopupMenu;

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            juce::ComboBox::mouseDown (e);
        else if (onPopupMenu)
            onPopupMenu();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            juce::ComboBox::mouseUp (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            juce::ComboBox::mouseDrag (e);
    }
};

std::unique_ptr<juce::Label> makeCaption (const char* text)
{
    auto l = std::make_unique<juce::Label> (juce::String(), juce::String (text).toUpperCase());
    l->setJustificationType (juce::Justification::centredTop);
    l->setBorderSize ({ 2, metrics::captionInset, 0, metrics::captionInset }); // wraps where cellWidthFor measured
    l->setMinimumHorizontalScale (1.0f); // wrap to a second line, never squeeze
    l->setInterceptsMouseClicks (false, false);
    return l;
}

int baseCellWidth (state::Kind kind, Widget widget)
{
    if (kind == state::Kind::choice && widget != Widget::standard)
        return metrics::ledColumnCellWidth;
    switch (kind)
    {
        case state::Kind::toggle: return metrics::switchCellWidth;
        case state::Kind::choice: return metrics::choiceCellWidth;
        case state::Kind::continuous:
        case state::Kind::stepped: break;
    }
    return metrics::knobCellWidth;
}
} // namespace

int NocturnePanel::captionLines (const juce::Font& font, const juce::String& caption, int width)
{
    // Greedy word wrap, as drawFittedText does when it may not squeeze. A word wider
    // than the width cannot be wrapped: report it as not fitting at all.
    int lines = 0;
    float used = 0.0f;
    const float space = juce::GlyphArrangement::getStringWidth (font, " ");
    for (const auto& word : juce::StringArray::fromTokens (caption.toUpperCase(), " ", ""))
    {
        const float w = juce::GlyphArrangement::getStringWidth (font, word);
        if (w > (float) width)
            return std::numeric_limits<int>::max();
        if (lines == 0 || used + space + w > (float) width)
        {
            ++lines;
            used = w;
        }
        else
        {
            used += space + w;
        }
    }
    return lines;
}

int NocturnePanel::cellWidthFor (state::Kind kind, Widget widget, const juce::String& caption) const
{
    // The grid width, widened (in 2 px steps) until the caption fits in two lines
    // with metrics::captionInset clear on either side, so neighbouring captions never touch.
    const auto font = lnf.labelFont (type::controlLabelHeight, type::controlLabelTracking);
    int w = baseCellWidth (kind, widget);
    while (captionLines (font, caption, w - 2 * metrics::captionInset) > 2)
        w += 2;
    return w;
}

int NocturnePanel::Section::contentWidth() const
{
    int w = 2 * metrics::sectionPadding;
    for (const auto& c : cells)
        w += c.width;
    return w;
}

void NocturnePanel::addControl (Section& section, juce::AudioProcessorValueTreeState& apvts, const PanelControl& spec)
{
    const auto* paramId = spec.paramId;
    const auto* caption = spec.caption;
    auto* param = apvts.getParameter (paramId);
    const auto index = state::indexOf (paramId);
    jassert (param != nullptr && index.has_value()); // the layout names an unknown parameter
    if (param == nullptr || ! index.has_value())
        return;

    Cell cell;
    switch (state::kParams[*index].kind)
    {
        case state::Kind::toggle:
        {
            auto b = std::make_unique<PanelSwitch> (caption);
            b->onPopupMenu = [this, paramId, ptr = b.get()] { controlMenuRequested (paramId, *ptr); };
            b->setClickingTogglesState (true);
            buttonAttachments.push_back (std::make_unique<ButtonAttachment> (apvts, paramId, *b));
            // The LED is its own component, bound to the parameter (not to the button).
            cell.led = std::make_unique<Led>();
            cell.led->setComponentID (juce::String (paramId) + ledIdSuffix);
            cell.led->setLampSize (metrics::switchLedDiameter, metrics::switchLedDiameter);
            cell.led->setAccessible (false); // the switch itself reports its state
            cell.led->bindToParameter (*param, Led::whenOn());
            b->getProperties().set (NocturneLookAndFeel::externalLedProperty, true);
            b->addAndMakeVisible (*cell.led);
            cell.control = std::move (b);
            cell.width = cellWidthFor (state::Kind::toggle, spec.widget, caption);
            break;
        }
        case state::Kind::choice:
        {
            if (spec.widget != Widget::standard)
            {
                const auto legend = spec.widget == Widget::ledColumnWave ? LedSelector::Legend::lfoWaves
                                                                         : LedSelector::Legend::text;
                auto column = std::make_unique<LedSelector> (*param, apvts.undoManager, legend);
                column->onPopupMenu = [this, paramId, ptr = column.get()] { controlMenuRequested (paramId, *ptr); };
                cell.control = std::move (column);
            }
            else
            {
                auto box = std::make_unique<PanelSelector>();
                box->onPopupMenu = [this, paramId, ptr = box.get()] { controlMenuRequested (paramId, *ptr); };
                if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (param))
                    box->addItemList (choice->choices, 1);
                comboAttachments.push_back (std::make_unique<ComboAttachment> (apvts, paramId, *box));
                cell.control = std::move (box);
            }
            cell.caption = makeCaption (caption);
            cell.width = cellWidthFor (state::Kind::choice, spec.widget, caption);
            break;
        }
        case state::Kind::continuous:
        case state::Kind::stepped:
        {
            auto knob = std::make_unique<GoldKnob> (*param, apvts.undoManager);
            if (dynamic_cast<juce::AudioParameterFloat*> (param) != nullptr) // units and note names
            {
                const auto unit = valueUnitFor (paramId);
                knob->setTextParser ([unit] (const juce::String& t) { return parseValueText (unit, t); });
            }
            knob->onPopupMenu = [this, paramId, ptr = knob.get()] { controlMenuRequested (paramId, *ptr); };
            knob->setHelpText ("Drag up or down (Shift for fine), scroll, or use the arrow keys. "
                               "Double-click resets to the default.");
            cell.control = std::move (knob);
            cell.caption = makeCaption (caption);
            cell.width = cellWidthFor (state::Kind::continuous, spec.widget, caption);
            break;
        }
    }

    cell.control->setComponentID (paramId);
    controlsById[paramId] = cell.control.get();
    if (cell.caption != nullptr)
        cell.caption->setComponentID (juce::String (paramId) + captionIdSuffix);
    // Accessibility: every control is named after its parameter, and described by where it is.
    cell.control->setTitle (param->getName (64));
    cell.control->setDescription (section.group->getText() + ": " + caption);
    section.group->addAndMakeVisible (*cell.control);
    if (cell.caption != nullptr)
        section.group->addAndMakeVisible (*cell.caption);
    section.cells.push_back (std::move (cell));
}

void NocturnePanel::addTapTempo (Section& section, juce::AudioProcessorValueTreeState& apvts)
{
    auto* param = apvts.getParameter (pid::bpm);
    jassert (param != nullptr);
    if (param == nullptr)
        return;
    constexpr const char* caption = "Tap";
    Cell cell;
    auto b = std::make_unique<TapTempoButton> (*param);
    b->setComponentID (juce::String (pid::bpm) + TapTempoButton::idSuffix);
    b->setTitle ("Tap Tempo");
    b->setDescription (section.group->getText() + ": " + caption);
    b->setHelpText ("Tap at least 4 times at the tempo you want: sets BPM.");
    tapTempo = b.get();
    cell.control = std::move (b);
    cell.width = cellWidthFor (state::Kind::toggle, Widget::standard, caption);
    section.group->addAndMakeVisible (*cell.control);
    section.cells.push_back (std::move (cell));
}

void NocturnePanel::addStepEditor (Section& section, juce::AudioProcessor& owner)
{
    // The plug-in's sequence, playing step and edits (#205); any other
    // processor (a test's) gets an empty, read-only display.
    StepEditor::Source source;
    if (auto* np = dynamic_cast<NocturneProcessor*> (&owner))
    {
        source.read = [np] { return np->getSequence(); };
        source.edit = [np] (const std::function<void (dsp::SeqPattern&)>& change, dsp::SeqLengthRule rule) {
            return np->editSequence (change, rule);
        };
        source.playingStep = [np] { return np->getPlayingStep(); };
        source.editable = [np] { return np->isSequenceEditable(); };
    }
    Cell cell;
    auto steps = std::make_unique<StepEditor> (std::move (source));
    steps->setComponentID (stepEditorId);
    steps->setDescription (section.group->getText() + ": Steps");
    stepEditor = steps.get();
    cell.control = std::move (steps);
    cell.width = metrics::stepEditorCellWidth;
    section.group->addAndMakeVisible (*cell.control);
    section.cells.push_back (std::move (cell));
}

NocturnePanel::NocturnePanel (juce::AudioProcessor& owner,
                                juce::AudioProcessorValueTreeState& apvts,
                                const std::vector<PanelSection>& layout,
                                bool showUnlisted)
    : panel ({ lnf.scriptFont (type::logoHeight) })
{
    setLookAndFeel (&lnf);
    getProperties().set (GoldKnob::readoutHostProperty, true); // knob read-outs scale with the panel

    std::set<std::string> placed;
    const auto makeSection = [this] (const char* title, Place place = Place::next) -> Section&
    {
        Section section;
        section.group = std::make_unique<juce::GroupComponent> (juce::String(), title);
        section.place = place;
        if (place == Place::footer)
            section.group->getProperties().set (NocturneLookAndFeel::bareSectionProperty, true);
        addAndMakeVisible (*section.group);
        sections.push_back (std::move (section));
        return sections.back();
    };

    for (const auto& spec : layout)
    {
        auto& section = makeSection (spec.title, spec.place);
        for (const auto& ctl : spec.controls)
        {
            const bool fresh = placed.insert (ctl.paramId).second;
            jassert (fresh); // the layout names a parameter twice
            if (fresh)
                addControl (section, apvts, ctl);
        }
        if (spec.tapTempo)
            addTapTempo (section, apvts);
        if (spec.stepEditor)
            addStepEditor (section, owner);
    }

    if (showUnlisted)
    {
        // As many "More" sections as needed, each no wider than one row, so
        // every control stays inside the (fixed-size) editor.
        Section* more = nullptr;
        for (const auto& spec : state::kParams)
            if (placed.count (spec.id) == 0)
            {
                const auto w = cellWidthFor (spec.kind, Widget::standard, spec.name);
                if (more == nullptr || more->contentWidth() + w > metrics::maxRowWidth)
                    more = &makeSection (unlistedSectionTitle);
                addControl (*more, apvts, { spec.id, spec.name });
            }
    }

    readout = std::make_unique<ParameterReadout> (owner);
    addAndMakeVisible (*readout);
    readoutTitle = std::make_unique<juce::Label> (juce::String(), "VALUE");
    readoutTitle->setComponentID (readoutTitleId);
    readoutTitle->setFont (lnf.labelFont (type::footerTitleHeight, type::sectionTitleTracking));
    readoutTitle->setColour (juce::Label::textColourId, palette::brassGold);
    readoutTitle->setJustificationType (juce::Justification::centredLeft);
    readoutTitle->setBorderSize ({});
    readoutTitle->setInterceptsMouseClicks (false, false);
    readoutTitle->setAccessible (false); // the read-out itself announces name and value
    addAndMakeVisible (*readoutTitle);

    // The preset strip (#55), after the read-out; the browser opens over the panel.
    if (auto* np = dynamic_cast<NocturneProcessor*> (&owner))
        presets = &np->getPresetManager();
    presetBar = std::make_unique<PresetBar> (presets, lnf);
    presetBar->onOpenBrowser = [this] { openPresetBrowser(); };
    addAndMakeVisible (*presetBar);

    // Flow the sections into rows no wider than metrics::maxRowWidth; a section
    // marked Place::newRow starts a row. Footer sections go to the footer strip.
    rows.emplace_back();
    int rowWidth = 0;
    for (int i = 0; i < (int) sections.size(); ++i)
    {
        const auto& section = sections[(size_t) i];
        if (section.place == Place::footer)
        {
            footerSections.push_back (i);
            continue;
        }
        const auto w = section.contentWidth();
        const auto needed = rows.back().empty() ? w : rowWidth + metrics::sectionGap + w;
        if (! rows.back().empty() && (needed > metrics::maxRowWidth || section.place == Place::newRow))
        {
            rows.emplace_back();
            rowWidth = w;
        }
        else
        {
            rowWidth = needed;
        }
        rows.back().push_back (i);
    }

    sectionHeight = metrics::sectionTitleBand + metrics::cellHeight + metrics::sectionPadding;
    const auto rowsHeight = (int) rows.size() * sectionHeight + ((int) rows.size() - 1) * metrics::rowGap;
    setOpaque (true); // the panel background covers every pixel
    setSize (metrics::editorWidth, metrics::panelMargin + rowsHeight + metrics::footerHeight);
}

NocturnePanel::~NocturnePanel()
{
    // Detach before the controls go (members are destroyed in reverse order anyway;
    // this keeps the LookAndFeel unset before anything else is torn down).
    setLookAndFeel (nullptr);
}

void NocturnePanel::paint (juce::Graphics& g)
{
    // Frame, face, footer rule and logotype: rendered once per size and scale, then blitted.
    panel.draw (g, getLocalBounds());
}

void NocturnePanel::controlMenuRequested (const juce::String& paramId, juce::Component& control)
{
    if (onControlMenu)
        onControlMenu (paramId, control);
}

void NocturnePanel::mouseDown (const juce::MouseEvent& e)
{
    // Clicks on section plates and captions arrive here too (they do not intercept clicks).
    if (e.mods.isPopupMenu() && onBackgroundMenu)
        onBackgroundMenu (e);
}

juce::Component* NocturnePanel::findControl (const juce::String& paramId) const
{
    const auto it = controlsById.find (paramId);
    return it != controlsById.end() ? it->second : nullptr;
}

void NocturnePanel::setLearningParameter (const juce::String& paramId)
{
    if (paramId == learningParam)
        return;
    auto glowBounds = [this] (const juce::String& id) {
        const auto* c = findControl (id);
        return c != nullptr ? learnGlowArea (*c).expanded (metrics::learnGlowRadius + 2.0f).getSmallestIntegerContainer()
                            : juce::Rectangle<int>();
    };
    repaint (glowBounds (learningParam));
    learningParam = paramId;
    repaint (glowBounds (learningParam));
}

juce::Rectangle<float> NocturnePanel::learnGlowArea (const juce::Component& control) const
{
    auto area = getLocalArea (control.getParentComponent(), control.getBounds()).toFloat();
    if (dynamic_cast<const GoldKnob*> (&control) != nullptr)
        return area.withSizeKeepingCentre ((float) metrics::knobDiameter + 6.0f, (float) metrics::knobDiameter + 6.0f);
    if (dynamic_cast<const juce::ToggleButton*> (&control) != nullptr) // the switch's cap and LED, not its caption
        return area.withTrimmedBottom ((float) metrics::labelHeight).reduced (6.0f, 4.0f);
    return area.expanded (2.0f);
}

void NocturnePanel::paintOverChildren (juce::Graphics& g)
{
    // MIDI learn (#56): a soft LED-red glow around the control waiting for a CC.
    const auto* control = learningParam.isNotEmpty() ? findControl (learningParam) : nullptr;
    if (control == nullptr)
        return;
    const auto area = learnGlowArea (*control);
    const bool round = dynamic_cast<const GoldKnob*> (control) != nullptr;
    const float radius = metrics::learnGlowRadius;
    for (int i = 6; i >= 1; --i) // soft halo: wide and faint outside, narrow and brighter inside
    {
        const float grow = radius * (float) i / 6.0f;
        g.setColour (palette::ledRed.withAlpha (0.06f + 0.05f * (float) (6 - i)));
        const auto r = area.expanded (grow);
        if (round)
            g.drawEllipse (r, 1.6f);
        else
            g.drawRoundedRectangle (r, 4.0f + grow, 1.6f);
    }
    g.setColour (palette::ledRed);
    if (round)
        g.drawEllipse (area, 1.5f);
    else
        g.drawRoundedRectangle (area, 4.0f, 1.5f);
}

void NocturnePanel::layoutCells (Section& s, int extra, int top)
{
    int cx = metrics::sectionPadding + extra / 2;
    for (auto& cell : s.cells)
    {
        const juce::Rectangle<int> area (cx, top, cell.width, metrics::cellHeight);
        const auto controlBand = area.withTrimmedBottom (metrics::labelHeight);
        if (dynamic_cast<GoldKnob*> (cell.control.get()) != nullptr)
            cell.control->setBounds (controlBand.withSizeKeepingCentre (metrics::knobDiameter + 12,
                                                                        metrics::knobDiameter + 12));
        else if (dynamic_cast<juce::ComboBox*> (cell.control.get()) != nullptr)
            cell.control->setBounds (controlBand.withSizeKeepingCentre (cell.width - 10, 22));
        else if (dynamic_cast<LedSelector*> (cell.control.get()) != nullptr)
            cell.control->setBounds (controlBand.reduced (4, 0));
        else
            cell.control->setBounds (area);

        if (cell.led != nullptr)
            cell.led->setBounds (NocturneLookAndFeel::switchLedArea (cell.control->getLocalBounds().toFloat())
                                     .withSizeKeepingCentre (22.0f, 22.0f)
                                     .toNearestInt());

        if (cell.caption != nullptr)
            cell.caption->setBounds (area.withTop (controlBand.getBottom()));
        cx += cell.width;
    }
}

void NocturnePanel::resized()
{
    int y = metrics::panelMargin;
    for (const auto& row : rows)
    {
        int used = 0;
        for (auto i : row)
            used += sections[(size_t) i].contentWidth();
        used += ((int) row.size() - 1) * metrics::sectionGap;
        // Spread the spare width evenly so every row is flush on both sides.
        const auto spare = metrics::maxRowWidth - used;
        int x = metrics::panelMargin;
        for (size_t k = 0; k < row.size(); ++k)
        {
            auto& s = sections[(size_t) row[k]];
            const auto extra = spare / (int) row.size() + ((int) k < spare % (int) row.size() ? 1 : 0);
            const auto w = s.contentWidth() + extra;
            s.group->setBounds (x, y, w, sectionHeight);
            layoutCells (s, extra, metrics::sectionTitleBand);
            x += w + metrics::sectionGap;
        }
        y += sectionHeight + metrics::rowGap;
    }

    // Footer strip under the gold rule (PanelRenderer draws the rule and the
    // logotype): the footer groups from the left, each a small title over its
    // controls, then the 7-segment read-out level with their control band.
    const auto groupTop = getHeight() - metrics::footerHeight + metrics::footerDividerInset + metrics::footerGroupInset;
    int x = metrics::panelMargin;
    for (auto i : footerSections)
    {
        auto& s = sections[(size_t) i];
        const auto w = s.contentWidth();
        s.group->setBounds (x, groupTop, w, metrics::footerTitleBand + metrics::cellHeight);
        layoutCells (s, 0, metrics::footerTitleBand);
        x += w + metrics::footerGroupGap;
    }
    const auto controlBandTop = groupTop + metrics::footerTitleBand;
    const auto controlBandHeight = metrics::cellHeight - metrics::labelHeight;
    readout->setBounds (x, controlBandTop + (controlBandHeight - metrics::displayHeight) / 2,
                        ParameterReadout::numDigits * metrics::displayDigitWidth + 28 + metrics::displayNameWidth,
                        metrics::displayHeight);
    readoutTitle->setBounds (x, groupTop, readout->getWidth(), metrics::footerTitleBand);

    // The preset strip (#55) right-aligned before the logotype, a footer gap
    // clear of it; the read-out's name takes the room left between them.
    const auto logo = PanelRenderer::logoArea (getWidth(), getHeight(), { lnf.scriptFont (type::logoHeight) });
    const int barWidth = PresetBar::preferredWidth();
    const int barX = logo.getX() - metrics::footerGroupGap - barWidth;
    presetBar->setBounds (barX, groupTop, barWidth, metrics::footerTitleBand + metrics::cellHeight);
    const int readoutWidth = juce::jmin (readout->getWidth(), barX - metrics::footerGroupGap - x);
    readout->setSize (readoutWidth, readout->getHeight());
    readoutTitle->setSize (readoutWidth, readoutTitle->getHeight());
    if (presetBrowser != nullptr)
        presetBrowser->setBounds (getLocalBounds());
}

void NocturnePanel::openPresetBrowser()
{
    if (presets == nullptr)
        return;
    if (presetBrowser == nullptr)
    {
        presetBrowser = std::make_unique<PresetBrowser> (*presets, lnf);
        presetBrowser->onPresetChanged = [this] { presetBar->refresh(); };
        presetBrowser->onClose = [this] {
            presetBar->refresh();
            if (presetBar->isShowing())
                presetBar->getNameButton().grabKeyboardFocus();
        };
        addChildComponent (*presetBrowser);
        presetBrowser->setBounds (getLocalBounds());
    }
    presetBrowser->open();
}

void NocturnePanel::refreshPresets()
{
    presetBar->timerTick();
    if (presetBrowser != nullptr)
        presetBrowser->refreshIfChanged();
}
} // namespace nocturne::gui
