// Which parameter appears in which panel section, and its short caption, in
// panel order (NOC-GUI-001; concept layout NOC-GUI-005, #54).
//
// Rows follow the approved concept (assets/design/nocturne-concept-approved.webp),
// re-flowed because Nocturne has about three times the concept's controls:
//   1  Poly Mod | Oscillator 1 | Oscillator 2            (concept row 1, left)
//   2  Mixer | Filter | HP Filter | Velocity             (concept row 1 right, HP and Vel)
//   3  LFO | Env (Filter) | Env (Amplifier)              (concept row 2, left)
//   4  Clock | Arpeggiator | Sequencer (with the step editor)
//   5  Aftertouch | Chord | Vintage
//   6  Effects | Globals | Master
//   footer  Glide | Voice, then the value read-out and the logotype (the
//           concept's Glide / Unison performance strip under the gold rule)
// Rows 4-6 are the sections the concept does not show, drawn in the same style
// (row 4 in the order of the hardware's clock, arpeggiator and sequencer, #202).
// Each parameter ID may appear at most once. A parameter appended to the schema
// but not yet listed here still gets a control: the editor puts it in a
// trailing "More" section (tests/integration/test_gui_editor.cpp checks both).
#pragma once

#include <vector>

#include "state/ParameterSchema.h"

namespace nocturne::gui
{
/** How a control is drawn. `standard` follows the parameter's kind: a gold knob
    for float parameters, an LED switch for toggles and a selector for choices. */
enum class Widget
{
    standard,
    ledColumn,    // a choice as a column of LEDs with text legends (LedSelector)
    ledColumnWave // the same with waveform legends (the LFO shape, as in the concept)
};

struct PanelControl
{
    const char* paramId;
    const char* caption;
    Widget widget = Widget::standard;
};

/** Where a section goes: after the previous one in its row, at the start of a new
    row, or in the footer strip under the gold rule (no plate; a small title). */
enum class Place
{
    next,
    newRow,
    footer
};

struct PanelSection
{
    const char* title;
    std::vector<PanelControl> controls;
    Place place = Place::next;
    /** Adds the Tap Tempo button (TapTempoButton, #202) after the controls: a
        momentary switch that sets the bpm parameter, not a parameter itself. */
    bool tapTempo = false;
    /** Adds the step display and editor (StepEditor, #205) after the controls:
        the sequence itself is program data, not a parameter. */
    bool stepEditor = false;
};

// Every parameter has a place here: none is deliberately hidden. The
// non-automatable ones (the chord memory, Chord Learn and the sequencer's
// Record / Rest-Tie / Back) are exactly those whose only interface is this
// panel (#54 review), so a hidden list would point the wrong way.
inline const std::vector<PanelSection> kPanelSections = {
    // Row 1
    { "Poly Mod",
      { { pid::pmFenvAmt, "Filter Env" },
        { pid::pmOsc2Amt, "Osc 2" },
        { pid::pmDestFreq1, "Freq 1" },
        { pid::pmDestShape1, "Shape 1" },
        { pid::pmDestPw1, "PW 1" },
        { pid::pmDestLpf, "LP Filter" },
        { pid::pmDestHpf, "HP Filter" } },
      Place::newRow },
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
    // Row 2. The key amounts (Off / Half / Full) are LED columns, like the concept's
    // LFO shape; the three velocity switches and the curve form the concept's VEL section.
    { "Mixer",
      { { pid::osc1Level, "Osc 1" },
        { pid::osc2Level, "Osc 2" },
        { pid::subLevel, "Sub" },
        { pid::noiseLevel, "Noise" } },
      Place::newRow },
    { "Filter",
      { { pid::lpfCutoff, "Cutoff" },
        { pid::lpfRes, "Resonance" },
        { pid::lpfEnvAmt, "Env Amt" },
        { pid::lpfKeyTrack, "Keyboard", Widget::ledColumn } } },
    { "HP Filter",
      { { pid::hpfCutoff, "Cutoff" },
        { pid::hpfRes, "Resonance" },
        { pid::hpfEnvAmt, "Env Amt" },
        { pid::hpfKeyTrack, "Keyboard", Widget::ledColumn } } },
    { "Velocity",
      { { pid::lpfVelocity, "Filter" },
        { pid::hpfVelocity, "HP Filter" },
        { pid::aenvVelocity, "Amp" },
        { pid::velCurve, "Curve" } } },
    // Row 3: the concept's second row (LFO with its shape LEDs, then both envelopes).
    { "LFO",
      { { pid::lfoFreq, "Frequency" },
        { pid::lfoInitialAmt, "Initial Amt" },
        { pid::lfoShape, "Shape", Widget::ledColumnWave },
        { pid::lfoSync, "Sync" },
        { pid::lfoDestFreq1, "Freq 1" },
        { pid::lfoDestFreq2, "Freq 2" },
        { pid::lfoDestPw12, "PW 1+2" },
        { pid::lfoDestAmp, "Amp" },
        { pid::lfoDestLpf, "LP Filter" },
        { pid::lfoDestHpf, "HP Filter" } },
      Place::newRow },
    { "Env (Filter)",
      { { pid::fenvA, "Attack" }, { pid::fenvD, "Decay" }, { pid::fenvS, "Sustain" }, { pid::fenvR, "Release" } } },
    { "Env (Amplifier)",
      { { pid::aenvA, "Attack" }, { pid::aenvD, "Decay" }, { pid::aenvS, "Sustain" }, { pid::aenvR, "Release" },
        { pid::aenvAmount, "Amount" } } },
    // Row 4 (#202 item 6): Clock | Arpeggiator | Sequencer, the order of the
    // hardware's three sections (OM p.38). Clock: BPM, the tempo while the host
    // reports none (#202 item 2), Value, the clock division the arpeggiator and
    // the sequencer share (OM p.46), and Tap Tempo, which sets BPM (OM p.39).
    // Arpeggiator: On, Mode, Octaves, Hold (#48) and Arp Beat Sync, a global
    // on the hardware (OM p.39) placed with the arpeggiator it quantizes, as the
    // velocity and aftertouch curves are placed with their sections.
    // Sequencer (#49): Play and Record and the two step-entry buttons, each
    // click of which is one press (rest / tie, step back), then the step
    // display and editor (#205 item 5): the sequence is program data, not a
    // parameter.
    { "Clock", { { pid::bpm, "BPM" }, { pid::clockValue, "Value" } }, Place::newRow, true },
    { "Arpeggiator",
      { { pid::arpOn, "On" },
        { pid::arpMode, "Mode" },
        { pid::arpOctaves, "Octaves" },
        { pid::hold, "Hold" },
        { pid::arpBeatSync, "Beat Sync" } } },
    { "Sequencer",
      { { pid::seqOn, "Play" },
        { pid::seqRecord, "Record" },
        { pid::seqRestTie, "Rest/Tie" },
        { pid::seqStepBack, "Back" } },
      Place::next,
      false,
      true },
    // Row 5: aftertouch (the concept's AFTERTOUCH, with its curve), then the
    // Unison chord memory (#32): while Learn is on, the plug-in collects
    // keys; when it is switched off they are stored (applied on the message
    // thread, see NocturneProcessor::applyCapturedChord). Size and the notes are
    // the stored chord (MIDI note numbers), saved with the program. The note
    // knobs' read-outs show note names (C4 = 60) from the parameters' text (#52).
    { "Aftertouch",
      { { pid::atAmount, "Amount" },
        { pid::atFreq1, "Freq 1" },
        { pid::atFreq2, "Freq 2" },
        { pid::atLpf, "LP Filter" },
        { pid::atHpf, "HP Filter" },
        { pid::atAmp, "Amp" },
        { pid::atLfoAmt, "LFO Amt" },
        { pid::atCurve, "Curve" } },
      Place::newRow },
    { "Chord",
      { { pid::chordLearn, "Learn" },
        { pid::chordSize, "Size" },
        { pid::chordNote1, "Note 1" },
        { pid::chordNote2, "Note 2" },
        { pid::chordNote3, "Note 3" },
        { pid::chordNote4, "Note 4" },
        { pid::chordNote5, "Note 5" },
        { pid::chordNote6, "Note 6" } },
      Place::next },
    { "Vintage", { { pid::slop, "Slop" }, { pid::vintageMode, "Vintage" } } },
    // Row 6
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
        { pid::fxBSync, "B Sync" } },
      Place::newRow },
    { "Globals",
      { { pid::pbendRange, "Bend Range" },
        { pid::stereoMono, "Output" },
        { pid::oscQuality, "Osc Quality" } } },
    { "Master", { { pid::masterVolume, "Volume" } } },
    // Footer strip, under the gold rule, as in the concept (GLIDE, UNISON).
    { "Glide", { { pid::glideOn, "Glide" }, { pid::glideRate, "Rate" }, { pid::glideMode, "Mode" } }, Place::footer },
    { "Voice",
      { { pid::unisonOn, "Unison" },
        { pid::unisonMode, "Unison Mode" },
        { pid::keyMode, "Key Mode" },
        { pid::panSpread, "Pan Spread" } },
      Place::footer },
};
} // namespace nocturne::gui
