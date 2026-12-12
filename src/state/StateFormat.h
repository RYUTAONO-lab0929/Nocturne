// Nocturne — versioned state, migration and preset files (NOC-STATE-001).
//
// JUCE-free so it can be unit- and fuzz-tested without the plug-in.
//
// State versions:
//   1  development builds before PR #83: values stored in engine units
//      (Hz, seconds, -1..1, 0..1, semitones, cents).
//   2  hardware program units (docs/specs/PARAMETER_MAPPING.md).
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
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ParameterSchema.h"

namespace nocturne::state
{
inline constexpr int kCurrentVersion = 2;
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
};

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

inline bool isIdChar (char c) noexcept { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }

inline bool isValidName (std::string_view n) noexcept
{
    if (n.size() > kMaxNameBytes)
        return false;
    for (char ch : n)
        if (const auto c = static_cast<unsigned char> (ch); c < 0x20 || c == 0x7f)
            return false; // no control characters; UTF-8 bytes >= 0x80 allowed
    return true;
}
} // namespace detail

/** Serialises a program as a preset file:
        NOCTURNE-PRESET 2
        name <text>
        <id> <value>          (one line per parameter, schema order) */
inline std::string writePresetText (const ParamValues& values, std::string_view name)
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
    for (std::size_t i = 0; i < kParamCount; ++i)
        out += std::string (kParams[i].id) + " " + detail::formatNumber (values[i]) + "\n";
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

    auto r = fromEntries (version, entries, Strictness::strict);
    r.name = std::move (name);
    return r;
}
} // namespace nocturne::state
