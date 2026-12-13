// Nocturne voice — one fully independent analog-style voice.
// Every voice owns its oscillator phases, filter states, envelopes, noise
// generator and parameter smoothers; nothing is shared between voices.
#pragma once

#include <array>
#include <cmath>
#include <initializer_list>

#include "../core/DspMath.h"
#include "../envelopes/AdsrEnvelope.h"
#include "../filters/LadderLowpass.h" // SvfHighpass
#include "../mixer/MixerStage.h"
#include "../filters/LpfModels.h"
#include "../oscillators/VcoOscillator.h"
#include "../vintage/SlopDrift.h"
#include "../vintage/VintageSpread.h"
#include "SynthParams.h"

namespace nocturne::dsp
{
/** Per-sample global LFO output for one render chunk (engine-owned arrays). */
struct LfoBlock
{
    const float* value = nullptr;   // shape value x depth (bipolar -1..1 or unipolar 0..1)
    const float* ampGain = nullptr; // LFO gain on the VCA, in 0..1
    const float* pressure = nullptr; // aftertouch amount x smoothed pressure, -1..1 (NOC-MOD-EXP-001)
};

/** Per-note expression of one voice (MPE, NOC-MIDI-002, ADD p.2-4): the
    engine fills it from the MIDI channel the voice's note arrived on, before
    each render. All zero = no expression. */
struct NoteExpression
{
    double bendSemis = 0.0;       // per-note pitch bend, semitones (ADD p.3)
    float cutoffOctaves = 0.0f;   // Y axis (CC 74) to the LPF cutoff (ADD p.4)
    float pw1 = 0.0f, pw2 = 0.0f; // Y axis to pulse width 1 / 2, duty-cycle offset (ADD p.4)
    float pressure = 0.0f;        // per-note pressure: aftertouch amount x curved pressure, -1..1 (INFERRED)
};

class Voice
{
public:
    const VintageSpread& getVintageSpread() const noexcept { return vintageSpread; }

    static constexpr float kEnvOctaves = 7.0f;      // full-scale filter envelope range
    static constexpr double kSmoothSeconds = 0.005; // de-zipper time (NOC-DSP-SMOOTH-001)
    static constexpr float kSlopOff = 1.0e-4f;      // smoothed slop below this counts as 0

    // Poly Mod full-scale depths (INFERRED, not documented; calibrate in M10).
    static constexpr double kPolyModFreqOctaves = 4.0;   // Freq 1: +-4 octaves, exponential
    static constexpr float kPolyModShapeUnits = 1.0f;    // Shape 1: +-full shape range
    static constexpr float kPolyModPwUnits = 0.45f;      // PW 1: +-0.45 duty cycle
    static constexpr double kPolyModFilterOctaves = 7.0; // LPF / HPF cutoff: +-7 octaves

    // Osc 2 Low Freq / Keyboard off (OM p.19). Both values INFERRED (UNVERIFIED):
    // Low Freq = 7 octaves down (A3 -> 1.72 Hz); Keyboard off = C4 as base note,
    // with pitch bend still applied.
    static constexpr double kOsc2LowFreqRatio = 1.0 / 128.0;
    static constexpr double kOsc2KeyOffNote = 60.0;

    // LFO full-depth ranges (INFERRED, not documented; calibrate in M10).
    static constexpr double kLfoFreqOctaves = 1.0;   // Freq 1 / Freq 2: +-1 octave
    static constexpr float kLfoPwUnits = 0.45f;      // PW 1+2: +-0.45 duty cycle
    static constexpr double kLfoFilterOctaves = 4.0; // LPF / HPF cutoff: +-4 octaves

    // Aftertouch full-scale ranges (INFERRED, U-AT-1; calibrate in M10): as the LFO's.
    static constexpr double kAtFreqOctaves = 1.0;   // Freq 1 / Freq 2: +-1 octave
    static constexpr double kAtFilterOctaves = 4.0; // LPF / HPF cutoff: +-4 octaves
    // MPE Y axis to pulse width (ADD p.4): stays within the knob's duty range
    // (hw::pulseWidth, 0.05-0.95; INFERRED).
    static constexpr float kPwKnobMin = 0.05f, kPwKnobMax = 0.95f;
    // Amp: amount x pressure adds to Amp Env Amount, clamped to 0..1, so at a
    // full Env Amount positive pressure has no effect (DOCUMENTED, OM p.61;
    // the additive law is INFERRED).

    /** Series order of the two filters (NOC-DSP-HPF-002, U-FLT-5). The
        hardware order is UNVERIFIED; the default is hypothesis H1, HPF -> LPF
        (docs/specs/SIGNAL_FLOW.md). An internal switch, not a panel control. */
    enum class FilterOrder { hpfThenLpf, lpfThenHpf };
    static constexpr FilterOrder kDefaultFilterOrder = FilterOrder::hpfThenLpf;

    /** Like the quality, the order reaches a voice only while it is idle: set
        during a note it waits for the voice to go idle or for the next note
        from idle (switching resets the HPF and re-primes the control delays,
        which would silence a sounding note for 47 samples). */
    void setFilterOrder (FilterOrder o) noexcept
    {
        requestedOrder = o;
        if (! isActive())
            applyFilterOrder();
    }
    /** The order in use (a request made during a note shows after it). */
    FilterOrder getFilterOrder() const noexcept { return filterOrder; }

    void prepare (double sr, uint32_t seed) noexcept
    {
        sampleRate = sr;
        oscFactor = oscFactorFor (requestedQuality, sr);
        osc1.prepare (sr * oscFactor);
        osc2.prepare (sr * oscFactor);
        sub.reset();
        lpf.prepare (sr);
        // Control delays follow the LPF's latency at this rate (47 at 2x, 0 at 1x).
        lpfDelay = lpf.latency();
        fadeTotal = std::max (1, static_cast<int> (std::lround (kStealFadeSeconds * sr)));
        lpCtl.setLength ((lpfDelay - 1) / 2 > 0 ? (lpfDelay - 1) / 2 : 0);
        gainCtl.setLength (lpfDelay);
        tailSamples = 0;
        configureFilterOrder(); // the HPF's rate and control delay
        filterEnv.prepare (sr);
        ampEnv.prepare (sr);
        noise.seed (seed);
        drift1.prepare (sr, seed * 747796405u + 11u); // independent drift per oscillator
        drift2.prepare (sr, seed * 2891336453u + 17u);
        vintageSpread.draw (seed * 1103515245u + 23u); // fixed per voice (component tolerances)
        // Free-running VCOs: start each voice at a different, deterministic phase.
        Random r (seed * 2654435761u + 1u);
        osc1.setPhase (0.5 + 0.5 * r.nextBipolar());
        osc2.setPhase (0.5 + 0.5 * r.nextBipolar());
        for (auto& s : smooth)
            s.reset (sr, kSmoothSeconds / 4.6, 0.0f); // reset() takes a time constant
        for (auto* s : { &exprCutoff, &exprPw1, &exprPw2, &exprPressure })
            s->reset (sr, kSmoothSeconds / 4.6, 0.0f);
        smoothersPrimed = false;
        reset();
    }

    void reset() noexcept
    {
        lpf.reset();
        controlsPrimed = false;
        tailSamples = 0;
        hpf.reset();
        filterEnv.reset();
        ampEnv.reset();
        note = -1; // no earlier pitch: the next note does not glide
        channel = fadeChannel = 0;
        exprFresh = true;
        gate = false;
        glideOffset = 0.0;
        glideStep = 0.0;
        stealPending = false;
        pendingRelease = false;
        fadeLeft = 0;
    }

    /** Steal fade (NOC-VOICE-004): length of the old note's fade-out when the
        engine gives a sounding voice to a different note. */
    static constexpr double kStealFadeSeconds = 0.003;

    /** glide: slide from this voice's last pitch (if it has one) to the new
        note, per `g` (the engine decides whether glide applies to this note).
        retrigger = false on a voice whose gate is on: legato, only the pitch
        moves; the envelopes and the velocity carry on (unison key modes). */
    void start (int midiNote, float vel, uint64_t timestamp, bool glide = false,
                const SynthParams::Glide& g = {}, bool retrigger = true, bool steal = false,
                int midiChannel = 0) noexcept
    {
        // Steal fade: a sounding voice given to a different note first fades the
        // old note out over kStealFadeSeconds (raised cosine, on the VCA gain
        // before its filter-latency delay, so the fade stays aligned with the
        // audio); the new note then starts from silence, its amp envelope from
        // zero and its velocity applied at that moment. The voice reports the
        // new note and gate at once, so the engine's note-off finds it.
        // Any start during a fade replaces the pending one: the fade always
        // finishes, so the old note never jumps back to full gain.
        if (stealPending || (steal && retrigger && sounding() && note != midiNote))
        {
            if (! stealPending)
            {
                fadeNote = note;
                fadeChannel = channel; // the old note keeps its own expression while it fades
                fadeLeft = fadeTotal;
            }
            stealPending = true;
            pendingRelease = false;
            pending = { vel, glide, g };
            note = midiNote;
            channel = midiChannel;
            gate = true;
            startedAt = timestamp;
            return;
        }
        startNow (midiNote, vel, timestamp, glide, g, retrigger, midiChannel);
    }

    void startNow (int midiNote, float vel, uint64_t timestamp, bool glide,
                   const SynthParams::Glide& g, bool retrigger, int midiChannel = 0) noexcept
    {
        channel = midiChannel;
        // Pitch the voice is at now (its note plus any glide still in progress).
        const double from = static_cast<double> (note) + glideOffset;
        glideOffset = 0.0;
        glideStep = 0.0;
        if (glide && note >= 0 && g.seconds > 0.0f && from != midiNote)
        {
            glideOffset = from - midiNote;
            const double samples = static_cast<double> (g.seconds) * sampleRate;
            // FR: a fixed rate (seconds per octave), so wider intervals take
            // longer; FT: every glide takes the same time.
            glideStep = g.fixedTime() ? std::abs (glideOffset) / samples : 12.0 / samples;
        }
        if (! retrigger && gate)
        {
            note = midiNote;
            startedAt = timestamp;
            return;
        }
        if (! isActive())
        {
            applyQuality(); // a quality change reaches a voice only while it is idle
            applyFilterOrder(); // so does an order change
            // An idle voice still holds the LPF resampler's history of its
            // last note (the amp envelope comes after the filter): clear it so
            // the new note does not start with ~1 ms of the old one. A steal of
            // an active voice keeps it: that audio is continuous.
            lpf.reset();
            band4.reset();
            stepTail.fill (0.0f);
            controlsPrimed = false;
            exprFresh = true; // a note from silence starts at its channel's expression, no glide in
        }
        note = midiNote;
        velocity = clamp (vel, 0.0f, 1.0f);
        velocityChanged = true;
        gate = true;
        startedAt = timestamp;
        filterEnv.noteOn();
        ampEnv.noteOn();
    }

    void release() noexcept
    {
        if (stealPending) // the new note starts after the fade, then releases
        {
            pendingRelease = true;
            gate = false;
            return;
        }
        gate = false;
        filterEnv.noteOff();
        ampEnv.noteOff();
    }

    /** Active while the amp envelope runs and for the LPF latency after it
        ends: the delayed VCA gain still holds the end of the release. */
    bool isActive() const noexcept { return stealPending || sounding(); }
    bool isGateOn() const noexcept { return gate; }
    int getNote() const noexcept { return note; }
    /** MIDI channel the note arrived on (MPE, NOC-MIDI-002); 0 = untagged (MPE
        off, the master channel, the arpeggiator and sequencer). Note-offs match it. */
    int getChannel() const noexcept { return channel; }
    /** Channel whose expression the voice plays now: while a steal fades the
        old note, the old note's channel. */
    int getExpressionChannel() const noexcept { return stealPending ? fadeChannel : channel; }
    /** Per-note expression (MPE): `table` has kExpressionChannels entries, one
        per MIDI channel (index 0 = untagged, all zero); each render reads the
        entry of getExpressionChannel(). nullptr (MPE off) leaves every path
        exactly as without MPE. The table must outlive the renders (the
        engine owns it). Bend applies per block (as the global pitch wheel);
        the Y axis and pressure glide over 5 ms, except that a note starting
        from silence takes them at once. */
    static constexpr int kExpressionChannels = 17;
    void setExpressionTable (const NoteExpression* table) noexcept { exprTable = table; }
    uint64_t getStartTime() const noexcept { return startedAt; }
    /** Semitones from the note to the pitch the voice plays now (glide), for tests and metering. */
    double getGlideOffset() const noexcept { return glideOffset; }
    float getAmpLevel() const noexcept { return ampEnv.getLevel(); }
    float getFilterEnvLevel() const noexcept { return filterEnv.getLevel(); }

    /** Adds this voice's output into out[0..n). */
    void render (const SynthParams& p, float* out, int n, const LfoBlock& lfo = {}) noexcept
    {
        if (stealPending && (fadeLeft == 0 || ! sounding()))
            commitSteal();
        if (stealPending && fadeLeft < n)
        {
            // The fade ends inside this block: the old note to its end, then the new one.
            const int k = fadeLeft;
            renderBlock (p, out, k, lfo);
            commitSteal();
            auto at = [k] (const float* x) { return x != nullptr ? x + k : nullptr; };
            renderBlock (p, out + k, n - k, LfoBlock { at (lfo.value), at (lfo.ampGain), at (lfo.pressure) });
            return;
        }
        renderBlock (p, out, n, lfo);
        if (stealPending && fadeLeft == 0) // the fade ended with the block
            commitSteal();
    }

    /** True while a stolen voice fades its old note out (tests and metering). */
    bool isStealFading() const noexcept { return stealPending; }
    /** The old note's audio is still running (amp envelope or the filter-delay tail). */
    bool sounding() const noexcept { return ampEnv.isActive() || tailSamples > 0; }

private:
    void commitSteal() noexcept
    {
        stealPending = false;
        fadeLeft = 0;
        const int target = note;
        note = fadeNote; // glide (if any) starts from the pitch that was heard
        const bool rel = pendingRelease;
        pendingRelease = false;
        ampEnv.reset(); // faded to silence: the new note's VCA starts from zero
        exprFresh = true;
        startNow (target, pending.velocity, startedAt, pending.glide, pending.g, true, channel);
        if (rel)
            release();
    }

    void renderBlock (const SynthParams& p, float* out, int n, const LfoBlock& lfo) noexcept
    {
        setSmootherTargets (p);
        setExpressionTargets();
        requestedQuality = p.oscQuality;
        if (! isActive())
        {
            applyQuality();
            applyFilterOrder();
            for (auto& s : smooth)
                s.snap (s.getTarget());
            return;
        }

        // Vintage: per-voice envelope time spread (block rate; times are not smoothed).
        // Envelope times are set once per block from the knob target; pitch,
        // cutoff and gain below use the per-sample smoothed value. They differ
        // only for the ~5 ms after a Slop move, which is inaudible.
        const float vSlopBlock = p.vintage && p.slop > kSlopOff ? clamp (p.slop, 0.0f, 1.0f) : 0.0f;
        if (vSlopBlock > 0.0f)
        {
            auto scaled = [&] (AdsrEnvelope::Params e, VintageSpread::Index a, VintageSpread::Index d,
                               VintageSpread::Index r) {
                e.attack = static_cast<float> (e.attack * vintageSpread.timeScale (a, vSlopBlock));
                e.decay = static_cast<float> (e.decay * vintageSpread.timeScale (d, vSlopBlock));
                e.release = static_cast<float> (e.release * vintageSpread.timeScale (r, vSlopBlock));
                return e;
            };
            filterEnv.setParams (scaled (p.filterEnv, VintageSpread::kFA, VintageSpread::kFD, VintageSpread::kFR));
            ampEnv.setParams (scaled (p.ampEnv, VintageSpread::kAA, VintageSpread::kAD, VintageSpread::kAR));
        }
        else
        {
            filterEnv.setParams (p.filterEnv);
            ampEnv.setParams (p.ampEnv);
        }

        // While a steal fades, the old note keeps its pitch and key tracking.
        const int heard = stealPending ? fadeNote : note;
        // MPE per-note bend (ADD p.3) adds to the global wheel; it bends the
        // whole voice, Osc 2 with Keyboard off too (INFERRED, as the wheel).
        const double noteBend = exprActive ? expr.bendSemis : 0.0;
        const double baseNote = static_cast<double> (heard) + p.pitchBendSemis + noteBend;
        const double f1Base = midiToHz (baseNote + p.osc1.semitones + p.osc1.fineCents * 0.01);
        // Osc 2 Keyboard off: ignores the played note, sits at kOsc2KeyOffNote
        // (+ bend, still modulatable). Low Freq: scaled by kOsc2LowFreqRatio (1/128).
        const double osc2Note = (p.osc2Keyboard ? baseNote : kOsc2KeyOffNote + p.pitchBendSemis + noteBend)
                                + p.osc2.semitones + p.osc2.fineCents * 0.01;
        const double f2Base = midiToHz (osc2Note) * (p.osc2LowFreq ? kOsc2LowFreqRatio : 1.0);
        // Rate and mode are read at note-on; turning glide off, or the rate to
        // 0, ends a glide in progress here (at the next block).
        if (glideOffset != 0.0 && (! p.glide.on || p.glide.seconds <= 0.0f))
        {
            glideOffset = 0.0;
            glideStep = 0.0;
        }
        const double keyOct = (heard - 60) / 12.0 * p.lpfKeyTrack;
        const double hpKeyOct = (heard - 60) / 12.0 * p.hpfKeyTrack; // HPF key amount (OM p.23), as the LPF's

        for (int i = 0; i < n; ++i)
        {
            const float fe = filterEnv.process();
            const float ae = ampEnv.process();
            if (ampEnv.isActive())
                tailSamples = lpfDelay; // play out the delayed gain after the release ends
            else if (tailSamples > 0)
                --tailSamples;
            const float lvl1 = smooth[kLevel1].next(), lvl2 = smooth[kLevel2].next();
            const float sh1 = smooth[kShape1].next(), sh2 = smooth[kShape2].next();
            float pw1 = smooth[kPw1].next(), pw2 = smooth[kPw2].next();
            const float subLvl = smooth[kSub].next(), noiseLvl = smooth[kNoise].next();
            const float cutLog2 = smooth[kCutoffLog2].next();
            const float res = smooth[kRes].next();
            const float hpLog2 = smooth[kHpfLog2].next(), hpRes = smooth[kHpfRes].next();
            const float envAmt = smooth[kEnvAmt].next();
            const float ampAmt = smooth[kAmpAmt].next(), ampVel = smooth[kAmpVel].next();
            const float lpfVel = smooth[kLpfVel].next(); // LPF Velocity scales only the env amount (OM p.23)
            const float hpEnvAmt = smooth[kHpfEnvAmt].next(), hpfVel = smooth[kHpfVel].next(); // the same for the HPF
            const float pmEnv = smooth[kPmEnv].next(), pmOsc2 = smooth[kPmOsc2].next();

            // Slop: slow per-oscillator drift. Always advanced (keeps the process
            // stationary); slop = 0 yields exactly 0 cents, i.e. bit-identical pitch.
            // The exponential smoother only approaches 0 asymptotically, so a
            // knob turned back to 0 is treated as off below kSlopOff (1e-4 ->
            // at most 2.5e-7 cents RMS, inaudible), restoring the exact path.
            const float lfoV = lfo.value != nullptr ? lfo.value[i] : 0.0f;
            const auto& lr = p.lfo;

            const float slopRaw = smooth[kSlop].next();
            const float slop = slopRaw > kSlopOff ? slopRaw : 0.0f;
            const float vSlop = p.vintage ? slop : 0.0f; // Vintage spread follows the same knob
            const double c1 = drift1.next (slop) + vintageSpread.pitchCents (VintageSpread::kOsc1, vSlop);
            const double c2 = drift2.next (slop) + vintageSpread.pitchCents (VintageSpread::kOsc2, vSlop);
            double f1B = f1Base, f2B = f2Base;
            if (glideOffset != 0.0) // glide: linear in pitch toward the note (Osc 2 only when it follows the keyboard)
            {
                const double r = std::exp2 (glideOffset / 12.0);
                f1B *= r;
                if (p.osc2Keyboard)
                    f2B *= r;
                glideOffset = glideOffset > 0.0 ? std::max (0.0, glideOffset - glideStep)
                                                : std::min (0.0, glideOffset + glideStep);
            }
            double f1 = slop > 0.0f ? f1B * std::exp2 (c1 / 1200.0) : f1B;
            double f2 = slop > 0.0f ? f2B * std::exp2 (c2 / 1200.0) : f2B;
            // MPE (ADD p.4): the Y axis moves the pulse width like the knob,
            // within the knob's range (INFERRED); the LFO and Poly Mod add on
            // top. Per-note pressure adds to the channel pressure's effect.
            float notePressure = 0.0f, yCutoff = 0.0f;
            if (exprActive)
            {
                const float y1 = exprPw1.next(), y2 = exprPw2.next();
                yCutoff = exprCutoff.next();
                notePressure = exprPressure.next();
                if (y1 != 0.0f)
                    pw1 = clamp (pw1 + y1, kPwKnobMin, kPwKnobMax);
                if (y2 != 0.0f)
                    pw2 = clamp (pw2 + y2, kPwKnobMin, kPwKnobMax);
            }
            float pw1L = pw1, pw2L = pw2;
            const bool atOn = lfo.pressure != nullptr || exprActive;
            const float atV = (lfo.pressure != nullptr ? lfo.pressure[i] : 0.0f) + notePressure;
            const auto& at = p.aftertouch;
            if (atOn)
            {
                if (at.toFreq1) f1 *= std::exp2 (kAtFreqOctaves * atV);
                if (at.toFreq2) f2 *= std::exp2 (kAtFreqOctaves * atV);
            }
            if (lfo.value != nullptr)
            {
                if (lr.toFreq1) f1 *= std::exp2 (kLfoFreqOctaves * lfoV);
                if (lr.toFreq2) f2 *= std::exp2 (kLfoFreqOctaves * lfoV);
                if (lr.toPw12)
                {
                    pw1L = clamp (pw1 + kLfoPwUnits * lfoV, 0.02f, 0.98f);
                    pw2L = clamp (pw2 + kLfoPwUnits * lfoV, 0.02f, 0.98f);
                }
            }

            // Oscillator section: oscFactor steps per sample at the oscillator
            // rate (NOC-DSP-OSC-006 part 3). Controls stay at the base rate;
            // noise is drawn once per sample and held (same values in every mode).
            const float nzRaw = noiseLvl > 0.0f ? noise.nextBipolar() : 0.0f; // scaled in the sum, as before (same rounding)
            const double oscRate = sampleRate * oscFactor;
            std::array<float, kMaxOscFactor> mixHi {};
            float pmSum = 0.0f;
            for (int q = 0; q < oscFactor; ++q)
            {
                // Master first: its output is a Poly Mod source and its wrap can
                // reset the slave on the next step.
                const float o2 = osc2.process (f2, sh2, pw2L);

                // Poly Mod: per-voice, per oscillator step (audio-rate).
                const float pm = pmEnv * fe + pmOsc2 * o2;
                const auto& route = p.polyMod;
                const double f1Mod = route.toFreq1 ? f1 * std::exp2 (kPolyModFreqOctaves * pm) : f1;
                const float sh1Mod = route.toShape1 ? clamp (sh1 + kPolyModShapeUnits * pm, 0.0f, 1.0f) : sh1;
                const float pw1Mod = route.toPw1 ? clamp (pw1L + kPolyModPwUnits * pm, 0.02f, 0.98f) : pw1L;

                const float o1 = osc1.process (f1Mod, sh1Mod, pw1Mod, pendingSync);
                pendingSync = p.osc1Sync ? osc2.getWrapFraction() : -1.0;

                const double dt1 = clamp (f1Mod / oscRate, 0.0, 0.49);
                double ph1 = osc1.getPhase() - dt1; // phase used for this sample
                ph1 -= std::floor (ph1);
                const float s = sub.process (ph1, dt1, osc1.getWrapFraction(), osc1.getLastSyncFraction(),
                                             osc1.getLastSyncPhaseBefore());

                float m = lvl1 * o1 + lvl2 * o2 + subLvl * s;
                if (noiseLvl > 0.0f)
                    m += noiseLvl * nzRaw;
                mixHi[(size_t) q] = m * 0.5f; // mixer gain (see below)
                pmSum += pm;
            }
            // The oscillators' output is one step late (two-sided BLEP); at N steps
            // per sample that is 1/N sample. Delay by N - 1 more steps, so every
            // mode is exactly one base sample late, as in Eco.
            if (oscFactor > 1)
                alignSteps (mixHi);
            // Poly Mod to the filters at the base rate: the mean over the steps
            // (exactly the one value in Eco).
            const float pmBase = oscFactor == 1 ? pmSum : pmSum / (float) oscFactor;
            const auto& route = p.polyMod;
            const double lpfPm = route.toLpf ? kPolyModFilterOctaves * pmBase : 0.0;
            const double hpfPm = route.toHpf ? kPolyModFilterOctaves * pmBase : 0.0;

            // Mixer gain: 0.5 keeps one source at full level (peak 0.5) below the
            // summing stage's knee; the stage itself (mixer::shape, applied in the
            // LPF's oversampled path) overdrives when several sources are up
            // (NOC-DSP-MIX-001, docs/architecture/MIXER_MODEL.md). Applied per step above.
            const float mix = mixHi[0];

            const double cutOct = keyOct + envAmt * lpfVel * kEnvOctaves * fe + lpfPm
                                  + (vSlop > 0.0f ? vintageSpread.cutoffOctaves (vSlop) : 0.0)
                                  + (lfo.value != nullptr && lr.toLpf ? kLfoFilterOctaves * lfoV : 0.0)
                                  + (atOn && at.toLpf ? kAtFilterOctaves * atV : 0.0)
                                  + static_cast<double> (yCutoff);
            const double lpLog2 = static_cast<double> (cutLog2) + cutOct;
            const double hpfLfo = (lfo.value != nullptr && lr.toHpf ? kLfoFilterOctaves * lfoV : 0.0)
                                  + (atOn && at.toHpf ? kAtFilterOctaves * atV : 0.0);
            // The HPF follows the same filter envelope with its own bipolar amount
            // (OM p.23-24); range and curve as the LPF's (INFERRED).
            const double hpLog2Mod = static_cast<double> (hpLog2) + hpKeyOct + hpEnvAmt * hpfVel * kEnvOctaves * fe
                                     + hpfPm + hpfLfo;
            const float ampAmtAt = atOn && at.toAmp ? clamp (ampAmt + atV, 0.0f, 1.0f) : ampAmt;
            float gain = ae * ampAmtAt * ampVel; // VCA: amp env x Amp Env Amount (+ aftertouch) x velocity (if on)
            if (lfo.ampGain != nullptr && lr.toAmp)
                gain *= lfo.ampGain[i];
            if (vSlop > 0.0f)
            {
                if (vSlop != cachedGainSlop) // pow() only while the knob is moving
                {
                    cachedGainSlop = vSlop;
                    cachedGain = static_cast<float> (vintageSpread.ampGain (vSlop));
                }
                gain *= cachedGain;
            }
            if (stealPending && fadeLeft > 0) // steal fade: raised cosine to 0 over fadeTotal samples
            {
                --fadeLeft;
                gain *= static_cast<float> (0.5 - 0.5 * std::cos (kPi * fadeLeft / fadeTotal));
            }

            // At 2x the LPF's half-band delays its audio: the core sees the input
            // (lpfDelay - 1) / 2 + 0.5 base samples late and its output is
            // lpfDelay late. At 1x (from 176.4 kHz) both are 0.
            // Delay the controls to match, so modulation, the HPF and the VCA
            // act on the audio they were computed for (NOC-DSP-LPF-002 part 2b).
            if (! controlsPrimed)
            {
                lpCtl.fill ({ lpLog2, res });
                lpCtlPrev = { lpLog2, res };
                hpCtl.fill ({ hpLog2Mod, hpRes });
                hpCtlPrev = { hpLog2Mod, hpRes };
                gainCtl.fill (0.0f); // silence before the note
                controlsPrimed = true;
            }
            LpControl lpNow { lpLog2, res };
            if (lpfDelay > 0)
            {
                const LpControl lp23 = lpCtl.push ({ lpLog2, res });
                // 23.5 samples. Tests resolve the alignment to about a sample (half
                // a sample is ~1.7 deg at 440 Hz), so 23 vs 23.5 is not pinned.
                lpNow = { 0.5 * (lp23.log2Hz + lpCtlPrev.log2Hz), 0.5f * (lp23.res + lpCtlPrev.res) };
                lpCtlPrev = lp23;
            }
            HpControl hpNow = hpCtl.push ({ hpLog2Mod, hpRes });
            if (hpfFirst() && lpfDelay > 0)
            {
                // Before the LPF the HPF acts on the LPF core's input, 23.5
                // samples late: the same alignment as the LPF's controls.
                const HpControl hp23 = hpNow;
                hpNow = { 0.5 * (hp23.log2Hz + hpCtlPrev.log2Hz), 0.5f * (hp23.res + hpCtlPrev.res) };
                hpCtlPrev = hp23;
            }
            const float gainNow = gainCtl.push (gain);

            const double lpHz = std::exp2 (lpNow.log2Hz);
            const double hpHz = std::exp2 (hpNow.log2Hz);
            const auto runLpf = [&] (auto&& stage) noexcept {
                if (oscFactor == 1)
                    return lpf.process (mix, lpHz, lpNow.res, stage);
                if (oscFactor == 2) // oscillators at the LPF core's 2x rate: no upsampler
                    return lpf.processAtCoreRate (mixHi[0], mixHi[1], lpHz, lpNow.res, stage);
                // 4x: band-limited and decimated to 2x here, with the same latency
                const auto two = band4.process (mixHi[0], mixHi[1], mixHi[2], mixHi[3]);
                return lpf.processAtCoreRate<false> (two[0], two[1], lpHz, lpNow.res, stage);
            };
            float y;
            if (hpfFirst())
            {
                // H1: mixer summing stage -> HPF -> LPF core, all at the core rate.
                // The cutoff clamp stays at the base rate's 0.45 fs.
                const auto hc = hpf.coeffs (hpHz, hpNow.res, 0.45 * sampleRate);
                y = runLpf ([&] (double v) noexcept { return hpf.step (mixer::shape (v), hc); });
            }
            else
            {
                y = runLpf ([] (double v) noexcept { return mixer::shape (v); });
                y = hpf.process (y, hpHz, hpNow.res);
            }
            out[i] += sanitize (y * gainNow);
        }
    }

public:
    /** Oscillator steps per base sample for a quality (SynthParams::oscQuality) at
        a host rate. Normal keeps the oscillators at about 96 kHz, High at about
        192 kHz; from 176.4 kHz (LPF core at 1x) every mode is 1x. Only rates
        where the result matches the LPF core's rate (or 1x) are used. */
    static int oscFactorFor (int quality, double sr) noexcept
    {
        if (sr >= NewtonLowpass::kOneXRate || quality <= 0)
            return 1;
        if (quality == 1)
            return sr < 88000.0 ? 2 : 1;
        return sr < 88000.0 ? 4 : 2;
    }
    int getOscFactor() const noexcept { return oscFactor; }

    /** Oscillator quality for the next note (render() also takes it from the
        params). It reaches the oscillators only while the voice is idle. */
    void setQuality (int q) noexcept
    {
        requestedQuality = q;
        if (! isActive())
            applyQuality();
    }

private:
    static constexpr int kMaxOscFactor = 4;

    bool hpfFirst() const noexcept { return filterOrder == FilterOrder::hpfThenLpf; }

    /** Adopts requestedOrder (idle voices only, like applyQuality). */
    void applyFilterOrder() noexcept
    {
        if (requestedOrder == filterOrder)
            return;
        filterOrder = requestedOrder;
        configureFilterOrder();
    }

    /** Before the LPF the HPF runs at the LPF core's rate with the LPF's
        control delay (23 + 0.5); after it, at the base rate with the full
        latency (47). */
    void configureFilterOrder() noexcept
    {
        const bool first = hpfFirst();
        hpf.prepare (first && lpf.isOversampled() ? 2.0 * sampleRate : sampleRate);
        hpCtl.setLength (first ? ((lpfDelay - 1) / 2 > 0 ? (lpfDelay - 1) / 2 : 0) : lpfDelay);
        controlsPrimed = false;
    }

    /** Adopts requestedQuality (idle voices only: a running note keeps its mode). */
    void applyQuality() noexcept
    {
        const int f = oscFactorFor (requestedQuality, sampleRate);
        if (f == oscFactor)
            return;
        oscFactor = f;
        const double p1 = osc1.getPhase(), p2 = osc2.getPhase();
        osc1.prepare (sampleRate * f);
        osc2.prepare (sampleRate * f);
        osc1.setPhase (p1);
        osc2.setPhase (p2);
        sub.reset();
        stepTail.fill (0.0f);
        lpf.reset();
        band4.reset();
        controlsPrimed = false;
    }

    /** Delays the oscFactor steps of one sample by oscFactor - 1 steps. */
    void alignSteps (std::array<float, kMaxOscFactor>& x) noexcept
    {
        const int n = oscFactor, lag = n - 1;
        std::array<float, 2 * kMaxOscFactor> all {};
        for (int q = 0; q < lag; ++q)
            all[(size_t) q] = stepTail[(size_t) q];
        for (int q = 0; q < n; ++q)
            all[(size_t) (lag + q)] = x[(size_t) q];
        for (int q = 0; q < n; ++q)
            x[(size_t) q] = all[(size_t) q];
        for (int q = 0; q < lag; ++q)
            stepTail[(size_t) q] = all[(size_t) (n + q)];
    }

    enum SmoothIndex { kLevel1, kLevel2, kShape1, kShape2, kPw1, kPw2, kSub, kNoise, kCutoffLog2, kRes, kHpfLog2, kHpfRes, kEnvAmt, kPmEnv, kPmOsc2, kSlop, kAmpAmt, kAmpVel, kLpfVel, kHpfEnvAmt, kHpfVel, kNumSmooth };

    void setSmootherTargets (const SynthParams& p) noexcept
    {
        const float t[kNumSmooth] = { p.osc1.level, p.osc2.level, p.osc1.shape, p.osc2.shape, p.osc1.pulseWidth,
                                      p.osc2.pulseWidth, p.subLevel, p.noiseLevel,
                                      static_cast<float> (std::log2 (std::max (p.lpfCutoffHz, 1.0f))), p.lpfResonance,
                                      static_cast<float> (std::log2 (std::max (p.hpfCutoffHz, 1.0f))), p.hpfResonance,
                                      p.lpfEnvAmount, p.polyMod.filterEnvAmount, p.polyMod.osc2Amount, p.slop,
                                      p.ampEnvAmount, p.ampVelocity ? velocityGain() : 1.0f,
                                      p.lpfVelocity ? velocity : 1.0f, p.hpfEnvAmount, p.hpfVelocity ? velocity : 1.0f };
        for (int i = 0; i < kNumSmooth; ++i)
        {
            smooth[i].setTarget (t[i]);
            if (! smoothersPrimed)
                smooth[i].snap (t[i]);
        }
        if (velocityChanged) // a new note's velocity applies at once, as before; switch changes glide
        {
            smooth[kAmpVel].snap (t[kAmpVel]);
            smooth[kLpfVel].snap (t[kLpfVel]);
            smooth[kHpfVel].snap (t[kHpfVel]);
            velocityChanged = false;
        }
        smoothersPrimed = true;
    }

    float velocityGain() const noexcept { return 0.3f + 0.7f * velocity; }

    /** MPE expression smoothers (5 ms, as the knobs): targets from the last
        setExpression; a note from silence snaps to them. Off: held at 0. */
    void setExpressionTargets() noexcept
    {
        exprActive = exprTable != nullptr;
        const int ch = getExpressionChannel();
        expr = exprActive && ch > 0 && ch < kExpressionChannels ? exprTable[ch] : NoteExpression {};
        const bool on = exprActive;
        const float t[4] = { on ? expr.cutoffOctaves : 0.0f, on ? expr.pw1 : 0.0f, on ? expr.pw2 : 0.0f,
                             on ? expr.pressure : 0.0f };
        Smoother* s[4] = { &exprCutoff, &exprPw1, &exprPw2, &exprPressure };
        for (int k = 0; k < 4; ++k)
        {
            if (! std::isfinite (t[k]))
                continue;
            s[k]->setTarget (t[k]);
            if (exprFresh || ! on || ! isActive())
                s[k]->snap (t[k]);
        }
        exprFresh = false;
    }

    /** Fixed-length delay for control values; push returns the value from N pushes ago. */
    template <typename T, int N>
    struct ControlDelay
    {
        std::array<T, N> buf {};
        int pos = 0;
        int len = N; // active length, 0..N (0: no delay)
        void setLength (int l) noexcept
        {
            len = l < 0 ? 0 : (l > N ? N : l);
            pos = 0;
        }
        T push (T v) noexcept
        {
            if (len == 0)
                return v;
            const T outV = buf[(size_t) pos];
            buf[(size_t) pos] = v;
            pos = pos + 1 == len ? 0 : pos + 1;
            return outV;
        }
        void fill (T v) noexcept { buf.fill (v); }
    };
    struct LpControl { double log2Hz = 0.0; float res = 0.0f; };
    struct HpControl { double log2Hz = 0.0; float res = 0.0f; };
    static constexpr int kLpfDelay = NewtonLowpass::latencySamples();      // 47: audio out at 2x (max)
    static constexpr int kLpfCoreDelay = (kLpfDelay - 1) / 2;              // 23 (+ 0.5): core input at 2x
    int lpfDelay = kLpfDelay;                                              // at the prepared rate: 47 or 0

    double sampleRate = 48000.0;
    int requestedQuality = 0;
    int oscFactor = 1; // oscillator steps per base sample (1, 2 or 4)
    std::array<float, kMaxOscFactor> stepTail {}; // alignSteps history
    BandLimit4to2 band4;                            // High at 44.1-48 kHz
    VcoOscillator osc1, osc2;
    SubOscillator sub;
    NewtonLowpass lpf; // NOC-DSP-LPF-002: Newton OTA cascade, 2x below 176.4 kHz, 1x above (LPF_MODELS.md)
    SvfHighpass hpf;
    AdsrEnvelope filterEnv, ampEnv;
    Random noise;
    SlopDrift drift1, drift2;
    VintageSpread vintageSpread;
    float cachedGainSlop = -1.0f, cachedGain = 1.0f;
    ControlDelay<LpControl, kLpfCoreDelay> lpCtl;
    LpControl lpCtlPrev;
    HpControl hpCtlPrev;
    FilterOrder filterOrder = kDefaultFilterOrder, requestedOrder = kDefaultFilterOrder;
    ControlDelay<HpControl, kLpfDelay> hpCtl;
    ControlDelay<float, kLpfDelay> gainCtl;
    bool controlsPrimed = false;
    int tailSamples = 0;
    Smoother smooth[kNumSmooth];
    bool smoothersPrimed = false;
    double pendingSync = -1.0;
    int note = -1;
    int channel = 0, fadeChannel = 0; // MPE: the note's MIDI channel, and the fading old note's
    NoteExpression expr;
    const NoteExpression* exprTable = nullptr;
    bool exprActive = false, exprFresh = true;
    Smoother exprCutoff, exprPw1, exprPw2, exprPressure;
    double glideOffset = 0.0; // semitones from the note to the pitch now (glide)
    double glideStep = 0.0;   // semitones per sample toward the note
    float velocity = 0.0f;
    bool velocityChanged = false;
    // Steal fade state (NOC-VOICE-004).
    struct PendingStart
    {
        float velocity = 0.0f;
        bool glide = false;
        SynthParams::Glide g {};
    } pending;
    bool stealPending = false, pendingRelease = false;
    int fadeNote = -1, fadeLeft = 0, fadeTotal = 144;
    bool gate = false;
    uint64_t startedAt = 0;
};
} // namespace nocturne::dsp
