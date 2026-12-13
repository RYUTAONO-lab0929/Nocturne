#include "GoldKnob.h"

#include <cmath>

#include "DesignSystem.h"
#include "NocturneLookAndFeel.h"

namespace nocturne::gui
{
juce::String parameterValueText (const juce::RangedAudioParameter& p, float normalised)
{
    auto text = p.getText (juce::jlimit (0.0f, 1.0f, normalised), 0).trim();
    const auto label = p.getLabel().trim();
    return label.isEmpty() ? text : text + " " + label;
}

//==============================================================================
class GoldKnob::Readout final : public juce::Component
{
public:
    Readout()
    {
        setInterceptsMouseClicks (false, false);
        setAlwaysOnTop (true);
    }

    void setText (const juce::String& t)
    {
        if (t != text)
        {
            text = t;
            repaint();
        }
    }

    const juce::String& getText() const noexcept { return text; }

    int preferredWidth() const
    {
        const auto font = nocturneLookAndFeel() != nullptr ? nocturneLookAndFeel()->readoutFont()
                                                           : juce::Font (juce::FontOptions {}.withHeight (type::valueHeight));
        return juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (font, text))) + 12;
    }

    void paint (juce::Graphics& g) override
    {
        if (auto* lnf = nocturneLookAndFeel())
        {
            lnf->drawValueReadout (g, getLocalBounds().toFloat(), text);
            return;
        }
        g.fillAll (palette::pianoBlack);
        g.setColour (palette::highlightGold);
        g.drawText (text, getLocalBounds(), juce::Justification::centred, false);
    }

private:
    NocturneLookAndFeel* nocturneLookAndFeel() const { return dynamic_cast<NocturneLookAndFeel*> (&getLookAndFeel()); }

    juce::String text;
};

//==============================================================================
class GoldKnob::ValueInterface final : public juce::AccessibilityValueInterface
{
public:
    explicit ValueInterface (GoldKnob& k) : knob (k) {}

    bool isReadOnly() const override { return ! knob.isEnabled(); }
    double getCurrentValue() const override { return knob.getNormalisedValue(); }
    void setValue (double v) override { knob.applyEdit ((float) v); }
    juce::String getCurrentValueAsString() const override { return knob.getValueText(); }
    void setValueAsString (const juce::String& text) override { knob.setFromText (text); }
    AccessibleValueRange getRange() const override { return { { 0.0, 1.0 }, (double) knob.keyStep (false) }; }

private:
    GoldKnob& knob;
};

//==============================================================================
GoldKnob::GoldKnob (juce::RangedAudioParameter& p, juce::UndoManager* um)
    : param (p),
      value (p.convertFrom0to1 (p.getValue())),
      attachment (p, [this] (float v) { parameterChanged (v); }, um)
{
    setWantsKeyboardFocus (true);
    setRepaintsOnMouseActivity (false);
    setTitle (p.getName (64));
    attachment.sendInitialUpdate();
}

GoldKnob::~GoldKnob()
{
    // Never leave the host with an open gesture.
    endDragGesture();
}

void GoldKnob::setFormatter (Formatter f)
{
    formatter = std::move (f);
    updateReadout();
}

juce::String GoldKnob::getTextForNormalised (float normalised) const
{
    return formatter != nullptr ? formatter (normalised) : parameterValueText (param, normalised);
}

float GoldKnob::keyStep (bool fine) const noexcept
{
    const auto& r = param.getNormalisableRange();
    if (r.interval > 0.0f && r.end > r.start)
        return r.interval / (r.end - r.start);
    return fine ? continuousKeyStep * fineFactor : continuousKeyStep;
}

float GoldKnob::pageStep() const noexcept
{
    const auto step = keyStep (false);
    if (step >= pageKeyStep)
        return step;
    return std::round (pageKeyStep / step) * step;
}

const juce::Component* GoldKnob::getReadout() const noexcept { return readout.get(); }

bool GoldKnob::isReadoutShowing() const noexcept
{
    return readout != nullptr && readout->isVisible() && readout->getParentComponent() != nullptr;
}

juce::String GoldKnob::getReadoutText() const { return readout != nullptr ? readout->getText() : juce::String(); }

bool GoldKnob::isFine (const juce::ModifierKeys& m) noexcept { return m.isShiftDown() || m.isCommandDown(); }

void GoldKnob::applyEdit (float normalised)
{
    normalised = juce::jlimit (0.0f, 1.0f, normalised);
    wheelResidual = 0.0f;
    if (dragGestureOpen)
    {
        // A key or accessibility edit during a drag joins the open gesture (no nested
        // begin/end), and the drag continues from the new value.
        dragNormalised = normalised;
        attachment.setValueAsPartOfGesture (param.convertFrom0to1 (normalised));
        return;
    }
    attachment.setValueAsCompleteGesture (param.convertFrom0to1 (normalised));
}

void GoldKnob::setTextParser (TextParser p) { textParser = std::move (p); }

bool GoldKnob::setFromText (const juce::String& text)
{
    if (textParser != nullptr)
    {
        const auto v = textParser (text);
        if (! v.has_value() || ! std::isfinite (*v))
            return false; // text that does not parse leaves the value alone
        applyEdit (param.convertTo0to1 (*v));
        return true;
    }
    if (text.trim().isEmpty())
        return false;
    applyEdit (param.getValueForText (text));
    return true;
}

void GoldKnob::parameterChanged (float newValue)
{
    const bool changed = newValue != value;
    value = newValue;
    updateReadout();
    repaint();
    if (changed)
    {
        // Screen readers hear the new value, as with JUCE's Slider (#54 review).
        ++accessibleValueNotifications;
        if (auto* handler = getAccessibilityHandler())
            handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
    }
}

void GoldKnob::endDragGesture()
{
    if (dragGestureOpen)
    {
        dragGestureOpen = false;
        attachment.endGesture();
    }
}

void GoldKnob::updateReadout()
{
    const bool wanted = isEnabled() && (hovering || mouseIsDown);
    if (! wanted)
    {
        if (readout != nullptr)
            readout->setVisible (false);
        return;
    }

    // The read-out lives in the panel (the first parent marked readoutHostProperty,
    // #56: it scales with the panel), else the editor or the top-level component,
    // not in the knob's section, so it can overlap the caption and is never clipped.
    juce::Component* host = nullptr;
    for (auto* p = getParentComponent(); p != nullptr && host == nullptr; p = p->getParentComponent())
        if (p->getProperties().contains (readoutHostProperty))
            host = p;
    if (host == nullptr)
        host = findParentComponentOfClass<juce::AudioProcessorEditor>();
    if (host == nullptr)
        host = getTopLevelComponent();
    if (host == nullptr || host == this)
        return;

    if (readout == nullptr)
        readout = std::make_unique<Readout>();
    if (readout->getParentComponent() != host)
        host->addChildComponent (*readout);

    readout->setText (getValueText());
    const auto knobInHost = host->getLocalArea (this, getLocalBounds());
    const auto w = juce::jmax (metrics::knobCellWidth - 8, readout->preferredWidth());
    auto bounds = juce::Rectangle<int> (w, metrics::readoutHeight)
                      .withCentre ({ knobInHost.getCentreX(), 0 })
                      .withY (knobInHost.getBottom() - 2);
    bounds = bounds.constrainedWithin (host->getLocalBounds());
    readout->setBounds (bounds);
    readout->setVisible (true);
    readout->toFront (false);
}

//==============================================================================
void GoldKnob::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    NocturneLookAndFeel::drawGoldKnob (g, area, getNormalisedValue(), rotaryStartAngle, rotaryEndAngle, isEnabled());
    if (keyboardFocusShown && hasKeyboardFocus (false))
        NocturneLookAndFeel::drawKnobFocusRing (g, area);
}

void GoldKnob::mouseEnter (const juce::MouseEvent&)
{
    hovering = true;
    updateReadout();
}

void GoldKnob::mouseExit (const juce::MouseEvent&)
{
    hovering = false;
    updateReadout();
}

void GoldKnob::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) // the context menu (#56): no drag follows (mouseIsDown stays false)
    {
        if (onPopupMenu)
            onPopupMenu();
        return;
    }
    if (! isEnabled())
        return;
    if (keyboardFocusShown)
    {
        keyboardFocusShown = false;
        repaint();
    }
    // JUCE gives a knob keyboard focus on click (focusChangedByMouseClick), so the
    // arrow keys work afterwards; the focus ring stays hidden for mouse users.
    mouseIsDown = true;
    // A press JUCE counts as a second click (within 400 ms and 8 px of the last one,
    // even if that one was a drag) waits until the mouse has moved significantly
    // (JUCE's 4 px drag threshold): a pixel of jitter on a double-click must not add
    // a gesture next to the reset, but a quick second stroke still drags.
    awaitingDragThreshold = e.getNumberOfClicks() >= 2;
    ignoreRestOfPress = false;
    dragNormalised = getNormalisedValue();
    lastDragY = e.position.y;
    wheelResidual = 0.0f;
    updateReadout();
}

void GoldKnob::mouseDrag (const juce::MouseEvent& e)
{
    if (! isEnabled() || ! mouseIsDown || ignoreRestOfPress)
        return;
    if (awaitingDragThreshold)
    {
        if (! e.mouseWasDraggedSinceMouseDown())
            return;
        // Past the threshold no double-click fires on release: drag from here.
        awaitingDragThreshold = false;
        dragNormalised = getNormalisedValue();
        lastDragY = e.position.y;
        return;
    }
    const auto dy = e.position.y - lastDragY;
    if (dy == 0.0f)
        return;
    lastDragY = e.position.y;

    // The gesture opens on the first movement, so a click or a double-click that
    // does not move the knob does not send an empty gesture to the host.
    if (! dragGestureOpen)
    {
        dragGestureOpen = true;
        attachment.beginGesture();
    }

    const auto scale = (isFine (e.mods) ? fineFactor : 1.0f) / dragPixelsForFullRange;
    dragNormalised = juce::jlimit (0.0f, 1.0f, dragNormalised - dy * scale); // up = more
    attachment.setValueAsPartOfGesture (param.convertFrom0to1 (dragNormalised));
}

void GoldKnob::mouseUp (const juce::MouseEvent&)
{
    mouseIsDown = false;
    ignoreRestOfPress = false;
    awaitingDragThreshold = false;
    endDragGesture();
    updateReadout();
}

void GoldKnob::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    // JUCE 9 sends this after the second mouse-up. Should it come while the button
    // is still down, the reset closes any drag and the rest of that press is ignored.
    endDragGesture();
    applyEdit (param.getDefaultValue());
    dragNormalised = getNormalisedValue();
    lastDragY = e.position.y;
    ignoreRestOfPress = mouseIsDown;
}

void GoldKnob::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // Ignored while the button is down: the drag owns the value (and any open gesture).
    if (! isEnabled() || mouseIsDown)
        return;
    // Shift turns a vertical wheel into a horizontal one on macOS: use either axis.
    auto delta = wheel.deltaY != 0.0f ? wheel.deltaY : -wheel.deltaX;
    if (delta == 0.0f)
        return;
    if (wheel.isReversed)
        delta = -delta;
    delta *= wheelSensitivity * (isFine (e.mods) ? fineFactor : 1.0f);

    const auto& r = param.getNormalisableRange();
    const bool stepped = r.interval > 0.0f;
    const auto step = keyStep (false);
    if (stepped && ! wheel.isSmooth && std::abs (delta) < step)
        delta = std::copysign (step, delta); // a notch always moves a stepped parameter

    const auto target = juce::jlimit (0.0f, 1.0f, getNormalisedValue() + delta + (stepped ? wheelResidual : 0.0f));
    attachment.setValueAsCompleteGesture (param.convertFrom0to1 (target));
    // Keep what a smooth (trackpad) scroll has not yet turned into a whole step.
    wheelResidual = stepped && wheel.isSmooth ? target - getNormalisedValue() : 0.0f;
}

bool GoldKnob::keyPressed (const juce::KeyPress& key)
{
    if (! isEnabled())
        return false;
    const auto code = key.getKeyCode();
    const bool fine = key.getModifiers().isShiftDown();
    const auto current = getNormalisedValue();

    if (code == juce::KeyPress::upKey || code == juce::KeyPress::rightKey)
        applyEdit (current + keyStep (fine));
    else if (code == juce::KeyPress::downKey || code == juce::KeyPress::leftKey)
        applyEdit (current - keyStep (fine));
    else if (code == juce::KeyPress::pageUpKey)
        applyEdit (current + pageStep());
    else if (code == juce::KeyPress::pageDownKey)
        applyEdit (current - pageStep());
    else if (code == juce::KeyPress::homeKey)
        applyEdit (0.0f);
    else if (code == juce::KeyPress::endKey)
        applyEdit (1.0f);
    else
        return false;
    return true;
}

void GoldKnob::focusGained (FocusChangeType cause)
{
    keyboardFocusShown = cause != focusChangedByMouseClick;
    repaint();
}

void GoldKnob::focusLost (FocusChangeType)
{
    keyboardFocusShown = false;
    repaint();
}

void GoldKnob::enablementChanged()
{
    if (! isEnabled())
    {
        mouseIsDown = false;
        endDragGesture();
    }
    updateReadout();
    repaint();
}

void GoldKnob::moved()
{
    if (isReadoutShowing())
        updateReadout();
}

std::unique_ptr<juce::AccessibilityHandler> GoldKnob::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler> (
        *this, juce::AccessibilityRole::slider, juce::AccessibilityActions {},
        juce::AccessibilityHandler::Interfaces { std::make_unique<ValueInterface> (*this) });
}
} // namespace nocturne::gui
