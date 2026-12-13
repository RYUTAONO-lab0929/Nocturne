// Nocturne engine parameter block (plain values, already in engine units).
// The plugin layer converts host/APVTS values into this struct once per block.
#pragma once

#include "../envelopes/AdsrEnvelope.h"
#include "ChordMemory.h"

namespace nocturne::dsp
{
struct OscParams
{
    float semitones = 0.0f; // coarse frequency offset, semitones
    float fineCents = 0.0f; // fine tune, cents
    float shape = 0.5f;     // 0 tri, 0.5 saw, 1 pulse
    float pulseWidth = 0.5f;
    float level = 0.8f;     // mixer level 0..1
};

struct SynthParams
{
    OscParams osc1;
    OscParams osc2 { 0.0f, 0.0f, 0.5f, 0.5f, 0.0f };
    bool osc1Sync = false;     // hard sync: Osc 1 (slave) reset by Osc 2 (master), OM p.19
    bool osc2LowFreq = false;  // Osc 2 Low Freq (OM p.19): drops Osc 2 to LFO rates
    bool osc2Keyboard = true;  // Osc 2 Keyboard (OM p.19): off = ignore notes, fixed base pitch
    /** Oscillator quality (NOC-DSP-OSC-006 part 3, not a hardware control):
        0 Eco (oscillators at the host rate), 1 Normal (about 96 kHz),
        2 High (about 192 kHz). See Voice::oscFactorFor and OSC_ALIASING.md.
        The DSP default is Eco (the engine as before); the plug-in's default is Normal. */
    int oscQuality = 0;
    /** Poly Mod (DOCUMENTED OM pp.36-37): per-voice sources Filter Env and Osc 2,
        each with a bipolar amount (-1..1), routed to shared on/off destinations.
        Full-scale depths per destination are INFERRED (see MODULATION_MODEL.md). */
    struct PolyMod
    {
        float filterEnvAmount = 0.0f; // -1..1
        float osc2Amount = 0.0f;      // -1..1
        bool toFreq1 = false, toShape1 = false, toPw1 = false, toLpf = false, toHpf = false;
    } polyMod;
    struct Lfo
    {
        int shape = 0;              // 0 tri, 1 saw, 2 rev saw, 3 square, 4 random (order INFERRED)
        float rateHz = 2.0f;        // free-running rate (Lfo::kMinHz..kMaxHz)
        float initialAmount = 0.0f; // 0..1, constant depth; mod wheel adds to it (OM p.35, p.58)
        bool sync = false;          // phase locked to the musical clock (OM p.35)
        bool noise = false;         // Random + Freq fully clockwise = white noise (OM p.34-35)
        double syncPeriodPpq = 1.0; // cycle length in quarter notes when synced
        bool toFreq1 = false, toFreq2 = false, toPw12 = false, toAmp = false, toLpf = false, toHpf = false;
    } lfo;
    // Aftertouch (channel pressure), NOC-MOD-EXP-001 (OM p.59-61): one bipolar
    // amount to any of six destinations. Pressure itself is not a parameter
    // (SynthEngine::setPressure).
    struct Aftertouch
    {
        float amount = 0.0f; // -1..1
        bool toFreq1 = false, toFreq2 = false, toLpf = false, toHpf = false, toAmp = false, toLfoAmt = false;
        bool anyVoiceDest() const noexcept { return toFreq1 || toFreq2 || toLpf || toHpf || toAmp; }
        int curve = 3; // global aftertouch curve 0..7 (ADD p.5); 3 = linear (dsp/modulation/ResponseCurve.h)
    } aftertouch;
    int velocityCurve = 3; // global velocity curve 0..7 (OM p.16); 3 = linear
    // Glide, NOC-VOICE-003 (OM p.49-50): polyphonic, each voice slides from its
    // own last pitch. Modes: 0 FR fixed rate, 1 FRA fixed rate auto, 2 FT fixed
    // time, 3 FTA fixed time auto ("auto" = only when a key is already held).
    struct Glide
    {
        bool on = false;
        int mode = 0;
        float seconds = 0.0f; // FR: seconds per octave; FT: seconds per glide
        bool fixedTime() const noexcept { return mode >= 2; }
        bool legatoOnly() const noexcept { return mode == 1 || mode == 3; }
    } glide;
    // Unison, NOC-VOICE-002 (OM p.50-53): one note on a stack of voices.
    struct Unison
    {
        bool on = false;
        int voices = 6;     // 1..6
        bool chord = false; // Chord mode selected (unison_mode 6)
        // Chord memory (OM p.51-52, #32): in Chord mode each key plays this
        // chord, one voice per note, moved so its lowest note lands on the
        // key. No chord stored (size 0) plays as 6 voices, as before
        // (INFERRED, U-UNI-2).
        Chord chordMemory;
        bool playsChord() const noexcept { return chord && chordMemory.size > 0; }
        // Key mode, NOC-VOICE-004 (OM p.52, p.59): 0 LO, 1 LOr, 2 Hi, 3 Hir,
        // 4 LAS, 5 LAr. Low / high / last note priority; "r" retriggers the
        // envelopes when the sounding note changes, the others play legato.
        int keyMode = 5;
        int priority() const noexcept { return keyMode / 2; } // 0 low, 1 high, 2 last
        bool retrigger() const noexcept { return keyMode % 2 != 0; }
    } unison;
    // Pan Spread, NOC-STEREO-001 (OM p.59): 0..1, voices alternate left and right.
    float panSpread = 0.0f;
    // Global Stereo/Mono, NOC-STEREO-001 part 2 (OM p.17): in Mono the voices
    // are centred regardless of Pan Spread.
    bool monoOutput = false;
    float slop = 0.0f;       // 0..1, Slop knob (OM p.20); 0 = perfectly stable
    bool vintage = false;    // Vintage mode (ADD p.5): global, Slop sets the voice spread
    float subLevel = 0.0f;   // sub-oscillator (triangle, 1 octave below osc1), 0..1
    float noiseLevel = 0.0f; // white noise, 0..1

    float lpfCutoffHz = 8000.0f;
    float lpfResonance = 0.0f;   // 0..1
    float lpfEnvAmount = 0.0f;   // -1..1, scaled to +-kEnvOctaves
    float lpfKeyTrack = 0.0f;    // 0..1 (1 = 1 oct/oct)
    float hpfCutoffHz = 20.0f;
    float hpfResonance = 0.0f;
    float hpfEnvAmount = 0.0f;   // -1..1, scaled to +-kEnvOctaves, as the LPF's (OM p.23)
    float hpfKeyTrack = 0.0f;    // 0..1 (1 = 1 oct/oct), as the LPF's (OM p.23)

    AdsrEnvelope::Params filterEnv;
    AdsrEnvelope::Params ampEnv;
    float ampEnvAmount = 1.0f; // 0..1, depth of the amp envelope into the VCA (OM p.28; linear INFERRED)
    bool ampVelocity = true;   // Amp Velocity (OM p.28): velocity scales the VCA gain
    bool lpfVelocity = false;  // LPF Velocity (OM p.23): velocity scales the LPF env amount
    bool hpfVelocity = false;  // HPF Velocity (OM p.23): velocity scales the HPF env amount

    float masterVolume = 0.7f; // linear gain 0..1
    float pitchBendSemis = 0.0f;
};
} // namespace nocturne::dsp
