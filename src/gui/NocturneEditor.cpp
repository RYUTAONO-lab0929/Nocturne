#include "NocturneEditor.h"

#include <set>
#include <string>

namespace nocturne::gui
{
namespace
{
std::unique_ptr<juce::Label> makeCaption (const char* text)
{
    auto l = std::make_unique<juce::Label> (juce::String(), juce::String (text).toUpperCase());
    l->setJustificationType (juce::Justification::centredTop);
    l->setBorderSize ({ 2, 0, 0, 0 });
    l->setMinimumHorizontalScale (0.85f);
    l->setInterceptsMouseClicks (false, false);
    return l;
}

int cellWidthFor (state::Kind kind)
{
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

int NocturneEditor::Section::contentWidth() const
{
    int w = 2 * metrics::sectionPadding;
    for (const auto& c : cells)
        w += c.width;
    return w;
}

void NocturneEditor::addControl (Section& section,
                                 juce::AudioProcessorValueTreeState& apvts,
                                 const char* paramId,
                                 const char* caption)
{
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
            auto b = std::make_unique<juce::ToggleButton> (caption);
            b->setClickingTogglesState (true);
            buttonAttachments.push_back (std::make_unique<ButtonAttachment> (apvts, paramId, *b));
            cell.control = std::move (b);
            cell.width = cellWidthFor (state::Kind::toggle);
            break;
        }
        case state::Kind::choice:
        {
            auto box = std::make_unique<juce::ComboBox>();
            if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (param))
                box->addItemList (choice->choices, 1);
            comboAttachments.push_back (std::make_unique<ComboAttachment> (apvts, paramId, *box));
            cell.control = std::move (box);
            cell.caption = makeCaption (caption);
            cell.width = cellWidthFor (state::Kind::choice);
            break;
        }
        case state::Kind::continuous:
        case state::Kind::stepped:
        {
            auto s = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                     juce::Slider::NoTextBox);
            s->setRotaryParameters (juce::MathConstants<float>::pi * 1.2f, juce::MathConstants<float>::pi * 2.8f, true);
            sliderAttachments.push_back (std::make_unique<SliderAttachment> (apvts, paramId, *s));
            cell.control = std::move (s);
            cell.caption = makeCaption (caption);
            cell.width = cellWidthFor (state::Kind::continuous);
            break;
        }
    }

    cell.control->setComponentID (paramId);
    if (cell.caption != nullptr)
        cell.caption->setComponentID (juce::String (paramId) + captionIdSuffix);
    cell.control->setTitle (param->getName (64));
    section.group->addAndMakeVisible (*cell.control);
    if (cell.caption != nullptr)
        section.group->addAndMakeVisible (*cell.caption);
    section.cells.push_back (std::move (cell));
}

NocturneEditor::NocturneEditor (juce::AudioProcessor& owner,
                                juce::AudioProcessorValueTreeState& apvts,
                                const std::vector<PanelSection>& layout,
                                bool showUnlisted)
    : juce::AudioProcessorEditor (owner)
{
    setLookAndFeel (&lnf);

    std::set<std::string> placed;
    const auto makeSection = [this] (const char* title) -> Section&
    {
        Section section;
        section.group = std::make_unique<juce::GroupComponent> (juce::String(), title);
        addAndMakeVisible (*section.group);
        sections.push_back (std::move (section));
        return sections.back();
    };

    for (const auto& spec : layout)
    {
        auto& section = makeSection (spec.title);
        for (const auto& ctl : spec.controls)
        {
            const bool fresh = placed.insert (ctl.paramId).second;
            jassert (fresh); // the layout names a parameter twice
            if (fresh)
                addControl (section, apvts, ctl.paramId, ctl.caption);
        }
    }

    if (showUnlisted)
    {
        // As many "More" sections as needed, each no wider than one row, so
        // every control stays inside the (fixed-size) editor.
        Section* more = nullptr;
        for (const auto& spec : state::kParams)
            if (placed.count (spec.id) == 0)
            {
                const auto w = cellWidthFor (spec.kind);
                if (more == nullptr || more->contentWidth() + w > metrics::maxRowWidth)
                    more = &makeSection (unlistedSectionTitle);
                addControl (*more, apvts, spec.id, spec.name);
            }
    }

    // Flow the sections into rows no wider than metrics::maxRowWidth.
    rows.emplace_back();
    int rowWidth = 0;
    for (int i = 0; i < (int) sections.size(); ++i)
    {
        const auto w = sections[(size_t) i].contentWidth();
        const auto needed = rows.back().empty() ? w : rowWidth + metrics::sectionGap + w;
        if (! rows.back().empty() && needed > metrics::maxRowWidth)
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
    const auto rowsHeight = (int) rows.size() * sectionHeight + ((int) rows.size() - 1) * metrics::sectionGap;
    setResizable (false, false);
    setSize (metrics::maxRowWidth + 2 * metrics::panelMargin,
             metrics::panelMargin + rowsHeight + metrics::footerHeight);
}

NocturneEditor::~NocturneEditor()
{
    // Detach before the controls go (members are destroyed in reverse order anyway;
    // this keeps the LookAndFeel unset before anything else is torn down).
    setLookAndFeel (nullptr);
}

void NocturneEditor::paint (juce::Graphics& g)
{
    g.fillAll (palette::pianoBlack);

    const auto footer = getLocalBounds().removeFromBottom (metrics::footerHeight).reduced (metrics::panelMargin, 0);
    g.setColour (palette::brassGold.withAlpha (0.6f));
    g.drawHorizontalLine (footer.getY() + 6, (float) footer.getX(), (float) footer.getRight());

    g.setColour (palette::brassGold);
    g.setFont (lnf.scriptFont (type::logoHeight));
    g.drawText ("Nocturne", footer.withTrimmedTop (8), juce::Justification::centredRight, false);
}

void NocturneEditor::resized()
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

            int cx = metrics::sectionPadding + extra / 2;
            for (auto& cell : s.cells)
            {
                const juce::Rectangle<int> area (cx, metrics::sectionTitleBand, cell.width, metrics::cellHeight);
                const auto controlBand = area.withTrimmedBottom (metrics::labelHeight);
                if (dynamic_cast<juce::Slider*> (cell.control.get()) != nullptr)
                    cell.control->setBounds (controlBand.withSizeKeepingCentre (metrics::knobDiameter + 12,
                                                                                metrics::knobDiameter + 12));
                else if (dynamic_cast<juce::ComboBox*> (cell.control.get()) != nullptr)
                    cell.control->setBounds (controlBand.withSizeKeepingCentre (cell.width - 10, 22));
                else
                    cell.control->setBounds (area);

                if (cell.caption != nullptr)
                    cell.caption->setBounds (area.withTop (controlBand.getBottom()));
                cx += cell.width;
            }
            x += w + metrics::sectionGap;
        }
        y += sectionHeight + metrics::sectionGap;
    }
}
} // namespace nocturne::gui
