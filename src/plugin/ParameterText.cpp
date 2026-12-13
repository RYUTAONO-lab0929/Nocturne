#include "ParameterText.h"

#include <cmath>

#include "dsp/params/HardwareMapping.h"
#include "state/ParameterSchema.h"

namespace nocturne
{
namespace hw = dsp::hw;
namespace
{
/** `v` with exactly `decimals` places (juce::String (double, 0) would print full precision). */
juce::String fixed (double v, int decimals)
{
    return decimals <= 0 ? juce::String (juce::roundToInt (v)) : juce::String (v, decimals);
}

/** `v` with `decimals` places, trailing zeros (and a trailing point) removed. */
juce::String trimmed (double v, int decimals)
{
    auto s = fixed (v, decimals);
    if (s.containsChar ('.'))
        s = s.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
    if (s == "-0")
        s = "0";
    return s;
}

/** 3 significant digits: 1.23, 12.3, 123. */
juce::String threeDigits (double v)
{
    const auto a = std::abs (v);
    return fixed (v, a < 10.0 ? 2 : a < 100.0 ? 1 : 0);
}

juce::String signedText (double v, int decimals)
{
    const auto s = trimmed (v, decimals);
    return v > 0.0 && s != "0" ? "+" + s : s;
}

float number (const juce::String& text)
{
    return text.retainCharacters ("0123456789.-+eE").getFloatValue();
}

float envValueFromSeconds (float s)
{
    return 127.0f * std::log (s / hw::kEnvMinSeconds) / std::log (hw::kEnvMaxSeconds / hw::kEnvMinSeconds);
}

float glideValueFromSeconds (float s)
{
    if (s <= 0.0f)
        return 0.0f;
    return 127.0f * std::log (s / 0.001f) / std::log (hw::kGlideMaxSeconds / 0.001f);
}

/** "12 ms", "1.5 s" or a bare number (milliseconds) -> seconds. */
float seconds (const juce::String& text)
{
    const auto t = text.toLowerCase();
    const auto n = number (t);
    if (t.contains ("ms"))
        return n * 0.001f;
    if (t.containsChar ('s'))
        return n;
    return n * 0.001f;
}

juce::String timeText (float s)
{
    if (s < 1.0f)
        return threeDigits (s * 1000.0) + " ms";
    return threeDigits (s) + " s";
}
} // namespace

juce::String midiNoteName (int noteNumber)
{
    return juce::MidiMessage::getMidiNoteName (juce::jlimit (0, 127, noteNumber), true, true, 4);
}

int midiNoteFromText (const juce::String& text)
{
    const auto t = text.trim().toUpperCase();
    if (t.isEmpty())
        return -1;
    if (juce::CharacterFunctions::isDigit (t[0]))
        return t.getIntValue();
    static constexpr int pitchClass[] = { 9, 11, 0, 2, 4, 5, 7 }; // A B C D E F G
    if (t[0] < 'A' || t[0] > 'G')
        return -1;
    int note = pitchClass[t[0] - 'A'];
    int i = 1;
    if (t[i] == '#')
        ++note, ++i;
    else if (t[i] == 'B')
        --note, ++i;
    const auto octave = t.substring (i).trim();
    if (octave.isEmpty() || ! octave.containsOnly ("-0123456789"))
        return -1;
    return note + (octave.getIntValue() + 1) * 12; // C4 = 60
}

ValueUnit valueUnitFor (std::string_view id) noexcept
{
    using U = ValueUnit;
    if (id == pid::lpfCutoff || id == pid::hpfCutoff)
        return U::hertz;
    for (const char* t : { pid::fenvA, pid::fenvD, pid::fenvR, pid::aenvA, pid::aenvD, pid::aenvR })
        if (id == t)
            return U::envTime;
    if (id == pid::glideRate)
        return U::glideTime;
    if (id == pid::osc1Fine || id == pid::osc2Fine)
        return U::cents;
    if (id == pid::osc1Freq || id == pid::osc2Freq)
        return U::oscSemitones;
    if (id == pid::pbendRange)
        return U::semitones;
    for (const char* b : { pid::lpfEnvAmt, pid::hpfEnvAmt, pid::pmFenvAmt, pid::pmOsc2Amt, pid::atAmount })
        if (id == b)
            return U::bipolarPercent;
    if (id == pid::masterVolume)
        return U::percent;
    for (const char* n : pid::chordNotes)
        if (id == n)
            return U::midiNote;
    return U::raw;
}

juce::String valueToText (ValueUnit unit, float v, bool stepped)
{
    switch (unit)
    {
        case ValueUnit::hertz:
        {
            const auto hz = hw::cutoffHz (v);
            return hz >= 1000.0f ? threeDigits (hz / 1000.0) + " kHz" : threeDigits (hz) + " Hz";
        }
        case ValueUnit::envTime: return timeText (hw::envSeconds (v));
        case ValueUnit::glideTime: return hw::glideSeconds (v) <= 0.0f ? juce::String ("Off") : timeText (hw::glideSeconds (v));
        case ValueUnit::cents: return signedText (hw::fineCents (v), 1) + " ct";
        case ValueUnit::oscSemitones: return signedText (hw::freqSemitones (v), 0) + " st";
        case ValueUnit::semitones: return juce::String (juce::roundToInt (v)) + " st";
        case ValueUnit::bipolarPercent: return signedText (hw::bipolar (v) * 100.0f, 1) + " %";
        case ValueUnit::percent: return trimmed (std::round (v * 100.0f), 0) + " %";
        case ValueUnit::midiNote: return midiNoteName (juce::roundToInt (v));
        case ValueUnit::raw: break;
    }
    return stepped ? juce::String (juce::roundToInt (v)) : trimmed (v, 1);
}

std::optional<float> parseValueText (ValueUnit unit, const juce::String& text)
{
    const auto t = text.trim().toLowerCase();
    if (unit == ValueUnit::glideTime && t.startsWith ("off"))
        return 0.0f;
    if (unit == ValueUnit::midiNote)
    {
        const auto n = midiNoteFromText (t);
        if (n < 0)
            return std::nullopt;
        return (float) juce::jlimit (0, 127, n);
    }
    // A number must come first (optional sign or point): "-12 st", ".5 s", "1.5k".
    const auto body = t.trimCharactersAtStart ("+-").trimStart();
    if (! (juce::CharacterFunctions::isDigit (body[0])
           || (body[0] == '.' && juce::CharacterFunctions::isDigit (body[1]))))
        return std::nullopt;
    return textToValueUnchecked (unit, t);
}

float textToValue (ValueUnit unit, const juce::String& text)
{
    if (const auto v = parseValueText (unit, text))
        return *v;
    // Host-typed text that does not parse: the default for notes (C4), else the range minimum.
    return unit == ValueUnit::midiNote ? 60.0f : 0.0f;
}

float textToValueUnchecked (ValueUnit unit, const juce::String& text)
{
    const auto t = text.trim().toLowerCase();
    switch (unit)
    {
        case ValueUnit::hertz:
        {
            auto hz = number (t);
            if (t.contains ("k"))
                hz *= 1000.0f;
            return 164.0f + 12.0f * std::log2 (juce::jmax (1.0e-3f, hz) / hw::kCutoffTopHz);
        }
        case ValueUnit::envTime: return envValueFromSeconds (juce::jmax (hw::kEnvMinSeconds, seconds (t)));
        case ValueUnit::glideTime: return t.startsWith ("off") ? 0.0f : glideValueFromSeconds (seconds (t));
        case ValueUnit::cents: return 127.0f + number (t) / 50.0f * 127.0f;
        case ValueUnit::oscSemitones: return number (t) + hw::kFreqUnison;
        case ValueUnit::semitones: return number (t);
        case ValueUnit::bipolarPercent: return 127.0f + number (t) / 100.0f * 127.0f;
        case ValueUnit::percent: return number (t) / 100.0f;
        case ValueUnit::midiNote: return (float) juce::jlimit (0, 127, juce::jmax (0, midiNoteFromText (t)));
        case ValueUnit::raw: break;
    }
    return number (t);
}

juce::AudioParameterFloatAttributes floatTextAttributes (std::string_view paramId, bool stepped)
{
    const auto unit = valueUnitFor (paramId);
    return juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction ([unit, stepped] (float v, int maxLength) {
            const auto s = valueToText (unit, v, stepped);
            return maxLength > 0 ? s.substring (0, maxLength) : s;
        })
        .withValueFromStringFunction ([unit] (const juce::String& text) { return textToValue (unit, text); });
}
} // namespace nocturne
