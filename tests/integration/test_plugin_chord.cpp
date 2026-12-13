// Integration tests: Unison chord memory in the plug-in (NOC-VOICE-002 part 2,
// #32). Chord Learn collects keys on the audio thread; the message thread
// stores them in the chord parameters, which are saved with the state.
#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <vector>

#include "plugin/PluginProcessor.h"
#include "state/ParameterSchema.h"

using namespace nocturne;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

void setParam (NocturneProcessor& p, const char* id, float value)
{
    auto* param = p.getState().getParameter (id);
    REQUIRE (param != nullptr);
    param->setValueNotifyingHost (param->convertTo0to1 (value));
}

float value (NocturneProcessor& p, const char* id) { return p.getState().getRawParameterValue (id)->load(); }

void prepare (NocturneProcessor& p)
{
    p.setPlayConfigDetails (0, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);
}

/** One 512-sample block; note-ons (velocity 1) and note-offs at sample 0 and 100. */
void block (NocturneProcessor& p, std::initializer_list<int> on = {}, std::initializer_list<int> off = {})
{
    juce::AudioBuffer<float> buf (2, 512);
    buf.clear();
    juce::MidiBuffer midi;
    for (int n : on)
        midi.addEvent (juce::MidiMessage::noteOn (1, n, 1.0f), 0);
    for (int n : off)
        midi.addEvent (juce::MidiMessage::noteOff (1, n), 100);
    p.processBlock (buf, midi);
}

std::vector<int> gatedNotes (const NocturneProcessor& p)
{
    std::vector<int> n;
    for (int v = 0; v < dsp::SynthEngine::kNumVoices; ++v)
        if (p.getEngine().getVoice (v).isGateOn())
            n.push_back (p.getEngine().getVoice (v).getNote());
    return n;
}
} // namespace

TEST_CASE ("Plug-in Chord Learn stores the keys pressed and Chord mode plays them", "[plugin][chord]")
{
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    block (p);
    setParam (p, pid::chordLearn, 1.0f);
    block (p, { 64, 60 });         // keys pressed while learning (a chord ...)
    block (p, { 67 }, { 64, 60 }); // ... or one at a time: a released key stays
    block (p, {}, { 67 });
    CHECK_FALSE (p.applyCapturedChord()); // still learning: nothing stored yet
    CHECK (value (p, pid::chordSize) == 0.0f);
    setParam (p, pid::chordLearn, 0.0f);
    CHECK_FALSE (p.applyCapturedChord()); // the audio thread sees the switch at its next block
    block (p);
    REQUIRE (p.applyCapturedChord()); // message thread: writes the parameters
    CHECK_FALSE (p.applyCapturedChord()); // once
    CHECK (value (p, pid::chordSize) == 3.0f);
    CHECK (value (p, pid::chordNote1) == 64.0f);
    CHECK (value (p, pid::chordNote2) == 60.0f);
    CHECK (value (p, pid::chordNote3) == 67.0f);

    // Chord mode plays the stored chord, its lowest note on the key.
    setParam (p, pid::unisonOn, 1.0f);
    setParam (p, pid::unisonMode, 6.0f);
    block (p, { 62 });
    CHECK (gatedNotes (p) == std::vector<int> { 66, 62, 69 });
    block (p, {}, { 62 });
    CHECK (gatedNotes (p).empty());

    // Learning again with no key pressed keeps the stored chord.
    setParam (p, pid::chordLearn, 1.0f);
    block (p);
    setParam (p, pid::chordLearn, 0.0f);
    block (p);
    CHECK_FALSE (p.applyCapturedChord());
    CHECK (value (p, pid::chordSize) == 3.0f);
    p.releaseResources();
}

TEST_CASE ("Plug-in state saves the chord and never reopens Chord Learn", "[plugin][chord][state]")
{
    JuceSession session;
    NocturneProcessor a;
    setParam (a, pid::unisonOn, 1.0f);
    setParam (a, pid::unisonMode, 6.0f);
    setParam (a, pid::chordSize, 2.0f);
    setParam (a, pid::chordNote1, 48.0f);
    setParam (a, pid::chordNote2, 55.0f);
    setParam (a, pid::chordLearn, 1.0f);
    juce::MemoryBlock mb;
    a.getStateInformation (mb);

    NocturneProcessor b;
    b.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (value (b, pid::chordSize) == 2.0f);
    CHECK (value (b, pid::chordNote1) == 48.0f);
    CHECK (value (b, pid::chordNote2) == 55.0f);
    CHECK (value (b, pid::chordLearn) == 0.0f);
    prepare (b);
    block (b, { 60 });
    CHECK (gatedNotes (b) == std::vector<int> { 60, 67 });
    b.releaseResources();
}

TEST_CASE ("Plug-in state restore during Chord Learn keeps the loaded chord", "[plugin][chord][state]")
{
    // Review of #178: the restore turns Chord Learn off; the keys collected
    // before it must not then be stored over the chord just loaded.
    JuceSession session;
    NocturneProcessor src;
    setParam (src, pid::chordSize, 2.0f);
    setParam (src, pid::chordNote1, 48.0f);
    setParam (src, pid::chordNote2, 55.0f);
    juce::MemoryBlock mb;
    src.getStateInformation (mb);

    NocturneProcessor p;
    prepare (p);
    block (p);
    setParam (p, pid::chordLearn, 1.0f);
    block (p, { 70, 74 });
    p.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (value (p, pid::chordLearn) == 0.0f);
    block (p);
    CHECK_FALSE (p.applyCapturedChord());
    CHECK (value (p, pid::chordSize) == 2.0f);
    CHECK (value (p, pid::chordNote1) == 48.0f);
    CHECK (value (p, pid::chordNote2) == 55.0f);

    // A capture published (learning ended) but not yet applied when the state
    // is restored is dropped too.
    setParam (p, pid::chordLearn, 1.0f);
    block (p, { 70 });
    setParam (p, pid::chordLearn, 0.0f);
    block (p); // published
    p.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK_FALSE (p.applyCapturedChord());
    CHECK (value (p, pid::chordNote1) == 48.0f);

    // Learning after the restore works.
    setParam (p, pid::chordLearn, 1.0f);
    block (p, { 62 });
    setParam (p, pid::chordLearn, 0.0f);
    block (p);
    REQUIRE (p.applyCapturedChord());
    CHECK (value (p, pid::chordSize) == 1.0f);
    CHECK (value (p, pid::chordNote1) == 62.0f);
    p.releaseResources();
}

TEST_CASE ("Plug-in chord parameters and Chord Learn are not host-automatable", "[plugin][chord]")
{
    JuceSession session;
    NocturneProcessor p;
    for (const char* id : { pid::chordLearn, pid::chordSize, pid::chordNote1, pid::chordNote6 })
    {
        INFO (id);
        CHECK_FALSE (p.getState().getParameter (id)->isAutomatable());
    }
    CHECK (p.getState().getParameter (pid::unisonMode)->isAutomatable());
    CHECK (p.getState().getParameter (pid::lpfCutoff)->isAutomatable());
}

TEST_CASE ("Plug-in Chord Learn writes only the chord parameters that change", "[plugin][chord]")
{
    // Fewer host gestures / undo steps: capturing the chord already stored
    // notifies nothing; a capture that changes one note notifies only it.
    struct Counter final : juce::AudioProcessorParameter::Listener
    {
        int calls = 0, gestures = 0;
        void parameterValueChanged (int, float) override { ++calls; }
        void parameterGestureChanged (int, bool) override { ++gestures; }
    };
    JuceSession session;
    NocturneProcessor p;
    prepare (p);
    auto capture = [&p] (std::initializer_list<int> keys) {
        setParam (p, pid::chordLearn, 1.0f);
        block (p, keys);
        setParam (p, pid::chordLearn, 0.0f);
        block (p);
        return p.applyCapturedChord();
    };
    REQUIRE (capture ({ 64, 60, 67 }));
    Counter counter;
    std::vector<juce::AudioProcessorParameter*> watched;
    for (const char* id : { pid::chordSize, pid::chordNote1, pid::chordNote2, pid::chordNote3, pid::chordNote4,
                            pid::chordNote5, pid::chordNote6 })
        watched.push_back (p.getState().getParameter (id));
    for (auto* prm : watched)
        prm->addListener (&counter);
    REQUIRE (capture ({ 64, 60, 67 })); // the same chord again
    CHECK (counter.calls == 0);
    CHECK (counter.gestures == 0);
    REQUIRE (capture ({ 64, 62, 67 })); // one note changes
    CHECK (counter.calls == 1);
    CHECK (counter.gestures == 2); // begin + end
    CHECK (value (p, pid::chordNote2) == 62.0f);
    for (auto* prm : watched)
        prm->removeListener (&counter);
    p.releaseResources();
}
