// NOC-SEQ-002 (#49): step sequencer playback, tie / rest, recording, transport,
// transposition, stuck-note fuzz and the lock-free sequence hand-over.
//
// Expected note tables are written out by hand or computed here by an
// independent interval model (a note step sounds from its step start to the
// gate end of the last tie that follows it), not by the tick logic of
// src/dsp/sequencing/Sequencer.h. Times come from long-double grid arithmetic
// (a boundary at grid position p sounds on the first sample at or after p).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

#include "dsp/sequencing/SequenceEdit.h"
#include "dsp/sequencing/SequenceExchange.h"
#include "dsp/sequencing/Sequencer.h"
#include "dsp/voices/SynthEngine.h"
#include "midi/SeqTransport.h"

using namespace nocturne::dsp;

namespace
{
struct Out
{
    std::int64_t sample;
    bool on;
    int note;
    int velocity; // MIDI byte, 0 for note-offs
    bool operator== (const Out&) const = default;
    bool operator< (const Out& o) const
    {
        // Within a sample: note-offs first, then by note.
        return std::tie (sample, on, note) < std::tie (o.sample, o.on, o.note);
    }
};

std::ostream& operator<< (std::ostream& os, const Out& o)
{
    return os << "{" << o.sample << (o.on ? " on " : " off ") << o.note << " v" << o.velocity << "}";
}

struct Recorder
{
    std::vector<Out>* out;
    const std::int64_t* now;
    void noteOn (int n, float v) { out->push_back ({ *now, true, n, (int) std::lround (v * 127.0f) }); }
    void noteOff (int n) { out->push_back ({ *now, false, n, 0 }); }
};

struct In
{
    std::int64_t sample;
    enum
    {
        keyOn,
        keyOff,
        settings,
        clear,
        load,
        edit, // a panel edit of every step and the length (Sequencer::applyEdit), at a block start
        midiStart,
        midiContinue,
        midiStop
    } kind;
    int note = 0;
    float velocity = 1.0f;
    SeqSettings s {};
    SeqPattern p {};
};

/** Drives a HostClock + Sequencer the way the plug-in does: per block,
    clock.beginBlock, seq.beginBlock, then inputs and ticks in sample order,
    inputs at a sample before the tick at that sample. Keys the sequencer does
    not take are counted in `passed` (they would go on to the arpeggiator). */
struct Rig
{
    double sr = 48000.0;
    double bpm = 120.0;
    HostClock clock;
    Sequencer seq;
    SeqSettings settings;
    std::vector<In> inputs;
    std::vector<Out> out;
    std::vector<std::pair<int, bool>> passed; // (note, on) passed on
    std::int64_t now = 0;
    std::function<HostClock::Transport (std::int64_t start)> transport;
    std::function<int()> blockSize = [] { return 256; };

    explicit Rig (double sampleRate = 48000.0, double tempo = 120.0) : sr (sampleRate), bpm (tempo)
    {
        clock.prepare (sr);
        transport = [this] (std::int64_t start) {
            HostClock::Transport t;
            t.hasTempo = true;
            t.bpm = bpm;
            t.hasPosition = true;
            t.ppq = (double) start * bpm / (60.0 * sr);
            t.playing = true;
            return t;
        };
    }

    void stopped()
    {
        transport = [this] (std::int64_t) {
            HostClock::Transport t;
            t.hasTempo = true;
            t.bpm = bpm;
            t.hasPosition = true;
            t.ppq = 77.7; // ignored while stopped
            t.playing = false;
            return t;
        };
    }

    void key (std::int64_t at, int note, std::int64_t until = -1, float vel = 1.0f)
    {
        inputs.push_back ({ at, In::keyOn, note, vel });
        if (until >= 0)
            inputs.push_back ({ until, In::keyOff, note, 0.0f });
    }
    void set (std::int64_t at, SeqSettings s) { inputs.push_back ({ at, In::settings, 0, 0.0f, s }); }
    void load (std::int64_t at, const SeqPattern& p) { inputs.push_back ({ at, In::load, 0, 0.0f, {}, p }); }
    void edit (std::int64_t at, const SeqPattern& p) { inputs.push_back ({ at, In::edit, 0, 0.0f, {}, p }); }
    /** A MIDI Start / Continue / Stop (In::midiStart ...). */
    void realtime (std::int64_t at, decltype (In::kind) k) { inputs.push_back ({ at, k }); }
    int realtimeMessages = 0;

    void run (std::int64_t total)
    {
        std::stable_sort (inputs.begin(), inputs.end(), [] (const In& a, const In& b) { return a.sample < b.sample; });
        Recorder rec { &out, &now };
        std::size_t next = 0;
        for (std::int64_t start = 0; start < total;)
        {
            const int n = (int) std::min<std::int64_t> (std::max (1, blockSize()), total - start);
            clock.beginBlock (transport (start), n);
            now = start;
            // A load is handed over at the block start (as from the exchange).
            for (; next < inputs.size() && (inputs[next].kind == In::load || inputs[next].kind == In::edit)
                   && inputs[next].sample <= start;
                 ++next)
            {
                if (inputs[next].kind == In::load)
                    seq.setPattern (inputs[next].p, rec);
                else
                {
                    std::array<std::uint32_t, kSeqMaxSteps> all {};
                    all.fill (1);
                    SeqLengthEdit len;
                    len.setEdit = 1;
                    len.setTo = inputs[next].p.length;
                    seq.applyEdit (inputs[next].p, all, len, 0);
                }
            }
            seq.beginBlock (clock, settings, rec);
            auto drain = [&] (int upTo) {
                for (int t = seq.nextTickOffset(); t < upTo; t = seq.nextTickOffset())
                {
                    now = start + t;
                    seq.processTick (rec);
                }
            };
            for (; next < inputs.size() && inputs[next].sample < start + n; ++next)
            {
                const auto& e = inputs[next];
                if (e.kind == In::load)
                    break; // waits for the next block start
                const int off = (int) std::max<std::int64_t> (0, e.sample - start);
                drain (off);
                now = start + off;
                switch (e.kind)
                {
                    case In::keyOn:
                        if (! seq.keyOn (e.note, e.velocity))
                            passed.push_back ({ e.note, true });
                        break;
                    case In::keyOff:
                        if (! seq.keyOff (e.note))
                            passed.push_back ({ e.note, false });
                        break;
                    case In::clear: seq.allNotesOff (rec); break;
                    case In::settings:
                        settings = e.s;
                        seq.setSettings (settings, off, rec);
                        break;
                    case In::load: break;
                    case In::midiStart:
                    case In::midiContinue:
                    case In::midiStop:
                    {
                        // As the processor: the message may press Play, then
                        // the settings are applied at the event (#205).
                        const auto r = e.kind == In::midiStart      ? nocturne::midi::Realtime::start
                                       : e.kind == In::midiContinue ? nocturne::midi::Realtime::continuePlay
                                                                    : nocturne::midi::Realtime::stop;
                        nocturne::midi::ParamChange c;
                        if (nocturne::midi::applyRealtime (r, settings.play, seq, off, rec, c))
                        {
                            CHECK (c.index == nocturne::midi::kSeqOnParam);
                            settings.play = c.value >= 0.5f;
                        }
                        seq.setSettings (settings, off, rec);
                        ++realtimeMessages;
                        break;
                    }
                }
            }
            drain (n);
            start += n;
        }
    }

    std::vector<Out> sorted() const
    {
        auto r = out;
        std::stable_sort (r.begin(), r.end());
        return r;
    }
};

SeqSettings play (int value = 6)
{
    SeqSettings s;
    s.play = true;
    s.clockValue = value;
    return s;
}

SeqStep notes (std::initializer_list<std::pair<int, int>> nv)
{
    SeqStep s;
    for (auto [n, v] : nv)
        REQUIRE (s.addNote (n, v));
    return s;
}
SeqStep note (int n, int v = 100) { return notes ({ { n, v } }); }
const SeqStep kRest = SeqStep::makeRest();
const SeqStep kTie = SeqStep::makeTie();

SeqPattern pattern (std::initializer_list<SeqStep> steps)
{
    SeqPattern p;
    for (const auto& s : steps)
        p.steps[(size_t) p.length++] = s;
    return p;
}

/** First sample at or after a grid position (quarter notes), as long double. */
std::int64_t gridSample (long double ppq, double sr, double bpm)
{
    const long double s = ppq * 60.0L * (long double) sr / (long double) bpm;
    return (std::int64_t) std::ceil (s - 1e-6L);
}

struct Value
{
    int index;
    long double step;
    bool swing;
};
// Step lengths written out from OM p.40 / p.46's list (quarter notes).
const Value kValues[] = { { 0, 2.0L, false },  { 1, 1.0L, false },        { 2, 0.5L, false },
                          { 3, 0.75L, false }, { 4, 0.5L, true },         { 5, 1.0L / 3.0L, false },
                          { 6, 0.25L, false }, { 7, 0.25L, true },        { 8, 1.0L / 6.0L, false },
                          { 9, 0.125L, false } };

/** Start and gate end (quarter notes) of global step i. Swing: pairs long-short 2:1. */
std::pair<long double, long double> stepTimes (const Value& v, std::int64_t i)
{
    if (! v.swing)
        return { i * v.step, (i + 0.5L) * v.step };
    const long double pair = 2.0L * v.step;
    const long double base = (long double) (i / 2) * pair;
    return i % 2 == 0 ? std::make_pair (base, base + pair / 3.0L) : std::make_pair (base + pair * 2.0L / 3.0L, base + pair * 5.0L / 6.0L);
}

/** Independent interval model of playback from host PPQ 0, play on from the
    start: a note step at global step i sounds from its start to the gate end
    of step j, where i+1 .. j are the ties right after it (wrapping at the
    length, never further than the next note or rest). A tie with nothing
    before it is silent. Events at or after `total` are left out. */
std::vector<Out> reference (const SeqPattern& p, const Value& v, double sr, double bpm, std::int64_t total, int transpose = 0)
{
    std::vector<Out> r;
    if (p.length == 0)
        return r;
    for (std::int64_t i = 0;; ++i)
    {
        const auto start = gridSample (stepTimes (v, i).first, sr, bpm);
        if (start >= total)
            break;
        const auto& st = p.steps[(size_t) (i % p.length)];
        if (st.kind != SeqStepKind::note)
            continue;
        std::int64_t j = i;
        while (j - i < p.length - 1 && p.steps[(size_t) ((j + 1) % p.length)].kind == SeqStepKind::tie)
            ++j;
        const auto end = gridSample (stepTimes (v, j).second, sr, bpm);
        for (int k = 0; k < st.count; ++k)
        {
            const int n = st.notes[(size_t) k] + transpose;
            if (n < 0 || n > 127)
                continue;
            r.push_back ({ start, true, n, st.velocities[(size_t) k] });
            if (end < total)
                r.push_back ({ end, false, n, 0 });
        }
    }
    std::stable_sort (r.begin(), r.end());
    return r;
}

SeqPattern randomPattern (std::mt19937& rng, int maxLen = 64)
{
    SeqPattern p;
    p.length = std::uniform_int_distribution<int> (1, maxLen) (rng);
    for (int i = 0; i < p.length; ++i)
    {
        const int k = std::uniform_int_distribution<int> (0, 9) (rng);
        if (k < 2)
            p.steps[(size_t) i] = kRest;
        else if (k < 4)
            p.steps[(size_t) i] = kTie;
        else
        {
            SeqStep s;
            const int count = std::uniform_int_distribution<int> (1, 6) (rng);
            while (s.count < count)
                s.addNote (std::uniform_int_distribution<int> (24, 100) (rng), std::uniform_int_distribution<int> (1, 127) (rng));
            p.steps[(size_t) i] = s;
        }
    }
    return p;
}

/** Recording helper: Record on, keys, then off. */
SeqSettings recording (bool restTie = false, bool back = false)
{
    SeqSettings s;
    s.record = true;
    s.restTie = restTie;
    s.stepBack = back;
    return s;
}
} // namespace

// ---------------------------------------------------------------- playback

TEST_CASE ("Seq playback: a chord, a tie, a rest and a single note, worked by hand", "[seq][playback]")
{
    // 16th at 120 BPM / 48 kHz: a step is 6000 samples, the gate 3000.
    Rig r;
    r.settings = play (6);
    r.load (0, pattern ({ notes ({ { 60, 100 }, { 64, 90 }, { 67, 80 } }), kTie, kRest, note (62, 70) }));
    r.run (24000 + 6000 + 1); // one loop and the next chord
    const std::vector<Out> want {
        { 0, true, 60, 100 },     { 0, true, 64, 90 },      { 0, true, 67, 80 },  // step 1: the chord
        { 9000, false, 60, 0 },   { 9000, false, 64, 0 },   { 9000, false, 67, 0 }, // tied through step 2, ends at its gate
        { 18000, true, 62, 70 },  { 21000, false, 62, 0 },                         // step 3 rest; step 4 D
        { 24000, true, 60, 100 }, { 24000, true, 64, 90 },  { 24000, true, 67, 80 }, // loop: step 1 again
    };
    CHECK (r.sorted() == want);
}

TEST_CASE ("Seq playback: six notes per step, each with its own velocity", "[seq][playback][chord]")
{
    Rig r;
    r.settings = play (2); // 8th: 12000 samples, gate 6000
    const auto six = notes ({ { 48, 10 }, { 55, 30 }, { 60, 50 }, { 64, 70 }, { 67, 90 }, { 72, 127 } });
    r.load (0, pattern ({ six, note (36, 64) }));
    r.run (24001);
    const std::pair<int, int> chord[] = { { 48, 10 }, { 55, 30 }, { 60, 50 }, { 64, 70 }, { 67, 90 }, { 72, 127 } };
    std::vector<Out> want;
    for (auto [n, v] : chord)
    {
        want.push_back ({ 0, true, n, v });
        want.push_back ({ 6000, false, n, 0 });
        want.push_back ({ 24000, true, n, v });
    }
    want.push_back ({ 12000, true, 36, 64 });
    want.push_back ({ 18000, false, 36, 0 });
    std::stable_sort (want.begin(), want.end());
    CHECK (r.sorted() == want);
}

TEST_CASE ("Seq playback: ties across steps and across the loop point", "[seq][playback][tie]")
{
    Rig r;
    r.settings = play (6);
    // Step 1 is a tie: on the first pass nothing is sounding (silent); after the
    // loop it carries G from step 3 on, so G sounds from 12000 to the gate of
    // the next pass's step 1 (24000 + 3000).
    r.load (0, pattern ({ kTie, note (64), note (67) }));
    r.run (36000 + 1);
    const std::vector<Out> want {
        { 6000, true, 64, 100 },  { 9000, false, 64, 0 },
        { 12000, true, 67, 100 }, { 21000, false, 67, 0 }, // through the tie at 18000 (loop point), gate end 21000
        { 24000, true, 64, 100 }, { 27000, false, 64, 0 }, { 30000, true, 67, 100 },
    };
    CHECK (r.sorted() == want);

    SECTION ("a tie chain longer than the rest of the pattern ends before the note comes round")
    {
        Rig q;
        q.settings = play (6);
        q.load (0, pattern ({ note (60), kTie, kTie }));
        q.run (18000 + 1);
        const std::vector<Out> w { { 0, true, 60, 100 }, { 15000, false, 60, 0 }, { 18000, true, 60, 100 } };
        CHECK (q.sorted() == w);
    }
    SECTION ("only ties: silent")
    {
        Rig q;
        q.settings = play (6);
        q.load (0, pattern ({ kTie, kTie }));
        q.run (30000);
        CHECK (q.out.empty());
    }
    SECTION ("a one-step sequence repeats its note with a gap")
    {
        Rig q;
        q.settings = play (6);
        q.load (0, pattern ({ note (50) }));
        q.run (12001);
        const std::vector<Out> w { { 0, true, 50, 100 }, { 3000, false, 50, 0 }, { 6000, true, 50, 100 },
                                   { 9000, false, 50, 0 }, { 12000, true, 50, 100 } };
        CHECK (q.sorted() == w);
    }
}

TEST_CASE ("Seq playback: an empty sequence plays nothing; the length sets the loop", "[seq][playback][length]")
{
    {
        Rig r;
        r.settings = play (6);
        r.run (60000);
        CHECK (r.out.empty());
    }
    // A 64-step sequence loops after step 64; a 5-step one after step 5.
    for (int len : { 5, 64 })
    {
        INFO ("length " << len);
        SeqPattern p;
        for (int i = 0; i < len; ++i)
            p.steps[(size_t) p.length++] = note (40 + i);
        Rig r;
        r.settings = play (9); // 32nd: 3000 samples
        r.load (0, p);
        r.run (3000LL * (len + 2));
        std::vector<int> ons;
        for (const auto& o : r.out)
            if (o.on)
                ons.push_back (o.note);
        REQUIRE ((int) ons.size() == len + 2);
        for (int i = 0; i < len + 2; ++i)
            CHECK (ons[(size_t) i] == 40 + i % len);
    }
}

TEST_CASE ("Seq timing: on the host grid at every clock value, tempo, sample rate and block size", "[seq][timing]")
{
    std::mt19937 patterns (2026);
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    const double tempos[] = { 30.0, 97.3, 120.0, 250.0 };
    for (const auto& v : kValues)
        for (double sr : rates)
            for (double bpm : tempos)
            {
                const auto p = randomPattern (patterns, 12);
                const std::int64_t total = gridSample (v.step * (long double) (2 * p.length + 3), sr, bpm) + 1;
                const auto want = reference (p, v, sr, bpm, total);
                std::mt19937 rng (7);
                for (int bs : { 1, 37, 512, 2048, 0 })
                {
                    if (bs == 1 && total > 400000)
                        continue; // sample-sized blocks only where the run stays short
                    INFO ("value " << v.index << " sr " << sr << " bpm " << bpm << " block " << bs);
                    Rig r (sr, bpm);
                    r.settings = play (v.index);
                    r.load (0, p);
                    if (bs == 0)
                        r.blockSize = [&rng] { return std::uniform_int_distribution<int> (1, 2048) (rng); };
                    else
                        r.blockSize = [bs] { return bs; };
                    r.run (total);
                    CHECK (r.sorted() == want);
                }
            }
}

TEST_CASE ("Seq timing: 40 random sequences against the interval model", "[seq][timing][model]")
{
    for (int seed = 1; seed <= 40; ++seed)
    {
        std::mt19937 rng ((unsigned) seed);
        const auto p = randomPattern (rng);
        const auto& v = kValues[(size_t) std::uniform_int_distribution<int> (0, 9) (rng)];
        const double bpm = std::uniform_real_distribution<double> (30.0, 250.0) (rng);
        const std::int64_t total = gridSample (v.step * (long double) (p.length + 5), 48000.0, bpm) + 1;
        INFO ("seed " << seed << " value " << v.index << " length " << p.length);
        Rig r (48000.0, bpm);
        r.settings = play (v.index);
        r.load (0, p);
        r.blockSize = [&rng] { return std::uniform_int_distribution<int> (1, 1024) (rng); };
        r.run (total);
        CHECK (r.sorted() == reference (p, v, 48000.0, bpm, total));
    }
}

TEST_CASE ("Seq timing: free-running (host stopped) Play starts step 1 at once and keeps the tempo", "[seq][timing][free]")
{
    for (int bs : { 64, 333, 1024 })
    {
        INFO ("block " << bs);
        Rig r (48000.0, 90.0);
        r.stopped();
        r.blockSize = [bs] { return bs; };
        r.load (0, pattern ({ note (62), note (65) }));
        r.set (1001, play (2)); // 8th at 90 BPM = 16000 samples
        r.run (1001 + 16000 * 3);
        const std::vector<Out> want { { 1001, true, 62, 100 },          { 1001 + 8000, false, 62, 0 },
                                      { 1001 + 16000, true, 65, 100 },  { 1001 + 24000, false, 65, 0 },
                                      { 1001 + 32000, true, 62, 100 },  { 1001 + 40000, false, 62, 0 } };
        CHECK (r.sorted() == want);
    }
}

TEST_CASE ("Seq timing: following the host, Play mid-bar joins the step of the host position", "[seq][timing]")
{
    Rig r;
    r.load (0, pattern ({ note (60), note (62), note (64), note (65) }));
    r.set (14000, play (6)); // between grid steps 2 (12000) and 3 (18000)
    r.run (30001);
    // Grid step 3 is sequence step 4 (F); grid step 4 wraps to step 1.
    const std::vector<Out> want { { 18000, true, 65, 100 }, { 21000, false, 65, 0 }, { 24000, true, 60, 100 },
                                  { 27000, false, 60, 0 },  { 30000, true, 62, 100 } };
    CHECK (r.sorted() == want);
}

// ---------------------------------------------------------------- transport

TEST_CASE ("Seq transport: stop ends notes at once and runs free from step 1; start returns to the grid", "[seq][transport]")
{
    Rig r;
    r.transport = [] (std::int64_t start) {
        HostClock::Transport t;
        t.hasTempo = t.hasPosition = true;
        t.bpm = 120.0;
        t.ppq = (double) start / 24000.0;
        t.playing = start < 4000 || start >= 40000;
        return t;
    };
    r.blockSize = [] { return 1000; };
    r.settings = play (2); // 8th = 12000, gate 6000
    r.load (0, pattern ({ note (60), note (62), note (64) }));
    r.run (52001);
    const std::vector<Out> want {
        { 0, true, 60, 100 },      { 4000, false, 60, 0 }, // stop inside the gate: ends at the stop
        { 4000, true, 60, 100 },   { 10000, false, 60, 0 }, // free from the stop: step 1 at once
        { 16000, true, 62, 100 },  { 22000, false, 62, 0 },
        { 28000, true, 64, 100 },  { 34000, false, 64, 0 },
        // start at 40000 (host PPQ 40000/24000 = 1.67 = 8th 3.33): the next grid step
        // is 8th 4 at 48000 = step 4 mod 3 = step 2
        { 48000, true, 62, 100 },
    };
    CHECK (r.sorted() == want);
}

TEST_CASE ("Seq transport: a loop or seek ends the sounding notes and plays the step of the new position", "[seq][transport][loop]")
{
    for (int bs : { 500, 1000 })
    {
        INFO ("block " << bs);
        Rig r;
        r.blockSize = [bs] { return bs; };
        r.transport = [] (std::int64_t start) {
            HostClock::Transport t;
            t.hasTempo = t.hasPosition = t.playing = true;
            t.bpm = 120.0;
            // A host loop: 0 .. 20000 samples, then back to 0 (PPQ from the loop start).
            t.ppq = (double) (start % 20000) / 24000.0;
            return t;
        };
        r.settings = play (6);
        // A note tied through the loop end: at the jump it must end at once.
        r.load (0, pattern ({ note (60), note (62), note (64), note (67), kTie }));
        r.run (26001);
        const std::vector<Out> want {
            { 0, true, 60, 100 },     { 3000, false, 60, 0 },  { 6000, true, 62, 100 }, { 9000, false, 62, 0 },
            { 12000, true, 64, 100 }, { 15000, false, 64, 0 }, { 18000, true, 67, 100 },
            { 20000, false, 67, 0 }, // the loop jump (tied G would have gone on to 27000)
            { 20000, true, 60, 100 }, { 23000, false, 60, 0 }, { 26000, true, 62, 100 },
        };
        CHECK (r.sorted() == want);
    }
}

TEST_CASE ("Seq transport: a seek between steps ends a tied note at the jump, not at the next tick", "[seq][transport][loop]")
{
    Rig r;
    r.blockSize = [] { return 1000; };
    r.transport = [] (std::int64_t start) {
        HostClock::Transport t;
        t.hasTempo = t.hasPosition = t.playing = true;
        t.bpm = 120.0;
        // At sample 9000 the host jumps 7500 samples ahead (into step 3, after its gate).
        t.ppq = (double) (start < 9000 ? start : start + 7500) / 24000.0;
        return t;
    };
    r.settings = play (6); // 16th = 6000
    r.load (0, pattern ({ note (60), kTie, kTie, kTie }));
    r.run (18001);
    const std::vector<Out> want {
        { 0, true, 60, 100 },
        { 9000, false, 60, 0 },   // the seek: the tied note ends here
        { 16500, true, 60, 100 }, // host 24000: step 1 again
    };
    CHECK (r.sorted() == want);
}

// ------------------------------------------------- MIDI Start / Stop (#205)

TEST_CASE ("Seq MIDI Start / Stop: free-running, Start plays step 1 at its sample, Stop ends at its sample (#205)", "[seq][midi-transport]")
{
    for (int bs : { 1, 37, 1000 })
    {
        INFO ("block " << bs);
        Rig r;
        r.stopped();
        r.blockSize = [bs] { return bs; };
        r.settings = play (2);
        r.settings.play = false; // Play off: the message switches it on
        r.load (0, pattern ({ note (60), note (62), note (64) }));
        r.realtime (5003, In::midiStart);
        r.realtime (5003 + 15000, In::midiStop); // inside step 2's gate
        r.run (60000);
        // 8th at 120 BPM = 12000 samples, gate 6000; the grid starts at the Start.
        const std::vector<Out> want { { 5003, true, 60, 100 }, { 5003 + 6000, false, 60, 0 },
                                      { 5003 + 12000, true, 62, 100 }, { 5003 + 15000, false, 62, 0 } };
        CHECK (r.sorted() == want);
        CHECK (! r.settings.play);
        CHECK (r.realtimeMessages == 2);
    }
}

TEST_CASE ("Seq MIDI Start while playing free-running restarts from step 1; Continue changes nothing (#205)", "[seq][midi-transport]")
{
    auto run = [] (decltype (In::kind) k) {
        Rig r;
        r.stopped();
        r.blockSize = [] { return 333; };
        r.settings = play (2);
        r.settings.unison = true; // keys transpose the playing sequence
        r.load (0, pattern ({ note (60), note (62), note (64) }));
        r.key (20000, 67, 21000); // +7 from the next step (24000)
        r.realtime (40000, k);
        r.run (52001);
        return std::pair { r.sorted(), r.seq.transposition() };
    };
    // Free from the first block: steps at 0, 12000, 24000 (+7), 36000 (+7), ...
    const auto [cont, contTranspose] = run (In::midiContinue);
    const std::vector<Out> wantContinue { { 0, true, 60, 100 },     { 6000, false, 60, 0 },  { 12000, true, 62, 100 },
                                          { 18000, false, 62, 0 },  { 24000, true, 71, 100 }, { 30000, false, 71, 0 },
                                          { 36000, true, 67, 100 }, { 42000, false, 67, 0 },  { 48000, true, 69, 100 } };
    CHECK (cont == wantContinue);
    CHECK (contTranspose == 7);
    // Start at 40000: the sounding note ends there, step 1 starts there untransposed.
    const auto [start, startTranspose] = run (In::midiStart);
    const std::vector<Out> wantStart { { 0, true, 60, 100 },     { 6000, false, 60, 0 },  { 12000, true, 62, 100 },
                                       { 18000, false, 62, 0 },  { 24000, true, 71, 100 }, { 30000, false, 71, 0 },
                                       { 36000, true, 67, 100 }, { 40000, false, 67, 0 },  { 40000, true, 60, 100 },
                                       { 46000, false, 60, 0 },  { 52000, true, 62, 100 } };
    CHECK (start == wantStart);
    CHECK (startTranspose == 0);
}

TEST_CASE ("Seq MIDI Start / Continue / Stop following the host: the host grid wins (#205)", "[seq][midi-transport]")
{
    auto run = [] (std::vector<std::pair<std::int64_t, decltype (In::kind)>> msgs, bool playing) {
        Rig r; // host playing from PPQ 0 at 120 BPM
        r.blockSize = [] { return 500; };
        r.settings = play (2);
        r.settings.play = playing;
        r.load (0, pattern ({ note (60), note (62), note (64), note (65) }));
        for (auto [at, k] : msgs)
            r.realtime (at, k);
        r.run (50001);
        return r.sorted();
    };
    // Playing: Start mid-step does not restart, Continue does nothing either.
    const auto plain = run ({}, true);
    CHECK (run ({ { 14000, In::midiStart } }, true) == plain);
    CHECK (run ({ { 14000, In::midiContinue } }, true) == plain);
    CHECK (plain.size() == 9u); // 5 steps on, 4 off (the 5th ends after the run)
    // Not playing: Start joins the host grid, as Play on mid-bar: grid step 2
    // (24000) is sequence step 3.
    const std::vector<Out> joined { { 24000, true, 64, 100 }, { 30000, false, 64, 0 }, { 36000, true, 65, 100 },
                                    { 42000, false, 65, 0 },  { 48000, true, 60, 100 } };
    CHECK (run ({ { 14000, In::midiStart } }, false) == joined);
    CHECK (run ({ { 14000, In::midiContinue } }, false) == joined);
    // Stop ends the note at its sample; nothing plays after it.
    const std::vector<Out> stopped { { 0, true, 60, 100 }, { 6000, false, 60, 0 }, { 12000, true, 62, 100 },
                                     { 14000, false, 62, 0 } };
    CHECK (run ({ { 14000, In::midiStop } }, true) == stopped);
}

TEST_CASE ("Seq MIDI Continue after Stop starts as Play on: Nocturne keeps no stopped position (#205)", "[seq][midi-transport]")
{
    Rig r;
    r.stopped();
    r.blockSize = [] { return 256; };
    r.settings = play (2);
    r.load (0, pattern ({ note (60), note (62), note (64) }));
    r.realtime (15000, In::midiStop);
    r.realtime (30001, In::midiContinue);
    r.run (42002);
    const std::vector<Out> want { { 0, true, 60, 100 },     { 6000, false, 60, 0 },  { 12000, true, 62, 100 },
                                  { 15000, false, 62, 0 },  { 30001, true, 60, 100 }, { 36001, false, 60, 0 },
                                  { 42001, true, 62, 100 } };
    CHECK (r.sorted() == want);
}

TEST_CASE ("applyRealtime: which messages change Play (#205)", "[seq][midi-transport]")
{
    using nocturne::midi::Realtime;
    Sequencer seq;
    struct NullSink
    {
        void noteOn (int, float) {}
        void noteOff (int) {}
    } sink;
    nocturne::midi::ParamChange c;
    CHECK (nocturne::midi::applyRealtime (Realtime::start, false, seq, 0, sink, c));
    CHECK (c.index == nocturne::midi::kSeqOnParam);
    CHECK (c.value == 1.0f);
    c = {};
    CHECK (nocturne::midi::applyRealtime (Realtime::continuePlay, false, seq, 0, sink, c));
    CHECK (c.value == 1.0f);
    CHECK (nocturne::midi::applyRealtime (Realtime::stop, true, seq, 0, sink, c));
    CHECK (c.index == nocturne::midi::kSeqOnParam);
    CHECK (c.value == 0.0f);
    for (auto [r, on] : { std::pair { Realtime::start, true }, std::pair { Realtime::continuePlay, true },
                          std::pair { Realtime::stop, false } })
        CHECK (! nocturne::midi::applyRealtime (r, on, seq, 0, sink, c)); // already so: no change
    CHECK (std::string_view (nocturne::state::kParams[(size_t) nocturne::midi::kSeqOnParam].id) == "seq_on");
}

TEST_CASE ("Seq switching: Play off, All Notes Off and a sequence load end the notes at once", "[seq][switch]")
{
    SECTION ("Play off at a sample inside a tie")
    {
        Rig r;
        r.settings = play (6);
        r.load (0, pattern ({ notes ({ { 60, 100 }, { 63, 100 } }), kTie }));
        r.set (7777, SeqSettings {});
        r.run (30000);
        const std::vector<Out> want { { 0, true, 60, 100 }, { 0, true, 63, 100 }, { 7777, false, 60, 0 }, { 7777, false, 63, 0 } };
        CHECK (r.sorted() == want);
        CHECK (r.seq.soundingNoteCount() == 0);
    }
    SECTION ("All Notes Off: notes end, playback goes on at the next step")
    {
        Rig r;
        r.settings = play (6);
        r.load (0, pattern ({ note (60), kTie, note (62) }));
        r.inputs.push_back ({ 4000, In::clear });
        r.run (12001);
        const std::vector<Out> want { { 0, true, 60, 100 }, { 4000, false, 60, 0 }, { 12000, true, 62, 100 } };
        CHECK (r.sorted() == want);
    }
    SECTION ("a new sequence ends the old notes at the block start")
    {
        Rig r;
        r.blockSize = [] { return 1000; };
        r.settings = play (6);
        r.load (0, pattern ({ note (60), kTie }));
        r.load (5000, pattern ({ note (70) }));
        r.run (6001);
        const std::vector<Out> want { { 0, true, 60, 100 }, { 5000, false, 60, 0 }, { 6000, true, 70, 100 } };
        CHECK (r.sorted() == want);
    }
    SECTION ("a clock value change mid-note: the new rate's grid ends it")
    {
        Rig r;
        r.blockSize = [] { return 4000; }; // the change and the new ticks all inside one block
        r.settings = play (2); // 8th: gate end at 6000
        r.load (0, pattern ({ note (60), note (62) }));
        r.set (1000, play (9)); // 32nd: ticks every 1500; next tick 1500 is a gate end
        r.run (3001);
        const std::vector<Out> want { { 0, true, 60, 100 }, { 1500, false, 60, 0 }, { 3000, true, 62, 100 } };
        CHECK (r.sorted() == want);
    }
}

// ---------------------------------------------------------------- recording

TEST_CASE ("Seq record: chords, rests, ties and step back enter the expected steps", "[seq][record]")
{
    Rig r;
    r.stopped();
    r.load (0, pattern ({ note (99), note (98) })); // an old sequence: replaced
    r.set (100, recording());
    // Step 1: C E G as a chord (keys overlap; the chord grows while a key is down).
    r.key (200, 60, 400, 100.0f / 127.0f);
    r.key (300, 64, 500, 90.0f / 127.0f);
    r.key (450, 67, 600, 80.0f / 127.0f); // added while 64 is still down
    // Step 2: a rest (no key down).
    r.set (700, recording (true));
    // Steps 3-5: D, tied two more steps (two presses while holding D).
    r.key (800, 62, 1100, 70.0f / 127.0f);
    r.set (900, recording (false));
    r.set (1000, recording (true));
    // Step 6: F, then stepped back (erased) and replaced by A.
    r.key (1200, 65, 1300);
    r.set (1400, recording (true, true));
    r.key (1500, 69, 1600, 50.0f / 127.0f);
    r.set (1700, SeqSettings {}); // Record off
    r.run (2000);
    const auto want = pattern ({ notes ({ { 60, 100 }, { 64, 90 }, { 67, 80 } }), kRest, note (62, 70), kTie, kTie,
                                 note (69, 50) });
    CHECK (r.seq.pattern() == want);
    CHECK (r.seq.takeRecordedChange());
    CHECK_FALSE (r.seq.takeRecordedChange());
    // Every key was heard (passed on), none taken.
    CHECK (r.passed.size() == 12);
    CHECK (r.out.empty()); // nothing played back
}

TEST_CASE ("Seq record: Play on ends step entry; Rest/Tie and Back then change nothing", "[seq][record]")
{
    Rig r;
    r.stopped();
    r.set (0, recording());
    r.key (100, 60, 200);
    r.key (300, 62, 400);
    SeqSettings playRec = recording();
    playRec.play = true; // Record still on: now it transposes, it does not enter steps
    r.set (500, playRec);
    playRec.restTie = true;
    r.set (600, playRec);
    playRec.stepBack = true;
    r.set (700, playRec);
    playRec.restTie = false;
    r.set (800, playRec);
    r.run (1000);
    CHECK (r.seq.pattern() == pattern ({ note (60, 127), note (62, 127) }));
    CHECK_FALSE (r.seq.isRecording());
}

TEST_CASE ("Seq record: a 7th key and a repeated key add nothing; 64 steps is the limit", "[seq][record][limits]")
{
    Rig r;
    r.stopped();
    r.set (0, recording());
    for (int i = 0; i < 8; ++i)
        r.key (10 + i, 50 + i, 100);
    r.key (20, 50, 30); // 50 again while others are down
    // Then 70 single-note steps: only 63 more fit.
    for (int i = 0; i < 70; ++i)
        r.key (200 + 10 * i, 30 + i, 205 + 10 * i);
    r.set (2000, recording (true)); // a rest on a full sequence: ignored
    r.run (3000);
    const auto& p = r.seq.pattern();
    REQUIRE (p.length == 64);
    CHECK (p.steps[0] == notes ({ { 50, 127 }, { 51, 127 }, { 52, 127 }, { 53, 127 }, { 54, 127 }, { 55, 127 } }));
    for (int i = 1; i < 64; ++i)
        CHECK (p.steps[(size_t) i] == note (30 + i - 1, 127));
    CHECK (r.seq.recordCursor() == 64);
}

TEST_CASE ("Seq record: the old sequence stays until the first entry; step back on a fresh take does nothing", "[seq][record]")
{
    const auto old = pattern ({ note (40), note (41), note (42) });
    Rig r;
    r.stopped();
    r.load (0, old);
    r.set (10, recording());
    r.set (20, recording (false, true)); // step back before any entry
    r.set (30, SeqSettings {});
    r.run (100);
    CHECK (r.seq.pattern() == old);
    CHECK_FALSE (r.seq.takeRecordedChange());

    SECTION ("stepping back to the start empties the take")
    {
        Rig q;
        q.stopped();
        q.load (0, old);
        q.set (10, recording());
        q.key (20, 60, 30);
        q.key (40, 62, 50);
        q.set (60, recording (false, true));
        q.set (70, recording (false, false));
        q.set (80, recording (false, true)); // a third press: nothing left
        q.set (90, SeqSettings {});
        q.run (100);
        CHECK (q.seq.pattern().length == 0);
        CHECK (q.seq.pattern() == SeqPattern {});
    }
    SECTION ("Record off with a chord held keeps it as the last step")
    {
        Rig q;
        q.stopped();
        q.set (10, recording());
        q.key (20, 60);
        q.key (21, 64);
        q.set (30, SeqSettings {});
        q.key (40, 67, 50); // after recording: not recorded
        q.run (100);
        CHECK (q.seq.pattern() == pattern ({ notes ({ { 60, 127 }, { 64, 127 } }) }));
    }
    SECTION ("a press while not recording, or switching with Record, enters nothing")
    {
        Rig q;
        q.stopped();
        q.load (0, old);
        q.set (10, recording (true, true)); // Record on with both buttons changed at once
        q.set (20, SeqSettings { false, false, false, false }); // Record off with both changed back
        q.set (30, SeqSettings { false, false, true, true }); // presses while not recording
        q.run (100);
        CHECK (q.seq.pattern() == old);
    }
}

TEST_CASE ("Seq record then play: what was entered plays back step for step", "[seq][record][playback]")
{
    Rig r;
    r.stopped();
    r.set (0, recording());
    r.key (10, 60, 20, 100.0f / 127.0f);
    r.key (30, 64, 40, 64.0f / 127.0f);
    r.set (41, recording (true)); // tie 64? no key down: a rest
    r.key (50, 67, 70, 1.0f);
    r.set (60, recording (false)); // tie while 67 is down
    r.set (100, SeqSettings {});
    r.set (1000, play (6));
    r.run (1000 + 30000 + 1);
    const std::vector<Out> want { { 1000, true, 60, 100 },  { 4000, false, 60, 0 },  { 7000, true, 64, 64 },
                                  { 10000, false, 64, 0 },  { 19000, true, 67, 127 }, { 28000, false, 67, 0 },
                                  { 31000, true, 60, 100 } };
    CHECK (r.sorted() == want);
}

// ---------------------------------------------------------------- transpose

TEST_CASE ("Seq transpose: Record held while playing, or Unison on, makes keys transpose from middle C", "[seq][transpose]")
{
    SECTION ("Record + key while playing")
    {
        Rig r;
        r.settings = play (6);
        r.load (0, pattern ({ note (60), note (64) }));
        auto rec = play (6);
        rec.record = true;
        r.set (1000, rec);
        r.key (1100, 65, 1200); // +5
        r.set (1300, play (6));
        r.key (8000, 70, 8100); // Record no longer held: plays along, not taken
        r.run (12001);
        const std::vector<Out> want { { 0, true, 60, 100 }, { 3000, false, 60, 0 }, { 6000, true, 69, 100 },
                                      { 9000, false, 69, 0 }, { 12000, true, 65, 100 } };
        CHECK (r.sorted() == want);
        CHECK (r.passed == std::vector<std::pair<int, bool>> { { 70, true }, { 70, false } });
        CHECK (r.seq.pattern() == pattern ({ note (60), note (64) })); // nothing recorded while playing
    }
    SECTION ("Unison: any key transposes, down too, and its note-off is taken even after Unison goes off")
    {
        Rig r;
        auto uni = play (6);
        uni.unison = true;
        r.settings = uni;
        r.load (0, pattern ({ note (60) }));
        r.key (100, 48);         // -12
        r.set (200, play (6));   // Unison off while 48 is down
        r.run (6001);
        CHECK (r.passed.empty());
        CHECK (r.seq.keyOff (48)); // the transposing key's release is taken
        CHECK_FALSE (r.seq.keyOff (48));
        const std::vector<Out> want { { 0, true, 60, 100 }, { 3000, false, 60, 0 }, { 6000, true, 48, 100 } };
        CHECK (r.sorted() == want);
    }
    SECTION ("notes transposed off the MIDI range are left out")
    {
        Rig r;
        auto uni = play (6);
        uni.unison = true;
        r.settings = uni;
        r.load (0, pattern ({ notes ({ { 100, 100 }, { 120, 100 } }) }));
        r.key (10, 72); // +12: 132 is out
        r.run (6001);
        const std::vector<Out> want { { 0, true, 100, 100 }, { 0, true, 120, 100 }, { 3000, false, 100, 0 },
                                      { 3000, false, 120, 0 }, { 6000, true, 112, 100 } };
        CHECK (r.sorted() == want);
    }
    SECTION ("Play off and on again starts untransposed")
    {
        Rig r;
        auto uni = play (6);
        uni.unison = true;
        r.settings = uni;
        r.stopped();
        r.load (0, pattern ({ note (60) }));
        r.key (10, 62, 20);
        r.set (7000, SeqSettings {});
        r.set (8000, uni);
        r.run (8001);
        const std::vector<Out> want { { 0, true, 60, 100 }, { 3000, false, 60, 0 }, { 6000, true, 62, 100 },
                                      { 7000, false, 62, 0 }, { 8000, true, 60, 100 } };
        CHECK (r.sorted() == want);
    }
}

// ---------------------------------------------------------------- arp interaction

TEST_CASE ("Seq and arp exclude each other: Play or Record turns the arpeggiator off", "[seq][arp]")
{
    ArpSettings a;
    a.on = true;
    a.hold = true;
    a.mode = ArpMode::down;
    SeqSettings s;
    CHECK (arpWithSequencer (a, s).on);
    s.play = true;
    CHECK_FALSE (arpWithSequencer (a, s).on);
    CHECK_FALSE (arpWithSequencer (a, s).hold); // Hold steps aside too: no sustain wash
    CHECK (arpWithSequencer (a, s).mode == ArpMode::down);
    s.play = false;
    s.record = true;
    CHECK_FALSE (arpWithSequencer (a, s).on);
    CHECK_FALSE (arpWithSequencer (a, s).hold);
    CHECK (arpWithSequencer (a, SeqSettings {}).hold); // sequencer idle: Hold as set
    a.on = false;
    CHECK_FALSE (arpWithSequencer (a, SeqSettings {}).on);
}

// ---------------------------------------------------------------- engine and fuzz

namespace
{
/** Counts the sequencer's notes per pitch; fails on a note started twice or ended unstarted. */
struct Balance
{
    std::array<int, 128> on {};
    bool ok = true;
    int maxSounding = 0;
    void noteOn (int n, float v)
    {
        ok = ok && n >= 0 && n <= 127 && v > 0.0f && on[(size_t) n] == 0;
        ++on[(size_t) n];
        int c = 0;
        for (int x : on)
            c += x;
        maxSounding = std::max (maxSounding, c);
    }
    void noteOff (int n)
    {
        ok = ok && on[(size_t) n] == 1;
        on[(size_t) n] = 0;
    }
    int sounding() const
    {
        int c = 0;
        for (int x : on)
            c += x;
        return c;
    }
};

/** Both the balance check and a real engine get every note. */
struct EngineSink
{
    Balance& bal;
    SynthEngine& engine;
    void noteOn (int n, float v)
    {
        bal.noteOn (n, v);
        engine.noteOn (n, v);
    }
    void noteOff (int n)
    {
        bal.noteOff (n);
        engine.noteOff (n);
    }
};
} // namespace

TEST_CASE ("Seq fuzz: 40 seeds of random keys, switches, loads and transport never leave a note stuck", "[seq][fuzz]")
{
    for (int seed = 1; seed <= 40; ++seed)
    {
        INFO ("seed " << seed);
        std::mt19937 rng ((unsigned) seed);
        auto uni = [&] (int a, int b) { return std::uniform_int_distribution<int> (a, b) (rng); };
        HostClock clock;
        clock.prepare (48000.0);
        Sequencer seq;
        SynthEngine engine;
        engine.prepare (48000.0, 512);
        SynthParams sp;
        Balance bal;
        EngineSink sink { bal, engine };
        SeqSettings s;
        double ppq = 0.0, bpm = 120.0;
        bool playing = true;
        std::set<int> keysToEngine; // keys the sequencer passed on (played to the engine)
        std::vector<float> l (512), r (512);
        for (int b = 0; b < 600; ++b)
        {
            const int n = uni (1, 512);
            if (uni (0, 40) == 0)
                playing = ! playing;
            if (uni (0, 60) == 0)
                ppq = uni (0, 64) * 0.25; // seek / loop
            if (uni (0, 50) == 0)
                bpm = uni (30, 250);
            HostClock::Transport t { true, bpm, true, ppq, playing };
            clock.beginBlock (t, n);
            ppq += n * bpm / (60.0 * 48000.0);
            if (uni (0, 30) == 0)
                seq.setPattern (randomPattern (rng), sink);
            if (uni (0, 20) == 0)
            {
                sp.unison.on = uni (0, 3) == 0;
                engine.setParams (sp);
            }
            seq.beginBlock (clock, s, sink);
            int pos = 0;
            const int events = uni (0, 4);
            std::vector<int> at;
            for (int e = 0; e < events; ++e)
                at.push_back (uni (0, n - 1));
            std::sort (at.begin(), at.end());
            auto drainTo = [&] (int target) {
                for (int tk = seq.nextTickOffset(); tk < target; tk = seq.nextTickOffset())
                {
                    if (tk > pos)
                        engine.render (l.data(), r.data(), tk - pos);
                    pos = std::max (pos, tk);
                    seq.processTick (sink);
                    REQUIRE (bal.ok);
                }
                if (target > pos)
                {
                    engine.render (l.data(), r.data(), target - pos);
                    pos = target;
                }
            };
            for (int off : at)
            {
                drainTo (off);
                const int k = uni (0, 9);
                const int note = uni (36, 84);
                if (k < 3)
                {
                    if (! seq.keyOn (note, (float) uni (1, 127) / 127.0f))
                    {
                        engine.noteOn (note, 0.5f);
                        keysToEngine.insert (note);
                    }
                }
                else if (k < 6)
                {
                    if (! seq.keyOff (note) && keysToEngine.erase (note) > 0)
                        engine.noteOff (note);
                }
                else if (k == 6)
                {
                    seq.allNotesOff (sink);
                    engine.allNotesOff();
                    keysToEngine.clear();
                }
                else
                {
                    s.play = uni (0, 2) > 0;
                    s.record = uni (0, 3) == 0;
                    s.unison = sp.unison.on;
                    s.clockValue = uni (0, 9);
                    if (uni (0, 2) == 0)
                        s.restTie = ! s.restTie;
                    if (uni (0, 4) == 0)
                        s.stepBack = ! s.stepBack;
                    seq.setSettings (s, off, sink);
                }
                REQUIRE (bal.ok);
                REQUIRE (bal.sounding() == seq.soundingNoteCount());
                REQUIRE (bal.maxSounding <= kSeqMaxNotes);
            }
            drainTo (n);
        }
        // Everything off: Play off, keys up. Nothing of the sequencer sounds, no gate stays on.
        s = {};
        clock.beginBlock ({ true, bpm, true, ppq, playing }, 64);
        seq.beginBlock (clock, s, sink);
        for (int k : keysToEngine)
            if (! seq.keyOff (k))
                engine.noteOff (k);
        for (int k = 0; k < 128; ++k)
            seq.keyOff (k); // taken transposition keys come back too
        CHECK (bal.ok);
        CHECK (bal.sounding() == 0);
        CHECK (seq.soundingNoteCount() == 0);
        for (int v = 0; v < SynthEngine::kNumVoices; ++v)
            CHECK_FALSE (engine.getVoice (v).isGateOn());
    }
}

TEST_CASE ("Seq into the engine: unison stacks each step; a key played along shares the voices", "[seq][engine]")
{
    HostClock clock;
    clock.prepare (48000.0);
    SynthEngine engine;
    engine.prepare (48000.0, 6000);
    SynthParams sp;
    sp.unison.on = true;
    engine.setParams (sp);
    Balance bal;
    EngineSink sink { bal, engine };
    Sequencer seq;
    seq.setPattern (pattern ({ note (60), note (67) }), sink);
    std::vector<float> l (6000), r (6000);
    auto s = play (6);
    s.unison = true;
    int gated = 0;
    for (int b = 0; b < 2; ++b)
    {
        clock.beginBlock ({ true, 120.0, true, b * 0.25, true }, 3000);
        seq.beginBlock (clock, s, sink);
        int pos = 0;
        for (int t = seq.nextTickOffset(); t < 3000; t = seq.nextTickOffset())
        {
            engine.render (l.data(), r.data(), t - pos);
            pos = t;
            seq.processTick (sink);
        }
        if (b == 0)
        {
            gated = 0;
            for (int v = 0; v < SynthEngine::kNumVoices; ++v)
                gated += engine.getVoice (v).isGateOn() && engine.getVoice (v).getNote() == 60 ? 1 : 0;
        }
        engine.render (l.data(), r.data(), 3000 - pos);
    }
    CHECK (gated == SynthEngine::kNumVoices); // the whole stack on the step's note
}

TEST_CASE ("Seq tick list never overruns, even with an enormous block", "[seq][limits]")
{
    HostClock clock;
    clock.prepare (44100.0);
    Sequencer seq;
    Balance bal;
    SynthEngine engine;
    engine.prepare (44100.0, 64);
    EngineSink sink { bal, engine };
    seq.setPattern (pattern ({ note (60), kTie, note (61) }), sink);
    const int n = 2'000'000; // 1024 ticks at 32nd = 128 quarters: about 1.4 M samples at 250 BPM
    clock.beginBlock ({ true, 250.0, true, 0.0, true }, n);
    seq.beginBlock (clock, play (9), sink);
    int count = 0;
    for (int t = seq.nextTickOffset(); t < n; t = seq.nextTickOffset())
    {
        seq.processTick (sink);
        ++count;
    }
    CHECK (count == Sequencer::kMaxTicks);
    CHECK (bal.ok);
}

// ---------------------------------------------------------------- data

TEST_CASE ("Seq pattern: sanitize repairs anything a file could carry", "[seq][data]")
{
    SeqPattern p;
    p.length = 99;
    p.steps[0].kind = SeqStepKind::note; // no notes: a rest
    p.steps[1].kind = static_cast<SeqStepKind> (7);
    p.steps[2].kind = SeqStepKind::note;
    p.steps[2].count = 9;
    p.steps[2].notes = { 60, 60, 200, 61, 62, 63 };
    p.steps[2].velocities = { 0, 5, 5, 200, 5, 5 };
    p.steps[3] = kTie;
    p.steps[3].notes[0] = 9; // stray data in a tie
    p.sanitize();
    CHECK (p.length == 64);
    CHECK (p.steps[0] == kRest);
    CHECK (p.steps[1] == kRest);
    CHECK (p.steps[2] == notes ({ { 60, 1 }, { 127, 5 }, { 61, 127 }, { 62, 5 }, { 63, 5 } }));
    CHECK (p.steps[3] == kTie);
    SeqPattern q = pattern ({ note (1), note (2) });
    q.steps[5] = note (3); // past the length: cleared
    q.sanitize();
    CHECK (q == pattern ({ note (1), note (2) }));
    q.length = -3;
    q.sanitize();
    CHECK (q == SeqPattern {});
}

TEST_CASE ("Seq store: a recording made before the newest load is dropped, one made after it is kept", "[seq][exchange]")
{
    const auto loadedA = pattern ({ note (40) }), loadedB = pattern ({ note (90, 9) });
    SequenceStore st;
    Sequencer seq;
    struct
    {
        void noteOn (int, float) noexcept {}
        void noteOff (int) noexcept {}
    } sink;
    st.set (loadedA);                         // message: load, epoch 1
    st.deliver (seq, sink);                   // audio: plays A
    REQUIRE (seq.pattern() == loadedA);
    st.set (loadedB);                         // message: load B, epoch 2 (not yet taken by the audio thread)
    st.publish (pattern ({ note (50) }));     // audio: a recording made on A (epoch 1)
    CHECK_FALSE (st.collect());               // message: dropped
    CHECK (st.get() == loadedB);
    st.deliver (seq, sink);                   // audio: takes B
    CHECK (seq.pattern() == loadedB);
    st.publish (pattern ({ note (51) }));     // a recording made on B (epoch 2)
    CHECK (st.collect());
    CHECK (st.get() == pattern ({ note (51) }));
    st.publish (pattern ({ note (51) }));     // the same again: no change to report
    CHECK_FALSE (st.collect());
    // A recording published before a load never comes back after it.
    st.publish (pattern ({ note (52) }));
    st.set (loadedA);
    CHECK (st.get() == loadedA);
}

namespace
{
struct NullSink
{
    void noteOn (int, float) noexcept {}
    void noteOff (int) noexcept {}
};

// Hand-written decode of the NRPN table (OM p.80), independent of midi::seqStepField.
void nrpnNote (Sequencer& s, int step1, int slot1, int v) { s.receiveStepData (step1 - 1, slot1 - 1, false, v); }
void nrpnVel (Sequencer& s, int step1, int slot1, int v) { s.receiveStepData (step1 - 1, slot1 - 1, true, v); }
} // namespace

TEST_CASE ("Seq NRPN: a dump in table order builds the sequence; the length enters it (#205)", "[seq][nrpn]")
{
    Sequencer s;
    NullSink sink;
    // As the table orders a dump: every step's note 1, then every velocity 1, then slot 2 ...
    nrpnNote (s, 1, 1, 60);
    nrpnNote (s, 2, 1, 62);
    nrpnNote (s, 3, 1, 64);
    CHECK (s.pattern().length == 0); // nothing enters before the length
    CHECK_FALSE (s.takeRecordedChange());
    nrpnVel (s, 1, 1, 100);
    nrpnVel (s, 2, 1, 0); // velocity 0: slot left out, the step is a rest
    nrpnVel (s, 3, 1, 90);
    nrpnNote (s, 1, 2, 67);
    nrpnVel (s, 1, 2, 80);
    nrpnNote (s, 3, 6, 72); // slot 6 with no slot 2-5
    nrpnVel (s, 3, 6, 70);
    s.receiveLength (3); // 0-63 is 1-64 steps: 4 steps
    CHECK (s.takeRecordedChange());
    CHECK (s.pattern() == pattern ({ notes ({ { 60, 100 }, { 67, 80 } }), kRest, notes ({ { 64, 90 }, { 72, 70 } }), kRest }));
    // An unchanged value changes nothing; a changed one is published again.
    nrpnVel (s, 1, 1, 100);
    s.receiveLength (3);
    CHECK_FALSE (s.takeRecordedChange());
    nrpnVel (s, 1, 1, 101);
    CHECK (s.takeRecordedChange());
    CHECK (s.pattern().steps[0] == notes ({ { 60, 101 }, { 67, 80 } }));
    // Velocity to 0 for every slot: a rest; a note value with velocity 0 adds nothing.
    nrpnVel (s, 1, 1, 0);
    nrpnVel (s, 1, 2, 0);
    nrpnNote (s, 1, 4, 50);
    CHECK (s.pattern().steps[0] == kRest);
    // A repeated note plays once.
    nrpnNote (s, 2, 1, 55);
    nrpnVel (s, 2, 1, 40);
    nrpnNote (s, 2, 2, 55);
    nrpnVel (s, 2, 2, 41);
    CHECK (s.pattern().steps[1] == note (55, 40));
    s.setPattern ({}, sink);
}

TEST_CASE ("Seq NRPN: out-of-range values clamp to the printed ranges (#205)", "[seq][nrpn][limits]")
{
    Sequencer s;
    s.receiveLength (16383);
    CHECK (s.pattern().length == 64);
    s.receiveLength (-5);
    CHECK (s.pattern().length == 1);
    s.receiveLength (0);
    CHECK (s.pattern().length == 1);
    nrpnNote (s, 1, 1, 0);      // below 12
    nrpnVel (s, 1, 1, 16383);   // above 127
    CHECK (s.pattern().steps[0] == note (12, 127));
    nrpnNote (s, 1, 1, 109);    // above 108
    CHECK (s.pattern().steps[0] == note (108, 127));
    nrpnNote (s, 1, 1, 108);
    nrpnVel (s, 1, 1, 1);
    CHECK (s.pattern().steps[0] == note (108, 1));
    nrpnNote (s, 1, 1, 12);
    CHECK (s.pattern().steps[0] == note (12, 1));
    // Addresses outside 64 steps x 6 slots do nothing.
    s.takeRecordedChange();
    s.receiveStepData (64, 0, true, 100);
    s.receiveStepData (-1, 0, true, 100);
    s.receiveStepData (0, 6, true, 100);
    s.receiveStepData (0, -1, true, 100);
    CHECK_FALSE (s.takeRecordedChange());
    CHECK (s.pattern().steps[0] == note (12, 1));
}

TEST_CASE ("Seq NRPN: steps past the length wait; a shorter length clears, a longer one brings them back (#205)", "[seq][nrpn][length]")
{
    Sequencer s;
    NullSink sink;
    s.setPattern (pattern ({ note (40), kTie, notes ({ { 41, 10 }, { 43, 20 } }) }), sink);
    // Slots start from the loaded steps: slot 2 of step 3 is 43.
    nrpnVel (s, 3, 2, 30);
    CHECK (s.pattern().steps[2] == notes ({ { 41, 10 }, { 43, 30 } }));
    // A tie has no NRPN encoding: a slot left at velocity 0 keeps it a tie; a note makes it a note step.
    nrpnNote (s, 2, 1, 70);
    CHECK (s.pattern().steps[1] == kTie);
    nrpnVel (s, 2, 1, 50);
    CHECK (s.pattern().steps[1] == note (70, 50));
    nrpnVel (s, 2, 1, 0);
    CHECK (s.pattern().steps[1] == kRest);
    // Step 10, past the length: kept, not entered.
    nrpnNote (s, 10, 1, 80);
    nrpnVel (s, 10, 1, 81);
    CHECK (s.pattern().length == 3);
    CHECK (s.pattern().steps[9] == kRest);
    s.receiveLength (9); // 10 steps: 4-9 rests, 10 the note received
    CHECK (s.pattern().length == 10);
    CHECK (s.pattern().steps[3] == kRest);
    CHECK (s.pattern().steps[9] == note (80, 81));
    s.receiveLength (1); // 2 steps: the rest is cleared (canonical form) ...
    SeqPattern canon = s.pattern();
    canon.sanitize();
    CHECK (s.pattern() == canon);
    CHECK (s.pattern().steps[2] == kRest);
    s.receiveLength (9); // ... but what was received comes back
    CHECK (s.pattern().steps[2] == notes ({ { 41, 10 }, { 43, 30 } }));
    CHECK (s.pattern().steps[9] == note (80, 81));
    // A load starts the slots again from the loaded sequence: what was
    // received before it is gone.
    s.setPattern (pattern ({ note (30) }), sink);
    nrpnNote (s, 1, 2, 64);
    nrpnVel (s, 1, 2, 70);
    CHECK (s.pattern() == pattern ({ notes ({ { 30, 100 }, { 64, 70 } }) }));
    s.receiveLength (9);
    CHECK (s.pattern().steps[2] == kRest);
    CHECK (s.pattern().steps[9] == kRest);
}

TEST_CASE ("Seq NRPN: ties are not kept once a slot sounded, nor past a shortened length (#205)", "[seq][nrpn][tie]")
{
    Sequencer s;
    NullSink sink;
    s.setPattern (pattern ({ note (40), kTie, kTie }), sink);
    // A write that leaves no slot playing keeps a tie a tie.
    nrpnNote (s, 2, 1, 50);
    nrpnVel (s, 2, 3, 0);
    CHECK (s.pattern().steps[1] == kTie);
    // A tie that got a velocity and lost it is a rest, not a tie again.
    nrpnVel (s, 2, 1, 70);
    CHECK (s.pattern().steps[1] == note (50, 70));
    nrpnVel (s, 2, 1, 0);
    CHECK (s.pattern().steps[1] == kRest);
    // A tie past a shortened length comes back as a rest.
    s.receiveLength (1); // 2 steps
    s.receiveLength (2); // 3 steps
    CHECK (s.pattern() == pattern ({ note (40), kRest, kRest }));
}

TEST_CASE ("Seq NRPN: ignored while recording; slots follow what recording entered (#205)", "[seq][nrpn][record]")
{
    Rig r;
    r.stopped();
    r.load (0, pattern ({ note (99) }));
    r.set (100, recording());
    r.key (200, 60, 300, 100.0f / 127.0f);
    r.run (400);
    REQUIRE (r.seq.isRecording());
    REQUIRE (r.seq.pattern() == pattern ({ note (60) }));
    r.seq.takeRecordedChange();
    r.seq.receiveLength (5);
    nrpnVel (r.seq, 1, 1, 1);
    CHECK_FALSE (r.seq.takeRecordedChange());
    CHECK (r.seq.pattern() == pattern ({ note (60) }));
    // Record off: NRPNs act again, on the recorded steps.
    NullSink sink;
    r.seq.setSettings (SeqSettings {}, 0, sink);
    REQUIRE_FALSE (r.seq.isRecording());
    nrpnNote (r.seq, 1, 2, 64);
    nrpnVel (r.seq, 1, 2, 70);
    CHECK (r.seq.pattern() == pattern ({ notes ({ { 60, 100 }, { 64, 70 } }) }));
    CHECK (r.seq.takeRecordedChange());
}

TEST_CASE ("Seq store: a change taken by a save stays to be reported, once; a load drops it (#205)", "[seq][exchange][dirty]")
{
    SequenceStore st;
    Sequencer seq;
    struct
    {
        void noteOn (int, float) noexcept {}
        void noteOff (int) noexcept {}
    } sink;
    st.set (pattern ({ note (40) }));
    st.deliver (seq, sink);
    REQUIRE (seq.pattern() == pattern ({ note (40) }));
    CHECK_FALSE (st.takeUnreportedChange()); // a load is not a change to report
    st.publish (pattern ({ note (40) }));    // recorded the same sequence again
    CHECK (st.get() == pattern ({ note (40) }));
    CHECK_FALSE (st.takeUnreportedChange()); // unchanged: nothing to report
    st.publish (pattern ({ note (41) }));
    CHECK (st.get() == pattern ({ note (41) })); // a save takes the change ...
    CHECK_FALSE (st.collect());                  // ... so the timer's collect finds nothing new
    CHECK (st.takeUnreportedChange());           // ... but it is still reported
    CHECK_FALSE (st.takeUnreportedChange());     // once
    st.publish (pattern ({ note (42) }));
    CHECK (st.collect());
    CHECK (st.takeUnreportedChange());
    st.publish (pattern ({ note (43) }));
    CHECK (st.get() == pattern ({ note (43) }));
    st.set (pattern ({ note (44) })); // a load replaces it before it was reported
    CHECK_FALSE (st.takeUnreportedChange());
}

TEST_CASE ("Seq exchange: whole sequences cross threads without tearing, newest wins", "[seq][exchange]")
{
    SequenceExchange x;
    // Single-threaded semantics first.
    CHECK (x.receive() == nullptr);
    x.post (pattern ({ note (1) }), 1);
    x.post (pattern ({ note (2) }), 2);
    const auto* got = x.receive();
    REQUIRE (got != nullptr);
    CHECK (got->epoch == 2);
    CHECK (got->pattern == pattern ({ note (2) }));
    CHECK (x.receive() == nullptr);
    x.publish (pattern ({ note (3) }), 2);
    const auto* back = x.collect();
    REQUIRE (back != nullptr);
    CHECK (back->pattern == pattern ({ note (3) }));
    CHECK (x.collect() == nullptr);

    // Concurrent: a writer posts sequences whose every note equals the epoch
    // (mod 128) and whose length is epoch % 64 + 1; the reader checks each
    // sequence it receives is whole and epochs only grow.
    auto make = [] (std::uint32_t e) {
        SeqPattern p;
        p.length = (int) (e % 64) + 1;
        for (int i = 0; i < p.length; ++i)
        {
            SeqStep s;
            for (int k = 0; k < 6; ++k)
                s.addNote ((int) ((e + (std::uint32_t) k) % 128), 1 + (int) (e % 127));
            p.steps[(size_t) i] = s;
        }
        return p;
    };
    SequenceExchange y;
    constexpr std::uint32_t kCount = 20000;
    std::atomic<bool> done { false };
    std::thread writer ([&] {
        for (std::uint32_t e = 1; e <= kCount; ++e)
            y.post (make (e), e);
        done = true;
    });
    std::uint32_t last = 0;
    int received = 0;
    bool whole = true, ordered = true;
    while (! done.load() || last != kCount)
    {
        if (const auto* s = y.receive())
        {
            ++received;
            whole = whole && s->pattern == make (s->epoch);
            ordered = ordered && s->epoch > last;
            last = s->epoch;
        }
    }
    writer.join();
    CHECK (whole);
    CHECK (ordered);
    CHECK (last == kCount);
    CHECK (received > 0);
}

// ---------------------------------------------------------------- step editor (#205)

TEST_CASE ("Seq edit: rests, ties and notes past the end lengthen the sequence (#205, INFERRED)", "[seq][edit]")
{
    SeqPattern p = pattern ({ note (60, 90), SeqStep::makeTie() });
    seqedit::setRest (p, 1);
    CHECK (p == pattern ({ note (60, 90), SeqStep::makeRest() }));
    seqedit::setTie (p, 4); // past the end: steps 3 and 4 are rests, step 5 the tie
    CHECK (p.length == 5);
    CHECK (p.steps[2] == SeqStep::makeRest());
    CHECK (p.steps[3] == SeqStep::makeRest());
    CHECK (p.steps[4] == SeqStep::makeTie());
    seqedit::setNote (p, 7, 72);
    CHECK (p.length == 8);
    CHECK (p.steps[7] == note (72, seqedit::kEditVelocity)); // a new note: velocity 100
    seqedit::setNote (p, 0, 48);
    CHECK (p.steps[0] == note (48, 90)); // replaces the notes, keeps the step's velocity
    CHECK (p.length == 8);
    // Out of range: nothing.
    const auto before = p;
    seqedit::setNote (p, 64, 60);
    seqedit::setNote (p, -1, 60);
    seqedit::setNote (p, 3, 128);
    seqedit::setRest (p, 64);
    seqedit::setTie (p, -1);
    CHECK (p == before);
    p.sanitize();
    CHECK (p == before); // the edits keep the canonical form
}

TEST_CASE ("Seq edit: notes are added and removed one at a time, up to six (#205, INFERRED)", "[seq][edit]")
{
    SeqPattern p = pattern ({ SeqStep::makeTie() });
    CHECK (seqedit::toggleNote (p, 0, 60)); // a tie becomes a note step
    CHECK (p.steps[0] == note (60, seqedit::kEditVelocity));
    p.steps[0].velocities[0] = 70;
    for (int n : { 64, 67, 71, 74, 77 })
        CHECK (seqedit::toggleNote (p, 0, n));
    CHECK (p.steps[0] == notes ({ { 60, 70 }, { 64, 70 }, { 67, 70 }, { 71, 70 }, { 74, 70 }, { 77, 70 } }));
    CHECK_FALSE (seqedit::toggleNote (p, 0, 80)); // a seventh: nothing
    CHECK (p.steps[0].count == 6);
    CHECK (seqedit::toggleNote (p, 0, 67)); // present: removed, order kept
    CHECK (p.steps[0] == notes ({ { 60, 70 }, { 64, 70 }, { 71, 70 }, { 74, 70 }, { 77, 70 } }));
    for (int n : { 60, 64, 71, 74 })
        CHECK (seqedit::toggleNote (p, 0, n));
    CHECK (p.steps[0] == note (77, 70));
    CHECK (seqedit::toggleNote (p, 0, 77)); // the last note: a rest
    CHECK (p.steps[0] == SeqStep::makeRest());
    CHECK (p.length == 1);
    CHECK (seqedit::toggleNote (p, 2, 50)); // past the end: lengthens
    CHECK (p.length == 3);
    CHECK (p.steps[2] == note (50, seqedit::kEditVelocity));
}

TEST_CASE ("Seq edit: transposing moves every note of a step, or none (#205, INFERRED)", "[seq][edit]")
{
    SeqPattern p = pattern ({ notes ({ { 60, 100 }, { 64, 90 } }), SeqStep::makeRest(), note (126), SeqStep::makeTie() });
    CHECK (seqedit::transpose (p, 0, 12));
    CHECK (p.steps[0] == notes ({ { 72, 100 }, { 76, 90 } }));
    CHECK (seqedit::transpose (p, 0, -1));
    CHECK (p.steps[0] == notes ({ { 71, 100 }, { 75, 90 } }));
    CHECK (seqedit::transpose (p, 2, 1));
    CHECK (p.steps[2] == note (127));
    const auto before = p;
    CHECK_FALSE (seqedit::transpose (p, 2, 1));    // would leave 0..127
    CHECK_FALSE (seqedit::transpose (p, 0, -72));  // 71 - 72 < 0: no note moves
    CHECK_FALSE (seqedit::transpose (p, 1, 1));    // a rest has no notes
    CHECK_FALSE (seqedit::transpose (p, 3, 1));    // nor a tie
    CHECK_FALSE (seqedit::transpose (p, 4, 1));    // past the end
    CHECK (p == before);
}

TEST_CASE ("Seq edit: the length clears the steps past it and fills new ones with rests (#205, INFERRED)", "[seq][edit]")
{
    SeqPattern p = pattern ({ note (60), note (62), note (64), SeqStep::makeTie() });
    seqedit::setLength (p, 2);
    CHECK (p == pattern ({ note (60), note (62) }));
    seqedit::setLength (p, 5);
    CHECK (p == pattern ({ note (60), note (62), SeqStep::makeRest(), SeqStep::makeRest(), SeqStep::makeRest() }));
    seqedit::setLength (p, 0);
    CHECK (p.length == 1); // at least one step
    seqedit::setLength (p, 99);
    CHECK (p.length == kSeqMaxSteps);
    auto q = p;
    q.sanitize();
    CHECK (q == p);
    // The suggested note: the nearest note step before, else middle C.
    const auto s = pattern ({ note (50), SeqStep::makeRest(), notes ({ { 67, 1 }, { 40, 2 } }), SeqStep::makeTie() });
    CHECK (seqedit::suggestedNote (s, 0) == 60);
    CHECK (seqedit::suggestedNote (s, 1) == 50);
    CHECK (seqedit::suggestedNote (s, 2) == 50);
    CHECK (seqedit::suggestedNote (s, 3) == 67);
    CHECK (seqedit::suggestedNote (s, 30) == 67); // past the end: from the last step
}

namespace
{
/** The audio thread's side of a block, as the processor runs it: a load or
    an edit at the start, then (here) an NRPN write, then the publish. */
struct AudioSide
{
    SequenceStore& st;
    Sequencer seq;
    NullSink sink;
    void blockStart() { st.deliver (seq, sink); }
    void blockEnd()
    {
        if (seq.takeRecordedChange())
            st.publish (seq.pattern());
    }
};

SeqPattern twoSteps()
{
    return pattern ({ note (60), note (40) });
}
} // namespace

TEST_CASE ("Seq store: an edit is merged, handed over once and reported once (#205)", "[seq][exchange][edit][dirty]")
{
    SequenceStore st;
    AudioSide audio { st };
    st.set (pattern ({ note (40) }));
    audio.blockStart();
    CHECK (audio.seq.pattern() == pattern ({ note (40) }));
    CHECK_FALSE (st.takeUnreportedChange());

    // An edit that changes nothing: nothing handed over, nothing to report.
    CHECK_FALSE (st.edit ([] (SeqPattern& p) { seqedit::setNote (p, 0, 40); }));
    audio.blockStart();
    CHECK (audio.seq.pattern() == pattern ({ note (40) }));
    CHECK_FALSE (st.takeUnreportedChange());

    // A change: saved, merged into what plays, reported once.
    CHECK (st.edit ([] (SeqPattern& p) { seqedit::setNote (p, 0, 41); }));
    CHECK (st.get() == pattern ({ note (41) }));
    audio.blockStart();
    CHECK (audio.seq.pattern() == pattern ({ note (41) }));
    CHECK (st.takeUnreportedChange());
    CHECK_FALSE (st.takeUnreportedChange());
    audio.blockStart(); // nothing new
    CHECK (audio.seq.pattern() == pattern ({ note (41) }));

    // The edit's result is canonical (sanitized) whatever the change did.
    CHECK (st.edit ([] (SeqPattern& p) {
        p.length = 2;
        p.steps[5] = note (70); // past the length: cleared
    }));
    CHECK (st.get() == pattern ({ note (41), SeqStep::makeRest() }));
    audio.blockStart();
    CHECK (audio.seq.pattern() == st.get());

    // An edit made before a newer load is dropped on both sides; the load wins.
    CHECK (st.edit ([] (SeqPattern& p) { seqedit::setTie (p, 1); }));
    st.set (pattern ({ note (30) }));
    CHECK_FALSE (st.takeUnreportedChange()); // a load drops an edit not yet reported
    audio.blockStart();
    CHECK (audio.seq.pattern() == pattern ({ note (30) }));
    CHECK (st.get() == pattern ({ note (30) }));
    // A recording published before that load is dropped too.
    st.publish (pattern ({ note (99) }));
    st.set (pattern ({ note (31) }));
    CHECK (st.get() == pattern ({ note (31) }));
}

TEST_CASE ("Seq store: an NRPN change to another step during an edit is never lost (#205 review S1)", "[seq][exchange][edit][nrpn]")
{
    // The reviewer's race, made deterministic: the audio thread applies an
    // NRPN write to step 2 in the block during which the message thread edits
    // step 1 (the edit's collect sees nothing yet), and publishes it at the
    // block's end, before it takes the edit.
    SequenceStore st;
    AudioSide audio { st };
    st.set (twoSteps());
    audio.blockStart();
    audio.seq.receiveStepData (1, 0, false, 77);                 // audio: NRPN step 2 note -> 77
    CHECK (st.edit ([] (SeqPattern& p) { seqedit::setNote (p, 0, 61); })); // message: edit step 1
    audio.blockEnd();                                             // audio: publishes the NRPN change
    audio.blockStart();                                           // audio: takes the edit
    const auto want = pattern ({ note (61), note (77) });
    CHECK (audio.seq.pattern() == want); // what plays has both
    CHECK (st.get() == want);            // and so has what is saved
    CHECK (st.takeUnreportedChange());   // reported, once
    CHECK_FALSE (st.takeUnreportedChange());
    audio.blockEnd();
    audio.blockStart();
    CHECK (audio.seq.pattern() == want);
    CHECK (st.get() == want);
}

TEST_CASE ("Seq store: an NRPN change after an edit was applied survives later edits (#205 review S1)", "[seq][exchange][edit][nrpn]")
{
    SequenceStore st;
    AudioSide audio { st };
    st.set (twoSteps());
    audio.blockStart();
    CHECK (st.edit ([] (SeqPattern& p) { seqedit::setNote (p, 0, 62); })); // edit 1: step 1
    audio.blockStart();                                                     // applied
    audio.seq.receiveStepData (0, 0, false, 70);                            // NRPN: step 1 -> 70, after the edit
    CHECK (st.edit ([] (SeqPattern& p) { seqedit::setTie (p, 2); }));       // edit 2 (collects nothing yet)
    audio.blockEnd();                                                       // publishes step 1 = 70
    audio.blockStart();                                                     // takes edit 2: step 1 untouched
    const auto want = pattern ({ note (70), note (40), SeqStep::makeTie() });
    CHECK (audio.seq.pattern() == want);
    CHECK (st.get() == want);

    // The same step: an edit taken after the NRPN write wins on both sides.
    audio.seq.receiveStepData (1, 0, false, 50);                            // NRPN: step 2 -> 50
    CHECK (st.edit ([] (SeqPattern& p) { seqedit::setNote (p, 1, 52); }));  // edit: step 2 -> 52
    audio.blockEnd();
    audio.blockStart();
    const auto want2 = pattern ({ note (70), note (52), SeqStep::makeTie() });
    CHECK (audio.seq.pattern() == want2);
    CHECK (st.get() == want2);

    // A length change by NRPN and an edit of a step past it: both apply the same rule.
    audio.seq.receiveLength (0);                                           // NRPN: length 1
    CHECK (st.edit ([] (SeqPattern& p) { seqedit::setNote (p, 1, 53); }));  // edit step 2 (length unchanged)
    audio.blockEnd();
    audio.blockStart();
    CHECK (audio.seq.pattern() == st.get());
    CHECK (st.get() == pattern ({ note (70) })); // the shorter length clears the edited step on both sides
}

TEST_CASE ("Seq store: an edit applies to the sequence as the audio thread last published it (#205)", "[seq][exchange][edit][nrpn]")
{
    // An NRPN change already published when the edit is made: the edit's
    // change (here relative, a transposition) starts from it.
    SequenceStore st;
    AudioSide audio { st };
    st.set (twoSteps());
    audio.blockStart();
    audio.seq.receiveStepData (0, 0, false, 70); // step 1 -> 70
    audio.blockEnd();                            // published, not collected yet
    CHECK (st.edit ([] (SeqPattern& p) { seqedit::transpose (p, 0, 1); }));
    audio.blockStart();
    CHECK (st.get() == pattern ({ note (71), note (40) }));
    CHECK (audio.seq.pattern() == st.get());
}

TEST_CASE ("Seq: a panel edit arriving during step entry restarts it on the edited sequence (#205 review N3)", "[seq][record][edit]")
{
    // The panel checks Record / Play on the message thread; the audio thread
    // may have started step entry before the edit arrives. It then starts
    // over on the edited sequence, as after a load.
    Rig r;
    r.stopped();
    r.blockSize = [] { return 100; };
    r.load (0, pattern ({ note (99) }));
    r.set (100, recording());
    r.key (200, 60, 300);              // step 1 entered
    r.edit (400, pattern ({ note (50), note (51) }));
    r.key (500, 62, 600);              // the first entry after the edit starts a new sequence
    r.set (700, SeqSettings {});
    r.run (800);
    CHECK (r.seq.pattern() == pattern ({ note (62, 127) }));
}

TEST_CASE ("Seq store: an edit made before a newer load never reaches the loaded sequence (#205 review S1)", "[seq][exchange][edit]")
{
    SequenceStore st;
    AudioSide audio { st };
    st.set (twoSteps());
    audio.blockStart();
    CHECK (st.edit ([] (SeqPattern& p) { seqedit::setNote (p, 0, 45); }));
    st.set (pattern ({ note (30), note (31) })); // the audio thread takes both at once
    audio.blockStart();
    CHECK (audio.seq.pattern() == pattern ({ note (30), note (31) }));
    CHECK (st.get() == pattern ({ note (30), note (31) }));
    // The steps edited before the load count as unedited after it: an NRPN
    // change to step 1 made on the loaded sequence is taken.
    audio.seq.receiveStepData (0, 0, false, 33);
    audio.blockEnd();
    audio.blockStart();
    CHECK (st.get() == pattern ({ note (33), note (31) }));
    CHECK (audio.seq.pattern() == st.get());
}

TEST_CASE ("Seq store: the NRPN slots of an edited step start again from it (#205 review S1)", "[seq][exchange][edit][nrpn]")
{
    SequenceStore st;
    AudioSide audio { st };
    st.set (twoSteps());
    audio.blockStart();
    audio.seq.receiveStepData (1, 0, false, 41); // the slots are in use (synced from the load)
    audio.blockEnd();
    CHECK (st.edit ([] (SeqPattern& p) { seqedit::setNote (p, 0, 63); }));
    audio.blockStart();
    // A velocity for step 1's slot 2 adds its note (middle C, the empty slot's) to the edited note.
    audio.seq.receiveStepData (0, 1, true, 90);
    CHECK (audio.seq.pattern().steps[0] == notes ({ { 63, 100 }, { 60, 90 } }));
}

TEST_CASE ("Seq store: an edit past the old end never shortens a length an NRPN just raised (#205 review SF-A)", "[seq][exchange][edit][nrpn]")
{
    // The reviewer's len.cpp: in one audio block NRPN data fills steps 9-16
    // and 169 raises the length from 8 to 16; before the block's publish the
    // panel sets step 11, which on the message side (still 8 long) lengthens
    // the sequence to 11. That edit only needs the sequence to reach step 11.
    SequenceStore st;
    AudioSide audio { st };
    SeqPattern p;
    p.length = 8;
    for (int i = 0; i < 8; ++i)
        p.steps[(size_t) i] = note (60);
    st.set (p);
    audio.blockStart();
    for (int i = 8; i < 16; ++i)
    {
        audio.seq.receiveStepData (i, 0, false, 70);
        audio.seq.receiveStepData (i, 0, true, 90);
    }
    audio.seq.receiveLength (15);                                           // length 16
    CHECK (st.edit ([] (SeqPattern& q) { seqedit::setNote (q, 10, 50); })); // message: length 11
    audio.blockEnd();
    audio.blockStart();
    SeqPattern want = p;
    want.length = 16;
    for (int i = 8; i < 16; ++i)
        want.steps[(size_t) i] = note (70, 90);
    want.steps[10] = note (50);
    CHECK (audio.seq.pattern() == want);
    CHECK (st.get() == want);
}

TEST_CASE ("Seq store: an explicit length (End Sequence Here) is set, also over an NRPN raise (#205 review SF-A)", "[seq][exchange][edit][nrpn]")
{
    SequenceStore st;
    AudioSide audio { st };
    st.set (twoSteps());
    audio.blockStart();
    audio.seq.receiveLength (5); // NRPN: length 6
    CHECK (st.edit ([] (SeqPattern& q) { seqedit::setLength (q, 4); }, SeqLengthRule::exact));
    audio.blockEnd();
    audio.blockStart();
    const auto want = pattern ({ note (60), note (40), kRest, kRest });
    CHECK (audio.seq.pattern() == want);
    CHECK (st.get() == want);
    // The same edit as "at least" leaves the longer length.
    audio.seq.receiveLength (5);
    CHECK (st.edit ([] (SeqPattern& q) { seqedit::setNote (q, 2, 55); })); // within the length: no length edit
    audio.blockEnd();
    audio.blockStart();
    CHECK (audio.seq.pattern() == st.get());
    CHECK (st.get().length == 6);
    // An explicit length after a minimum not yet applied replaces it.
    CHECK (st.edit ([] (SeqPattern& q) { seqedit::setNote (q, 9, 57); }));                       // at least 10
    CHECK (st.edit ([] (SeqPattern& q) { seqedit::setLength (q, 3); }, SeqLengthRule::exact)); // then 3
    audio.blockStart();
    CHECK (audio.seq.pattern().length == 3);
    CHECK (audio.seq.pattern() == st.get());
}

TEST_CASE ("Seq store: a load and an edit posted between the audio thread's two reads are both taken (#205 review SF-B)", "[seq][exchange][edit]")
{
    // The audio thread reads the edit slot, then the load slot. A load and an
    // edit made on it, posted between those reads, are taken over two blocks:
    // the load now, the edit (seen with its load) at the next block. Read the
    // other way round, the edit would be seen without its load and dropped.
    SequenceStore st;
    Sequencer seq;
    NullSink sink;
    st.set (twoSteps());
    st.deliver (seq, sink);
    const auto loaded = pattern ({ note (30), note (31) });
    st.deliver (seq, sink, [&] {
        st.set (loaded);
        CHECK (st.edit ([] (SeqPattern& q) { seqedit::setNote (q, 1, 35); }));
    });
    st.deliver (seq, sink);
    const auto want = pattern ({ note (30), note (35) });
    CHECK (st.get() == want);
    CHECK (seq.pattern() == want);
}

TEST_CASE ("Seq store: steps an edit brings within the length drop the NRPN slots received for them (#205 review nit 4)", "[seq][exchange][edit][nrpn]")
{
    SequenceStore st;
    AudioSide audio { st };
    st.set (twoSteps());
    audio.blockStart();
    audio.seq.receiveStepData (2, 0, false, 66); // step 3, past the length: kept in its slot
    audio.seq.receiveStepData (2, 0, true, 90);
    CHECK (st.edit ([] (SeqPattern& q) { seqedit::setNote (q, 3, 50); })); // step 4: length 4, step 3 a rest
    audio.blockStart();
    CHECK (audio.seq.pattern() == pattern ({ note (60), note (40), kRest, note (50) }));
    // A velocity for step 3's slot 2: the old slot 1 (66) does not come back.
    audio.seq.receiveStepData (2, 1, true, 80);
    CHECK (audio.seq.pattern().steps[2] == note (60, 80));
}

TEST_CASE ("Seq store: an edit keeps the NRPN slots of the other steps (#205 review S1)", "[seq][exchange][edit][nrpn]")
{
    SequenceStore st;
    AudioSide audio { st };
    st.set (twoSteps());
    audio.blockStart();
    // A note received for step 3, past the length: kept in its slot.
    audio.seq.receiveStepData (2, 0, false, 66);
    audio.seq.receiveStepData (2, 0, true, 90);
    CHECK (st.edit ([] (SeqPattern& p) { seqedit::setNote (p, 0, 63); }));
    audio.blockStart();
    audio.seq.receiveLength (2); // length 3 brings the received step in
    CHECK (audio.seq.pattern() == pattern ({ note (63), note (40), note (66, 90) }));
}

TEST_CASE ("Seq store: edits racing audio-thread NRPN writes, both sides end equal and nothing is lost (#205 review S1)",
           "[seq][exchange][edit][thread]")
{
    // The reviewer's harness (2000 trials there): the message thread edits
    // step 1 while the audio thread runs blocks and writes step 2 by NRPN.
    int lost = 0, unequal = 0;
    constexpr int trials = 300;
    for (int t = 0; t < trials; ++t)
    {
        SequenceStore st;
        std::mutex m;
        AudioSide audio { st };
        st.set (twoSteps());
        std::atomic<bool> go { false }, audioDone { false };
        const int x = 50 + (t % 40);
        std::thread audioThread ([&] {
            while (! go.load()) {}
            for (int b = 0; b < 400; ++b)
            {
                audio.blockStart();
                if (b == 200)
                    audio.seq.receiveStepData (1, 0, false, x);
                audio.blockEnd();
            }
            audioDone = true;
        });
        std::thread messageThread ([&] {
            while (! go.load()) {}
            int k = 0;
            while (! audioDone.load())
            {
                const std::scoped_lock l (m);
                st.edit ([k] (SeqPattern& q) { seqedit::setNote (q, 0, (k & 1) ? 61 : 60); });
                ++k;
            }
        });
        go = true;
        audioThread.join();
        messageThread.join();
        audio.blockStart(); // a last block takes any edit still pending
        audio.blockEnd();
        const auto saved = st.get();
        if (audio.seq.pattern().steps[1].notes[0] != x || saved.steps[1].notes[0] != x)
            ++lost;
        if (! (audio.seq.pattern() == saved))
            ++unequal;
    }
    CHECK (lost == 0);
    CHECK (unequal == 0);
}
