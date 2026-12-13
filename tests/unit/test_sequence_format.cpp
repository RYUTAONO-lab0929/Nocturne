// NOC-SEQ-002 (#49): the step sequence in preset files (strict) and session
// state (lenient): round trip, migration from older versions, malformed input.
#include <catch2/catch_test_macros.hpp>

#include <random>
#include <string>
#include <vector>

#include "state/StateFormat.h"

using namespace nocturne;
using namespace nocturne::state;
using dsp::SeqPattern;
using dsp::SeqStep;

namespace
{
SeqStep noteStep (std::initializer_list<std::pair<int, int>> nv)
{
    SeqStep s;
    for (auto [n, v] : nv)
        REQUIRE (s.addNote (n, v));
    return s;
}

SeqPattern sample()
{
    SeqPattern p;
    p.length = 5;
    p.steps[0] = noteStep ({ { 60, 100 }, { 64, 90 }, { 67, 1 }, { 0, 127 }, { 127, 64 }, { 12, 5 } });
    p.steps[1] = SeqStep::makeTie();
    p.steps[2] = SeqStep::makeRest();
    p.steps[3] = noteStep ({ { 108, 127 } });
    p.steps[4] = SeqStep::makeTie();
    return p;
}

std::string replaced (std::string text, const std::string& from, const std::string& to)
{
    const auto at = text.find (from);
    REQUIRE (at != std::string::npos);
    return text.replace (at, from.size(), to);
}
} // namespace

TEST_CASE ("Sequence lines: exact text for a worked example", "[state][seq]")
{
    SeqPattern p;
    p.length = 3;
    p.steps[0] = noteStep ({ { 60, 100 }, { 64, 90 } });
    p.steps[1] = SeqStep::makeTie();
    CHECK (writeSequenceLines (p) == "seq_length 3\nseq_step 1 note 60:100 64:90\nseq_step 2 tie\nseq_step 3 rest\n");
    CHECK (writeSequenceLines (SeqPattern {}) == "seq_length 0\n");
}

TEST_CASE ("Preset with a sequence round-trips; write -> read -> write is identical", "[state][seq]")
{
    auto v = defaults();
    v[*indexOf (pid::seqOn)] = 1.0f;
    v[*indexOf (pid::seqRecord)] = 1.0f; // actions are written off and load off
    v[*indexOf (pid::seqRestTie)] = 1.0f;
    v[*indexOf (pid::seqStepBack)] = 1.0f;
    const auto text = writePresetText (v, "Steps", sample());
    CHECK (text.rfind ("NOCTURNE-PRESET 3\n", 0) == 0);
    CHECK (text.find ("seq_record 0\n") != std::string::npos);
    const auto r = parsePresetText (text);
    REQUIRE (r.ok);
    CHECK (r.sequence == sample());
    CHECK (r.values[*indexOf (pid::seqOn)] == 1.0f);
    CHECK (r.values[*indexOf (pid::seqRecord)] == 0.0f);
    CHECK (r.values[*indexOf (pid::seqRestTie)] == 0.0f);
    CHECK (r.values[*indexOf (pid::seqStepBack)] == 0.0f);
    CHECK (writePresetText (r.values, r.name, r.sequence) == text);

    // A full 64-step sequence of 6-note chords stays within the line limits.
    SeqPattern full;
    full.length = 64;
    for (int i = 0; i < 64; ++i)
        full.steps[(size_t) i] = noteStep ({ { 100, 127 }, { 101, 127 }, { 102, 127 }, { 103, 127 }, { 104, 127 }, { 105, 127 } });
    const auto big = parsePresetText (writePresetText (defaults(), "Full", full));
    REQUIRE (big.ok);
    CHECK (big.sequence == full);
}

TEST_CASE ("Older presets and presets without sequence lines load an empty sequence", "[state][seq][migration]")
{
    const auto v2 = parsePresetText ("NOCTURNE-PRESET 2\nname Old\nlpf_cutoff 100\nseq_on 1\n");
    REQUIRE (v2.ok);
    CHECK (v2.sequence == SeqPattern {});
    CHECK (v2.values[*indexOf (pid::seqOn)] == 1.0f);
    const auto v1 = parsePresetText ("NOCTURNE-PRESET 1\nname Older\nlpf_cutoff 1000\n");
    REQUIRE (v1.ok);
    CHECK (v1.sequence == SeqPattern {});
    CHECK (v1.values[*indexOf (pid::seqOn)] == 0.0f); // missing: default off
    const auto v3 = parsePresetText ("NOCTURNE-PRESET 3\nname None\n");
    REQUIRE (v3.ok);
    CHECK (v3.sequence == SeqPattern {});
}

TEST_CASE ("Malformed sequence lines reject the preset", "[state][seq]")
{
    const auto good = writePresetText (defaults(), "S", sample());
    REQUIRE (parsePresetText (good).ok);
    const std::vector<std::pair<const char*, std::string>> bad = {
        { "sequence in a version-2 file", replaced (good, "NOCTURNE-PRESET 3", "NOCTURNE-PRESET 2") },
        { "length above 64", replaced (good, "seq_length 5", "seq_length 65") },
        { "length negative", replaced (good, "seq_length 5", "seq_length -1") },
        { "length decimal", replaced (good, "seq_length 5", "seq_length 5.0") },
        { "length twice", good + "seq_length 5\n" },
        { "step missing", replaced (good, "seq_step 3 rest\n", "") },
        { "step past the length", replaced (good, "seq_length 5", "seq_length 4") },
        { "step twice", good + "seq_step 2 tie\n" },
        { "step 0", good + "seq_step 0 rest\n" },
        { "step 65", good + "seq_step 65 rest\n" },
        { "steps without a length", replaced (good, "seq_length 5\n", "") },
        { "unknown kind", replaced (good, "seq_step 3 rest", "seq_step 3 pause") },
        { "rest with notes", replaced (good, "seq_step 3 rest", "seq_step 3 rest 60:1") },
        { "tie trailing space", replaced (good, "seq_step 2 tie", "seq_step 2 tie ") },
        { "note without notes", replaced (good, "seq_step 4 note 108:127", "seq_step 4 note") },
        { "note above 127", replaced (good, "seq_step 4 note 108:127", "seq_step 4 note 128:127") },
        { "velocity 0", replaced (good, "seq_step 4 note 108:127", "seq_step 4 note 108:0") },
        { "velocity 128", replaced (good, "seq_step 4 note 108:127", "seq_step 4 note 108:128") },
        { "no colon", replaced (good, "seq_step 4 note 108:127", "seq_step 4 note 108") },
        { "double space", replaced (good, "seq_step 1 note 60:100 64:90", "seq_step 1 note 60:100  64:90") },
        { "trailing space", replaced (good, "seq_step 4 note 108:127", "seq_step 4 note 108:127 ") },
        { "note twice", replaced (good, "seq_step 4 note 108:127", "seq_step 4 note 108:127 108:1") },
        { "seventh note", replaced (good, "seq_step 4 note 108:127", "seq_step 4 note 1:1 2:1 3:1 4:1 5:1 6:1 7:1") },
        { "sign", replaced (good, "seq_step 4 note 108:127", "seq_step 4 note +108:127") },
        { "hex", replaced (good, "seq_step 4 note 108:127", "seq_step 4 note 0x6c:127") },
        { "step number text", replaced (good, "seq_step 3 rest", "seq_step three rest") },
    };
    for (const auto& [why, text] : bad)
    {
        INFO (why);
        const auto r = parsePresetText (text);
        CHECK_FALSE (r.ok);
        CHECK_FALSE (r.error.empty());
    }
}

TEST_CASE ("Session sequence text is read leniently: bad lines skipped, missing steps rests", "[state][seq][lenient]")
{
    CHECK (readSequenceLenient (writeSequenceLines (sample())) == sample());
    CHECK (readSequenceLenient ("") == SeqPattern {});
    // CRLF, junk lines, a bad step (rest), a duplicate (last wins), a step past the length (dropped).
    const auto p = readSequenceLenient ("seq_length 3\r\nseq_step 1 note 60:100\r\ngarbage\n"
                                        "seq_step 2 note 999:1\nseq_step 3 tie\nseq_step 3 note 70:5\n"
                                        "seq_step 9 note 1:1\nseq_length x\n");
    SeqPattern want;
    want.length = 3;
    want.steps[0] = noteStep ({ { 60, 100 } });
    want.steps[2] = noteStep ({ { 70, 5 } });
    CHECK (p == want);
    // A length too long is skipped: the earlier one stands.
    CHECK (readSequenceLenient ("seq_length 2\nseq_length 99\nseq_step 1 tie\n").length == 2);
}

TEST_CASE ("Sequence parser fuzz: random and mutated lines never crash and stay canonical", "[state][seq][fuzz]")
{
    std::mt19937 rng (49);
    const std::string base = writeSequenceLines (sample());
    const std::string alphabet = "seq_lngthp 0123456789:notierst\n\r-+.";
    for (int i = 0; i < 20000; ++i)
    {
        std::string text = base;
        const int edits = std::uniform_int_distribution<int> (1, 6) (rng);
        for (int e = 0; e < edits; ++e)
        {
            const auto at = std::uniform_int_distribution<std::size_t> (0, text.size()) (rng);
            const char c = alphabet[std::uniform_int_distribution<std::size_t> (0, alphabet.size() - 1) (rng)];
            switch (std::uniform_int_distribution<int> (0, 2) (rng))
            {
                case 0: text.insert (at, 1, c); break;
                case 1:
                    if (at < text.size())
                        text.erase (at, 1);
                    break;
                default:
                    if (at < text.size())
                        text[at] = c;
                    break;
            }
        }
        auto p = readSequenceLenient (text);
        auto canon = p;
        canon.sanitize();
        REQUIRE (p == canon);
        // Strict: through a preset file; whatever loads is canonical too.
        const auto r = parsePresetText ("NOCTURNE-PRESET 3\nname f\n" + text);
        if (r.ok)
        {
            auto c = r.sequence;
            c.sanitize();
            REQUIRE (r.sequence == c);
        }
    }
}
