#include "ParameterUndo.h"

namespace nocturne
{
/** One gesture: the parameter's normalised value before and after. */
class ParameterUndo::Step final : public juce::UndoableAction
{
public:
    Step (ParameterUndo& o, juce::AudioProcessorParameter& p, float before, float after)
        : owner (o), param (p), from (before), to (after)
    {
    }

    bool perform() override { return write (to); } // the gesture already wrote it: a no-op the first time
    bool undo() override { return write (from); }

private:
    bool write (float v)
    {
        if (param.getValue() == v)
            return true;
        const juce::ScopedValueSetter<bool> guard (owner.applying, true);
        param.beginChangeGesture();
        param.setValueNotifyingHost (v);
        param.endChangeGesture();
        return true;
    }

    ParameterUndo& owner;
    juce::AudioProcessorParameter& param;
    float from, to;
};

ParameterUndo::ParameterUndo (juce::AudioProcessor& p) : processor (p)
{
    const auto& params = processor.getParameters();
    startValue.assign ((size_t) params.size(), 0.0f);
    openGestures.assign ((size_t) params.size(), 0);
    for (auto* prm : params)
        prm->addListener (this);
}

ParameterUndo::~ParameterUndo()
{
    for (auto* prm : processor.getParameters())
        prm->removeListener (this);
}

void ParameterUndo::parameterGestureChanged (int index, bool starting)
{
    if (applying || index < 0 || index >= (int) openGestures.size())
        return;
    if (! juce::MessageManager::existsAndIsCurrentThread())
        return; // only the panel's (message-thread) edits are undoable
    auto* prm = processor.getParameters()[index];
    auto& depth = openGestures[(size_t) index];
    if (starting)
    {
        if (depth++ == 0)
            startValue[(size_t) index] = prm->getValue();
        return;
    }
    if (depth == 0)
        return; // an end without a begin (not ours to record)
    if (--depth > 0)
        return;
    const float before = startValue[(size_t) index];
    const float after = prm->getValue();
    if (before == after)
        return;
    undoManager.beginNewTransaction (prm->getName (64));
    undoManager.perform (new Step (*this, *prm, before, after));
    undoManager.beginNewTransaction(); // the next gesture never joins this one
}

bool ParameterUndo::undo() { return undoManager.undo(); }
bool ParameterUndo::redo() { return undoManager.redo(); }

void ParameterUndo::clear()
{
    undoManager.clearUndoHistory();
}

int ParameterUndo::countUndoSteps()
{
    return undoManager.getUndoDescriptions().size(); // one description per transaction
}
} // namespace nocturne
