// Display text for the float parameters (NOC-GUI-003, #52), shown by the host
// and by the gold knobs' value read-out, and its inverse for typed-in values.
//
// Parameters keep their hardware value space (OM p.79-80); the text shows the
// engine unit that value maps to in dsp/params/HardwareMapping.h (Hz, ms/s,
// cents, semitones, %, note names). Those curves are INFERRED, so the text describes what
// Nocturne's engine does, not a measured Prophet-6 value. Parameters without a
// physical unit show their hardware value.
#pragma once

#include <optional>
#include <string_view>

#include <juce_audio_processors/juce_audio_processors.h>

namespace nocturne
{
enum class ValueUnit
{
    raw,            // hardware value (integers for stepped parameters, else up to 1 decimal)
    hertz,          // filter cutoff
    envTime,        // envelope attack/decay/release
    glideTime,      // glide rate, 0 = off
    cents,          // oscillator fine
    oscSemitones,   // oscillator frequency, relative to the played note
    semitones,      // pitch wheel range
    bipolarPercent, // 0-254 bipolar amounts, 127 = 0 %
    percent,        // 0..1 values (master volume)
    midiNote        // 0-127 MIDI note numbers (chord memory), shown as C4 = 60
};

/** "C4" for 60, "C#4" for 61, "C-1" for 0, "G9" for 127 (sharps; clamped to 0..127). */
juce::String midiNoteName (int noteNumber);
/** Inverse of midiNoteName; also accepts flats ("Db4") and bare note numbers. -1 if unparseable. */
int midiNoteFromText (const juce::String&);

ValueUnit valueUnitFor (std::string_view paramId) noexcept;

juce::String valueToText (ValueUnit, float value, bool stepped);
/** Inverse of valueToText (units optional: "1.5k", "1500 Hz", "20 ms", "2 s", "-25%", "E3").
    Not clamped. nullopt if the text does not parse: it must start with a number
    (optional sign), or be a note name / note number for notes, or "Off" for glide. */
std::optional<float> parseValueText (ValueUnit, const juce::String& text);
/** parseValueText for the host (it must return a number): text that does not parse
    gives the range minimum, or C4 (60, the default) for note parameters. The gold
    knobs use parseValueText instead and ignore such text. */
float textToValue (ValueUnit, const juce::String& text);
/** The conversion itself, without the parse check. */
float textToValueUnchecked (ValueUnit, const juce::String& text);

/** Attributes with the string/value functions for parameter `paramId`. */
juce::AudioParameterFloatAttributes floatTextAttributes (std::string_view paramId, bool stepped);
} // namespace nocturne
