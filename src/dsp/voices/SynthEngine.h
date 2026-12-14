// Nocturne engine — 6-voice polyphonic engine, JUCE-free.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "Voice.h"
#include "../modulation/Lfo.h"
#include "../modulation/ResponseCurve.h"

namespace nocturne::dsp
{
class SynthEngine
{
public:
    static constexpr int kNumVoices = 6;

    /** Gain of the 6-voice sum before Master Volume (NOC-DSP-MIX-001 part 1,
        docs/architecture/HEADROOM.md): -11 dB, a nominal staging choice. The
        reference is a 6-note chord with all four sources at full level (saw,
        filter open), which peaks at about full scale with Master Volume at 1.
        It does NOT keep every patch below full scale: pulse voicings, high
        resonance and effects still exceed it (see the doc; output stage #20).
        INFERRED gain staging, not a hardware measurement. */
    static constexpr float kVoiceBusGain = 0.2818f;

    /** MPE (NOC-MIDI-002; Prophet-6 OS 1.6.7, ADD p.2-4). The plug-in decides
        which MIDI channels are member channels and passes their number with
        each note and per-note message; the engine keeps one expression state
        per channel and gives every voice its note's channel's state. */
    struct MpeSettings
    {
        bool on = false;
        float noteBendRange = 48.0f; // per-note bend range, semitones (1-96, default 48, ADD p.3)
        enum class YDest { lpf, pw1, pw2, pwAll } yDest = YDest::lpf; // CC 74 destination (ADD p.4)
        bool yBipolar = false;       // uni: adds 0..127; bi: -63..+63 around 64 (ADD p.4)
        bool operator== (const MpeSettings&) const = default;
    };
    /** Highest MIDI channel number (channels are 1-16; 0 = untagged). */
    static constexpr int kMaxChannel = 16;
    /** Y axis (CC 74) offset, in the destination's panel units, per received
        value: uni adds 0..127 (no CC 74 yet: 0), bi adds value - 64, clamped to
        -63..+63 (no CC 74 yet: 0). DOCUMENTED (ADD p.4). */
    static float yAxisUnits (float cc74, bool bipolar) noexcept
    {
        if (! (cc74 >= 0.0f))
            return 0.0f; // none received on this channel
        const float v = std::min (cc74, 127.0f);
        return bipolar ? std::clamp (v - 64.0f, -63.0f, 63.0f) : v;
    }
    /** Panel units to engine units (INFERRED): LPF cutoff 1 unit = 1 semitone
        (hw::cutoffHz), pulse width 1 unit = 0.9 / 255 duty (hw::pulseWidth). */
    static constexpr float kYCutoffOctavesPerUnit = 1.0f / 12.0f;
    static constexpr float kYPwDutyPerUnit = 0.9f / 255.0f;

    void prepare (double sr, int maxBlockSize) noexcept
    {
        sampleRate = sr;
        maxBlock = maxBlockSize;
        for (int v = 0; v < kNumVoices; ++v)
            voices[(size_t) v].prepare (sr, 0x1234u + 7919u * (uint32_t) v);
        volume.reset (sr, 0.02, outputVolume());
        lfo.prepare (sr, 0xC0FFEEu);
        // Until a host position arrives, the synced LFO runs on its own 120 BPM clock.
        transportPpq = 0.0;
        transportRate = 120.0 / (60.0 * sr);
        // A held pressure does not survive prepare (#173, INFERRED): the host may
        // have stopped with a key pressed and the release never arrives, so the
        // next session starts with none. The mod wheel stays where it was left.
        clearPressure();
        resetAllChannels(); // likewise the per-note (MPE) controllers
        lfoDepth.reset (sr, 0.005 / 4.6, lfoDepthTarget());
        atEffect.reset (sr, 0.005 / 4.6, atEffectTarget());
        panWidth.reset (sr, 0.005 / 4.6, panTarget());
        depthPrimed = false;
        clock = 0;
        sustainDown = false;
        sustained.fill (false);
        panSide.fill (false);
        nextPanSide = false;
        heldCount = 0;
        unisonNote = -1;
        unisonState = -1;
    }

    /** Master Volume at the outputs (NOC-DSP-VOL-001, #150): the plug-in
        applies it after the distortion and effects (dsp::MasterVolume), so
        it turns this engine's own volume stage off. Default on, for engine-only
        use: the engine's output then includes Master Volume, as before. */
    void setApplyMasterVolume (bool on) noexcept { applyVolume = on; }

    void setParams (const SynthParams& p) noexcept
    {
        params = p;
        // Unison switched on or off, its voice count changed, or (in Chord
        // mode) the stored chord changed: the notes sounding were laid out for
        // the old mode, so release them (INFERRED, U-UNI-1, U-UNI-2).
        const bool chord = p.unison.on && p.unison.playsChord();
        const int uni = ! p.unison.on ? 0 : chord ? kChordState : p.unison.voices;
        const Chord layout = chord ? p.unison.chordMemory : Chord {};
        if (unisonState >= 0 && (uni != unisonState || ! (layout == unisonChord)))
        {
            allNotesOff(); // also clears the held-key stack
        }
        unisonState = uni;
        unisonChord = layout;
        for (auto& voice : voices) // idle voices adopt it now; a note started next uses it
            voice.setQuality (p.oscQuality);
        volume.setTarget (outputVolume());
        // Aftertouch curve (ADD p.5): a curve change re-shapes a held pressure
        // at once (then glides like any pressure change).
        pressureTarget = responseCurve (pressureRaw, p.aftertouch.curve);
        lfoDepth.setTarget (lfoDepthTarget());
        atEffect.setTarget (atEffectTarget());
        if (! depthPrimed) // first parameters after prepare(): start at the target, no 5 ms fade-in
        {
            // Volume too (#173): otherwise a fresh engine glides from the default
            // while a re-prepared one starts at the previous session's volume.
            volume.snap (outputVolume());
            lfoDepth.snap (lfoDepthTarget());
            atEffect.snap (atEffectTarget());
            panWidth.snap (panTarget());
        }
        depthPrimed = true;
        updateVoiceParams();
    }
    const SynthParams& getParams() const noexcept { return params; }

    /** Performance controllers (OM p.74, #193): received MIDI, not parameters,
        kept like the mod wheel (prepare, CC 121 and All Sound Off leave them;
        RP-015 leaves volume and the sound controllers, INFERRED).

        CC 7 volume, 0..1 (value / 127, linear like Master Volume; INFERRED),
        default 1 (none received: unity). DOCUMENTED that it is combined with
        Master Volume; Nocturne multiplies them (outputVolume). */
    void setMidiVolume (float v) noexcept
    {
        midiVolume = std::isfinite (v) ? clamp (v, 0.0f, 1.0f) : 1.0f;
        volume.setTarget (outputVolume());
    }
    float getMidiVolume() const noexcept { return midiVolume; }
    /** Master Volume x CC 7 volume: the gain at the outputs (here, or the
        plug-in's dsp::MasterVolume). Equals Master Volume until a CC 7 arrives. */
    float outputVolume() const noexcept { return params.masterVolume * midiVolume; }

    /** CC 74 brightness, 0-127, added to the low-pass cutoff (DOCUMENTED,
        OM p.74) in panel units: one unit is a semitone, as the MPE Y axis
        (kYCutoffOctavesPerUnit; INFERRED), 0 (the default) adds nothing. It
        applies to every voice and glides like the cutoff knob; the sum is
        limited as any modulated cutoff, not to the knob's range (INFERRED). */
    void setBrightness (float cc74) noexcept
    {
        brightness = std::isfinite (cc74) ? clamp (cc74, 0.0f, 127.0f) : 0.0f;
        updateVoiceParams();
    }
    float getBrightness() const noexcept { return brightness; }

    /** MPE on/off and its global settings (ADD p.2-4). Switching MPE on or
        off releases the notes and clears the per-channel controllers: notes
        played before the switch were matched by note only (INFERRED). */
    void setMpe (const MpeSettings& s) noexcept
    {
        MpeSettings clean = s;
        clean.noteBendRange = std::isfinite (s.noteBendRange) ? std::clamp (s.noteBendRange, 0.0f, 96.0f) : 48.0f;
        if (clean.on != mpe.on)
        {
            allNotesOff();
            resetAllChannels();
        }
        mpe = clean;
    }
    const MpeSettings& getMpe() const noexcept { return mpe; }

    /** Per-note controllers of MIDI channel ch (1-16), MPE only: the pitch
        wheel (-1..1, x the per-note range), CC 74 (0-127) and channel pressure
        (0..1). Other channels are ignored. A voice plays the controllers of
        the channel its note arrived on, whenever they arrive (before or
        during the note). */
    void setNoteBend (int ch, float wheel) noexcept
    {
        if (validChannel (ch))
            chBend[(size_t) ch] = std::isfinite (wheel) ? clamp (wheel, -1.0f, 1.0f) : 0.0f;
    }
    void setNoteTimbre (int ch, float cc74) noexcept
    {
        if (validChannel (ch))
            chTimbre[(size_t) ch] = std::isfinite (cc74) ? clamp (cc74, 0.0f, 127.0f) : -1.0f;
    }
    void setNotePressure (int ch, float p) noexcept
    {
        if (validChannel (ch))
            chPressure[(size_t) ch] = std::isfinite (p) ? clamp (p, 0.0f, 1.0f) : 0.0f;
    }
    /** Reset All Controllers on a member channel (INFERRED after RP-015 / the
        MPE spec): centre its bend, no CC 74, no pressure. */
    void resetChannel (int ch) noexcept
    {
        if (validChannel (ch))
        {
            chBend[(size_t) ch] = 0.0f;
            chTimbre[(size_t) ch] = -1.0f;
            chPressure[(size_t) ch] = 0.0f;
        }
    }
    void resetAllChannels() noexcept
    {
        for (int ch = 0; ch <= kMaxChannel; ++ch)
            resetChannel (ch);
    }
    /** The expression a voice on channel ch plays (tests and metering). */
    NoteExpression expressionFor (int ch) const noexcept
    {
        NoteExpression e;
        if (! mpe.on || ! validChannel (ch))
            return e;
        e.bendSemis = static_cast<double> (chBend[(size_t) ch]) * mpe.noteBendRange;
        const float y = yAxisUnits (chTimbre[(size_t) ch], mpe.yBipolar);
        using D = MpeSettings::YDest;
        if (mpe.yDest == D::lpf)
            e.cutoffOctaves = y * kYCutoffOctavesPerUnit;
        if (mpe.yDest == D::pw1 || mpe.yDest == D::pwAll)
            e.pw1 = y * kYPwDutyPerUnit;
        if (mpe.yDest == D::pw2 || mpe.yDest == D::pwAll)
            e.pw2 = y * kYPwDutyPerUnit;
        // Per-note pressure (Z): not described in ADD (UNVERIFIED). Nocturne
        // sends it through the aftertouch curve, amount and voice destinations,
        // as channel pressure, to its own voice only (INFERRED).
        const auto& at = params.aftertouch;
        if (at.anyVoiceDest())
            e.pressure = clamp (at.amount, -1.0f, 1.0f) * responseCurve (chPressure[(size_t) ch], at.curve);
        return e;
    }

    /** channel: the MIDI channel (1-16) of an MPE member-channel note, whose
        voice then plays that channel's per-note controllers and is released
        only by a note-off on the same channel; 0 (default) = untagged, as
        without MPE. With MPE off the channel is ignored. */
    void noteOn (int note, float velocity, int channel = 0) noexcept
    {
        channel = mpe.on && validChannel (channel) ? channel : 0; // MPE off: every note untagged, as before
        if (! (velocity > 0.0f))
        {
            noteOff (note, channel);
            return;
        }
        // Global velocity curve (OM p.16), applied once here: everything after
        // (envelopes, filter velocity, the held-key stack) sees the curved value.
        velocity = responseCurve (velocity, params.velocityCurve);
        // Key reset: the LFO cycle restarts unless other notes are held (OM p.35).
        // INFERRED: notes kept by the sustain pedal count as held (gate still on).
        bool anyHeld = false;
        for (auto& voice : voices)
            anyHeld = anyHeld || voice.isGateOn();
        // INFERRED: no key reset while synced, so the LFO stays locked to the clock grid.
        if (! anyHeld && ! params.lfo.sync)
            lfo.reset();
        if (params.unison.on)
        {
            // Key modes (OM p.52): the first key starts the stack; a key added
            // while others are held moves it only if it becomes the priority
            // note, legato or retriggered per the mode. INFERRED (U-UNI-1): a
            // key that does not change the sounding note retriggers nothing,
            // except the sounding key pressed again (a repeated note-on),
            // which the r modes retrigger.
            // MPE: a held key is a note on its channel; the stack plays the
            // expression of the channel of the key it sounds (INFERRED).
            const bool keysHeld = heldCount > 0;
            pushHeld (note, velocity, channel);
            const int target = priorityIndex();
            const auto& t = held[(size_t) target];
            const bool repeat = keysHeld && note == unisonNote && channel == unisonChannel && t.note == note
                                && t.channel == channel;
            if (! keysHeld || t.note != unisonNote || t.channel != unisonChannel
                || (repeat && params.unison.retrigger()))
                startUnison (t.note, t.velocity, anyHeld, ! keysHeld || params.unison.retrigger(), t.channel);
            return;
        }
        const int v = pickVoice (note, channel);
        sustained[(size_t) v] = false;
        // Pan Spread side: each note that starts an idle voice takes the next
        // side in turn (left, right, ...), so a single-note line alternates too.
        // A voice already sounding (retrigger, steal) keeps its side: no jump.
        if (! voices[(size_t) v].isActive())
        {
            panSide[(size_t) v] = nextPanSide;
            nextPanSide = ! nextPanSide;
        }
        // Glide (OM p.49-50): the auto modes glide only when a key is already
        // held; as for the key reset above, a note kept by the sustain pedal
        // counts as held (INFERRED, U-GLD-2).
        const auto& g = params.glide;
        const bool glide = g.on && (! g.legatoOnly() || anyHeld);
        // A sounding voice taken by a different note fades its old note out
        // first (steal fade, NOC-VOICE-004); a same-note retrigger does not.
        voices[(size_t) v].start (note, velocity, ++clock, glide, g, true, true, channel);
    }

    /** Releases the note played on `channel` (see noteOn); a note-off on
        another channel leaves it sounding. */
    void noteOff (int note, int channel = 0) noexcept
    {
        channel = mpe.on && validChannel (channel) ? channel : 0;
        if (params.unison.on)
        {
            // Unison: releasing a key moves the stack to the priority note of
            // the keys still held, if that changed (legato or retriggered per
            // the key mode); the last key up releases the stack (or leaves it
            // to the pedal).
            const int before = heldCount;
            removeHeld (note, channel);
            if (heldCount == before)
                return; // not a held key
            if (heldCount > 0)
            {
                const auto& h = held[(size_t) priorityIndex()];
                if (h.note != unisonNote || h.channel != unisonChannel)
                    startUnison (h.note, h.velocity, true, params.unison.retrigger(), h.channel);
                return;
            }
            unisonNote = -1;
            for (int v = 0; v < kNumVoices; ++v)
            {
                auto& voice = voices[(size_t) v];
                if (voice.isGateOn())
                {
                    if (sustainDown)
                        sustained[(size_t) v] = true;
                    else
                        voice.release();
                }
            }
            return;
        }
        for (int v = 0; v < kNumVoices; ++v)
        {
            auto& voice = voices[(size_t) v];
            if (voice.isGateOn() && voice.getNote() == note && voice.getChannel() == channel)
            {
                if (sustainDown)
                    sustained[(size_t) v] = true;
                else
                    voice.release();
            }
        }
    }

    /** Mod wheel 0..1 adds LFO depth to the selected destinations (OM p.58). */
    void setModWheel (float amount) noexcept
    {
        modWheel = clamp (amount, 0.0f, 1.0f);
        lfoDepth.setTarget (lfoDepthTarget());
    }

    /** Channel pressure 0..1 (OM p.59-61). Its effect on the voices, amount x
        pressure, glides over ~5 ms whether the pressure or the amount moves; with
        LFO Amt as a destination it adds to the LFO depth, which glides the same
        way (a negative amount adds depth of the inverted wave). With pressure
        held, switching on the first voice destination glides the effect in;
        other destination switches take effect at once, as the LFO's do. */
    void setPressure (float p) noexcept
    {
        pressureRaw = std::isfinite (p) ? clamp (p, 0.0f, 1.0f) : 0.0f;
        pressureTarget = responseCurve (pressureRaw, params.aftertouch.curve);
        lfoDepth.setTarget (lfoDepthTarget());
        atEffect.setTarget (atEffectTarget());
    }

    /** Reset All Controllers (CC 121, received per OM p.74; what it resets is
        INFERRED after MIDI RP-015, #173): pressure and mod wheel to 0. Voices
        may be sounding, so their effects glide out over ~5 ms like any pressure
        or wheel change. The plug-in also centres the pitch bend and releases
        the sustain pedal. */
    void resetControllers() noexcept
    {
        modWheel = 0.0f;
        clearPressure();
        lfoDepth.setTarget (lfoDepthTarget());
        atEffect.setTarget (atEffectTarget());
    }

    float getModWheel() const noexcept { return modWheel; }
    float getPressure() const noexcept { return pressureRaw; } // as received, before the curve

    void setSustain (bool down) noexcept
    {
        sustainDown = down;
        if (! down)
            for (int v = 0; v < kNumVoices; ++v)
                if (sustained[(size_t) v])
                {
                    sustained[(size_t) v] = false;
                    voices[(size_t) v].release();
                }
    }

    /** MPE per-channel controllers (INFERRED, after the MPE spec and JUCE's
        MPE classes): a member channel's bend and CC 74 are sticky, they stay
        after its note ends and apply to the channel's next note until a new
        value arrives. All Notes Off clears the per-channel pressure (no key
        is held, so no finger presses one) and keeps bend and CC 74; All
        Sound Off clears all three, as prepare() does (#173).

        Sustain (#200, INFERRED): neither All Notes Off nor All Sound Off
        changes the engine's sustain input. All Notes Off ends the notes the
        pedal holds too: this departs from MIDI 1.0, which leaves them
        sounding until pedal-up (a Nocturne choice, so a host stop leaves no
        drone). Only the pedal state follows the MIDI 1.0 rule that All Notes
        Off does not override the hold pedal: it stays down, so a note played
        while it is still down is held until it comes up. The sustain input
        is the caller's (the plug-in's arpeggiator: pedal or Hold), which
        lifts the pedal on All Sound Off and Reset All Controllers; prepare()
        lifts it here. */
    void allNotesOff() noexcept
    {
        heldCount = 0;
        unisonNote = -1;
        sustained.fill (false);
        for (auto& v : voices)
            if (v.isGateOn())
                v.release();
        chPressure.fill (0.0f);
    }

    void allSoundOff() noexcept
    {
        heldCount = 0;
        unisonNote = -1;
        sustained.fill (false);
        for (auto& v : voices)
            v.reset();
        // No key is held after All Sound Off, so no pressure either (#173,
        // INFERRED). The voices were just silenced, so the aftertouch effects
        // snap to their new targets: nothing sounds to jump, and the next note
        // starts exactly as without pressure. The mod wheel stays.
        clearPressure();
        resetAllChannels(); // and the per-channel (MPE) bend, CC 74 and pressure
        lfoDepth.snap (lfoDepthTarget());
        atEffect.snap (atEffectTarget());
    }

    /** Lowest note whose gate is on (key held, or kept by the sustain pedal),
        -1 when none is held. */
    int lowestHeldNote() const noexcept
    {
        int lowest = -1;
        for (auto& v : voices)
            if (v.isGateOn() && (lowest < 0 || v.getNote() < lowest))
                lowest = v.getNote();
        return lowest;
    }

    int activeVoiceCount() const noexcept
    {
        int c = 0;
        for (auto& v : voices)
            c += v.isActive() ? 1 : 0;
        return c;
    }
    const Voice& getVoice (int i) const noexcept { return voices[(size_t) i]; }
    double getLfoPhase() const noexcept { return lfo.getPhase(); }
    /** Raw LFO output of the last rendered sample (before depth), for tests and metering. */
    float getLfoValue() const noexcept { return lastLfo; }

    /** Musical position (quarter notes) of the next rendered sample and the
        quarter notes per sample (HostClock::ppqAt / ppqPerSample). Call before
        each render while a clock is available; the synced LFO reads it. */
    void setTransport (double ppq, double ppqPerSample) noexcept
    {
        if (std::isfinite (ppq) && std::isfinite (ppqPerSample) && ppqPerSample >= 0.0)
        {
            transportPpq = ppq;
            transportRate = ppqPerSample;
        }
    }

    /** Renders the voices into L and R (overwrites). n <= maxBlockSize is not
        required. With Pan Spread 0, in global Mono (after its 5 ms glide), or
        when right is null or aliases left (one output channel), the voices are
        summed to mono and copied to both. */
    void render (float* left, float* right, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
            left[i] = 0.0f;
        // MPE: each voice reads its channel's row of this table (computed per
        // render call, so a controller applies from the event's sample on).
        // Off: no table, every voice path exactly as without MPE.
        if (mpe.on)
            for (int ch = 0; ch <= kMaxChannel; ++ch)
                exprTable[(size_t) ch] = expressionFor (ch);
        for (auto& v : voices)
            v.setExpressionTable (mpe.on ? exprTable.data() : nullptr);
        // Pan Spread (OM p.59): smoothed width; off (the common case) keeps the
        // mono path below exactly. Gated like the depths, below kDepthOff.
        if (right == nullptr) // one channel: same as right aliasing left
            right = left;
        const bool stereo = right != left;
        panWidth.setTarget (stereo ? panTarget() : 0.0f);
        const bool panLive = stereo && (panWidth.getTarget() > kDepthOff || panWidth.value() > kDepthOff);
        if (panLive)
            for (int i = 0; i < n; ++i)
                right[i] = 0.0f;
        // The LFO always runs, so its phase is continuous. While the depth is
        // exactly 0 for the whole block (the common case), voices render the
        // block in one call, exactly as without an LFO; otherwise they render in
        // 64-sample chunks reading a per-sample LFO array.
        const auto shape = static_cast<Lfo::Shape> (std::clamp (params.lfo.shape, 0, 4));
        const bool bipolar = Lfo::isBipolar (shape);
        const bool synced = params.lfo.sync && params.lfo.syncPeriodPpq > 0.0;
        const bool noise = params.lfo.noise && shape == Lfo::Shape::random && ! synced;
        auto nextLfo = [&] {
            if (noise)
                return lastLfo = lfo.processNoise();
            if (! synced)
                return lastLfo = lfo.process (shape, params.lfo.rateHz);
            const double cycles = transportPpq / params.lfo.syncPeriodPpq;
            const double cycle = std::floor (cycles);
            transportPpq += transportRate;
            return lastLfo = lfo.processSynced (shape, cycles - cycle, cycle);
        };
        // Aftertouch on the voices: smoothed amount x pressure, per sample. Off
        // (the common case) leaves the paths below exactly as without aftertouch;
        // the effect is gated off once it has glided below kDepthOff (the step
        // there is at most 1e-5 of full scale).
        atEffect.setTarget (atEffectTarget());
        const bool atLive = std::abs (atEffect.getTarget()) > kDepthOff || std::abs (atEffect.value()) > kDepthOff;
        if (std::abs (lfoDepth.getTarget()) <= kDepthOff && std::abs (lfoDepth.value()) <= kDepthOff && ! atLive && ! panLive)
        {
            for (int i = 0; i < n; ++i)
            {
                nextLfo();
                lfoDepth.next();
                atEffect.next();
                panWidth.next();
            }
            for (auto& v : voices)
                v.render (voiceParams(), left, n);
        }
        else
        {
            for (int start = 0; start < n; start += kLfoChunk)
            {
                const int len = std::min (kLfoChunk, n - start);
                bool active = false;
                for (int i = 0; i < len; ++i)
                {
                    const float raw = nextLfo();
                    const float dRaw = lfoDepth.next();
                    const float d = std::abs (dRaw) > kDepthOff ? dRaw : 0.0f; // smoother never reaches 0 exactly
                    active = active || d != 0.0f;
                    lfoValue[(size_t) i] = raw * d;
                    const float uni = bipolar ? 0.5f * (raw + 1.0f) : raw;
                    // Negative depth (aftertouch to LFO Amt) is depth of the
                    // inverted wave: unipolar 1 - uni in place of uni.
                    lfoAmp[(size_t) i] = d >= 0.0f ? 1.0f - d * (1.0f - uni) : 1.0f + d * uni;
                    pressureValue[(size_t) i] = atEffect.next();
                    panValue[(size_t) i] = panWidth.next();
                }
                LfoBlock block = active ? LfoBlock { lfoValue.data(), lfoAmp.data() } : LfoBlock {};
                if (atLive)
                    block.pressure = pressureValue.data();
                if (! panLive)
                {
                    for (auto& v : voices)
                        v.render (voiceParams(), left + start, len, block);
                    continue;
                }
                // Each voice into its own chunk, then placed on its side (set at
                // note-on, alternating) by width w. Balance law (INFERRED,
                // U-OUT-1): the far channel is scaled by 1 - w, the near one
                // stays at unity, so a channel's worst-case peak (the sum of
                // the voices' magnitudes) is no higher than the mono sum's.
                for (int v = 0; v < kNumVoices; ++v)
                {
                    auto& voice = voices[(size_t) v];
                    if (! voice.isActive())
                    {
                        voice.render (voiceParams(), voiceOut.data(), len, block); // keeps an idle voice's state as in mono
                        continue;
                    }
                    std::fill (voiceOut.begin(), voiceOut.begin() + len, 0.0f);
                    voice.render (voiceParams(), voiceOut.data(), len, block);
                    const bool toRight = panSide[(size_t) v];
                    float* nearCh = (toRight ? right : left) + start;
                    float* farCh = (toRight ? left : right) + start;
                    for (int i = 0; i < len; ++i)
                    {
                        const float s = voiceOut[(size_t) i];
                        nearCh[i] += s;
                        farCh[i] += (1.0f - panValue[(size_t) i]) * s;
                    }
                }
            }
        }
        if (panLive)
        {
            // (x * bus) * volume, as in the mono path below and as
            // dsp::MasterVolume applies it at the outputs (#150).
            if (applyVolume)
                for (int i = 0; i < n; ++i)
                {
                    const float v = volume.next();
                    left[i] = sanitize (left[i] * kVoiceBusGain * v);
                    right[i] = sanitize (right[i] * kVoiceBusGain * v);
                }
            else
                for (int i = 0; i < n; ++i)
                {
                    left[i] = sanitize (left[i] * kVoiceBusGain);
                    right[i] = sanitize (right[i] * kVoiceBusGain);
                }
            return;
        }
        for (int i = 0; i < n; ++i)
        {
            // (x * bus) * volume: the same rounding whether the volume is applied
            // here or, at the outputs, by dsp::MasterVolume.
            const float s = sanitize (applyVolume ? left[i] * kVoiceBusGain * volume.next() : left[i] * kVoiceBusGain);
            left[i] = s;
            right[i] = s;
        }
    }

private:
    /** Pan width target: Pan Spread, or 0 in global Mono (OM p.17: Mono centres
        the voices). Switching glides over the same 5 ms as the knob. */
    float panTarget() const noexcept { return params.monoOutput ? 0.0f : clamp (params.panSpread, 0.0f, 1.0f); }

    /** Unison: voices 0..n-1 all start the note (n = the Unison voice count,
        OM p.50-53). Each voice keeps its own Slop drift, which detunes the
        stack. In Chord mode with a chord stored (OM p.51-52), voice i plays
        chord note i moved to the key instead, n = the chord size; the key
        modes, velocity and retrigger work as for a stack (INFERRED, U-UNI-2). retrigger restarts the envelopes; otherwise voices whose gate is
        on only change pitch (legato key modes, #34). `legato` tells the auto
        glide modes a key was held.
        Pan Spread: voice v sits on side v % 2 (even left, odd right), so the
        stack is spread evenly whatever the voices played before (INFERRED,
        U-OUT-1, U-UNI-1). */
    void startUnison (int note, float velocity, bool legato, bool retrigger, int channel) noexcept
    {
        unisonNote = note;
        unisonChannel = channel;
        const auto& u = params.unison;
        const bool chord = u.playsChord();
        const int n = chord ? std::clamp (u.chordMemory.size, 1, kNumVoices) : std::clamp (u.voices, 1, kNumVoices);
        const auto& g = params.glide;
        const bool glide = g.on && (! g.legatoOnly() || legato);
        ++clock;
        for (int v = 0; v < n; ++v)
        {
            sustained[(size_t) v] = false;
            panSide[(size_t) v] = (v % 2) != 0;
            voices[(size_t) v].start (chord ? u.chordMemory.noteFor (v, note) : note, velocity, clock, glide, g, retrigger,
                                      false, channel);
        }
    }

    /** Index in `held` of the key the stack plays: lowest, highest or newest
        held key, per the key mode (heldCount > 0). */
    int priorityIndex() const noexcept
    {
        const int prio = params.unison.priority();
        if (prio == 2)
            return heldCount - 1;
        int best = 0;
        for (int i = 1; i < heldCount; ++i)
            if (prio == 0 ? held[(size_t) i].note < held[(size_t) best].note
                          : held[(size_t) i].note > held[(size_t) best].note)
                best = i;
        return best;
    }

    // Keys held down in unison, oldest first. A full stack drops its oldest
    // key that is not sounding (in LO / Hi the oldest key may be the one heard).
    void pushHeld (int note, float velocity, int channel) noexcept
    {
        removeHeld (note, channel);
        if (heldCount == kMaxHeld)
        {
            int drop = 0;
            while (drop < kMaxHeld - 1 && held[(size_t) drop].note == unisonNote && held[(size_t) drop].channel == unisonChannel)
                ++drop;
            for (int i = drop + 1; i < kMaxHeld; ++i)
                held[(size_t) i - 1] = held[(size_t) i];
            --heldCount;
        }
        held[(size_t) heldCount++] = { note, velocity, channel };
    }

    void removeHeld (int note, int channel) noexcept
    {
        int out = 0;
        for (int i = 0; i < heldCount; ++i)
            if (held[(size_t) i].note != note || held[(size_t) i].channel != channel)
                held[(size_t) out++] = held[(size_t) i];
        heldCount = out;
    }

    /** Voice allocation (baseline NOC-DSP-VOICE-001):
        1. a voice already playing this note on this channel (same-note
           retrigger; MPE: the same note on another channel takes another voice),
        2. a free voice,
        3. the oldest released voice,
        4. the oldest held voice.
        Envelopes restart from their current level, so stealing does not click. */
    int pickVoice (int note, int channel) const noexcept
    {
        for (int v = 0; v < kNumVoices; ++v)
            if (voices[(size_t) v].isActive() && voices[(size_t) v].getNote() == note
                && voices[(size_t) v].getChannel() == channel)
                return v;
        for (int v = 0; v < kNumVoices; ++v)
            if (! voices[(size_t) v].isActive())
                return v;
        int best = -1;
        for (int v = 0; v < kNumVoices; ++v)
            if (! voices[(size_t) v].isGateOn()
                && (best < 0 || voices[(size_t) v].getStartTime() < voices[(size_t) best].getStartTime()))
                best = v;
        if (best >= 0)
            return best;
        best = 0;
        for (int v = 1; v < kNumVoices; ++v)
            if (voices[(size_t) v].getStartTime() < voices[(size_t) best].getStartTime())
                best = v;
        return best;
    }

    /** Initial Amount + mod wheel (0..1), plus amount x pressure when LFO Amt is
        an aftertouch destination; the sum is clamped to -1..1 (law INFERRED, U-LFO-3). */
    float lfoDepthTarget() const noexcept
    {
        const float base = clamp (params.lfo.initialAmount + modWheel, 0.0f, 1.0f);
        const auto& at = params.aftertouch;
        if (! at.toLfoAmt)
            return base;
        return clamp (base + clamp (at.amount, -1.0f, 1.0f) * pressureTarget, -1.0f, 1.0f);
    }

    static constexpr int kLfoChunk = 64;
    static constexpr float kDepthOff = 1.0e-5f;
    double sampleRate = 48000.0;
    int maxBlock = 512;
    Lfo lfo;
    Smoother lfoDepth;
    double transportPpq = 0.0, transportRate = 0.0;
    float lastLfo = 0.0f;
    float modWheel = 0.0f;
    float midiVolume = 1.0f; // CC 7, 0..1
    float brightness = 0.0f; // CC 74, 0-127
    SynthParams brightParams; // params with the brightness in the cutoff (brightness > 0 only)
    /** What the voices play: params, or with CC 74 brightness added to the cutoff. */
    const SynthParams& voiceParams() const noexcept { return brightness > 0.0f ? brightParams : params; }
    void updateVoiceParams() noexcept
    {
        if (! (brightness > 0.0f))
            return;
        brightParams = params;
        brightParams.lpfCutoffHz = params.lpfCutoffHz * std::exp2 (brightness * kYCutoffOctavesPerUnit);
    }
    bool depthPrimed = false;
    /** Aftertouch effect on the voices: amount x pressure, 0 with no voice destination. */
    float atEffectTarget() const noexcept
    {
        const auto& at = params.aftertouch;
        return at.anyVoiceDest() ? clamp (at.amount, -1.0f, 1.0f) * pressureTarget : 0.0f;
    }

    std::array<float, kLfoChunk> lfoValue {}, lfoAmp {}, pressureValue {}, panValue {}, voiceOut {};
    Smoother panWidth;
    std::array<bool, kNumVoices> panSide {}; // false = left
    bool nextPanSide = false;
    Smoother atEffect;
    float pressureRaw = 0.0f;    // channel pressure as received, 0..1
    float pressureTarget = 0.0f; // through the aftertouch curve
    void clearPressure() noexcept { pressureRaw = pressureTarget = 0.0f; }
    std::array<Voice, kNumVoices> voices;
    std::array<bool, kNumVoices> sustained {};
    SynthParams params;
    Smoother volume;
    bool applyVolume = true;
    uint64_t clock = 0;
    bool sustainDown = false;
    struct HeldKey
    {
        int note = 0;
        float velocity = 0.0f;
        int channel = 0; // MPE member channel, 0 = untagged
    };
    static constexpr int kMaxHeld = 16;
    std::array<HeldKey, kMaxHeld> held {};
    int heldCount = 0;
    int unisonNote = -1; // the note the unison stack plays, -1 when released
    int unisonChannel = 0; // and its channel (MPE)
    static bool validChannel (int ch) noexcept { return ch >= 0 && ch <= kMaxChannel; }
    MpeSettings mpe;
    std::array<float, kMaxChannel + 1> chBend {};     // per-channel pitch wheel, -1..1
    std::array<float, kMaxChannel + 1> chTimbre = [] {  // per-channel CC 74, 0..127; -1 = none received
        std::array<float, kMaxChannel + 1> a {};
        a.fill (-1.0f);
        return a;
    }();
    std::array<float, kMaxChannel + 1> chPressure {}; // per-channel pressure, 0..1
    std::array<NoteExpression, kMaxChannel + 1> exprTable {};
    static_assert (kMaxChannel + 1 == Voice::kExpressionChannels);
    static constexpr int kChordState = 100;
    int unisonState = -1; // 0 = off, voice count, kChordState (a chord); -1 before the first setParams
    Chord unisonChord;    // the chord the stack plays (empty when not in Chord mode)
};
} // namespace nocturne::dsp
