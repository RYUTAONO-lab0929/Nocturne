// Nocturne — text form of the step sequence (NOC-SEQ-002, #49). JUCE-free.
//
// The sequence is saved with the program (OM p.42, DOCUMENTED). It is not
// parameter data, so it has its own lines, used both in preset files (strict)
// and in session state (lenient, the SEQUENCE element's `data` attribute):
//
//     seq_length 3
//     seq_step 1 note 60:100 64:90
//     seq_step 2 tie
//     seq_step 3 rest
//
// `seq_length` is 0-64; `seq_step <n>` is given for every n in 1..length:
// `rest`, `tie`, or `note` with 1-6 `note:velocity` pairs (note 0-127,
// velocity 1-127, no note twice). Nothing else; plain decimal digits only.
// docs/specs/STATE_FORMAT.md, docs/specs/SEQUENCER.md.
#pragma once

#include <array>
#include <string>
#include <string_view>
#include <utility>

#include "dsp/sequencing/Sequencer.h"

namespace nocturne::state
{
inline constexpr std::string_view kSeqLengthKey = "seq_length";
inline constexpr std::string_view kSeqStepKey = "seq_step";

namespace seqdetail
{
/** Plain decimal 0..max (1-3 digits, no sign); false otherwise. */
inline bool parseSmall (std::string_view s, int max, int& out) noexcept
{
    if (s.empty() || s.size() > 3)
        return false;
    int v = 0;
    for (char c : s)
    {
        if (c < '0' || c > '9')
            return false;
        v = v * 10 + (c - '0');
    }
    if (v > max)
        return false;
    out = v;
    return true;
}

/** Splits off the next space-separated token (single spaces only). */
inline std::string_view nextToken (std::string_view& rest) noexcept
{
    const auto sp = rest.find (' ');
    const auto tok = rest.substr (0, sp);
    rest = sp == std::string_view::npos ? std::string_view {} : rest.substr (sp + 1);
    return tok;
}
} // namespace seqdetail

inline std::string formatSeqStep (const dsp::SeqStep& s)
{
    switch (s.kind)
    {
        case dsp::SeqStepKind::tie: return "tie";
        case dsp::SeqStepKind::note:
        {
            std::string out = "note";
            for (int i = 0; i < s.count; ++i)
                out += " " + std::to_string (s.notes[(size_t) i]) + ":" + std::to_string (s.velocities[(size_t) i]);
            return out;
        }
        case dsp::SeqStepKind::rest: break;
    }
    return "rest";
}

/** Parses the step text after the step number; false on anything malformed. */
inline bool parseSeqStep (std::string_view text, dsp::SeqStep& out) noexcept
{
    auto rest = text;
    const auto kind = seqdetail::nextToken (rest);
    dsp::SeqStep s;
    if (kind == "rest" || kind == "tie")
    {
        if (text.size() != kind.size()) // nothing after the kind, not even a space
            return false;
        out = kind == "tie" ? dsp::SeqStep::makeTie() : dsp::SeqStep::makeRest();
        return true;
    }
    if (kind != "note" || rest.empty() || rest.back() == ' ')
        return false;
    while (! rest.empty())
    {
        const auto pair = seqdetail::nextToken (rest); // empty for a double space: rejected below
        const auto colon = pair.find (':');
        int note = 0, vel = 0;
        if (colon == std::string_view::npos || ! seqdetail::parseSmall (pair.substr (0, colon), 127, note)
            || ! seqdetail::parseSmall (pair.substr (colon + 1), 127, vel) || vel < 1)
            return false;
        if (! s.addNote (note, vel))
            return false; // a 7th note or a note twice
    }
    out = s;
    return true;
}

/** The sequence as lines (each ending in '\n'): seq_length, then every step. */
inline std::string writeSequenceLines (const dsp::SeqPattern& p)
{
    dsp::SeqPattern c = p;
    c.sanitize();
    std::string out = std::string (kSeqLengthKey) + " " + std::to_string (c.length) + "\n";
    for (int i = 0; i < c.length; ++i)
        out += std::string (kSeqStepKey) + " " + std::to_string (i + 1) + " " + formatSeqStep (c.steps[(size_t) i]) + "\n";
    return out;
}

/** Collects sequence lines. Strict (presets): any malformed or repeated line,
    a step past the length or a missing step is an error. Lenient (sessions):
    bad lines are skipped, missing steps are rests, the last repeat wins. */
class SequenceReader
{
public:
    /** True if `key` is a sequence line (the caller passes it here). */
    static bool isSequenceKey (std::string_view key) noexcept { return key == kSeqLengthKey || key == kSeqStepKey; }

    /** One line, split at its first space. False (with `error`) only in strict mode. */
    bool line (std::string_view key, std::string_view rest, bool strict, std::string& error)
    {
        if (key == kSeqLengthKey)
        {
            int n = 0;
            if (! seqdetail::parseSmall (rest, dsp::kSeqMaxSteps, n) || (strict && haveLength))
                return fail (strict, error, "bad sequence length");
            haveLength = true;
            pattern.length = n;
            return true;
        }
        auto r = rest;
        const auto num = seqdetail::nextToken (r);
        int index = 0;
        dsp::SeqStep s;
        if (! seqdetail::parseSmall (num, dsp::kSeqMaxSteps, index) || index < 1 || r.empty() || ! parseSeqStep (r, s))
            return fail (strict, error, "bad sequence step");
        if (strict && seen[(size_t) index - 1])
            return fail (strict, error, "duplicate sequence step " + std::to_string (index));
        seen[(size_t) index - 1] = true;
        pattern.steps[(size_t) index - 1] = s;
        return true;
    }

    /** The sequence read. Strict: false (with `error`) when steps are missing
        or lie past the length, or steps come without a length. */
    bool finish (bool strict, std::string& error, dsp::SeqPattern& out)
    {
        if (strict)
        {
            for (int i = 0; i < dsp::kSeqMaxSteps; ++i)
            {
                if (seen[(size_t) i] && (! haveLength || i >= pattern.length))
                    return fail (strict, error, "sequence step " + std::to_string (i + 1) + " past the length");
                if (! seen[(size_t) i] && i < pattern.length)
                    return fail (strict, error, "missing sequence step " + std::to_string (i + 1));
            }
        }
        out = pattern;
        out.sanitize(); // lenient: steps past the length are dropped, missing ones are rests
        return true;
    }

private:
    static bool fail (bool strict, std::string& error, std::string why)
    {
        if (strict)
        {
            error = std::move (why);
            return false;
        }
        return true; // lenient: skip the line
    }

    dsp::SeqPattern pattern;
    std::array<bool, dsp::kSeqMaxSteps> seen {};
    bool haveLength = false;
};

/** Session state: lenient, never fails. Lines end in '\n' (a '\r' before it is ignored). */
inline dsp::SeqPattern readSequenceLenient (std::string_view text)
{
    SequenceReader reader;
    std::string ignored;
    std::size_t start = 0;
    while (start < text.size() && start < 64 * 1024)
    {
        auto end = text.find ('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        auto line = text.substr (start, end - start);
        if (! line.empty() && line.back() == '\r')
            line.remove_suffix (1);
        const auto sp = line.find (' ');
        if (sp != std::string_view::npos && line.size() <= 256)
        {
            const auto key = line.substr (0, sp);
            if (SequenceReader::isSequenceKey (key))
                reader.line (key, line.substr (sp + 1), false, ignored);
        }
        start = end + 1;
    }
    dsp::SeqPattern p;
    reader.finish (false, ignored, p);
    return p;
}
} // namespace nocturne::state
