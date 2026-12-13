#include "PluginProcessor.h"

#include "gui/NocturneEditor.h"
#include "state/StateFormat.h"

namespace nocturne
{
NocturneProcessor::NocturneProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "NocturneState", createParameterLayout()),
      snapshot (apvts)
{
    // Before prepareToPlay the rate is unknown: report the 2x latency (47),
    // which is right below 176.4 kHz; prepareToPlay sets the real one.
    setLatencySamples (dsp::NewtonLowpass::latencySamples());
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        rawParams[i] = apvts.getRawParameterValue (state::kParams[i].id);
    chordTimer.startTimerHz (30);
}

NocturneProcessor::~NocturneProcessor()
{
    chordTimer.stopTimer(); // first, on the message thread, before anything it calls goes
}

void NocturneProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate, samplesPerBlock);
    engine.setApplyMasterVolume (false); // Master Volume is applied at the outputs below
    engine.setParams (snapshot.read (pitchBendSemis));
    masterVolume.prepare (sampleRate, engine.getParams().masterVolume);
    // Below 176.4 kHz every voice's LPF runs at 2x with a linear-phase
    // half-band, so all audio is 47 samples late; from 176.4 kHz up it runs at
    // 1x with no latency (NOC-DSP-OSC-006). Report it so hosts compensate.
    setLatencySamples (dsp::NewtonLowpass::latencySamplesAt (sampleRate));
    clock.prepare (sampleRate);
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

void NocturneProcessor::handleMidi (const juce::MidiMessage& m) noexcept
{
    if (m.isNoteOn())
    {
        chordCapture.noteOn (m.getNoteNumber()); // only while Chord Learn is on
        engine.noteOn (m.getNoteNumber(), m.getFloatVelocity());
    }
    else if (m.isNoteOff())
        engine.noteOff (m.getNoteNumber());
    else if (m.isSustainPedalOn())
        engine.setSustain (true);
    else if (m.isSustainPedalOff())
        engine.setSustain (false);
    else if (m.isAllNotesOff())
        engine.allNotesOff();
    else if (m.isAllSoundOff())
        engine.allSoundOff();
    else if (m.isPitchWheel())
    {
        pitchWheel = static_cast<float> ((m.getPitchWheelValue() - 8192) / 8192.0);
        pitchBendSemis = pitchWheel * snapshot.pitchBendRange();
    }
    else if (m.isResetAllControllers()) // CC 121 (OM p.74); what it resets is INFERRED after MIDI RP-015 (#173)
    {
        engine.resetControllers(); // pressure and mod wheel to 0
        engine.setSustain (false); // sustain pedal up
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
        // Present value for CC 96 / 97: a value still waiting for the message
        // thread counts, so repeated steps inside one timer period add up.
        auto current = [this] (int i) {
            float v;
            if (midiMailbox.peek ((std::size_t) i, v))
                return v;
            return rawParams[(size_t) i]->load();
        };
        midi::ParamChange change;
        if (midiParams.controller (m.getChannel(), m.getControllerNumber(), m.getControllerValue(), current, change))
            midiMailbox.post ((std::size_t) change.index, change.value);
    }
}

void NocturneProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    const int numCh = buffer.getNumChannels();
    if (numCh == 0)
        return;

    // Host transport -> musical clock (NOC-CLOCK-001). Missing fields keep the
    // clock free-running at the last tempo, like the hardware's internal clock.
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
    clock.beginBlock (transport, numSamples);

    // Chord Learn (NOC-VOICE-002 part 2): on starts an empty capture, off
    // publishes the keys pressed meanwhile for the message thread to store.
    chordCapture.setLearning (snapshot.chordLearn());
    pitchBendSemis = pitchWheel * snapshot.pitchBendRange(); // the range may have changed
    engine.setParams (snapshot.read (pitchBendSemis));
    snapshot.applyEffects (effects); // chain setters run here, on the audio thread

    float* left = buffer.getWritePointer (0);
    float* right = numCh > 1 ? buffer.getWritePointer (1) : left;

    // Lowest note held at any moment of this block (ring mod tracking): a
    // note that starts and ends inside one block still counts.
    int blockLowest = engine.lowestHeldNote();
    auto noteLowest = [&blockLowest] (int n) {
        if (n >= 0 && (blockLowest < 0 || n < blockLowest))
            blockLowest = n;
    };

    // Sample-accurate MIDI: render up to each event, then apply it.
    int pos = 0;
    for (const auto metadata : midi)
    {
        const int eventPos = juce::jlimit (0, numSamples, metadata.samplePosition);
        if (eventPos > pos)
        {
            engine.setTransport (clock.ppqAt (pos), clock.ppqPerSample());
            engine.render (left + pos, right + pos, eventPos - pos);
            pos = eventPos;
        }
        handleMidi (metadata.getMessage());
        noteLowest (engine.lowestHeldNote());
        engine.setParams (snapshot.read (pitchBendSemis));
    }
    if (pos < numSamples)
    {
        engine.setTransport (clock.ppqAt (pos), clock.ppqPerSample());
        engine.render (left + pos, right + pos, numSamples - pos);
    }

    // Distortion on the summed voices, before the effects (NOC-DSP-DIST-001;
    // the order is a hypothesis, U-OUT-3). Amount 0 leaves the buffer untouched.
    distortion.setAmount (snapshot.distortionAmount());
    distortion.process (left, right, numSamples);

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
    masterVolume.setTarget (engine.getParams().masterVolume);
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
    // Host-safe path for received CC / NRPN values: setValueNotifyingHost
    // notifies the host and the editor, which may lock or allocate, so it is
    // never called on the audio thread. The audio thread posts to a lock-free
    // mailbox instead (NOC-MIDI-001).
    return midiMailbox.take ([this] (std::size_t i, float v) {
        auto* prm = apvts.getParameter (state::kParams[i].id);
        prm->beginChangeGesture();
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
        prm->endChangeGesture();
    });
}

juce::AudioProcessorEditor* NocturneProcessor::createEditor()
{
    // Every parameter on the Nocturne LookAndFeel (NOC-GUI-001); the concept
    // panel layout follows in NOC-GUI-005.
    return new gui::NocturneEditor (*this, apvts);
}

void NocturneProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("stateVersion", state::kCurrentVersion, nullptr);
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

    juce::ValueTree tree (apvts.state.getType());
    for (std::size_t i = 0; i < state::kParamCount; ++i)
    {
        juce::ValueTree param ("PARAM");
        param.setProperty ("id", state::kParams[i].id, nullptr);
        param.setProperty ("value", loaded.values[i], nullptr);
        tree.appendChild (param, nullptr);
    }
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
}
} // namespace nocturne

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new nocturne::NocturneProcessor();
}
