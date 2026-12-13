#include "LedSelector.h"

#include <cmath>

#include "DesignSystem.h"
#include "NocturneLookAndFeel.h"

namespace nocturne::gui
{
namespace
{
constexpr float lampDiameter = 6.0f;
constexpr int ledColumnWidth = 16; // LED with room for its halo
} // namespace

//==============================================================================
class LedSelector::ValueInterface final : public juce::AccessibilityTextValueInterface
{
public:
    explicit ValueInterface (LedSelector& s) : selector (s) {}

    bool isReadOnly() const override { return ! selector.isEnabled(); }
    juce::String getCurrentValueAsString() const override
    {
        return selector.names[selector.getSelectedIndex()];
    }
    void setValueAsString (const juce::String& text) override
    {
        if (isReadOnly())
            return;
        const auto t = text.trim();
        const auto byName = selector.names.indexOf (t, true);
        if (byName >= 0)
            selector.selectIndex (byName);
        else if (t.containsOnly ("0123456789") && t.isNotEmpty()) // 1-based number, as shown
            selector.selectIndex (t.getIntValue() - 1);
    }

private:
    LedSelector& selector;
};

//==============================================================================
LedSelector::LedSelector (juce::RangedAudioParameter& p, juce::UndoManager* um, Legend l)
    : param (p),
      legend (l),
      attachment (p,
                  [this] (float v)
                  {
                      const auto i = juce::jlimit (0, juce::jmax (0, getNumChoices() - 1), (int) std::lround (v));
                      if (i != selected)
                      {
                          selected = i;
                          repaint();
                          // Screen readers hear the new choice, as with JUCE's ComboBox.
                          ++accessibleValueNotifications;
                          if (auto* handler = getAccessibilityHandler())
                              handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
                      }
                  },
                  um)
{
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (&p))
        names = choice->choices;
    jassert (! names.isEmpty()); // only for choice parameters

    for (int k = 0; k < names.size(); ++k)
    {
        auto led = std::make_unique<Led>();
        led->setComponentID (juce::String (p.getParameterID()) + ledIdInfix + juce::String (k));
        led->setLampSize (lampDiameter, lampDiameter);
        led->setAccessible (false); // the selector reports the selection
        led->setInterceptsMouseClicks (false, false);
        led->bindToParameter (p, Led::whenChoice (k));
        addAndMakeVisible (*led);
        leds.push_back (std::move (led));
    }

    setWantsKeyboardFocus (true);
    setTitle (p.getName (64));
    attachment.sendInitialUpdate();
}

LedSelector::~LedSelector() = default;

float LedSelector::getNormalisedValue() const noexcept
{
    return getNumChoices() > 1 ? (float) selected / (float) (getNumChoices() - 1) : 0.0f;
}

void LedSelector::selectIndex (int index)
{
    if (getNumChoices() == 0 || ! isEnabled())
        return;
    attachment.setValueAsCompleteGesture ((float) juce::jlimit (0, getNumChoices() - 1, index));
}

juce::Rectangle<int> LedSelector::rowArea (int index) const
{
    const int n = juce::jmax (1, getNumChoices());
    const int rowH = juce::jmin (14, getHeight() / n);
    const int top = (getHeight() - rowH * n) / 2;
    return { 0, top + index * rowH, getWidth(), rowH };
}

juce::String LedSelector::shortLegend (const juce::String& choiceName)
{
    // "Half" -> "HALF", "1 Octave" -> "1 OCT"; keep the legend to one short word.
    auto s = choiceName.toUpperCase();
    if (s.length() <= 4)
        return s;
    const auto first = s.upToFirstOccurrenceOf (" ", false, false);
    const auto rest = s.fromFirstOccurrenceOf (" ", false, false);
    if (rest.isNotEmpty() && first.length() <= 2)
        return first + " " + rest.substring (0, 3);
    return s.substring (0, 4);
}

void LedSelector::resized()
{
    for (int k = 0; k < getNumChoices(); ++k)
    {
        const auto row = rowArea (k);
        leds[(size_t) k]->setBounds (row.withWidth (ledColumnWidth));
    }
}

void LedSelector::drawWave (juce::Graphics& g, juce::Rectangle<float> r, int index) const
{
    // Triangle, sawtooth, reverse sawtooth, square, random (sample and hold): the
    // schema's LFO shape order. Anything else falls back to the text legend.
    const float x0 = r.getX(), x1 = r.getRight(), y0 = r.getY(), y1 = r.getBottom();
    const float xm = r.getCentreX(), ym = r.getCentreY();
    juce::Path p;
    switch (index)
    {
        case 0: p.startNewSubPath (x0, ym); p.lineTo (x0 + r.getWidth() * 0.25f, y0); p.lineTo (x0 + r.getWidth() * 0.75f, y1); p.lineTo (x1, ym); break;
        case 1: p.startNewSubPath (x0, y1); p.lineTo (xm, y0); p.lineTo (xm, y1); p.lineTo (x1, y0); p.lineTo (x1, y1); break;
        case 2: p.startNewSubPath (x0, y0); p.lineTo (xm, y1); p.lineTo (xm, y0); p.lineTo (x1, y1); p.lineTo (x1, y0); break;
        case 3: p.startNewSubPath (x0, y1); p.lineTo (x0, y0); p.lineTo (xm, y0); p.lineTo (xm, y1); p.lineTo (x1, y1); p.lineTo (x1, y0); break;
        default:
        {
            const float w = r.getWidth() / 4.0f;
            const float levels[] = { 0.7f, 0.1f, 0.9f, 0.4f };
            p.startNewSubPath (x0, y0 + levels[0] * r.getHeight());
            for (int i = 0; i < 4; ++i)
            {
                const float y = y0 + levels[i] * r.getHeight();
                p.lineTo (x0 + w * (float) i, y);
                p.lineTo (x0 + w * (float) (i + 1), y);
            }
            break;
        }
    }
    g.strokePath (p, juce::PathStrokeType (1.1f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
}

void LedSelector::paint (juce::Graphics& g)
{
    const float alpha = isEnabled() ? 1.0f : 0.4f;
    g.setColour (palette::brassGold.withAlpha (alpha));
    auto* lnf = dynamic_cast<NocturneLookAndFeel*> (&getLookAndFeel());
    const auto font = lnf != nullptr ? lnf->labelFont (type::legendHeight, type::controlLabelTracking)
                                     : juce::Font (juce::FontOptions {}.withHeight (type::legendHeight));
    g.setFont (font);
    for (int k = 0; k < getNumChoices(); ++k)
    {
        const auto row = rowArea (k).withTrimmedLeft (ledColumnWidth + 2);
        if (legend == Legend::lfoWaves && k < 5)
            drawWave (g, row.toFloat().withWidth (16.0f).withSizeKeepingCentre (16.0f, 7.0f), k);
        else
            g.drawText (shortLegend (names[k]), row, juce::Justification::centredLeft, false);
    }

    if (keyboardFocusShown && hasKeyboardFocus (false))
    {
        g.setColour (palette::highlightGold);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 2.0f, 1.0f);
    }
}

void LedSelector::focusGained (FocusChangeType cause)
{
    keyboardFocusShown = cause != focusChangedByMouseClick; // the ring is for keyboard users only
    repaint();
}

void LedSelector::focusLost (FocusChangeType)
{
    keyboardFocusShown = false;
    repaint();
}

void LedSelector::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) // the context menu (#56), not a selection
    {
        if (onPopupMenu)
            onPopupMenu();
        return;
    }
    if (! isEnabled())
        return;
    for (int k = 0; k < getNumChoices(); ++k)
        if (rowArea (k).contains (e.getPosition()))
        {
            selectIndex (k);
            return;
        }
}

bool LedSelector::keyPressed (const juce::KeyPress& key)
{
    // Cmd/Ctrl/Alt + arrow belongs to the host (e.g. its own shortcuts).
    const auto mods = key.getModifiers();
    if (mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown() || ! isEnabled())
        return false;
    const auto code = key.getKeyCode();
    if (code == juce::KeyPress::upKey || code == juce::KeyPress::leftKey)
        selectIndex (selected - 1);
    else if (code == juce::KeyPress::downKey || code == juce::KeyPress::rightKey)
        selectIndex (selected + 1);
    else if (code == juce::KeyPress::homeKey)
        selectIndex (0);
    else if (code == juce::KeyPress::endKey)
        selectIndex (getNumChoices() - 1);
    else
        return false;
    return true;
}

std::unique_ptr<juce::AccessibilityHandler> LedSelector::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler> (
        *this, juce::AccessibilityRole::comboBox,
        juce::AccessibilityActions().addAction (juce::AccessibilityActionType::press,
                                                [this] { selectIndex ((selected + 1) % juce::jmax (1, getNumChoices())); }),
        juce::AccessibilityHandler::Interfaces { std::make_unique<ValueInterface> (*this) });
}
} // namespace nocturne::gui
