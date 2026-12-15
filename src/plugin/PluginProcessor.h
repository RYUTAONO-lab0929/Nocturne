#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <mutex>

#include "ParameterUndo.h"
#include "PresetManager.h"
#include "Parameters.h"
#include "dsp/effects/Distortion.h"
#include "dsp/effects/Effects.h"
#include "dsp/output/MasterVolume.h"
#include "dsp/output/OutputStage.h"
#include "dsp/sequencing/Arpeggiator.h"
#include "dsp/sequencing/HostClock.h"
#include "dsp/sequencing/SequenceExchange.h"
#include "dsp/sequencing/Sequencer.h"
#include "dsp/voices/ChordMemory.h"
#include "dsp/voices/SynthEngine.h"
#include "midi/LiveParams.h"
#include "midi/MidiLearn.h"
#include "midi/MidiSettings.h"
#include "midi/Mpe.h"
#include "midi/ParamMailbox.h"
#include "midi/ParamReceiver.h"
#include "midi/SeqTransport.h"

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
    /** The arpeggiator in front of the engine (NOC-SEQ-001; read on the audio thread, tests only). */
    const dsp::Arpeggiator& getArpeggiator() const noexcept { return arp; }
    /** The step sequencer in front of the arpeggiator (NOC-SEQ-002; read on the audio thread, tests only). */
    const dsp::Sequencer& getSequencer() const noexcept { return seq; }
    /** The step sequence saved with the program (NOC-SEQ-002, #49). Any thread
        but the audio thread: the audio thread plays it from its next block
        (lock-free hand-over, dsp/sequencing/SequenceExchange.h); the notes
        sounding end, a recording in progress starts over. */
    void setSequence (const dsp::SeqPattern&);
    /** The sequence as saved: the last one set or loaded, or what recording
        made of it since (any thread but the audio thread). */
    dsp::SeqPattern getSequence();
    /** The panel's step editor (#205, message thread): applies `change` to the
        saved sequence and hands the steps it changed to the audio thread,
        which merges them into the sequence it plays at its next block
        (dsp::SequenceStore::edit / deliver: a concurrent NRPN change survives;
        the notes sounding, the step position and the transposition go on).
        A change marks the project as modified through the message timer, as
        a recording does. Refused (false) while Record is on and Play off:
        step entry owns the sequence then, as for the sequence NRPNs. True
        when the sequence changed. `lengthRule`: whether a longer length was
        set (exact, End Sequence Here) or only needed to reach the edited
        step (at least; dsp::SeqLengthEdit). */
    bool editSequence (const std::function<void (dsp::SeqPattern&)>& change,
                       dsp::SeqLengthRule lengthRule = dsp::SeqLengthRule::atLeast);
    /** False while step entry (Record on, Play off) owns the sequence. */
    bool isSequenceEditable() const noexcept;
    /** The sequence step playing now (0-based), or -1 while the sequencer is
        not playing; written by the audio thread after each block (#205). */
    int getPlayingStep() const noexcept { return playingStep.load (std::memory_order_relaxed); }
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
    /** CC / NRPN parameter receive (NOC-MIDI-001): message thread. The audio
        thread already plays a received value from the MIDI event on
        (midi::LiveParams); this writes the newest value per parameter to the
        host parameters, so the host, the editor and the saved state see it.
        No change gesture is opened (see the .cpp). Called by the message
        timer (getMessageTimer) about 30 times a second; returns how many it wrote. */
    int applyMidiParameterChanges();
    /** The message-thread timer that delivers received MIDI values and
        captured chords (tests fire its callback without a message loop). */
    juce::Timer& getMessageTimer() noexcept { return chordTimer; }
    /** The value the audio thread plays for a parameter (tests). */
    float getLiveValue (const char* id) const noexcept;

    /** MIDI learn (NOC-GUI-007, #56): the editor arms, forgets and cancels on
        the message thread; the audio thread learns and plays (lock-free,
        midi/MidiLearn.h). The mappings are saved with the state (MIDI_LEARN). */
    midi::MidiLearn& getMidiLearn() noexcept { return midiLearn; }
    /** Undo / redo of the panel's gestures (#56; message thread). */
    ParameterUndo& getParameterUndo() noexcept { return parameterUndo; }
    bool undoParameterChange();
    bool redoParameterChange();
    /** The editor's size as a factor of its logical size (#56), saved with the
        state (EDITOR scale); clamped to gui::metrics::minEditorScale..maxEditorScale. */
    float getEditorScale() const noexcept { return editorScale.load (std::memory_order_relaxed); }
    void setEditorScale (float scale) noexcept;

    /** MPE (NOC-MIDI-002, #58): the hardware's global MIDI Channel = mpe and
        Globals page 3 (ADD p.2-4). A plug-in setting, saved with the session
        (MPE element) but not in presets: it is global on the hardware.
        Message thread (the editor's menu); the audio thread takes it at its
        next block. Switching MPE on or off releases the notes sounding, lifts
        the pedal and rests the wheels (as CC 123 + CC 121, #193). */
    midi::MpeConfig getMpeConfig() const noexcept { return mpeStore.load(); }
    void setMpeConfig (const midi::MpeConfig&);
    /** Member channels of the lower zone the audio thread uses now (2..1+N).
        Any thread: a lock-free atomic the audio thread writes. A restored
        state resets it to the default at the next block (#222). */
    int getMpeZoneMembers() const noexcept { return mpeZone.members(); }

    /** Global MIDI settings (#193 item 3): the hardware's MIDI Channel (All,
        1-16) and Param Rcv (OM p.13-14), see midi/MidiSettings.h. A plug-in
        setting saved with the session (MIDI element), not a parameter and not
        in presets, like MPE. Message thread (the editor's menu); the audio
        thread takes it at its next block. A change of the input filter (the
        channel with MPE off, or MPE switched) ends the notes and resets the
        controllers (as CC 123 + CC 121). */
    midi::MidiSettings getMidiSettings() const noexcept { return midiSettingsStore.load(); }
    void setMidiSettings (const midi::MidiSettings&);

    /** The preset slot and library (NOC-GUI-006, #55; message thread, see PresetManager.h). */
    PresetManager& getPresetManager() noexcept { return presets; }
    /** Every parameter's current value in schema order (any thread). */
    state::ParamValues getCurrentValues() const;

private:
    /** Where the arpeggiator sends notes: the engine's own note path, the same
        one played notes take with the arpeggiator off (NOC-SEQ-001). */
    struct EngineSink
    {
        dsp::SynthEngine& engine;
        void noteOn (int note, float velocity) noexcept { engine.noteOn (note, velocity); }
        void noteOff (int note) noexcept { engine.noteOff (note); }
        void sustain (bool down) noexcept { engine.setSustain (down); }
    };
    void handleMidi (const juce::MidiMessage& m, int sampleOffset, EngineSink& sink) noexcept;
    /** A message on an MPE member channel: its note and per-note controllers.
        Returns false for a message the normal path handles (All Notes Off,
        All Sound Off). */
    bool handleMpeMember (const juce::MidiMessage& m, int channel) noexcept;
    /** All Notes Off (CC 123): ends the sequencer's and the engine's notes
        and forgets the arpeggiator's keys (latched too); the pedal stays. */
    void endNotesAsAllNotesOff (EngineSink& sink) noexcept;
    /** A changed MPE zone while MPE is on (MCM or the reset after a load):
        as All Notes Off (forgets the arpeggiator's keys, latched too), then
        resets every channel's bend, CC 74 and pressure. */
    void endNotesForZoneChange (EngineSink& sink) noexcept;
    /** Takes the MPE settings the message thread stored (block start). */
    void applyMpeSettings (EngineSink& sink) noexcept;
    /** Takes the MIDI settings the message thread stored (block start, after
        applyMpeSettings; `mpeWasOn` is MPE before it). A change of the input
        filter (MPE on / off, or the channel with MPE off) resets as CC 123 + CC 121. */
    void applyMidiSettings (EngineSink& sink, bool mpeWasOn) noexcept;
    /** Semitones of a full pitch wheel on the master channel: the program's
        Pitch Wheel Range, or the MPE master range while MPE is on (ADD p.3). */
    float wheelRange() const noexcept;
    /** Takes what recording published into the saved sequence; when it changed,
        tells the host the project has unsaved changes (message thread). */
    void collectRecordedSequence();
    /** Clears the undo history if a state restore asked for it (message thread). */
    void applyPendingUndoClear();
    /** Tells the host when a MIDI mapping changed (message thread). */
    void reportMidiLearnChanges();
    /** Sets every parameter and the sequence: the path of a session restore
        and of a preset load. Clears the undo history (#56, #55). */
    void applyProgram (const state::ParamValues&, const dsp::SeqPattern&);
    std::array<std::atomic<float>*, state::kParamCount> bindPresetValueSources();

    juce::AudioProcessorValueTreeState apvts;
    // After apvts: listens to every parameter's gestures (#56). The APVTS
    // itself gets no undo manager (see ParameterUndo.h).
    ParameterUndo parameterUndo { *this };
    std::atomic<bool> undoClearPending { false }; // set by a state restore on any thread
    std::atomic<float> editorScale { 1.0f };
    // The values the audio thread plays: the host parameters plus received
    // CC / NRPN values, applied at the MIDI event (NOC-MIDI-001).
    midi::LiveParams<state::kParamCount> live;
    ParameterSnapshot::Source bindLiveParams();
    ParameterSnapshot snapshot;
    dsp::SynthEngine engine;
    dsp::HostClock clock;
    // Every key event passes through the sequencer (it records keys, or takes
    // them to transpose a playing sequence), then the arpeggiator (off:
    // straight to the engine). The sequencer's notes go to the engine.
    dsp::Sequencer seq;
    dsp::Arpeggiator arp;
    // The sequence crosses threads lock-free; the message side keeps the saved
    // copy under a mutex the audio thread never takes (NOC-SEQ-002).
    dsp::SequenceStore seqStore; // message-side calls guarded by seqMutex
    std::mutex seqMutex;         // message side only
    std::atomic<int> playingStep { -1 }; // audio thread writes, the panel reads (#205)
    dsp::fx::Distortion distortion; // voice bus, before the effects (OM p.48; order U-OUT-3)
    dsp::fx::EffectsChain effects; // after the voices (OM p.28)
    dsp::MasterVolume masterVolume; // at the outputs, after the effects (OM p.15, #150)
    dsp::fx::Clock lastFxClock;     // context the effects last saw
    dsp::fx::Factory fxFactory { dsp::fx::makeEffect }; // shipped algorithms
    std::vector<float> fxMonoScratch; // second channel for a mono output bus
    // MPE (NOC-MIDI-002): settings from the message thread; the audio
    // thread's copy and its lower zone.
    midi::MpeSettingsStore mpeStore;
    midi::MpeConfig mpeActive;
    midi::MpeZone mpeZone;                            // audio thread (members() any thread)
    std::atomic<bool> mpeZoneResetPending { false }; // set by a state restore on any thread
    // Global MIDI settings (#193): from the message thread; the audio thread's copy.
    midi::MidiSettingsStore midiSettingsStore;
    midi::MidiSettings midiActive;
    float pitchWheel = 0.0f;     // -1..1, last pitch wheel position
    float pitchBendSemis = 0.0f; // pitchWheel x the program's Pitch Wheel Range
    // Chord Learn: keys are collected on the audio thread and published
    // lock-free; the timer writes them to the parameters on the message thread.
    dsp::ChordCapture chordCapture;
    // CC / NRPN receive: parsed on the audio thread and played at once (live),
    // posted lock-free so the message timer can tell the host (NOC-MIDI-001).
    midi::ParamReceiver midiParams;
    midi::ParamMailbox<state::kParamCount> midiMailbox;
    // User-learned CCs (#56): override the fixed CC map for their CC.
    midi::MidiLearn midiLearn;
    std::uint32_t reportedMappingRevision = 0; // message thread
    // A restore (any thread) hands its mapping revision to the timer, which
    // adopts it without telling the host.
    std::atomic<std::uint32_t> restoredMappingRevision { 0 };
    std::atomic<bool> mappingRestorePending { false };
    struct ChordTimer final : juce::Timer
    {
        explicit ChordTimer (NocturneProcessor& p) : owner (p) {}
        void timerCallback() override
        {
            owner.applyMidiParameterChanges();
            owner.applyCapturedChord();
            owner.collectRecordedSequence();
            owner.applyPendingUndoClear();
            owner.reportMidiLearnChanges();
        }
        NocturneProcessor& owner;
    };
    // The preset slot (#55): after the state it reads and writes.
    std::array<std::atomic<float>*, state::kParamCount> presetValueSources = bindPresetValueSources();
    PresetManager presets { PresetManager::Host {
        [this] { return getCurrentValues(); },
        [this] { return getSequence(); },
        [this] (const state::ParamValues& v, const dsp::SeqPattern& s) { applyProgram (v, s); },
        [this] { updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true)); } } };
    ChordTimer chordTimer { *this }; // last member: stops before the rest goes

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NocturneProcessor)
};
} // namespace nocturne
