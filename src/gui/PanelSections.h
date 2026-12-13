// Which parameter appears in which panel section, and its short caption
// (NOC-GUI-001). Section order follows the approved concept (Poly Mod, Osc,
// Mixer, Filter / LFO, envelopes, HP filter) plus the added Nocturne sections
// (Vintage, Effects, Master). The exact concept geometry is NOC-GUI-005 (#54);
// this table only decides grouping. Every parameter ID must appear exactly once
// (checked by tests/integration/test_gui_editor.cpp).
#pragma once

#include <initializer_list>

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
    std::initializer_list<PanelControl> controls;
};

inline const std::initializer_list<PanelSection> kPanelSections = {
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
    { "HP Filter", { { pid::hpfCutoff, "Cutoff" }, { pid::hpfRes, "Resonance" } } },
    { "Env (Filter)",
      { { pid::fenvA, "Attack" }, { pid::fenvD, "Decay" }, { pid::fenvS, "Sustain" }, { pid::fenvR, "Release" } } },
    { "Env (Amplifier)",
      { { pid::aenvA, "Attack" }, { pid::aenvD, "Decay" }, { pid::aenvS, "Sustain" }, { pid::aenvR, "Release" },
        { pid::aenvAmount, "Amount" }, { pid::aenvVelocity, "Velocity" } } },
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
    { "Vintage", { { pid::slop, "Slop" }, { pid::vintageMode, "Vintage" } } },
    { "Effects",
      { { pid::fxOn, "FX On" },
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
    { "Master", { { pid::masterVolume, "Volume" } } },
};
} // namespace nocturne::gui
