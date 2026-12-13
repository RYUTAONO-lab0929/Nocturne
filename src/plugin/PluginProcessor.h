#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Parameters.h"
#include "dsp/effects/Distortion.h"
#include "dsp/effects/Effects.h"
#include "dsp/output/MasterVolume.h"
#include "dsp/output/OutputStage.h"
#include "dsp/sequencing/HostClock.h"
#include "dsp/voices/ChordMemory.h"
#include "dsp/voices/SynthEngine.h"
#include "midi/ParamMailbox.h"
#include "midi/ParamReceiver.h"

namespace nocturne
{
class NocturneProcessor final : public juce::AudioProcessor
{
public:
    NocturneProcessor();
    ~NocturneProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Nocturne"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    // Reverbs and delay repeats ring on after the last note (INFERRED value).
    double getTailLengthSeconds() const override { return 8.0; } // longest hall RT60 (NOC-FX-HALL)

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Init"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }
    /** Musical clock following the host transport (read on the audio thread). */
    const dsp::HostClock& getClock() const noexcept { return clock; }
    const dsp::SynthEngine& getEngine() const noexcept { return engine; }
    const dsp::fx::EffectsChain& getEffects() const noexcept { return effects; }
    const dsp::fx::Distortion& getDistortion() const noexcept { return distortion; }
    /** The context the effects got in the last processBlock. Tests only: it is
        written on the audio thread without synchronisation. */
    const dsp::fx::Clock& getLastFxClock() const noexcept { return lastFxClock; }
    /** Supplies the effect algorithms (and test stand-ins); used by the next prepareToPlay(). */
    void setEffectFactory (dsp::fx::Factory f) { fxFactory = std::move (f); }
    /** Chord Learn (NOC-VOICE-002 part 2): message thread. Writes a chord the
        audio thread captured into the chord parameters; returns true when it
        did. A message-thread timer calls it about 30 times a second, so a
        capture is applied only while the host runs a message loop. Each
        parameter that changes gets its own gesture (JUCE has no grouped
        gesture), so a host may record up to 7 undo steps for one capture. */
    bool applyCapturedChord();
    /** CC / NRPN parameter receive (NOC-MIDI-001): message thread. Writes the
        parameter values the audio thread received as CC or NRPN since the
        last call (newest value per parameter) to the host parameters, each in
        its own gesture; returns how many it wrote. The same timer calls it,
        so a received value reaches the sound within about one timer period
        (33 ms) and only while the host runs a message loop. */
    int applyMidiParameterChanges();

private:
    void handleMidi (const juce::MidiMessage& m) noexcept;

    juce::AudioProcessorValueTreeState apvts;
    ParameterSnapshot snapshot;
    dsp::SynthEngine engine;
    dsp::HostClock clock;
    dsp::fx::Distortion distortion; // voice bus, before the effects (OM p.48; order U-OUT-3)
    dsp::fx::EffectsChain effects; // after the voices (OM p.28)
    dsp::MasterVolume masterVolume; // at the outputs, after the effects (OM p.15, #150)
    dsp::fx::Clock lastFxClock;     // context the effects last saw
    dsp::fx::Factory fxFactory { dsp::fx::makeEffect }; // shipped algorithms
    std::vector<float> fxMonoScratch; // second channel for a mono output bus
    float pitchWheel = 0.0f;     // -1..1, last pitch wheel position
    float pitchBendSemis = 0.0f; // pitchWheel x the program's Pitch Wheel Range
    // Chord Learn: keys are collected on the audio thread and published
    // lock-free; the timer writes them to the parameters on the message thread.
    dsp::ChordCapture chordCapture;
    // CC / NRPN receive: parsed on the audio thread, posted lock-free, written
    // to the host parameters on the message thread (NOC-MIDI-001).
    midi::ParamReceiver midiParams;
    midi::ParamMailbox<state::kParamCount> midiMailbox;
    std::array<std::atomic<float>*, state::kParamCount> rawParams {};
    struct ChordTimer final : juce::Timer
    {
        explicit ChordTimer (NocturneProcessor& p) : owner (p) {}
        void timerCallback() override
        {
            owner.applyMidiParameterChanges();
            owner.applyCapturedChord();
        }
        NocturneProcessor& owner;
    };
    ChordTimer chordTimer { *this }; // last member: stops before the rest goes

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NocturneProcessor)
};
} // namespace nocturne
