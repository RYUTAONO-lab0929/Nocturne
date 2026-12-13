// Nocturne — versioned state, migration and preset files (NOC-STATE-001).
//
// JUCE-free so it can be unit- and fuzz-tested without the plug-in.
//
// State versions:
//   1  development builds. Before PR #83 values were engine units (Hz,
//      seconds, -1..1, 0..1, semitones, cents); builds from #83 until this
//      change still wrote "1" but already used hardware units. The two are
//      told apart by value ranges (isEngineUnitState).
//   2  hardware program units (docs/specs/PARAMETER_MAPPING.md).
//   3  adds the step sequence (NOC-SEQ-002, #49): the SEQUENCE element in
//      sessions, seq_length / seq_step lines in presets (SequenceFormat.h).
//      Parameter values are unchanged from 2; older states load an empty
//      sequence.
//
// Two strictness levels:
//   lenient  DAW session state. Never refuse a session: unknown IDs are
//            skipped, out-of-range values clamped, the last duplicate wins,
//            non-finite values fall back to the default.
//   strict   preset files (external data). Any malformed content rejects the
//            whole file; unknown IDs are only reported (forward compatibility).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ParameterSchema.h"
#include "SequenceFormat.h"

namespace nocturne::state
{
inline constexpr int kCurrentVersion = 3;
/** First version that carries the step sequence. */
inline constexpr int kSequenceVersion = 3;
inline constexpr int kFirstVersion = 1;

enum class Strictness
{
    lenient,
    strict
};

struct Entry
{
    std::string id;
    double value;
};

struct LoadResult
{
    bool ok = false;
    std::string error;
    int version = 0;
    std::string name;
    ParamValues values = defaults();
    std::vector<std::string> unknownIds;
    /** The step sequence (empty for versions before kSequenceVersion). */
    dsp::SeqPattern sequence;
};

/** Switches that are actions, not part of a sound: never automatable, always
    loaded off and written as 0, so no session, undo or preset reopens them
    (Chord Learn; the sequencer's Record, Rest/Tie and Step Back, #49). */
inline bool isActionParam (std::size_t i) noexcept
{
    const std::string_view id = kParams[i].id;
    return id == pid::chordLearn || id == pid::seqRecord || id == pid::seqRestTie || id == pid::seqStepBack;
}

// ---------------------------------------------------------------- migration

/** Converts one version-1 value (engine units) to version 2 (hardware units).
    Values whose meaning did not change are returned unchanged. */
inline double migrateV1ToV2 (std::string_view id, double v) noexcept
{
    using std::log;
    using std::log2;
    const auto is = [&] (std::initializer_list<const char*> ids) {
        for (auto* s : ids)
            if (id == s)
                return true;
        return false;
    };
    if (is ({ pid::osc1Freq, pid::osc2Freq }))
        return v + dsp::hw::kFreqUnison; // semitones -> 0..60
    if (is ({ pid::osc1Fine, pid::osc2Fine }))
        return v / 50.0 * 127.0 + 127.0; // cents -> 0..254
    if (is ({ pid::osc1Shape, pid::osc2Shape }))
        return v * 254.0;
    if (is ({ pid::osc1Pw, pid::osc2Pw }))
        return (v - 0.05) / 0.9 * 255.0;
    if (is ({ pid::osc1Level, pid::osc2Level, pid::subLevel, pid::noiseLevel, pid::fenvS, pid::aenvS, pid::slop }))
        return v * 127.0;
    if (is ({ pid::lpfCutoff, pid::hpfCutoff }))
        return v > 0.0 ? 164.0 + 12.0 * log2 (v / dsp::hw::kCutoffTopHz) : 0.0;
    if (is ({ pid::lpfRes, pid::hpfRes, pid::lfoInitialAmt }))
        return v * 255.0;
    if (is ({ pid::lpfEnvAmt, pid::pmFenvAmt, pid::pmOsc2Amt }))
        return v * 127.0 + 127.0;
    if (is ({ pid::lpfKeyTrack }))
        return std::round (v * 2.0); // 0..1 float -> Off/Half/Full
    if (is ({ pid::fenvA, pid::fenvD, pid::fenvR, pid::aenvA, pid::aenvD, pid::aenvR }))
        return v > 0.0 ? 127.0 * log (v / dsp::hw::kEnvMinSeconds) / log (dsp::hw::kEnvMaxSeconds / dsp::hw::kEnvMinSeconds)
                       : 0.0;
    if (is ({ pid::lfoFreq }))
        return v > 0.0 ? 254.0 * log (v / dsp::hw::kLfoMinHz) / log (dsp::hw::kLfoMaxHz / dsp::hw::kLfoMinHz) : 0.0;
    return v; // master volume, switches, LFO shape: unchanged
}

/** Ranges of the engine-unit layout used before PR #83 (min, max). */
inline bool engineUnitRange (std::string_view id, double& lo, double& hi) noexcept
{
    struct R { const char* id; double lo, hi; };
    static constexpr R kOld[] = {
        { pid::osc1Freq, -24, 24 }, { pid::osc2Freq, -24, 24 }, { pid::osc1Fine, -50, 50 }, { pid::osc2Fine, -50, 50 },
        { pid::osc1Shape, 0, 1 }, { pid::osc2Shape, 0, 1 }, { pid::osc1Pw, 0.05, 0.95 }, { pid::osc2Pw, 0.05, 0.95 },
        { pid::osc1Level, 0, 1 }, { pid::osc2Level, 0, 1 }, { pid::subLevel, 0, 1 }, { pid::noiseLevel, 0, 1 },
        { pid::lpfCutoff, 20, 20000 }, { pid::hpfCutoff, 20, 20000 }, { pid::lpfRes, 0, 1 }, { pid::hpfRes, 0, 1 },
        { pid::lpfEnvAmt, -1, 1 }, { pid::lpfKeyTrack, 0, 1 }, { pid::fenvA, 0.0005, 20 }, { pid::aenvA, 0.0005, 20 },
        { pid::fenvD, 0.001, 20 }, { pid::fenvR, 0.001, 20 }, { pid::aenvD, 0.001, 20 }, { pid::aenvR, 0.001, 20 },
        { pid::fenvS, 0, 1 }, { pid::aenvS, 0, 1 }, { pid::pmFenvAmt, -1, 1 }, { pid::pmOsc2Amt, -1, 1 },
        { pid::slop, 0, 1 }, { pid::lfoFreq, 0.05, 500 }, { pid::lfoInitialAmt, 0, 1 },
    };
    for (const auto& r : kOld)
        if (id == r.id)
        {
            lo = r.lo;
            hi = r.hi;
            return true;
        }
    return false;
}

/** True when a version-1 state is in engine units: every value whose meaning
    changed lies inside its old engine range. A hardware-unit state (written by
    builds from PR #83 on, still labelled 1) falls outside at least one of them
    in practice: e.g. HPF cutoff 0 < 20 Hz, sustain 127 > 1, fine 127 > 50. */
inline bool isEngineUnitState (const std::vector<Entry>& entries) noexcept
{
    int checked = 0;
    for (const auto& e : entries)
    {
        double lo = 0, hi = 0;
        if (! engineUnitRange (e.id, lo, hi) || ! std::isfinite (e.value))
            continue;
        if (e.value < lo - 1e-6 || e.value > hi + 1e-6)
            return false;
        ++checked;
    }
    return checked > 0;
}

inline double migrate (std::string_view id, double v, int fromVersion) noexcept
{
    if (fromVersion < 2)
        v = migrateV1ToV2 (id, v);
    return v;
}

// ---------------------------------------------------------------- entries -> values

/** Builds a complete value set from (id, value) pairs saved by `version`.
    IDs missing from the input keep their defaults. */
inline LoadResult fromEntries (int version, const std::vector<Entry>& entries, Strictness strictness)
{
    LoadResult r;
    r.version = version;
    const bool strict = strictness == Strictness::strict;
    if (version < kFirstVersion || (strict && version > kCurrentVersion))
    {
        r.error = "unsupported version " + std::to_string (version);
        return r;
    }
    // Version 1 written by builds from PR #83 on is already in hardware units.
    if (version == 1 && ! isEngineUnitState (entries))
        version = 2;
    r.version = version;
    std::array<bool, kParamCount> seen {};
    for (const auto& e : entries)
    {
        const auto idx = indexOf (e.id);
        if (! idx)
        {
            r.unknownIds.push_back (e.id);
            continue;
        }
        const auto& spec = kParams[*idx];
        if (seen[*idx] && strict)
        {
            r.error = "duplicate parameter " + e.id;
            return r;
        }
        seen[*idx] = true;
        double v = migrate (e.id, e.value, version);
        if (! std::isfinite (v))
        {
            if (strict)
            {
                r.error = "non-finite value for " + e.id;
                return r;
            }
            v = defaultValue (*idx);
        }
        if (v < spec.min || v > spec.max)
        {
            // Strict files must be in range; allow a tiny tolerance for decimal round-off.
            const double tol = 1e-4 * (spec.max - spec.min);
            if (strict && (v < spec.min - tol || v > spec.max + tol))
            {
                r.error = "value out of range for " + e.id;
                return r;
            }
            v = std::fmin (std::fmax (v, (double) spec.min), (double) spec.max);
        }
        if (spec.kind != Kind::continuous)
            v = std::round (v);
        r.values[*idx] = static_cast<float> (v);
    }
    // Actions, not part of a sound: no session, undo or preset ever reopens
    // Chord Learn or sequencer recording.
    for (std::size_t i = 0; i < kParamCount; ++i)
        if (isActionParam (i))
            r.values[i] = 0.0f;
    r.ok = true;
    return r;
}

// ---------------------------------------------------------------- preset text

inline constexpr std::string_view kPresetMagic = "NOCTURNE-PRESET";
inline constexpr std::size_t kMaxPresetBytes = 64 * 1024;
inline constexpr std::size_t kMaxLineBytes = 256;
inline constexpr std::size_t kMaxNameBytes = 64;
inline constexpr std::size_t kMaxLines = 1024;

namespace detail
{
/** Locale-independent decimal parser: [+-]digits[.digits][(e|E)[+-]digits]. */
inline bool parseNumber (std::string_view s, double& out) noexcept
{
    if (s.empty() || s.size() > 32)
        return false;
    std::size_t i = 0;
    bool neg = false;
    if (s[i] == '+' || s[i] == '-')
        neg = s[i++] == '-';
    double mant = 0.0;
    int digits = 0, fracDigits = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        mant = mant * 10.0 + (s[i++] - '0'), ++digits;
    if (i < s.size() && s[i] == '.')
    {
        ++i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9')
            mant = mant * 10.0 + (s[i++] - '0'), ++digits, ++fracDigits;
    }
    if (digits == 0)
        return false;
    int exp = 0;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E'))
    {
        ++i;
        bool eneg = false;
        if (i < s.size() && (s[i] == '+' || s[i] == '-'))
            eneg = s[i++] == '-';
        int edigits = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9' && edigits < 4)
            exp = exp * 10 + (s[i++] - '0'), ++edigits;
        if (edigits == 0)
            return false;
        exp = eneg ? -exp : exp;
    }
    if (i != s.size())
        return false;
    out = (neg ? -mant : mant) * std::pow (10.0, exp - fracDigits);
    return true;
}

/** Fixed 6-decimal, locale-independent formatting of |v| < 1e9. */
inline std::string formatNumber (double v)
{
    const auto scaled = static_cast<long long> (std::llround (std::fabs (v) * 1e6));
    std::string s = (v < 0 && scaled != 0 ? "-" : "") + std::to_string (scaled / 1000000);
    auto frac = std::to_string (scaled % 1000000);
    frac.insert (0, 6 - frac.size(), '0');
    while (! frac.empty() && frac.back() == '0')
        frac.pop_back();
    return frac.empty() ? s : s + "." + frac;
}

/** True when `a` and `b` are the same 32-bit pattern (so -0 differs from 0). */
inline bool sameBits (float a, float b) noexcept { return std::memcmp (&a, &b, sizeof (float)) == 0; }

/** Text that parses back (parseNumber) to exactly `v`, bit for bit, so a preset
    written and read again holds identical values (#55):
      - the shortest of 6..12 fixed decimals that does (values that need no more
        than six are written as formatNumber always wrote them), for |v| < 1e6;
      - otherwise (tiny values such as 1e-7, subnormals, large values) the
        shortest decimal exponent form with 1..12 significant digits,
        "1.4e-45", which parseNumber has always read;
      - negative zero as "-0".
    Non-finite values (never in a parameter) are written as "0". */
inline std::string formatFloatExact (float v)
{
    if (! std::isfinite (v))
        return "0";
    if (v == 0.0f)
        return std::signbit (v) ? "-0" : "0";
    const auto roundTrips = [v] (const std::string& text) {
        double back = 0.0;
        return parseNumber (text, back) && sameBits (static_cast<float> (back), v);
    };
    const double mag = std::fabs ((double) v);
    if (mag < 1.0e6)
        for (int decimals = 6; decimals <= 12; ++decimals)
        {
            const auto scale = (long long) std::llround (std::pow (10.0, decimals));
            const auto scaled = static_cast<long long> (std::llround (mag * (double) scale));
            if (scaled == 0)
                continue;
            std::string s = (v < 0 ? "-" : "") + std::to_string (scaled / scale);
            auto frac = std::to_string (scaled % scale);
            frac.insert (0, (std::size_t) decimals - frac.size(), '0');
            while (! frac.empty() && frac.back() == '0')
                frac.pop_back();
            s = frac.empty() ? s : s + "." + frac;
            if (roundTrips (s))
                return s;
        }
    // Exponent form: d[.ddd]e<exp>, the fewest significant digits that round-trip.
    std::string last;
    const int exp10 = (int) std::floor (std::log10 (mag));
    for (int digits = 1; digits <= 12; ++digits)
        for (int e : { exp10, exp10 - 1, exp10 + 1 }) // log10 may be off by one at the edges
        {
            const double scaled = mag / std::pow (10.0, e - (digits - 1));
            auto m = (long long) std::llround (scaled);
            if (m <= 0)
                continue;
            auto mantissa = std::to_string (m);
            if ((int) mantissa.size() != digits)
                continue; // not this exponent
            std::string s = (v < 0 ? "-" : "") + mantissa.substr (0, 1);
            auto rest = mantissa.substr (1);
            while (! rest.empty() && rest.back() == '0')
                rest.pop_back();
            if (! rest.empty())
                s += "." + rest;
            s += "e" + std::to_string (e);
            last = s;
            if (roundTrips (s))
                return s;
        }
    return last;
}

inline bool isIdChar (char c) noexcept { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }

/** Well-formed UTF-8 (no overlongs, surrogates or code points > U+10FFFF). */
inline bool isValidUtf8 (std::string_view s) noexcept
{
    std::size_t i = 0;
    while (i < s.size())
    {
        const auto c = static_cast<unsigned char> (s[i]);
        int extra = 0;
        std::uint32_t cp = 0;
        if (c < 0x80) { ++i; continue; }
        if (c >= 0xC2 && c <= 0xDF) { extra = 1; cp = c & 0x1Fu; }
        else if (c >= 0xE0 && c <= 0xEF) { extra = 2; cp = c & 0x0Fu; }
        else if (c >= 0xF0 && c <= 0xF4) { extra = 3; cp = c & 0x07u; }
        else return false;
        if (i + (std::size_t) extra >= s.size()) // truncated sequence
            return false;
        for (int k = 1; k <= extra; ++k)
        {
            const auto cc = static_cast<unsigned char> (s[i + (std::size_t) k]);
            if ((cc & 0xC0u) != 0x80u)
                return false;
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        if ((extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            return false;
        i += (std::size_t) extra + 1;
    }
    return true;
}

inline bool isValidName (std::string_view n) noexcept
{
    if (n.empty() || n.size() > kMaxNameBytes || ! isValidUtf8 (n))
        return false;
    for (char ch : n)
        if (const auto c = static_cast<unsigned char> (ch); c < 0x20 || c == 0x7f)
            return false; // no control characters; UTF-8 bytes >= 0x80 allowed
    return true;
}
} // namespace detail

/** Serialises a program as a preset file (values with formatFloatExact, so
    they read back bit-identical):
        NOCTURNE-PRESET 3
        name <text>
        <id> <value>          (one line per parameter, schema order)
        seq_length <n>        (then one seq_step line per step, SequenceFormat.h) */
inline std::string writePresetText (const ParamValues& values, std::string_view name, const dsp::SeqPattern& sequence = {})
{
    std::string out (kPresetMagic);
    out += " " + std::to_string (kCurrentVersion) + "\n";
    out += "name ";
    for (char ch : name.substr (0, kMaxNameBytes))
    {
        const auto c = static_cast<unsigned char> (ch);
        out += (c < 0x20 || c == 0x7f) ? ' ' : ch;
    }
    out += "\n";
    for (std::size_t i = 0; i < kParamCount; ++i) // actions always written off
        out += std::string (kParams[i].id) + " " + detail::formatFloatExact (isActionParam (i) ? 0.0f : values[i]) + "\n";
    out += writeSequenceLines (sequence);
    return out;
}

/** Parses a preset file strictly. On any error `ok` is false and nothing is applied. */
inline LoadResult parsePresetText (std::string_view text)
{
    LoadResult fail;
    auto reject = [&] (std::string why) {
        fail.error = std::move (why);
        return fail;
    };
    if (text.empty())
        return reject ("empty file");
    if (text.size() > kMaxPresetBytes)
        return reject ("file too large");

    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start < text.size())
    {
        auto end = text.find ('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        auto line = text.substr (start, end - start);
        if (! line.empty() && line.back() == '\r')
            line.remove_suffix (1);
        if (line.size() > kMaxLineBytes)
            return reject ("line too long");
        if (! line.empty())
            lines.push_back (line);
        if (lines.size() > kMaxLines)
            return reject ("too many lines");
        start = end + 1;
    }
    if (lines.empty())
        return reject ("empty file");

    // Header: "NOCTURNE-PRESET <version>"
    const auto header = lines[0];
    if (header.substr (0, kPresetMagic.size()) != kPresetMagic || header.size() <= kPresetMagic.size() + 1
        || header[kPresetMagic.size()] != ' ')
        return reject ("not a Nocturne preset");
    double versionNumber = 0.0;
    const auto versionText = header.substr (kPresetMagic.size() + 1);
    if (versionText.find_first_not_of ("0123456789") != std::string_view::npos || versionText.size() > 6
        || ! detail::parseNumber (versionText, versionNumber))
        return reject ("bad version");
    const int version = static_cast<int> (versionNumber);
    if (version < kFirstVersion)
        return reject ("bad version");
    if (version > kCurrentVersion)
        return reject ("preset needs a newer Nocturne (version " + std::to_string (version) + ")");

    std::string name;
    bool haveName = false;
    std::vector<Entry> entries;
    SequenceReader sequence;
    std::string seqError;
    for (std::size_t li = 1; li < lines.size(); ++li)
    {
        const auto line = lines[li];
        const auto space = line.find (' ');
        if (space == std::string_view::npos || space == 0)
            return reject ("malformed line " + std::to_string (li + 1));
        const auto key = line.substr (0, space);
        const auto rest = line.substr (space + 1);
        if (key == "name")
        {
            if (haveName || ! detail::isValidName (rest))
                return reject ("bad name");
            name = std::string (rest);
            haveName = true;
            continue;
        }
        if (SequenceReader::isSequenceKey (key))
        {
            if (version < kSequenceVersion)
                return reject ("sequence lines need version " + std::to_string (kSequenceVersion));
            if (! sequence.line (key, rest, true, seqError))
                return reject (seqError + " on line " + std::to_string (li + 1));
            continue;
        }
        for (char c : key)
            if (! detail::isIdChar (c))
                return reject ("bad parameter id on line " + std::to_string (li + 1));
        double v = 0.0;
        if (! detail::parseNumber (rest, v))
            return reject ("bad value on line " + std::to_string (li + 1));
        entries.push_back ({ std::string (key), v });
    }
    if (! haveName)
        return reject ("missing name");

    dsp::SeqPattern seq;
    if (! sequence.finish (true, seqError, seq))
        return reject (seqError);
    auto r = fromEntries (version, entries, Strictness::strict);
    r.name = std::move (name);
    r.sequence = seq;
    return r;
}
} // namespace nocturne::state
