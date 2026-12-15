#include "PluginProcessor.h"

#include "gui/NocturneEditor.h"
#include "state/StateFormat.h"

#include <cmath>
#include <cstdlib>

namespace nocturne
{
NocturneProcessor::NocturneProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "NocturneState", createParameterLayout()),
      snapshot (bindLiveParams())
{
    reportedMappingRevision = midiLearn.getMappingRevision();
    // Before prepareToPlay the rate is unknown: report the 2x latency (47),
    // which is right below 176.4 kHz; prepareToPlay sets the real one.
    setLatencySamples (dsp::NewtonLowpass::latencySamples());
    chordTimer.startTimerHz (30);
}

NocturneProcessor::~NocturneProcessor()
{
    chordTimer.stopTimer(); // first, on the message thread, before anything it calls goes
}

ParameterSnapshot::Source NocturneProcessor::bindLiveParams()
{
    // Runs in the member initialisers, after apvts: every parameter's live
    // slot starts at the host value; the snapshot reads the live slots.
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        live.bind (i, apvts.getRawParameterValue (state::kParams[i].id));
    return [this] (const char* id) {
        const int i = midi::paramIndex (id);
        jassert (i >= 0);
        return live.get ((std::size_t) i);
    };
}

float NocturneProcessor::getLiveValue (const char* id) const noexcept
{
    const int i = midi::paramIndex (id);
    return i >= 0 ? live.value ((std::size_t) i) : 0.0f;
}

void NocturneProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate, samplesPerBlock);
    engine.setApplyMasterVolume (false); // Master Volume is applied at the outputs below
    engine.setMpe (dsp::SynthEngine::MpeSettings { mpeActive.on, (float) mpeActive.noteBendRange,
                                                   static_cast<dsp::SynthEngine::MpeSettings::YDest> (mpeActive.yDest),
                                                   mpeActive.yBipolar });
    live.sync ([this] (std::size_t i) { return midiMailbox.isPending (i); });
    engine.setParams (snapshot.read (pitchBendSemis));
    masterVolume.prepare (sampleRate, engine.outputVolume()); // Master Volume x CC 7 (#193)
    // Below 176.4 kHz every voice's LPF runs at 2x with a linear-phase
    // half-band, so all audio is 47 samples late; from 176.4 kHz up it runs at
    // 1x with no latency (NOC-DSP-OSC-006). Report it so hosts compensate.
    setLatencySamples (dsp::NewtonLowpass::latencySamplesAt (sampleRate));
    clock.prepare (sampleRate);
    seq.reset(); // keeps the sequence; no sounding note, switches seen afresh
    arp.reset(); // the engine was just reset too: no key, no sounding note, sustain up
    const int fxBlock = std::max (1, samplesPerBlock);
    distortion.setAmount (snapshot.distortionAmount());
    distortion.prepare (sampleRate); // starts at the current amount, no fade
    effects.prepare (sampleRate, fxBlock, fxFactory);
    fxMonoScratch.assign ((size_t) fxBlock, 0.0f);
}

bool NocturneProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

float NocturneProcessor::wheelRange() const noexcept
{
    return mpeActive.on ? static_cast<float> (mpeActive.masterBendRange) : snapshot.pitchBendRange();
}

void NocturneProcessor::setMpeConfig (const midi::MpeConfig& c)
{
    const auto clean = c.sanitized();
    if (clean == mpeStore.load())
        return;
    mpeStore.store (clean);
    // Not a parameter: tell the host the project changed.
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

void NocturneProcessor::applyMpeSettings (EngineSink& sink) noexcept
{
    // A restored session starts from the default zone, as a new instance does
    // (#222): a sender's MPE Configuration Message is not saved. While MPE is
    // on, a changed zone ends the notes, as an MCM does.
    if (mpeZoneResetPending.exchange (false, std::memory_order_acq_rel))
    {
        const int before = mpeZone.members();
        mpeZone.reset();
        if (mpeActive.on && mpeZone.members() != before)
            endNotesForZoneChange (sink); // as for an MCM below (#226)
    }
    const auto c = mpeStore.load();
    if (c == mpeActive)
        return;
    if (c.on != mpeActive.on)
    {
        // Notes played before the switch were matched by note only (or by
        // channel): end them all, wherever they are held (INFERRED).
        seq.allNotesOff (sink);
        arp.clearKeys (sink);
        // The zone is kept: a Configuration Message sent before MPE was
        // switched on still counts (INFERRED).
    }
    mpeActive = c;
    engine.setMpe (dsp::SynthEngine::MpeSettings { c.on, (float) c.noteBendRange,
                                                   static_cast<dsp::SynthEngine::MpeSettings::YDest> (c.yDest),
                                                   c.yBipolar }); // releases the engine's notes on a switch
    pitchBendSemis = pitchWheel * wheelRange();
}

void NocturneProcessor::setMidiSettings (const midi::MidiSettings& s)
{
    const auto clean = s.sanitized();
    if (clean == midiSettingsStore.load())
        return;
    midiSettingsStore.store (clean);
    // Not a parameter: tell the host the project changed.
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

void NocturneProcessor::applyMidiSettings (EngineSink& sink, bool mpeWasOn) noexcept
{
    const auto s = midiSettingsStore.load();
    // Which channels play is the effective input filter: the MPE zone while
    // MPE is on, else the MIDI Channel setting. #193 review, INFERRED: a note,
    // the pedal or a wheel held on a channel the new filter drops (or reads
    // differently: a member channel's pedal is ignored under MPE) could never
    // be released, so any change of the filter (MPE switched on or off, or
    // the channel changed with MPE off) acts as All Notes Off (CC 123) plus
    // Reset All Controllers (CC 121): the notes end (also the sequencer's and
    // the arpeggiator's latched keys), the pedal comes up, the wheels and
    // pressure go to rest and every channel's NRPN selection is cleared.
    // CC 7 / 74 stay, as after CC 121. A channel change while MPE is on
    // changes no filter: nothing ends.
    if (mpeActive.on != mpeWasOn || (! mpeActive.on && s.channel != midiActive.channel))
    {
        endNotesAsAllNotesOff (sink);
        engine.resetControllers();
        if (mpeActive.on)
            engine.resetAllChannels(); // as CC 121 on the master channel
        arp.setPedal (false, sink);
        pitchWheel = 0.0f;
        pitchBendSemis = 0.0f;
        midiParams.reset();
    }
    if (s == midiActive)
        return;
    midiParams.setMode (s.paramRcv); // Param Rcv (OM p.14); a new mode clears the NRPN selections
    midiActive = s;
}

void NocturneProcessor::endNotesAsAllNotesOff (EngineSink& sink) noexcept
{
    seq.allNotesOff (sink); // its notes end; playback goes on
    arp.clearKeys (sink); // latched keys too, and the arpeggiated note
    engine.allNotesOff();
}

void NocturneProcessor::endNotesForZoneChange (EngineSink& sink) noexcept
{
    // #226, INFERRED: a zone change means "the notes end", everywhere they
    // are held, as for All Notes Off (CC 123): the sequencer's notes end
    // (playback goes on) and the arpeggiator forgets its keys, latched ones
    // too, so it does not start again at its next step the notes the engine
    // has just ended. The pedal and Hold stay as they are, as after CC 123.
    endNotesAsAllNotesOff (sink);
    // Beyond CC 123 (which keeps bend and CC 74): every channel's bend,
    // CC 74 and pressure are reset, as the channels now belong to a new zone.
    engine.resetAllChannels();
}

bool NocturneProcessor::handleMpeMember (const juce::MidiMessage& m, int ch) noexcept
{
    // Member channel (ADD p.2-3): the note and its own bend, Y axis (CC 74)
    // and pressure. Notes go straight to the engine, past the sequencer and
    // the arpeggiator, which see the master channel only (INFERRED: their
    // notes have no channel of their own). Other controllers on a member
    // channel are ignored (INFERRED, MPE spec: zone-wide messages belong on
    // the master channel), except Reset All Controllers, which resets that
    // channel, and All Notes / Sound Off, which act as on any channel.
    if (m.isNoteOn())
    {
        chordCapture.noteOn (m.getNoteNumber());
        engine.noteOn (m.getNoteNumber(), m.getFloatVelocity(), ch);
    }
    else if (m.isNoteOff())
        engine.noteOff (m.getNoteNumber(), ch);
    else if (m.isPitchWheel())
        engine.setNoteBend (ch, static_cast<float> ((m.getPitchWheelValue() - 8192) / 8192.0));
    else if (m.isChannelPressure())
        engine.setNotePressure (ch, static_cast<float> (m.getChannelPressureValue()) / 127.0f);
    else if (m.isAllNotesOff() || m.isAllSoundOff())
        return false;
    else if (m.isResetAllControllers())
        engine.resetChannel (ch);
    else if (m.isController() && m.getControllerNumber() == 74)
        engine.setNoteTimbre (ch, static_cast<float> (m.getControllerValue()));
    return true;
}

void NocturneProcessor::handleMidi (const juce::MidiMessage& m, int sampleOffset, EngineSink& sink) noexcept
{
    // MIDI Start / Continue / Stop (system real-time, no channel, so before
    // the MPE routing below) press the sequencer's Play switch; they never
    // move the clock, so the host transport wins (#205, INFERRED;
    // midi/SeqTransport.h). MIDI clock and Song Position stay ignored.
    if (m.isMidiStart() || m.isMidiContinue() || m.isMidiStop())
    {
        const auto r = m.isMidiStart() ? midi::Realtime::start
                       : m.isMidiContinue() ? midi::Realtime::continuePlay : midi::Realtime::stop;
        midi::ParamChange change;
        if (midi::applyRealtime (r, live.value ((std::size_t) midi::kSeqOnParam) >= 0.5f, seq, sampleOffset, sink, change))
        {
            live.set ((std::size_t) change.index, change.value);
            midiMailbox.post ((std::size_t) change.index, change.value);
        }
        return;
    }
    // MPE Configuration Message (RPN 6) on channel 1: taken whether MPE is on
    // or off, and kept (INFERRED). While MPE is on, a changed zone ends the
    // notes: notes on channels that left it could never be released. The
    // sequencer's notes and the arpeggiator's keys end with them (#226).
    // The message then goes on below: CC 101 / 100 / 6 of an MCM also reach
    // ParamReceiver, which drops data entry for an RPN (it implements none).
    // If it ever handles RPN data entry, it must leave RPN 6 (0 / 6) to the
    // zone, or an MCM would also change a parameter (#222).
    if (m.isController() && mpeZone.controller (m.getChannel(), m.getControllerNumber(), m.getControllerValue())
        && mpeActive.on)
        endNotesForZoneChange (sink);
    // MPE (NOC-MIDI-002): member channels play per-note; the master channel
    // takes the path below (keys, wheels, pedal, CC / NRPN, all global);
    // other channels are ignored apart from All Notes / Sound Off (INFERRED).
    if (mpeActive.on)
    {
        const int ch = m.getChannel();
        if (mpeZone.isMember (ch))
        {
            if (handleMpeMember (m, ch))
                return;
        }
        else if (! mpeZone.isMaster (ch))
        {
            if (! (m.isAllNotesOff() || m.isAllSoundOff()))
                return;
        }
    }
    // MIDI Channel (#193 item 3, OM p.13): with MPE off, a message on another
    // channel than the one set is ignored, whatever it is (All = every
    // channel). MPE on overrides it: the zone decides (midi/MidiSettings.h).
    else if (! midiActive.accepts (m.getChannel()))
        return;
    // Keys and the sustain pedal go through the arpeggiator (NOC-SEQ-001): with
    // it off they reach the engine unchanged; with it on it plays the notes.
    // The sequencer sees every key first: while recording it enters the key
    // (which still sounds); while a playing sequence is transposed it takes it.
    if (m.isNoteOn())
    {
        chordCapture.noteOn (m.getNoteNumber()); // played keys only, while Chord Learn is on
        if (! seq.keyOn (m.getNoteNumber(), m.getFloatVelocity()))
            arp.keyOn (m.getNoteNumber(), m.getFloatVelocity(), sampleOffset, sink);
    }
    else if (m.isNoteOff())
    {
        if (! seq.keyOff (m.getNoteNumber()))
            arp.keyOff (m.getNoteNumber(), sink);
    }
    else if (m.isSustainPedalOn())
        arp.setPedal (true, sink);
    else if (m.isSustainPedalOff())
        arp.setPedal (false, sink);
    else if (m.isAllNotesOff())
    {
        // #200, INFERRED, a hybrid: every note ends, also those the pedal
        // holds, which departs from MIDI 1.0 (it leaves them sounding until
        // pedal-up; a Nocturne choice, so a host stop leaves no drone). Only
        // the pedal state follows the MIDI 1.0 rule that All Notes Off does not
        // override the hold pedal: it stays down, so notes played while it is
        // still down are held until a pedal-up, CC 121 or CC 120.
        endNotesAsAllNotesOff (sink);
    }
    else if (m.isAllSoundOff())
    {
        seq.allNotesOff (sink);
        arp.clearKeys (sink);
        engine.allSoundOff();
        // The panic message: nothing sounds and nothing is held afterwards, so
        // the pedal comes up too, as pressure (#173) and the per-note
        // controllers (#221) are cleared (#200, INFERRED). Hold, a panel
        // switch, still holds, as after CC 121.
        arp.setPedal (false, sink);
    }
    else if (m.isPitchWheel())
    {
        pitchWheel = static_cast<float> ((m.getPitchWheelValue() - 8192) / 8192.0);
        pitchBendSemis = pitchWheel * wheelRange();
    }
    else if (m.isResetAllControllers()) // CC 121 (OM p.74); what it resets is INFERRED after MIDI RP-015 (#173)
    {
        engine.resetControllers(); // pressure and mod wheel to 0
        if (mpeActive.on)
            engine.resetAllChannels(); // on the master channel: the whole zone (INFERRED)
        arp.setPedal (false, sink); // sustain pedal up (Hold, if on, still holds)
        pitchWheel = 0.0f;         // pitch bend centred
        pitchBendSemis = 0.0f;
        midiParams.resetChannel (m.getChannel()); // NRPN selection to null (RP-015, INFERRED)
    }
    else if (m.isController() && m.getControllerNumber() == 1) // mod wheel -> LFO depth (OM p.58)
        engine.setModWheel (static_cast<float> (m.getControllerValue()) / 127.0f);
    else if (m.isChannelPressure()) // aftertouch (OM p.59-61)
        engine.setPressure (static_cast<float> (m.getChannelPressureValue()) / 127.0f);
    else if (m.isController()) // parameter CCs and NRPNs (OM p.76-80, NOC-MIDI-001)
    {
        auto current = [this] (int i) { return live.value ((std::size_t) i); }; // for CC 96 / 97
        midi::ParamChange change;
        // A learned CC (#56) first: while learning, this CC is assigned; a
        // learned CC overrides the fixed map for that CC. Reserved CCs (data
        // entry, (N)RPN select) never reach a learned mapping, so the NRPN
        // parser always sees them. Learned CCs bypass ParamReceiver's Mode
        // (Param Rcv): they are the user's explicit assignment. The MIDI
        // Channel setting (above) applies to them like to every channel
        // message (#193, INFERRED).
        const int cc = m.getControllerNumber(), ccValue = m.getControllerValue();
        // Sequence data (169 length, 256-1023 steps, #205) goes to the
        // sequencer, which publishes a change as a recording does. BPM (167)
        // is the bpm parameter since #202, received like any other.
        auto dataNrpn = [this] (int number, int value) noexcept { midi::applyDataNrpn (seq, number, value); };
        const bool learned = midiLearn.controller (cc, ccValue, change);
        if (! learned && (cc == midi::kVolumeCc || cc == midi::kBrightnessCc))
        {
            // Performance controllers (OM p.74, #193), on any channel (the MPE
            // master channel too), not parameters, so Param Rcv does not gate
            // them. A learned CC 7 / 74 (above) is a parameter instead.
            if (cc == midi::kVolumeCc)
                engine.setMidiVolume (static_cast<float> (ccValue) / 127.0f);
            else
                engine.setBrightness (static_cast<float> (ccValue));
            return;
        }
        if (learned || midiParams.controller (m.getChannel(), cc, ccValue, current, change, dataNrpn))
        {
            // The sound takes the value now, at this event (the caller re-reads
            // the snapshot after every event); the host parameter follows on
            // the message thread.
            live.set ((std::size_t) change.index, change.value);
            midiMailbox.post ((std::size_t) change.index, change.value);
            pitchBendSemis = pitchWheel * wheelRange(); // NRPN 31 may have changed it
        }
    }
}

void NocturneProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    const int numCh = buffer.getNumChannels();
    if (numCh == 0)
        return;

    // Host transport -> musical clock (NOC-CLOCK-001). Without a playing
    // position the clock free-runs, like the hardware's internal clock; without
    // a host tempo it runs at the BPM parameter (#202, below).
    dsp::HostClock::Transport transport;
    if (auto* head = getPlayHead())
        if (const auto pos = head->getPosition())
        {
            if (const auto bpm = pos->getBpm())
            {
                transport.hasTempo = true;
                transport.bpm = *bpm;
            }
            if (const auto ppq = pos->getPpqPosition())
            {
                transport.hasPosition = true;
                transport.ppq = *ppq;
            }
            transport.playing = pos->getIsPlaying();
        }
    // Host, editor and automation changes since the last block reach the
    // values the audio thread plays (received MIDI values are already there).
    // A host or editor change made while a block runs applies at the next
    // block's start.
    live.sync ([this] (std::size_t i) { return midiMailbox.isPending (i); });

    // The BPM parameter (#202 item 2, INFERRED precedence) is the tempo while
    // the host reports none (no play head, or a head without tempo:
    // Standalone); a host tempo always wins. A change, by the host, the editor,
    // tap tempo or NRPN 167, takes effect at the next block's start.
    clock.setInternalBpm (snapshot.bpm());
    clock.beginBlock (transport, numSamples);

    // Chord Learn (NOC-VOICE-002 part 2): on starts an empty capture, off
    // publishes the keys pressed meanwhile for the message thread to store.
    chordCapture.setLearning (snapshot.chordLearn());
    // MPE settings from the message thread first: the wheel range depends on them.
    EngineSink sink { engine };
    const bool mpeWasOn = mpeActive.on;
    applyMpeSettings (sink);
    applyMidiSettings (sink, mpeWasOn); // after MPE: a switch changes the input filter
    pitchBendSemis = pitchWheel * wheelRange(); // the range may have changed
    engine.setParams (snapshot.read (pitchBendSemis));

    float* left = buffer.getWritePointer (0);
    float* right = numCh > 1 ? buffer.getWritePointer (1) : left;

    // Lowest note held at any moment of this block (ring mod tracking): a
    // note that starts and ends inside one block still counts.
    int blockLowest = engine.lowestHeldNote();
    auto noteLowest = [&blockLowest] (int n) {
        if (n >= 0 && (blockLowest < 0 || n < blockLowest))
            blockLowest = n;
    };

    // Sample-accurate MIDI: render up to each event, then apply it. Voice
    // parameters received as CC / NRPN change at the event's sample; the
    // distortion and effects below run once per block and take the values
    // as they stand at the block's end (NOC-MIDI-001). The arpeggiator's
    // notes start and end at their own ticks between the events; events at a
    // sample are applied before a tick at that sample (NOC-SEQ-001).
    // A sequence loaded on the message thread takes over at the block start (NOC-SEQ-002).
    // A panel edit made meanwhile is merged into it (#205).
    seqStore.deliver (seq, sink);
    // The sequencer, then the arpeggiator; while the sequencer plays or
    // records, the arpeggiator acts as off (they exclude each other, OM p.41).
    auto seqSettings = snapshot.seqSettings();
    seq.beginBlock (clock, seqSettings, sink);
    arp.beginBlock (clock, dsp::arpWithSequencer (snapshot.arpSettings(), seqSettings), sink);
    int pos = 0;
    // Ticks in time order; at one sample the sequencer's before the arpeggiator's.
    auto nextTick = [&] { return std::min (seq.nextTickOffset(), arp.nextTickOffset()); };
    auto renderTo = [&] (int target) {
        for (int t = nextTick(); t < target; t = nextTick())
        {
            if (t > pos)
            {
                engine.setTransport (clock.ppqAt (pos), clock.ppqPerSample());
                engine.render (left + pos, right + pos, t - pos);
                pos = t;
            }
            if (seq.nextTickOffset() == t)
                seq.processTick (sink);
            else
                arp.processTick (sink);
            noteLowest (engine.lowestHeldNote());
        }
        if (target > pos)
        {
            engine.setTransport (clock.ppqAt (pos), clock.ppqPerSample());
            engine.render (left + pos, right + pos, target - pos);
            pos = target;
        }
    };
    for (const auto metadata : midi)
    {
        const int eventPos = juce::jlimit (0, numSamples, metadata.samplePosition);
        renderTo (eventPos);
        handleMidi (metadata.getMessage(), pos, sink);
        noteLowest (engine.lowestHeldNote());
        engine.setParams (snapshot.read (pitchBendSemis));
        seqSettings = snapshot.seqSettings(); // a CC / NRPN may have changed them
        seq.setSettings (seqSettings, pos, sink);
        arp.setSettings (dsp::arpWithSequencer (snapshot.arpSettings(), seqSettings), pos, sink);
    }
    renderTo (numSamples);
    // A sequence changed by recording goes to the message side for saving.
    if (seq.takeRecordedChange())
        seqStore.publish (seq.pattern());
    // The step the panel shows as playing (#205).
    playingStep.store (seq.isPlaying() ? seq.currentStep() : -1, std::memory_order_relaxed);

    // Distortion on the summed voices, before the effects (NOC-DSP-DIST-001;
    // the order is a hypothesis, U-OUT-3). Amount 0 leaves the buffer untouched.
    distortion.setAmount (snapshot.distortionAmount());
    distortion.process (left, right, numSamples);
    snapshot.applyEffects (effects); // chain setters run here, on the audio thread

    // Effects after the voices. Off (and faded out) leaves the buffer untouched.
    const dsp::fx::Clock fxClock { clock.getBpm(), blockLowest };
    lastFxClock = fxClock;
    if (right != left)
        effects.process (left, right, numSamples, fxClock);
    else if (! effects.isBypassed() && ! fxMonoScratch.empty()) // nothing to do before prepareToPlay()
    {
        // Mono bus: run the stereo chain on a copy and fold back to mono.
        const int chunk = static_cast<int> (fxMonoScratch.size());
        for (int start = 0; start < numSamples; start += chunk)
        {
            const int n = std::min (chunk, numSamples - start);
            std::copy (left + start, left + start + n, fxMonoScratch.begin());
            effects.process (left + start, fxMonoScratch.data(), n, fxClock);
            for (int i = 0; i < n; ++i)
                left[start + i] = 0.5f * (left[start + i] + fxMonoScratch[(size_t) i]);
        }
    }

    // Master Volume at the outputs (OM p.15, NOC-DSP-VOL-001): after the
    // distortion and effects, so it sets the level only, not their drive.
    // Before the output stage, so lowering it keeps a patch under the knee.
    // CC 7 volume is combined with it (OM p.74, #193): engine.outputVolume().
    masterVolume.setTarget (engine.outputVolume());
    masterVolume.process (left, right, numSamples);

    // Output stage last (NOC-DSP-VCA-001, docs/architecture/HEADROOM.md):
    // identity below -1 dBFS, rounds peaks above it off toward full scale.
    dsp::OutputStage::process (left, numSamples);
    if (right != left)
        dsp::OutputStage::process (right, numSamples);

    for (int ch = 2; ch < numCh; ++ch)
        buffer.clear (ch, 0, numSamples);
}

bool NocturneProcessor::applyCapturedChord()
{
    dsp::Chord chord;
    if (! chordCapture.take (chord))
        return false;
    auto store = [this] (const char* id, float v) {
        auto* prm = apvts.getParameter (id);
        prm->beginChangeGesture();
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
        prm->endChangeGesture();
    };
    // Only values that change are written (fewer host undo steps). The audio
    // thread may read the parameters between two writes and see a mixed
    // chord for a block; that only releases the chord sounding (a changed
    // chord does), and the next block plays the complete new chord.
    auto storeIfChanged = [&] (const char* id, float v) {
        if (apvts.getRawParameterValue (id)->load() != v)
            store (id, v);
    };
    for (int i = 0; i < chord.size; ++i)
        storeIfChanged (pid::chordNotes[i], (float) chord.notes[(size_t) i]);
    storeIfChanged (pid::chordSize, (float) chord.size);
    return true;
}

int NocturneProcessor::applyMidiParameterChanges()
{
    // The audio thread already plays received values (LiveParams); this only
    // tells the host and the editor, and puts the value in the saved state.
    // setValueNotifyingHost may lock or allocate, so it never runs on the
    // audio thread: the audio thread posts to a lock-free mailbox instead.
    //
    // No change gesture: a begin/end pair here would nest inside a gesture
    // the user may hold on the same control (a knob being dragged), and its
    // end would release the user's touch in the host; it would also make
    // hosts in Touch / Latch record every MIDI move as automation. Without a
    // gesture the host sees a plain value change. Host automation in Read
    // mode still wins at its next change (LiveParams::sync).
    // The normalised round trip may leave the host value one ulp from the
    // live value; sync() then copies it into the mirror (inaudible).
    // Exception: when the result is approximatelyEqual to the old host value
    // (within FLT_EPSILON relative), the APVTS keeps the old value, so the
    // host value does not change, sync() sees nothing new and the mirror keeps
    // the received value. Host and sound then differ by an ulp or two until the
    // next host change; a state reload plays the host value, so the sound
    // moves by an ulp or two. Inaudible (INFERRED).
    return midiMailbox.take ([this] (std::size_t i, float v) {
        auto* prm = apvts.getParameter (state::kParams[i].id);
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    });
}

juce::AudioProcessorEditor* NocturneProcessor::createEditor()
{
    // The panel (every parameter, NOC-GUI-001/005) inside the scaling editor
    // with MIDI learn and undo (NOC-GUI-007).
    return new gui::NocturneEditor (*this);
}

bool NocturneProcessor::undoParameterChange()
{
    applyPendingUndoClear();
    return parameterUndo.undo();
}

bool NocturneProcessor::redoParameterChange()
{
    applyPendingUndoClear();
    return parameterUndo.redo();
}

void NocturneProcessor::applyPendingUndoClear()
{
    if (undoClearPending.exchange (false))
        parameterUndo.clear();
}

void NocturneProcessor::setEditorScale (float scale) noexcept
{
    if (std::isfinite (scale))
        editorScale.store (juce::jlimit (gui::metrics::minEditorScale, gui::metrics::maxEditorScale, scale),
                           std::memory_order_relaxed);
}

void NocturneProcessor::reportMidiLearnChanges()
{
    // A learned or forgotten CC changes the saved state but no parameter:
    // tell the host, so the project counts as modified.
    if (mappingRestorePending.exchange (false, std::memory_order_acquire))
        reportedMappingRevision = restoredMappingRevision.load (std::memory_order_relaxed);
    const auto rev = midiLearn.getMappingRevision();
    if (rev == reportedMappingRevision)
        return;
    reportedMappingRevision = rev;
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

void NocturneProcessor::collectRecordedSequence()
{
    bool changed = false;
    {
        const std::scoped_lock lock (seqMutex);
        seqStore.collect(); // epoch-checked (dsp::SequenceStore)
        // Also a change getStateInformation took before this timer ran (#205):
        // that state may not be the one the host saves.
        changed = seqStore.takeUnreportedChange();
    }
    // The sequence is not a parameter: tell the host the project changed, so
    // a recording is not lost by closing without saving.
    if (changed)
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

void NocturneProcessor::setSequence (const dsp::SeqPattern& p)
{
    const std::scoped_lock lock (seqMutex);
    seqStore.set (p);
}

dsp::SeqPattern NocturneProcessor::getSequence()
{
    const std::scoped_lock lock (seqMutex);
    return seqStore.get();
}

bool NocturneProcessor::isSequenceEditable() const noexcept
{
    const auto on = [this] (const char* id) { return apvts.getRawParameterValue (id)->load() > 0.5f; };
    return ! (on (pid::seqRecord) && ! on (pid::seqOn));
}

bool NocturneProcessor::editSequence (const std::function<void (dsp::SeqPattern&)>& change, dsp::SeqLengthRule lengthRule)
{
    // Checked here, on the parameters: the audio thread may switch step entry
    // on before it takes the edit. That gap is closed there: an edit that
    // arrives during step entry restarts the recording on the edited sequence,
    // as a load does (Sequencer::applyEdit), so both sides stay the same.
    if (! isSequenceEditable())
        return false;
    // The timer reports the change to the host (collectRecordedSequence), so
    // an edit marks the project as modified exactly as a recording does.
    const std::scoped_lock lock (seqMutex);
    return seqStore.edit (change, lengthRule);
}

void NocturneProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("stateVersion", state::kCurrentVersion, nullptr);
    // Actions (Chord Learn, the sequencer's Record, Rest/Tie, Step Back) are
    // written as 0: a session never reopens a capture or a recording.
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        if (state::isActionParam (i))
            if (auto param = state.getChildWithProperty ("id", juce::String (state::kParams[i].id)); param.isValid())
                param.setProperty ("value", 0.0f, nullptr);
    // The step sequence, saved with the program (OM p.42): the same lines as a
    // preset file (state/SequenceFormat.h), read back leniently.
    juce::ValueTree sequence ("SEQUENCE");
    sequence.setProperty ("data", juce::String (state::writeSequenceLines (getSequence())), nullptr);
    state.appendChild (sequence, nullptr);
    // MIDI learn (#56): one MAP per learned CC, by parameter ID (IDs are permanent).
    juce::ValueTree learn ("MIDI_LEARN");
    for (int cc = 0; cc < midi::MidiLearn::numCcs; ++cc)
        if (const int param = midiLearn.paramFor (cc); param >= 0)
        {
            juce::ValueTree map ("MAP");
            map.setProperty ("cc", cc, nullptr);
            map.setProperty ("param", juce::String (state::kParams[(std::size_t) param].id), nullptr);
            learn.appendChild (map, nullptr);
        }
    state.appendChild (learn, nullptr);
    // The editor's size (#56).
    juce::ValueTree editor ("EDITOR");
    editor.setProperty ("scale", (double) getEditorScale(), nullptr);
    state.appendChild (editor, nullptr);
    // MPE (#58): global settings, saved with the session (not in presets).
    {
        const auto c = getMpeConfig();
        static constexpr const char* yNames[] = { "lpf", "pw1", "pw2", "pwa" };
        namespace k = midi::mpeState;
        auto id = [] (std::string_view s) { return juce::Identifier (juce::String (s.data(), s.size())); };
        juce::ValueTree mpe ("MPE");
        mpe.setProperty (id (k::on), c.on ? 1 : 0, nullptr);
        mpe.setProperty (id (k::masterBendRange), c.masterBendRange, nullptr);
        mpe.setProperty (id (k::noteBendRange), c.noteBendRange, nullptr);
        mpe.setProperty (id (k::yAxis), juce::String (yNames[c.yDest]), nullptr);
        mpe.setProperty (id (k::yMode), juce::String (c.yBipolar ? "bi" : "uni"), nullptr);
        state.appendChild (mpe, nullptr);
    }
    // MIDI Channel and Param Rcv (#193): global settings, saved with the session (not in presets).
    {
        const auto m = getMidiSettings();
        namespace k = midi::midiState;
        auto id = [] (std::string_view s) { return juce::Identifier (juce::String (s.data(), s.size())); };
        const auto rcv = midi::paramRcvName (m.paramRcv);
        juce::ValueTree midiTree ("MIDI");
        midiTree.setProperty (id (k::channel), m.channel == midi::MidiSettings::kAllChannels ? juce::var ("all") : juce::var (m.channel), nullptr);
        midiTree.setProperty (id (k::paramRcv), juce::String (rcv.data(), rcv.size()), nullptr);
        state.appendChild (midiTree, nullptr);
    }
    // The preset slot (#55): name, bank, program, file, modified. Only with a preset.
    presets.writeState (state);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void NocturneProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    // Session state is external data: validate, migrate old versions, never
    // trust values. Lenient policy (StateFormat.h): a session always loads.
    if (data == nullptr || sizeInBytes <= 0 || sizeInBytes > 4 * 1024 * 1024)
        return; // reject empty or implausibly large state
    const auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;
    // Missing version = development builds before versioning (engine units).
    // Unreadable version text is treated like a missing one (lenient policy).
    const auto versionText = xml->getStringAttribute ("stateVersion").trim();
    const int version = versionText.isNotEmpty() && versionText.containsOnly ("0123456789") && versionText.length() <= 6
                            ? versionText.getIntValue()
                            : state::kFirstVersion;
    std::vector<state::Entry> entries;
    for (auto* child : xml->getChildWithTagNameIterator ("PARAM"))
    {
        const auto text = child->getStringAttribute ("value").trim();
        if (text.isEmpty() || ! text.containsOnly ("0123456789+-.eE"))
            continue; // not a number: keep the default
        entries.push_back ({ child->getStringAttribute ("id").toStdString(), text.getDoubleValue() });
    }
    const auto loaded = state::fromEntries (version, entries, state::Strictness::lenient);
    if (! loaded.ok)
        return; // version < 1: unusable, keep the current state

    // The sequence: version 3 on; older sessions have none (empty, NOC-SEQ-002).
    dsp::SeqPattern sequence;
    if (version >= state::kSequenceVersion)
        if (auto* s = xml->getChildByName ("SEQUENCE"))
            sequence = state::readSequenceLenient (s->getStringAttribute ("data").toStdString());

    // MIDI learn (#56): the saved mappings replace the current ones; a state
    // without MIDI_LEARN (older sessions) has none. Rows that do not name a
    // learnable CC and parameter are skipped (lenient, like the parameters).
    midiLearn.clear();
    if (auto* learn = xml->getChildByName ("MIDI_LEARN"))
        for (auto* map : learn->getChildWithTagNameIterator ("MAP"))
        {
            const auto ccText = map->getStringAttribute ("cc").trim();
            const auto index = state::indexOf (map->getStringAttribute ("param").toStdString());
            if (ccText.isNotEmpty() && ccText.length() <= 3 && ccText.containsOnly ("0123456789") && index.has_value())
                midiLearn.assign (ccText.getIntValue(), (int) *index);
        }
    // The editor's size (#56); a state without it keeps the current size.
    if (auto* editor = xml->getChildByName ("EDITOR"))
    {
        // Only a complete number counts ("-", "+", "1.2x" are ignored, not 0).
        const auto text = editor->getStringAttribute ("scale").trim().toStdString();
        char* end = nullptr;
        const double value = std::strtod (text.c_str(), &end);
        if (! text.empty() && end == text.c_str() + text.size() && std::isfinite (value))
            setEditorScale ((float) value);
    }
    // MPE (#58): a state without it (older sessions) has MPE off and the
    // hardware defaults; each malformed attribute keeps its default (lenient).
    {
        midi::MpeConfig c;
        if (auto* mpe = xml->getChildByName ("MPE"))
        {
            namespace k = midi::mpeState;
            auto attr = [mpe] (std::string_view name) {
                return mpe->getStringAttribute (juce::String (name.data(), name.size())).trim();
            };
            auto intAttr = [&attr] (std::string_view name, int fallback) {
                const auto text = attr (name);
                return text.isNotEmpty() && text.length() <= 3 && text.containsOnly ("0123456789") ? text.getIntValue()
                                                                                                  : fallback;
            };
            c.on = intAttr (k::on, 0) == 1;
            c.masterBendRange = intAttr (k::masterBendRange, c.masterBendRange);
            c.noteBendRange = intAttr (k::noteBendRange, c.noteBendRange);
            const auto y = attr (k::yAxis).toLowerCase();
            c.yDest = y == "pw1" ? midi::MpeConfig::yPw1 : y == "pw2" ? midi::MpeConfig::yPw2
                    : y == "pwa" ? midi::MpeConfig::yPwAll : midi::MpeConfig::yLpf;
            c.yBipolar = attr (k::yMode).toLowerCase() == "bi";
        }
        mpeStore.store (c.sanitized()); // the restored setting is the saved state: not reported as a change
        // The zone is the audio thread's: it resets it at its next block.
        // Known window: an MCM the audio thread takes in a block running
        // while this load happens on another thread is wiped at the next
        // block (the sender must announce the zone again). Until a block runs,
        // getMpeZoneMembers() (the menu label) still shows the old zone.
        mpeZoneResetPending.store (true, std::memory_order_release);
    }
    // MIDI Channel and Param Rcv (#193): a state without the element (older
    // sessions) has the defaults, All and CC + NRPN; each malformed attribute
    // keeps its default (lenient).
    {
        midi::MidiSettings m;
        if (auto* el = xml->getChildByName ("MIDI"))
        {
            namespace k = midi::midiState;
            auto attr = [el] (std::string_view name) {
                return el->getStringAttribute (juce::String (name.data(), name.size())).trim().toLowerCase();
            };
            const auto ch = attr (k::channel);
            if (ch.isNotEmpty() && ch.length() <= 2 && ch.containsOnly ("0123456789") && ch.getIntValue() >= 1
                && ch.getIntValue() <= 16)
                m.channel = ch.getIntValue();
            m.paramRcv = midi::paramRcvFromName (attr (k::paramRcv).toStdString(), m.paramRcv);
        }
        midiSettingsStore.store (m.sanitized()); // the saved state: not reported as a change
    }
    // The restored mappings are the saved state, not a change to it: the timer
    // adopts this revision instead of telling the host (which would mark a
    // freshly loaded project as modified). Any thread: published atomically.
    restoredMappingRevision.store (midiLearn.getMappingRevision(), std::memory_order_relaxed);
    mappingRestorePending.store (true, std::memory_order_release);

    applyProgram (loaded.values, sequence);
    // The preset slot (#55; optional, sessions before it have none). After the
    // values: they become the reference for "modified". Not reported to the host.
    presets.restoreState (xml->getChildByName (PresetManager::stateTag));
}

void NocturneProcessor::applyProgram (const state::ParamValues& values, const dsp::SeqPattern& sequence)
{
    // The one path a session restore and a preset load (#55) take into the
    // parameters and the sequence.
    juce::ValueTree tree (apvts.state.getType());
    for (std::size_t i = 0; i < state::kParamCount; ++i)
    {
        juce::ValueTree param ("PARAM");
        param.setProperty ("id", state::kParams[i].id, nullptr);
        param.setProperty ("value", state::isActionParam (i) ? 0.0f : values[i], nullptr);
        tree.appendChild (param, nullptr);
    }
    setSequence (sequence);

    // Undo steps refer to the values this restore replaces. The history is
    // message-thread only: cleared here on the message thread, else by the
    // timer or the next undo.
    if (juce::MessageManager::existsAndIsCurrentThread())
        parameterUndo.clear();
    else
        undoClearPending.store (true);

    // fromEntries loads Chord Learn off. Keys collected before this restore
    // must not overwrite the chord it loads: drop them, and any capture not
    // yet applied. Before replaceState: some hosts restore off the message
    // thread, so the timer could otherwise take a pending capture after the
    // new chord is in. After it too: a block that sees learning end (loaded
    // off) before the second discard publishes with an old epoch, which
    // take() then refuses.
    chordCapture.discard();
    midiMailbox.clear(); // values received before the restore must not overwrite it
    apvts.replaceState (tree);
    chordCapture.discard();
    midiMailbox.clear(); // again: a value posted during replaceState is older than the restore
    live.requestFullSync(); // the restored values win, even where equal to the old host values
}

std::array<std::atomic<float>*, state::kParamCount> NocturneProcessor::bindPresetValueSources()
{
    std::array<std::atomic<float>*, state::kParamCount> sources {};
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        sources[i] = apvts.getRawParameterValue (state::kParams[i].id);
    return sources;
}

state::ParamValues NocturneProcessor::getCurrentValues() const
{
    state::ParamValues v {};
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        v[i] = presetValueSources[i] != nullptr ? presetValueSources[i]->load() : state::defaultValue (i);
    return v;
}
} // namespace nocturne

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new nocturne::NocturneProcessor();
}
