// Nocturne engine parameter block (plain values, already in engine units).
// The plugin layer converts host/APVTS values into this struct once per block.
#pragma once

#include "../envelopes/AdsrEnvelope.h"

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
    bool osc1Sync = false;   // hard sync: Osc 1 (slave) reset by Osc 2 (master), OM p.19
    float subLevel = 0.0f;   // sub-oscillator (triangle, 1 octave below osc1), 0..1
    float noiseLevel = 0.0f; // white noise, 0..1

    float lpfCutoffHz = 8000.0f;
    float lpfResonance = 0.0f;   // 0..1
    float lpfEnvAmount = 0.0f;   // -1..1, scaled to +-kEnvOctaves
    float lpfKeyTrack = 0.0f;    // 0..1 (1 = 1 oct/oct)
    float hpfCutoffHz = 20.0f;
    float hpfResonance = 0.0f;

    AdsrEnvelope::Params filterEnv;
    AdsrEnvelope::Params ampEnv;

    float masterVolume = 0.7f; // linear gain 0..1
    float pitchBendSemis = 0.0f;
};
} // namespace nocturne::dsp
