// Tests for the parameter schema, versioned state migration and preset files (NOC-STATE-001).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <random>
#include <set>
#include <string>

#include "dsp/sequencing/HostClock.h"
#include "state/StateFormat.h"

using namespace nocturne;
using namespace nocturne::state;
namespace hw = nocturne::dsp::hw;

namespace
{
std::string validPreset() { return writePresetText (defaults(), "Night Mist"); }

std::string withLine (std::string text, const std::string& from, const std::string& to)
{
    const auto at = text.find (from);
    REQUIRE (at != std::string::npos);
    return text.replace (at, from.size(), to);
}
} // namespace

TEST_CASE ("Schema: unique well-formed IDs, sane ranges, defaults from HardwareValues", "[state]")
{
    std::set<std::string> ids;
    for (std::size_t i = 0; i < kParamCount; ++i)
    {
        const auto& p = kParams[i];
        INFO (p.id);
        CHECK (ids.insert (p.id).second);
        for (const char* c = p.id; *c; ++c)
            CHECK (detail::isIdChar (*c));
        CHECK (p.min < p.max);
        const float d = defaultValue (i);
        CHECK (d >= p.min);
        CHECK (d <= p.max);
        if (p.kind != Kind::continuous)
            CHECK (d == std::round (d));
        if (p.kind == Kind::toggle)
            CHECK ((p.min == 0.0f && p.max == 1.0f));
        if (p.kind == Kind::choice)
            for (int c = 0; c <= (int) p.max; ++c)
                CHECK (p.choices[c] != nullptr);
    }
    CHECK (kParamCount == 105); // 48 original, + lfo_sync, + 11 effects IDs, + 3 VCA-001 IDs, + osc_quality, + 3 HPF IDs, + distortion, + 8 MOD-EXP IDs, + 3 glide IDs, + pan_spread, + 2 unison IDs, + key_mode, + stereo_mono, + vel_curve, at_curve, + 7 chord memory IDs, + chord_learn, + 5 arpeggiator IDs, + 4 sequencer IDs, + arp_beat_sync, + bpm (all appended)
    CHECK (std::string (kParams[48].id) == "lfo_sync"); // earlier IDs keep their positions
    CHECK (std::string (kParams[49].id) == "fx_on");
    CHECK (std::string (kParams[59].id) == "fx_b_sync");
    CHECK (std::string (kParams[60].id) == "aenv_amount");
    CHECK (std::string (kParams[61].id) == "aenv_velocity");
    CHECK (std::string (kParams[62].id) == "lpf_velocity");
    CHECK (std::string (kParams[63].id) == "osc_quality");
    CHECK (std::string (kParams[64].id) == "hpf_env_amount");
    CHECK (std::string (kParams[65].id) == "hpf_key_track");
    CHECK (std::string (kParams[66].id) == "hpf_velocity");
    CHECK (std::string (kParams[67].id) == "distortion");
    {
        const char* modExp[] = { "pbend_range", "at_amount", "at_dest_freq1", "at_dest_freq2",
                                 "at_dest_lpf", "at_dest_hpf", "at_dest_amp", "at_dest_lfo_amt" };
        for (int i = 0; i < 8; ++i)
            CHECK (std::string (kParams[68 + i].id) == modExp[i]);
    }
    CHECK (std::string (kParams[76].id) == "glide_on");
    CHECK (std::string (kParams[77].id) == "glide_rate");
    CHECK (std::string (kParams[78].id) == "glide_mode");
    CHECK (std::string (kParams[78].id) == "glide_mode");
    CHECK (std::string (kParams[79].id) == "pan_spread");
    CHECK (std::string (kParams[80].id) == "unison_on");
    CHECK (std::string (kParams[81].id) == "unison_mode");
    CHECK (std::string (kParams[82].id) == "key_mode");
    CHECK (std::string (kParams[83].id) == "stereo_mono");
    CHECK (std::string (kParams[84].id) == "vel_curve");
    CHECK (std::string (kParams[85].id) == "at_curve");
    {
        const char* chord[] = { "unison_chord_size", "unison_chord_note1", "unison_chord_note2", "unison_chord_note3",
                                "unison_chord_note4", "unison_chord_note5", "unison_chord_note6", "chord_learn" };
        for (int i = 0; i < 8; ++i)
            CHECK (std::string (kParams[86 + i].id) == chord[i]);
    }
    {
        const char* arp[] = { "arp_on", "arp_mode", "arp_octaves", "clock_value", "hold" };
        for (int i = 0; i < 5; ++i)
            CHECK (std::string (kParams[94 + i].id) == arp[i]);
    }
    {
        const char* seq[] = { "seq_on", "seq_record", "seq_rest_tie", "seq_step_back" };
        for (int i = 0; i < 4; ++i)
            CHECK (std::string (kParams[99 + i].id) == seq[i]);
    }
    CHECK (std::string (kParams[103].id) == "arp_beat_sync"); // #202 item 3
    CHECK (std::string (kParams[104].id) == "bpm"); // #202 item 2
    CHECK (std::string (kParams[kParamCount - 1].id) == "bpm"); // new IDs only at the end
    // 120: the tempo the clock free-ran at before the parameter, so old states keep it.
    CHECK (defaultValue (*indexOf (pid::bpm)) == 120.0f);
    CHECK (defaultValue (*indexOf (pid::bpm)) == (float) dsp::HostClock::kDefaultBpm);
    CHECK (kParams[*indexOf (pid::bpm)].min == 30.0f); // OM p.39-40, NRPN 167 (DOCUMENTED)
    CHECK (kParams[*indexOf (pid::bpm)].max == 250.0f);
    CHECK (kParams[*indexOf (pid::bpm)].kind == Kind::stepped);
    CHECK (kParams[*indexOf (pid::bpm)].automatable);
    CHECK_FALSE (isActionParam (*indexOf (pid::bpm)));
    CHECK (defaultValue (*indexOf (pid::arpBeatSync)) == 0.0f); // off: old states keep their timing
    CHECK (kParams[*indexOf (pid::arpBeatSync)].automatable);
    CHECK_FALSE (isActionParam (*indexOf (pid::arpBeatSync)));
    CHECK (defaultValue (*indexOf (pid::seqOn)) == 0.0f); // off: old states keep their sound
    CHECK (kParams[*indexOf (pid::seqOn)].automatable);
    for (const char* id : { pid::seqRecord, pid::seqRestTie, pid::seqStepBack, pid::chordLearn })
    {
        INFO (id);
        CHECK (defaultValue (*indexOf (id)) == 0.0f);
        CHECK_FALSE (kParams[*indexOf (id)].automatable); // actions, not sound
        CHECK (isActionParam (*indexOf (id)));
    }
    CHECK_FALSE (isActionParam (*indexOf (pid::seqOn)));
    CHECK (defaultValue (*indexOf (pid::arpOn)) == 0.0f); // off: old states keep their sound
    CHECK (defaultValue (*indexOf (pid::hold)) == 0.0f);
    CHECK (defaultValue (*indexOf (pid::chordSize)) == 0.0f); // no chord: old Chord-mode states keep their sound
    CHECK (defaultValue (*indexOf (pid::velCurve)) == 3.0f); // linear: old states keep their response
    CHECK (defaultValue (*indexOf (pid::atCurve)) == 3.0f);
    CHECK (kParams[*indexOf (pid::atCurve)].max == 7.0f);
    CHECK (defaultValue (*indexOf (pid::stereoMono)) == 0.0f); // Stereo: old states keep their sound
    CHECK (kParams[*indexOf (pid::stereoMono)].max == 1.0f);
    CHECK (defaultValue (*indexOf (pid::keyMode)) == 5.0f); // Last Retrig: unison as before
    CHECK (kParams[*indexOf (pid::keyMode)].max == 5.0f);
    CHECK (defaultValue (*indexOf (pid::unisonOn)) == 0.0f); // off: old states keep their sound
    CHECK (defaultValue (*indexOf (pid::unisonMode)) == 5.0f); // 6 voices
    CHECK (kParams[*indexOf (pid::unisonMode)].max == 6.0f);
    CHECK (defaultValue (*indexOf (pid::panSpread)) == 0.0f); // centred: old states keep their sound
    CHECK (kParams[*indexOf (pid::panSpread)].max == 127.0f);
    CHECK (defaultValue (*indexOf (pid::glideOn)) == 0.0f); // off: old states keep their sound
    CHECK (kParams[*indexOf (pid::glideMode)].max == 3.0f);
    CHECK (std::string (kParams[*indexOf (pid::glideMode)].choices[3]) == "Fixed Time Auto");
    // NOC-MOD-EXP-001 defaults keep the sound of states saved before these IDs existed
    CHECK (defaultValue (*indexOf (pid::pbendRange)) == 2.0f); // the fixed range used before
    CHECK (kParams[*indexOf (pid::pbendRange)].max == 12.0f);
    CHECK (defaultValue (*indexOf (pid::atAmount)) == 127.0f); // centre = 0
    CHECK (kParams[*indexOf (pid::atAmount)].max == 254.0f);
    for (auto* id : { pid::atFreq1, pid::atFreq2, pid::atLpf, pid::atHpf, pid::atAmp, pid::atLfoAmt })
        CHECK (defaultValue (*indexOf (id)) == 0.0f);
    CHECK (defaultValue (*indexOf (pid::distortion)) == 0.0f); // bypass: old states keep their sound
    CHECK (kParams[*indexOf (pid::distortion)].max == 127.0f);
    // VCA-001 part 3 defaults keep the sound of states saved before these IDs existed
    CHECK (defaultValue (*indexOf (pid::hpfEnvAmt)) == 127.0f); // centre = 0
    CHECK (defaultValue (*indexOf (pid::hpfKeyTrack)) == 0.0f);
    CHECK (defaultValue (*indexOf (pid::hpfVelocity)) == 0.0f);
    CHECK (std::string (kParams[*indexOf (pid::hpfKeyTrack)].choices[2]) == "Full");
    CHECK (defaultValue (*indexOf (pid::oscQuality)) == 1.0f); // Normal
    CHECK (kParams[*indexOf (pid::oscQuality)].max == 2.0f);
    CHECK (std::string (kParams[*indexOf (pid::oscQuality)].choices[2]) == "High");
    // VCA-001 defaults keep the sound of states saved before these IDs existed
    CHECK (defaultValue (*indexOf (pid::aenvAmount)) == 127.0f);
    CHECK (defaultValue (*indexOf (pid::aenvVelocity)) == 1.0f);
    CHECK (defaultValue (*indexOf (pid::lpfVelocity)) == 0.0f);
    // effect type lists: A = Off + 9, B adds the 4 reverbs (OM p.29-30)
    CHECK (kParams[*indexOf (pid::fxAType)].max == 9.0f);
    CHECK (kParams[*indexOf (pid::fxBType)].max == 13.0f);
    CHECK (std::string (kParams[*indexOf (pid::fxAType)].choices[9]) == "Flanger 2");
    CHECK (std::string (kParams[*indexOf (pid::fxBType)].choices[13]) == "Spring");
    CHECK (defaultValue (*indexOf (pid::fxOn)) == 0.0f); // effects off in the default program (INFERRED)
    // spot-check that defaults really come from HardwareValues
    const hw::HardwareValues h;
    CHECK (defaultValue (*indexOf (pid::lpfCutoff)) == h.lpfCutoff);
    CHECK (defaultValue (*indexOf (pid::osc1Level)) == h.osc1.level);
    CHECK (defaultValue (*indexOf (pid::aenvS)) == h.ampEnv.sustain);
    CHECK (defaultValue (*indexOf (pid::osc2Keyboard)) == 1.0f);
}

TEST_CASE ("Schema: every entry reads and writes its own HardwareValues field", "[state]")
{
    // Set one parameter to a distinctive in-range value; only that parameter may change.
    for (std::size_t i = 0; i < kParamCount; ++i)
    {
        INFO (kParams[i].id);
        auto v = defaults();
        const float target = v[i] == kParams[i].max ? kParams[i].min : kParams[i].max;
        v[i] = target;
        const auto back = fromHardwareValues (toHardwareValues (v));
        for (std::size_t j = 0; j < kParamCount; ++j)
            CHECK (back[j] == (j == i ? target : defaultValue (j)));
    }
}

TEST_CASE ("Version 1 (engine-unit) state migrates to the same engine settings", "[state]")
{
    // Pre-#83 default session values plus some edited ones, in engine units.
    const std::vector<Entry> v1 = {
        { pid::osc1Freq, -12 },   { pid::osc1Fine, 25 },     { pid::osc1Shape, 0.25 },  { pid::osc1Pw, 0.2 },
        { pid::osc1Level, 0.8 },  { pid::osc2Freq, 7 },      { pid::osc2Fine, -50 },    { pid::osc2Shape, 1 },
        { pid::osc2Pw, 0.95 },    { pid::osc2Level, 0.5 },   { pid::subLevel, 0.3 },    { pid::noiseLevel, 0.1 },
        { pid::lpfCutoff, 8000 }, { pid::lpfRes, 0.6 },      { pid::lpfEnvAmt, -0.5 },  { pid::lpfKeyTrack, 0.3 },
        { pid::hpfCutoff, 20 },   { pid::hpfRes, 0.2 },      { pid::fenvA, 0.01 },      { pid::fenvD, 0.4 },
        { pid::fenvS, 0.25 },     { pid::fenvR, 1.5 },       { pid::aenvA, 0.002 },     { pid::aenvD, 0.4 },
        { pid::aenvS, 1 },        { pid::aenvR, 0.3 },       { pid::masterVolume, 0.7 }, { pid::osc1Sync, 1 },
        { pid::pmFenvAmt, 0.4 },  { pid::pmOsc2Amt, -1 },    { pid::pmDestLpf, 1 },     { pid::slop, 0.5 },
        { pid::lfoFreq, 2 },      { pid::lfoShape, 3 },      { pid::lfoInitialAmt, 0.4 }, { pid::lfoDestAmp, 1 },
        { pid::osc2Keyboard, 0 },
    };
    const auto r = fromEntries (1, v1, Strictness::lenient);
    REQUIRE (r.ok);
    const auto p = hw::toSynthParams (toHardwareValues (r.values));
    CHECK (p.osc1.semitones == -12.0f);
    CHECK (p.osc1.fineCents == Catch::Approx (25.0f).margin (1e-3));
    CHECK (p.osc1.shape == Catch::Approx (0.25f));
    CHECK (p.osc1.pulseWidth == Catch::Approx (0.2f));
    CHECK (p.osc1.level == Catch::Approx (0.8f));
    CHECK (p.osc2.semitones == 7.0f);
    CHECK (p.osc2.fineCents == Catch::Approx (-50.0f));
    CHECK (p.osc2.pulseWidth == Catch::Approx (0.95f));
    CHECK (p.osc2.shape == Catch::Approx (1.0f));
    CHECK (p.osc2.level == Catch::Approx (0.5f));
    CHECK (p.subLevel == Catch::Approx (0.3f));
    CHECK (p.noiseLevel == Catch::Approx (0.1f));
    CHECK (p.hpfResonance == Catch::Approx (0.2f));
    CHECK (p.filterEnv.decay == Catch::Approx (0.4f).epsilon (1e-4));
    CHECK (p.ampEnv.sustain == Catch::Approx (1.0f));
    CHECK (p.ampEnv.release == Catch::Approx (0.3f).epsilon (1e-4));
    CHECK (p.lpfCutoffHz == Catch::Approx (8000.0f).epsilon (1e-4));
    CHECK (p.lpfResonance == Catch::Approx (0.6f));
    CHECK (p.lpfEnvAmount == Catch::Approx (-0.5f));
    CHECK (p.lpfKeyTrack == 0.5f); // 0.3 -> Half (round(v*2), not round(v))
    CHECK (p.hpfCutoffHz == Catch::Approx (20.0f).epsilon (1e-4));
    CHECK (p.filterEnv.attack == Catch::Approx (0.01f).epsilon (1e-4));
    CHECK (p.filterEnv.sustain == Catch::Approx (0.25f));
    CHECK (p.filterEnv.release == Catch::Approx (1.5f).epsilon (1e-4));
    CHECK (p.ampEnv.attack == Catch::Approx (0.002f).epsilon (1e-4));
    CHECK (p.ampEnv.decay == Catch::Approx (0.4f).epsilon (1e-4));
    CHECK (p.masterVolume == Catch::Approx (0.7f));
    CHECK (p.osc1Sync);
    CHECK (p.polyMod.filterEnvAmount == Catch::Approx (0.4f));
    CHECK (p.polyMod.osc2Amount == Catch::Approx (-1.0f));
    CHECK (p.polyMod.toLpf);
    CHECK (p.slop == Catch::Approx (0.5f));
    CHECK (p.lfo.rateHz == Catch::Approx (2.0f).epsilon (1e-4));
    CHECK (p.lfo.shape == 3);
    CHECK (p.lfo.initialAmount == Catch::Approx (0.4f));
    CHECK (p.lfo.toAmp);
    CHECK_FALSE (p.osc2Keyboard);
    // Parameters the old state did not contain keep their defaults.
    CHECK_FALSE (p.osc2LowFreq);
    CHECK_FALSE (p.vintage);
}

TEST_CASE ("Version 1 engine-unit values at the old range edges land on the new edges", "[state]")
{
    const auto r = fromEntries (1, { { pid::aenvA, 0.0005 }, { pid::hpfCutoff, 20000 }, { pid::lfoFreq, 500 },
                                     { pid::lpfKeyTrack, 0.8 } },
                                Strictness::lenient);
    REQUIRE (r.ok);
    CHECK (r.version == 1);
    CHECK (r.values[*indexOf (pid::aenvA)] == Catch::Approx (0.0f).margin (1e-4));
    CHECK (r.values[*indexOf (pid::hpfCutoff)] == Catch::Approx (164.0f));
    CHECK (r.values[*indexOf (pid::lfoFreq)] == Catch::Approx (254.0f));
    CHECK (r.values[*indexOf (pid::lpfKeyTrack)] == 2.0f); // 0.8 -> Full
}

TEST_CASE ("Version 1 written in hardware units (builds #83-#85) is not migrated twice", "[state]")
{
    // Those builds saved the current layout but still labelled it version 1.
    std::vector<Entry> hwDefaults;
    for (std::size_t i = 0; i < kParamCount; ++i)
        hwDefaults.push_back ({ kParams[i].id, defaultValue (i) });
    CHECK_FALSE (isEngineUnitState (hwDefaults));
    auto r = fromEntries (1, hwDefaults, Strictness::lenient);
    REQUIRE (r.ok);
    CHECK (r.version == 2);
    CHECK (r.values == defaults());

    auto edited = hwDefaults;
    for (auto& e : edited)
        if (e.id == pid::lpfCutoff)
            e.value = 100.0;
    r = fromEntries (1, edited, Strictness::lenient);
    CHECK (r.values[*indexOf (pid::lpfCutoff)] == 100.0f);

    // A full engine-unit session (pre-#83 defaults) is recognised as such.
    const std::vector<Entry> engineDefaults = {
        { pid::osc1Freq, 0 },   { pid::osc1Fine, 0 },  { pid::osc1Shape, 0.5 }, { pid::osc1Pw, 0.5 }, { pid::osc1Level, 0.8 },
        { pid::osc2Freq, 0 },   { pid::osc2Fine, 0 },  { pid::osc2Shape, 0.5 }, { pid::osc2Pw, 0.5 }, { pid::osc2Level, 0 },
        { pid::subLevel, 0 },   { pid::noiseLevel, 0 }, { pid::lpfCutoff, 8000 }, { pid::lpfRes, 0 },
        { pid::lpfEnvAmt, 0 },  { pid::lpfKeyTrack, 0 }, { pid::hpfCutoff, 20 }, { pid::hpfRes, 0 },
        { pid::fenvA, 0.002 },  { pid::fenvD, 0.4 },   { pid::fenvS, 0 },      { pid::fenvR, 0.3 },
        { pid::aenvA, 0.002 },  { pid::aenvD, 0.4 },   { pid::aenvS, 1 },      { pid::aenvR, 0.3 },
        { pid::masterVolume, 0.7 }, { pid::pmFenvAmt, 0 }, { pid::pmOsc2Amt, 0 }, { pid::slop, 0 },
        { pid::lfoFreq, 2 },    { pid::lfoInitialAmt, 0 },
    };
    CHECK (isEngineUnitState (engineDefaults));
    r = fromEntries (1, engineDefaults, Strictness::lenient);
    CHECK (r.version == 1);
    CHECK (hw::cutoffHz (r.values[*indexOf (pid::lpfCutoff)]) == Catch::Approx (8000.0f).epsilon (1e-4));
    CHECK (r.values[*indexOf (pid::osc1Fine)] == Catch::Approx (127.0f));
    // One value outside the old engine range is enough to mean hardware units.
    auto mixed = engineDefaults;
    mixed.push_back ({ pid::aenvS, 127 });
    CHECK_FALSE (isEngineUnitState (mixed));
    // Below an old minimum counts too: HPF 0 could not exist in the 20 Hz-20 kHz layout.
    auto lowOnly = engineDefaults;
    for (auto& e : lowOnly)
        if (e.id == pid::hpfCutoff)
            e.value = 0.0;
    CHECK_FALSE (isEngineUnitState (lowOnly));
    CHECK_FALSE (isEngineUnitState ({})); // nothing to judge by
}

TEST_CASE ("Current-version state loads unchanged; lenient load repairs bad data", "[state]")
{
    auto v = defaults();
    v[*indexOf (pid::lpfCutoff)] = 100.0f;
    std::vector<Entry> e;
    for (std::size_t i = 0; i < kParamCount; ++i)
        e.push_back ({ kParams[i].id, v[i] });
    auto r = fromEntries (kCurrentVersion, e, Strictness::lenient);
    REQUIRE (r.ok);
    CHECK (r.values == v);

    r = fromEntries (kCurrentVersion,
                     { { pid::lpfRes, 999 }, { "no_such_param", 1 }, { pid::slop, NAN }, { pid::lfoShape, 2.4 },
                       { pid::subLevel, 10 }, { pid::subLevel, 20 } },
                     Strictness::lenient);
    REQUIRE (r.ok);
    CHECK (r.values[*indexOf (pid::lpfRes)] == 255.0f);              // clamped
    CHECK (r.values[*indexOf (pid::slop)] == defaultValue (*indexOf (pid::slop))); // NaN -> default
    CHECK (r.values[*indexOf (pid::lfoShape)] == 2.0f);              // choice rounded
    CHECK (r.values[*indexOf (pid::subLevel)] == 20.0f);             // last duplicate wins
    CHECK (r.unknownIds == std::vector<std::string> { "no_such_param" });
    CHECK_FALSE (fromEntries (0, {}, Strictness::lenient).ok);       // no version 0
    CHECK (fromEntries (kCurrentVersion + 1, {}, Strictness::lenient).ok); // newer session: best effort
}

TEST_CASE ("Preset text round-trips exactly at 6 decimals", "[state]")
{
    auto v = defaults();
    v[*indexOf (pid::lpfCutoff)] = 73.125f;
    v[*indexOf (pid::osc2Fine)] = 3.5f;
    v[*indexOf (pid::lfoShape)] = 4.0f;
    v[*indexOf (pid::vintageMode)] = 1.0f;
    const auto text = writePresetText (v, "Slow Fog \xE2\x80\x94 pad");
    const auto r = parsePresetText (text);
    REQUIRE (r.ok);
    CHECK (r.name == "Slow Fog \xE2\x80\x94 pad");
    CHECK (r.version == kCurrentVersion);
    for (std::size_t i = 0; i < kParamCount; ++i)
        CHECK (r.values[i] == Catch::Approx (v[i]).margin (1e-6));
    CHECK (writePresetText (r.values, r.name) == text); // stable
    // Windows line endings and a version-1 preset are accepted.
    std::string crlf;
    for (char c : text)
        crlf += c == '\n' ? std::string ("\r\n") : std::string (1, c);
    CHECK (parsePresetText (crlf).ok);
    const auto old = parsePresetText ("NOCTURNE-PRESET 1\nname Old\nlpf_cutoff 1000\naenv_attack 0.5\n");
    REQUIRE (old.ok);
    CHECK (hw::cutoffHz (old.values[*indexOf (pid::lpfCutoff)]) == Catch::Approx (1000.0f).epsilon (1e-4));
    CHECK (hw::envSeconds (old.values[*indexOf (pid::aenvA)]) == Catch::Approx (0.5f).epsilon (1e-4));
}

TEST_CASE ("Malformed preset files are rejected", "[state]")
{
    const auto good = validPreset();
    REQUIRE (parsePresetText (good).ok);
    const std::vector<std::pair<const char*, std::string>> bad = {
        { "empty", "" },
        { "only newlines", "\n\n\n" },
        { "wrong magic", withLine (good, "NOCTURNE-PRESET", "NOCTURNE-PATCH") },
        { "no version", withLine (good, "NOCTURNE-PRESET 3", "NOCTURNE-PRESET") },
        { "version 0", withLine (good, "NOCTURNE-PRESET 3", "NOCTURNE-PRESET 0") },
        { "newer version", withLine (good, "NOCTURNE-PRESET 3", "NOCTURNE-PRESET 4") },
        { "version text", withLine (good, "NOCTURNE-PRESET 3", "NOCTURNE-PRESET two") },
        { "version negative", withLine (good, "NOCTURNE-PRESET 3", "NOCTURNE-PRESET -2") },
        { "missing name", withLine (good, "name Night Mist\n", "") },
        { "two names", withLine (good, "name Night Mist\n", "name A\nname B\n") },
        { "control char in name", withLine (good, "Night Mist", std::string ("Night\x01Mist")) },
        { "name too long", withLine (good, "Night Mist", std::string (65, 'x')) },
        { "empty name", withLine (good, "name Night Mist", "name ") },
        { "truncated UTF-8", withLine (good, "Night Mist", std::string ("Night \xC3")) },
        { "overlong UTF-8", withLine (good, "Night Mist", std::string ("\xC0\xAF")) },
        { "UTF-8 surrogate", withLine (good, "Night Mist", std::string ("\xED\xA0\x80")) },
        { "stray continuation", withLine (good, "Night Mist", std::string ("a\x80" "b")) },
        { "duplicate id", good + "lpf_cutoff 10\n" },
        { "nan", withLine (good, "lpf_cutoff 164", "lpf_cutoff nan") },
        { "inf", withLine (good, "lpf_cutoff 164", "lpf_cutoff inf") },
        { "huge exponent", withLine (good, "lpf_cutoff 164", "lpf_cutoff 1e9999") },
        { "above range", withLine (good, "lpf_cutoff 164", "lpf_cutoff 165") },
        { "below range", withLine (good, "lpf_cutoff 164", "lpf_cutoff -1") },
        { "trailing junk", withLine (good, "lpf_cutoff 164", "lpf_cutoff 164x") },
        { "two values", withLine (good, "lpf_cutoff 164", "lpf_cutoff 1 2") },
        { "no value", withLine (good, "lpf_cutoff 164", "lpf_cutoff") },
        { "empty value", withLine (good, "lpf_cutoff 164", "lpf_cutoff ") },
        { "bare dot", withLine (good, "lpf_cutoff 164", "lpf_cutoff .") },
        { "uppercase id", withLine (good, "lpf_cutoff 164", "LPF_cutoff 164") },
        { "leading space", withLine (good, "lpf_cutoff 164", " lpf_cutoff 164") },
        { "line too long", good + "x " + std::string (300, '1') + "\n" },
        { "too large", good + std::string (70 * 1024, '\n') },
    };
    for (const auto& [why, text] : bad)
    {
        INFO (why);
        const auto r = parsePresetText (text);
        CHECK_FALSE (r.ok);
        CHECK_FALSE (r.error.empty());
    }
    // Line limit boundary: exactly kMaxLines lines load, one more is rejected.
    std::string many = "NOCTURNE-PRESET 2\nname x\n"; // version 2: no sequence lines
    for (std::size_t i = 2; i < kMaxLines; ++i)
        many += "u" + std::to_string (i) + " 1\n";
    CHECK (parsePresetText (many).ok);
    CHECK_FALSE (parsePresetText (many + "u_last 1\n").ok);
    // Name length boundary and valid multi-byte names.
    CHECK (parsePresetText (withLine (good, "Night Mist", std::string (64, 'x'))).ok);
    CHECK (parsePresetText (withLine (good, "Night Mist", "\xE5\xA4\x9C\xE6\x83\xB3\xE6\x9B\xB2 \xF0\x9F\x8C\x99")).ok);
}

TEST_CASE ("Unknown parameters in a preset are reported, not fatal", "[state]")
{
    const auto r = parsePresetText (validPreset() + "future_param 3\n");
    REQUIRE (r.ok);
    CHECK (r.unknownIds == std::vector<std::string> { "future_param" });
}

TEST_CASE ("Number parsing is exact enough and locale-free", "[state]")
{
    double v = 0;
    CHECK ((detail::parseNumber ("12.5", v) && v == 12.5));
    CHECK ((detail::parseNumber ("-0.25", v) && v == -0.25));
    CHECK ((detail::parseNumber ("+3", v) && v == 3.0));
    CHECK ((detail::parseNumber ("1e2", v) && v == 100.0));
    CHECK ((detail::parseNumber ("2.5E-1", v) && v == Catch::Approx (0.25)));
    CHECK_FALSE (detail::parseNumber ("1,5", v));
    CHECK_FALSE (detail::parseNumber ("1e", v));
    CHECK_FALSE (detail::parseNumber ("--1", v));
    CHECK_FALSE (detail::parseNumber ("0x10", v));
    CHECK (detail::formatNumber (73.125) == "73.125");
    CHECK (detail::formatNumber (0.0) == "0");
    CHECK (detail::formatNumber (-0.5) == "-0.5");
    CHECK (detail::formatNumber (164.0) == "164");
}

TEST_CASE ("Fuzz: mutated and random preset data never crashes or yields out-of-range values", "[state][fuzz]")
{
    std::mt19937 rng (0x4E4F43); // fixed seed: reproducible
    const auto good = validPreset();
    const std::string alphabet = "NOCTURNE-PRESET 0123456789.eE+-_ \n\rname\x01\xff";
    int accepted = 0;
    for (int iter = 0; iter < 20000; ++iter)
    {
        std::string s;
        if (iter % 4 == 0)
        {
            const int n = (int) (rng() % 600);
            for (int i = 0; i < n; ++i)
                s += (iter % 8 == 0) ? static_cast<char> (rng() & 0xff) : alphabet[rng() % alphabet.size()];
        }
        else
        {
            s = good;
            const int edits = 1 + (int) (rng() % 6);
            for (int e = 0; e < edits && ! s.empty(); ++e)
            {
                const auto pos = rng() % s.size();
                switch (rng() % 4)
                {
                    case 0: s[pos] = static_cast<char> (rng() & 0xff); break;
                    case 1: s.erase (pos, 1 + rng() % 8); break;
                    case 2: s.insert (pos, 1, alphabet[rng() % alphabet.size()]); break;
                    default: s.resize (pos); break;
                }
            }
        }
        const auto r = parsePresetText (s);
        if (! r.ok)
        {
            CHECK_FALSE (r.error.empty());
            continue;
        }
        ++accepted;
        for (std::size_t i = 0; i < kParamCount; ++i)
        {
            const float x = r.values[i];
            if (! (std::isfinite (x) && x >= kParams[i].min && x <= kParams[i].max))
                FAIL ("out-of-range value for " << kParams[i].id << " = " << x);
            if (kParams[i].kind != Kind::continuous && x != std::round (x))
                FAIL ("non-integer stepped value for " << kParams[i].id);
        }
    }
    CHECK (accepted > 100);   // the fuzzer also exercises the accept path
    CHECK (accepted < 20000); // and the reject path
}
