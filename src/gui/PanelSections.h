// Which parameter appears in which panel section, and its short caption
// (NOC-GUI-001). Section order follows the approved concept (Poly Mod, Osc,
// Mixer, Filter / LFO, envelopes, HP filter) plus the added Nocturne sections
// (Arpeggiator after the envelopes, where its row has room; Aftertouch, Glide,
// Voice, Chord, Vintage, Effects, Sequencer, Globals, Master). The exact
// concept geometry is NOC-GUI-005 (#54); this table only decides grouping.
// Each parameter ID may appear at most once. A parameter appended to the schema
// but not yet listed here still gets a control: the editor puts it in a
// trailing "More" section (tests/integration/test_gui_editor.cpp checks both).
#pragma once

#include <vector>

#include "state/ParameterSchema.h"

namespace nocturne::gui
{
struct PanelControl
{
    const char* paramId;
    const char* caption;
};

struct PanelSection
{
    const char* title;
    std::vector<PanelControl> controls;
};

inline const std::vector<PanelSection> kPanelSections = {
    { "Poly Mod",
      { { pid::pmFenvAmt, "Filter Env" },
        { pid::pmOsc2Amt, "Osc 2" },
        { pid::pmDestFreq1, "Freq 1" },
        { pid::pmDestShape1, "Shape 1" },
        { pid::pmDestPw1, "PW 1" },
        { pid::pmDestLpf, "LP Filter" },
        { pid::pmDestHpf, "HP Filter" } } },
    { "Oscillator 1",
      { { pid::osc1Freq, "Frequency" },
        { pid::osc1Fine, "Fine" },
        { pid::osc1Shape, "Shape" },
        { pid::osc1Pw, "Pulse Width" },
        { pid::osc1Sync, "Sync" } } },
    { "Oscillator 2",
      { { pid::osc2Freq, "Frequency" },
        { pid::osc2Fine, "Fine" },
        { pid::osc2Shape, "Shape" },
        { pid::osc2Pw, "Pulse Width" },
        { pid::osc2LowFreq, "Low Freq" },
        { pid::osc2Keyboard, "Keyboard" } } },
    { "Mixer",
      { { pid::osc1Level, "Osc 1" },
        { pid::osc2Level, "Osc 2" },
        { pid::subLevel, "Sub" },
        { pid::noiseLevel, "Noise" } } },
    { "Filter",
      { { pid::lpfCutoff, "Cutoff" },
        { pid::lpfRes, "Resonance" },
        { pid::lpfEnvAmt, "Env Amt" },
        { pid::lpfKeyTrack, "Keyboard" },
        { pid::lpfVelocity, "Velocity" } } },
    { "HP Filter",
      { { pid::hpfCutoff, "Cutoff" },
        { pid::hpfRes, "Resonance" },
        { pid::hpfEnvAmt, "Env Amt" },
        { pid::hpfKeyTrack, "Keyboard" },
        { pid::hpfVelocity, "Velocity" } } },
    { "Env (Filter)",
      { { pid::fenvA, "Attack" }, { pid::fenvD, "Decay" }, { pid::fenvS, "Sustain" }, { pid::fenvR, "Release" } } },
    { "Env (Amplifier)",
      { { pid::aenvA, "Attack" }, { pid::aenvD, "Decay" }, { pid::aenvS, "Sustain" }, { pid::aenvR, "Release" },
        { pid::aenvAmount, "Amount" }, { pid::aenvVelocity, "Velocity" } } },
    // Arpeggiator and Hold (#48). Minimal section, placed after the envelopes
    // because that row has the room: the editor keeps its 8 rows (1360 x 1016).
    // The concept geometry (with the clock and sequencer) is NOC-GUI-005 (#54).
    { "Arpeggiator",
      { { pid::arpOn, "On" },
        { pid::arpMode, "Mode" },
        { pid::arpOctaves, "Octaves" },
        { pid::clockValue, "Value" },
        { pid::hold, "Hold" } } },
    { "LFO",
      { { pid::lfoFreq, "Frequency" },
        { pid::lfoInitialAmt, "Initial Amt" },
        { pid::lfoShape, "Shape" },
        { pid::lfoSync, "Sync" },
        { pid::lfoDestFreq1, "Freq 1" },
        { pid::lfoDestFreq2, "Freq 2" },
        { pid::lfoDestPw12, "PW 1+2" },
        { pid::lfoDestAmp, "Amp" },
        { pid::lfoDestLpf, "LP Filter" },
        { pid::lfoDestHpf, "HP Filter" } } },
    { "Aftertouch",
      { { pid::atAmount, "Amount" },
        { pid::atFreq1, "Freq 1" },
        { pid::atFreq2, "Freq 2" },
        { pid::atLpf, "LP Filter" },
        { pid::atHpf, "HP Filter" },
        { pid::atAmp, "Amp" },
        { pid::atLfoAmt, "LFO Amt" } } },
    { "Glide", { { pid::glideOn, "Glide" }, { pid::glideRate, "Rate" }, { pid::glideMode, "Mode" } } },
    { "Voice",
      { { pid::unisonOn, "Unison" },
        { pid::unisonMode, "Unison Mode" },
        { pid::keyMode, "Key Mode" },
        { pid::panSpread, "Pan Spread" } } },
    // Unison chord memory (#32): while Learn is on, the plug-in collects keys;
    // when it is switched off they are stored (applied on the message thread,
    // see NocturneProcessor::applyCapturedChord). Size and the notes are the
    // stored chord (MIDI note numbers), saved with the program. The note knobs'
    // read-outs show note names (C4 = 60) from the parameters' text (#52).
    { "Chord",
      { { pid::chordLearn, "Learn" },
        { pid::chordSize, "Size" },
        { pid::chordNote1, "Note 1" },
        { pid::chordNote2, "Note 2" },
        { pid::chordNote3, "Note 3" },
        { pid::chordNote4, "Note 4" },
        { pid::chordNote5, "Note 5" },
        { pid::chordNote6, "Note 6" } } },
    { "Vintage", { { pid::slop, "Slop" }, { pid::vintageMode, "Vintage" } } },
    { "Effects",
      { { pid::distortion, "Distortion" },
        { pid::fxOn, "FX On" },
        { pid::fxAType, "Effect A" },
        { pid::fxAMix, "A Mix" },
        { pid::fxAParam1, "A Param 1" },
        { pid::fxAParam2, "A Param 2" },
        { pid::fxASync, "A Sync" },
        { pid::fxBType, "Effect B" },
        { pid::fxBMix, "B Mix" },
        { pid::fxBParam1, "B Param 1" },
        { pid::fxBParam2, "B Param 2" },
        { pid::fxBSync, "B Sync" } } },
    // Step sequencer (#49). Minimal: Play and Record, and the two step-entry
    // buttons, each click of which is one press (rest / tie, step back). The
    // sequence itself is program data, not a control. Placed before Globals,
    // whose row has the room, so the editor keeps its rows (1360 x 1016);
    // the concept geometry is #54.
    { "Sequencer",
      { { pid::seqOn, "Play" },
        { pid::seqRecord, "Record" },
        { pid::seqRestTie, "Rest/Tie" },
        { pid::seqStepBack, "Back" } } },
    { "Globals",
      { { pid::pbendRange, "Bend Range" },
        { pid::velCurve, "Vel Curve" },
        { pid::atCurve, "AT Curve" },
        { pid::stereoMono, "Output" },
        { pid::oscQuality, "Osc Quality" } } },
    { "Master", { { pid::masterVolume, "Volume" } } },
};
} // namespace nocturne::gui
