#include "NocturneEditor.h"

#include "PanelSections.h"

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
} // namespace

int NocturneEditor::Section::contentWidth() const
{
    int w = 2 * metrics::sectionPadding;
    for (const auto& c : cells)
        w += c.width;
    return w;
}

NocturneEditor::NocturneEditor (juce::AudioProcessor& owner, juce::AudioProcessorValueTreeState& apvts)
    : juce::AudioProcessorEditor (owner)
{
    setLookAndFeel (&lnf);

    for (const auto& spec : kPanelSections)
    {
        Section section;
        section.group = std::make_unique<juce::GroupComponent> (juce::String(), spec.title);
        addAndMakeVisible (*section.group);

        for (const auto& ctl : spec.controls)
        {
            auto* param = apvts.getParameter (ctl.paramId);
            const auto index = state::indexOf (ctl.paramId);
            jassert (param != nullptr && index.has_value()); // PanelSections.h names an unknown parameter
            if (param == nullptr || ! index.has_value())
                continue;

            Cell cell;
            switch (state::kParams[*index].kind)
            {
                case state::Kind::toggle:
                {
                    auto b = std::make_unique<juce::ToggleButton> (ctl.caption);
                    b->setClickingTogglesState (true);
                    buttonAttachments.push_back (std::make_unique<ButtonAttachment> (apvts, ctl.paramId, *b));
                    cell.control = std::move (b);
                    cell.width = metrics::switchCellWidth;
                    break;
                }
                case state::Kind::choice:
                {
                    auto box = std::make_unique<juce::ComboBox>();
                    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (param))
                        box->addItemList (choice->choices, 1);
                    comboAttachments.push_back (std::make_unique<ComboAttachment> (apvts, ctl.paramId, *box));
                    cell.control = std::move (box);
                    cell.caption = makeCaption (ctl.caption);
                    cell.width = metrics::choiceCellWidth;
                    break;
                }
                case state::Kind::continuous:
                case state::Kind::stepped:
                {
                    auto s = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                             juce::Slider::NoTextBox);
                    s->setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                            juce::MathConstants<float>::pi * 2.8f, true);
                    sliderAttachments.push_back (std::make_unique<SliderAttachment> (apvts, ctl.paramId, *s));
                    cell.control = std::move (s);
                    cell.caption = makeCaption (ctl.caption);
                    cell.width = metrics::knobCellWidth;
                    break;
                }
            }

            cell.control->setComponentID (ctl.paramId);
            if (cell.caption != nullptr)
                cell.caption->setComponentID (juce::String (ctl.paramId) + captionIdSuffix);
            cell.control->setTitle (param->getName (64));
            section.group->addAndMakeVisible (*cell.control);
            if (cell.caption != nullptr)
                section.group->addAndMakeVisible (*cell.caption);
            section.cells.push_back (std::move (cell));
        }
        sections.push_back (std::move (section));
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
