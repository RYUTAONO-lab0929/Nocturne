// NOC-SEQ-001 (#48): arpeggiator pattern, timing, hold and stuck-note tests.
//
// The expected sequences and sample positions are computed here independently
// of src/dsp/sequencing/Arpeggiator.h: patterns from the rules in
// docs/specs/ARPEGGIATOR.md (a plain reference written for the test), times
// from long-double grid arithmetic (step k starts on the first sample at or
// after k x step).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <vector>

#include "dsp/sequencing/Arpeggiator.h"
#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

namespace
{
enum class Kind
{
    on,
    off,
    sustain,
    allOff // the plug-in's engine.allNotesOff() after clearKeys (recorded by the rig)
};

struct Out
{
    std::int64_t sample;
    Kind kind;
    int note;
    float velocity;
    bool operator== (const Out&) const = default;
};

struct Recorder
{
    std::vector<Out>* out;
    const std::int64_t* now;
    void noteOn (int n, float v) { out->push_back ({ *now, Kind::on, n, v }); }
    void noteOff (int n) { out->push_back ({ *now, Kind::off, n, 0.0f }); }
    void sustain (bool d) { out->push_back ({ *now, Kind::sustain, d ? 1 : 0, 0.0f }); }
};

struct In
{
    std::int64_t sample;
    enum
    {
        keyOn,
        keyOff,
        pedal,
        settings,
        clear
    } kind;
    int note = 0;
    float velocity = 1.0f;
    ArpSettings s {};
};

/** Drives a HostClock + Arpeggiator the way the plug-in does: per block,
    clock.beginBlock, arp.beginBlock, then inputs and ticks in sample order,
    inputs at a sample before the tick at that sample. */
struct Rig
{
    double sr = 48000.0;
    HostClock clock;
    Arpeggiator arp;
    ArpSettings settings;
    std::vector<In> inputs;
    std::vector<Out> out;
    std::int64_t now = 0;
    /** Transport for the block starting at `start` (default: host playing at 120 BPM from 0). */
    std::function<HostClock::Transport (std::int64_t start)> transport;
    std::function<int()> blockSize = [] { return 256; };
    double bpm = 120.0;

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

    void key (std::int64_t at, int note, std::int64_t until = -1, float vel = 1.0f)
    {
        inputs.push_back ({ at, In::keyOn, note, vel, {} });
        if (until >= 0)
            inputs.push_back ({ until, In::keyOff, note, 0.0f, {} });
    }
    void set (std::int64_t at, ArpSettings s) { inputs.push_back ({ at, In::settings, 0, 0.0f, s }); }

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
            arp.beginBlock (clock, settings, rec);
            auto drain = [&] (int upTo) {
                for (int t = arp.nextTickOffset(); t < upTo; t = arp.nextTickOffset())
                {
                    now = start + t;
                    arp.processTick (rec);
                }
            };
            for (; next < inputs.size() && inputs[next].sample < start + n; ++next)
            {
                const auto& e = inputs[next];
                const int off = (int) std::max<std::int64_t> (0, e.sample - start);
                drain (off);
                now = start + off;
                switch (e.kind)
                {
                    case In::keyOn: arp.keyOn (e.note, e.velocity, off, rec); break;
                    case In::keyOff: arp.keyOff (e.note, rec); break;
                    case In::pedal: arp.setPedal (e.note != 0, rec); break;
                    case In::clear:
                        arp.clearKeys (rec);
                        out.push_back ({ now, Kind::allOff, -1, 0.0f });
                        break;
                    case In::settings:
                        settings = e.s;
                        arp.setSettings (settings, off, rec);
                        break;
                }
            }
            drain (n);
            start += n;
        }
    }

    std::vector<Out> only (Kind k) const
    {
        std::vector<Out> r;
        for (const auto& o : out)
            if (o.kind == k)
                r.push_back (o);
        return r;
    }
    std::vector<int> notesOn() const
    {
        std::vector<int> r;
        for (const auto& o : out)
            if (o.kind == Kind::on)
                r.push_back (o.note);
        return r;
    }
};

ArpSettings arp (ArpMode mode, int octaves = 1, int value = 6, bool hold = false)
{
    ArpSettings s;
    s.on = true;
    s.mode = mode;
    s.octaves = octaves;
    s.clockValue = value;
    s.hold = hold;
    return s;
}

// ---- independent reference patterns (docs/specs/ARPEGGIATOR.md) ----------
std::vector<int> refPass (ArpMode mode, std::vector<int> played, int octaves)
{
    if (mode != ArpMode::assign)
        std::sort (played.begin(), played.end());
    std::vector<int> pass;
    for (int o = 0; o < octaves; ++o)
        for (int n : played)
            if (n + 12 * o <= 127)
                pass.push_back (n + 12 * o);
    return pass;
}

/** The first `count` notes of the pattern. */
std::vector<int> refPattern (ArpMode mode, const std::vector<int>& played, int octaves, int count)
{
    auto pass = refPass (mode, played, octaves);
    std::vector<int> cycle;
    switch (mode)
    {
        case ArpMode::up:
        case ArpMode::assign: cycle = pass; break;
        case ArpMode::down: cycle.assign (pass.rbegin(), pass.rend()); break;
        case ArpMode::upDown:
            cycle = pass;
            for (int i = (int) pass.size() - 2; i >= 1; --i)
                cycle.push_back (pass[(size_t) i]);
            break;
        case ArpMode::random: break;
    }
    std::vector<int> r;
    for (int i = 0; i < count; ++i)
        r.push_back (cycle[(size_t) i % cycle.size()]);
    return r;
}

/** First sample at or after a grid position (quarter notes), as long double. */
std::int64_t gridSample (long double ppq, double sr, double bpm)
{
    const long double s = ppq * 60.0L * (long double) sr / (long double) bpm;
    return (std::int64_t) std::ceil (s - 1e-6L);
}

const std::vector<int> kOne { 64 };
const std::vector<int> kThree { 67, 60, 64 };              // played order G4, C4, E4
const std::vector<int> kSix { 72, 60, 67, 64, 71, 62 };    // played order, unsorted
const ArpMode kOrderedModes[] = { ArpMode::up, ArpMode::down, ArpMode::upDown, ArpMode::assign };
} // namespace

TEST_CASE ("Arp patterns: every ordered mode and octave range with 1, 3 and 6 keys", "[arp][pattern]")
{
    for (const auto* keys : { &kOne, &kThree, &kSix })
        for (ArpMode mode : kOrderedModes)
            for (int oct = 1; oct <= 3; ++oct)
            {
                INFO ("keys " << keys->size() << " mode " << (int) mode << " octaves " << oct);
                Rig r;
                r.settings = arp (mode, oct);
                // Keys a few samples apart, all before the first step (sample 0 is the
                // first step: put them at 0 so the first note is the pattern's first).
                for (std::size_t i = 0; i < keys->size(); ++i)
                    r.key (0, (*keys)[i]);
                const int steps = 2 * (int) keys->size() * oct * 2 + 3; // over two full up-down cycles
                r.run ((std::int64_t) (steps * 6000 + 100));             // 16th at 120 BPM / 48 kHz = 6000 samples
                const auto got = r.notesOn();
                REQUIRE ((int) got.size() >= steps);
                CHECK (std::vector<int> (got.begin(), got.begin() + steps) == refPattern (mode, *keys, oct, steps));
            }
}

TEST_CASE ("Arp patterns: worked by hand for three keys over two octaves", "[arp][pattern]")
{
    // Played G4 (67), C4 (60), E4 (64); two octaves. Written out by hand.
    const std::map<ArpMode, std::vector<int>> expected {
        { ArpMode::up, { 60, 64, 67, 72, 76, 79, 60, 64 } },
        { ArpMode::down, { 79, 76, 72, 67, 64, 60, 79, 76 } },
        { ArpMode::upDown, { 60, 64, 67, 72, 76, 79, 76, 72, 67, 64, 60, 64 } },
        { ArpMode::assign, { 67, 60, 64, 79, 72, 76, 67, 60 } },
    };
    for (const auto& [mode, want] : expected)
    {
        Rig r;
        r.settings = arp (mode, 2);
        for (int n : kThree)
            r.key (0, n);
        r.run ((std::int64_t) want.size() * 6000);
        CHECK (r.notesOn() == want);
    }
}

TEST_CASE ("Arp patterns: an octave copy landing exactly on 127 is played", "[arp][pattern]")
{
    Rig r;
    r.settings = arp (ArpMode::up, 3);
    r.key (0, 103);
    r.run (6000 * 6);
    CHECK (r.notesOn() == std::vector<int> { 103, 115, 127, 103, 115, 127 });
}

TEST_CASE ("Arp patterns: notes moved above 127 are left out, single key repeats", "[arp][pattern]")
{
    Rig r;
    r.settings = arp (ArpMode::up, 3);
    r.key (0, 110); // 110, 122, (134 left out)
    r.run (6 * 6000);
    CHECK (r.notesOn() == std::vector<int> { 110, 122, 110, 122, 110, 122 });

    Rig one;
    one.settings = arp (ArpMode::upDown, 1);
    one.key (0, 50);
    one.run (4 * 6000);
    CHECK (one.notesOn() == std::vector<int> { 50, 50, 50, 50 });
}

TEST_CASE ("Arp assign: played order, a key pressed again keeps its place, a new key goes last", "[arp][assign]")
{
    Rig r;
    r.settings = arp (ArpMode::assign, 1);
    r.inputs.push_back ({ 0, In::pedal, 1 }); // pedal down all along: a released key stays in the list
    r.key (0, 70);
    r.key (0, 50);
    r.key (0, 60);
    // Release 50 and press it again: it keeps its place (second).
    r.inputs.push_back ({ 13000, In::keyOff, 50 });
    r.key (14000, 50);
    // Add 55 just before step 8 (48000): it goes last, and the position (8) carries on.
    r.key (47990, 55);
    r.run (6000 * 12);
    CHECK (r.notesOn() == std::vector<int> { 70, 50, 60, 70, 50, 60, 70, 50, 70, 50, 60, 55 });
}

TEST_CASE ("Arp random: seeded and reproducible, only held notes, every note covered", "[arp][random]")
{
    // Six keys within an octave, so the two octaves hold 12 different notes.
    const std::vector<int> keys { 69, 60, 65, 62, 67, 64 };
    auto play = [&keys] (int octaves) {
        Rig r;
        r.settings = arp (ArpMode::random, octaves);
        for (int n : keys)
            r.key (0, n);
        r.run (6000LL * 1200);
        return r.notesOn();
    };
    const auto a = play (2), b = play (2);
    REQUIRE (a.size() == 1200);
    CHECK (a == b); // fixed seed: the same performance twice

    const auto pass = refPass (ArpMode::up, keys, 2);
    std::map<int, int> counts;
    for (int n : a)
        ++counts[n];
    CHECK (counts.size() == pass.size()); // every note of both octaves appears
    for (int n : pass)
    {
        INFO ("note " << n);
        // Uniform: 100 expected each; well inside +-40 % for 1200 draws.
        CHECK (counts[n] > 60);
        CHECK (counts[n] < 140);
    }
    // Not just a cycle in disguise: some note repeats at once, and the order differs from Up.
    int repeats = 0;
    for (std::size_t i = 1; i < a.size(); ++i)
        repeats += a[i] == a[i - 1];
    CHECK (repeats > 20);
    CHECK (std::vector<int> (a.begin(), a.begin() + 12) != refPattern (ArpMode::up, keys, 2, 12));
}

TEST_CASE ("Arp random: draws from the same pass as Up, so an octave copy on a held key counts twice (#202)", "[arp][random]")
{
    // Keys 60 and 72 over two octaves: the pass is 60 72 72 84 (72 is a held
    // key and the octave copy of 60). Random picks a position of that pass, so
    // 72 comes up twice as often as 60 or 84 -- the same share of the notes as
    // in Up, Down or Up+Down, which also play 72 twice per pass
    // (docs/specs/ARPEGGIATOR.md, decision kept in #202).
    const std::vector<int> keys { 72, 60 };
    const auto pass = refPass (ArpMode::random, keys, 2);
    REQUIRE (pass == std::vector<int> { 60, 72, 72, 84 });
    Rig r;
    r.settings = arp (ArpMode::random, 2);
    for (int n : keys)
        r.key (0, n);
    const int draws = 4000;
    r.run (6000LL * draws);
    const auto got = r.notesOn();
    REQUIRE ((int) got.size() == draws);

    // Exact: the documented seeded xorshift32 (13, 17, 5), one draw per step,
    // index = value mod pass length. Written here from the algorithm, not copied.
    std::uint32_t x = Arpeggiator::kRandomSeed;
    std::vector<int> want;
    for (int i = 0; i < draws; ++i)
    {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        want.push_back (pass[x % pass.size()]);
    }
    CHECK (got == want);

    std::map<int, int> counts;
    for (int n : got)
        ++counts[n];
    // Expected 1000 / 2000 / 1000; a merged pass (60 72 84) would give 1333 each.
    CHECK (counts.size() == 3);
    CHECK (std::abs (counts[60] - 1000) < 150);
    CHECK (std::abs (counts[72] - 2000) < 150);
    CHECK (std::abs (counts[84] - 1000) < 150);
}

TEST_CASE ("Arp random: a transport loop restarts the same random sequence", "[arp][random][loop]")
{
    Rig r;
    r.settings = arp (ArpMode::random, 2);
    for (int n : kSix)
        r.key (0, n);
    // Loop 2 beats (= 8 sixteenths = 96000 samples) four times.
    r.transport = [&r] (std::int64_t start) {
        HostClock::Transport t;
        t.hasTempo = t.hasPosition = t.playing = true;
        t.bpm = 120.0;
        t.ppq = (double) (start % 48000) * 120.0 / (60.0 * r.sr);
        return t;
    };
    r.blockSize = [] { return 500; }; // 48000 / 500 = 96 blocks per loop: the jump lands on a block start
    r.run (48000LL * 4);
    const auto n = r.notesOn();
    REQUIRE (n.size() == 32);
    for (int pass = 1; pass < 4; ++pass)
        CHECK (std::vector<int> (n.begin() + pass * 8, n.begin() + pass * 8 + 8) == std::vector<int> (n.begin(), n.begin() + 8));
}

TEST_CASE ("Arp timing: note on / off on the host grid at any tempo, rate, sample rate and block size", "[arp][timing]")
{
    struct Value
    {
        int index;
        double step;
        bool swing;
    };
    // Step lengths written out from OM p.40's list (quarter notes).
    const Value values[] = { { 0, 2.0, false }, { 1, 1.0, false }, { 3, 0.75, false }, { 4, 0.5, true },
                             { 5, 1.0 / 3.0, false }, { 6, 0.25, false }, { 7, 0.25, true }, { 8, 1.0 / 6.0, false },
                             { 9, 0.125, false } };
    const double rates[] = { 44100.0, 48000.0, 96000.0, 192000.0 };
    const double tempos[] = { 30.0, 97.3, 120.0, 250.0 };
    for (const auto& v : values)
        for (double sr : rates)
            for (double bpm : tempos)
            {
                // Reference: long-double grid. Straight: on at k*step, off at (k+1/2)*step.
                // Swing pairs: on at 0 and 2/3 of the pair, off at 1/3 and 5/6 (gate = half of each step).
                const long double pair = 2.0L * v.step;
                const std::int64_t total = gridSample (v.swing ? 4 * pair : 8.0L * v.step, sr, bpm) + 1;
                std::vector<Out> want;
                for (int k = 0;; ++k)
                {
                    long double onP, offP;
                    if (v.swing)
                    {
                        const long double base = (k / 2) * pair;
                        onP = base + (k % 2 == 0 ? 0.0L : pair * 2.0L / 3.0L);
                        offP = base + (k % 2 == 0 ? pair / 3.0L : pair * 5.0L / 6.0L);
                    }
                    else
                    {
                        onP = k * (long double) v.step;
                        offP = onP + v.step / 2.0L;
                    }
                    const auto on = gridSample (onP, sr, bpm), off = gridSample (offP, sr, bpm);
                    if (on >= total)
                        break;
                    want.push_back ({ on, Kind::on, 60, 1.0f });
                    if (off < total)
                        want.push_back ({ off, Kind::off, 60, 0.0f });
                }
                std::mt19937 rng (7);
                for (int bs : { 1, 32, 37, 512, 2048, 0 })
                {
                    INFO ("value " << v.index << " sr " << sr << " bpm " << bpm << " block " << bs);
                    Rig r (sr, bpm);
                    r.settings = arp (ArpMode::up, 1, v.index);
                    r.key (0, 60);
                    if (bs == 0)
                        r.blockSize = [&rng] { return std::uniform_int_distribution<int> (1, 2048) (rng); };
                    else
                        r.blockSize = [bs] { return bs; };
                    if (bs == 1 && (sr > 48000.0 || bpm < 100.0))
                        continue; // sample-sized blocks only where the run stays short
                    r.run (total);
                    CHECK (r.out == want);
                }
            }
}

TEST_CASE ("Arp timing: free-running (host stopped) starts on the key and keeps the tempo", "[arp][timing][free]")
{
    for (int bs : { 64, 333, 1024 })
    {
        INFO ("block " << bs);
        Rig r (48000.0, 90.0);
        r.transport = [] (std::int64_t) {
            HostClock::Transport t;
            t.hasTempo = true;
            t.bpm = 90.0;
            t.hasPosition = true;
            t.ppq = 123.456; // ignored while stopped
            t.playing = false;
            return t;
        };
        r.blockSize = [bs] { return bs; };
        r.settings = arp (ArpMode::up, 1, 2); // 8th at 90 BPM = 16000 samples
        r.key (1001, 62);
        r.key (1001, 65);
        r.run (1001 + 16000 * 4);
        const auto on = r.only (Kind::on);
        REQUIRE (on.size() == 4);
        for (int k = 0; k < 4; ++k)
            CHECK (on[(size_t) k].sample == 1001 + 16000 * k);
        CHECK (on[0].note == 62);
        CHECK (on[1].note == 65);
        const auto off = r.only (Kind::off);
        REQUIRE (off.size() >= 3);
        CHECK (off[0].sample == 1001 + 8000);
    }
}

TEST_CASE ("Arp timing: following the host, a key between steps waits for the next step", "[arp][timing]")
{
    Rig r;
    r.settings = arp (ArpMode::up, 1, 6);
    r.key (2500, 60); // between steps 0 (0) and 1 (6000)
    r.run (13000);
    const auto on = r.only (Kind::on);
    REQUIRE (on.size() == 2);
    CHECK (on[0].sample == 6000);
    CHECK (on[1].sample == 12000);
}

TEST_CASE ("Arp transport: stop ends the note at once and runs free; start returns to the grid", "[arp][transport]")
{
    Rig r;
    bool playing = true;
    r.transport = [&] (std::int64_t start) {
        HostClock::Transport t;
        t.hasTempo = t.hasPosition = true;
        t.bpm = 120.0;
        t.ppq = (double) start / 24000.0; // 120 BPM at 48 kHz
        t.playing = playing && (start < 30000 || start >= 60000);
        return t;
    };
    r.blockSize = [] { return 1000; };
    r.settings = arp (ArpMode::up, 1, 6, true); // Hold: the arpeggio keeps going without keys
    r.key (0, 60, 100);
    r.key (0, 64, 100);
    r.run (75000);
    std::vector<Out> on = r.only (Kind::on), off = r.only (Kind::off);
    // Playing: notes at 0, 6000, ..., 24000 (5 notes).
    // 24000 starts a note (gate to 27000); stop at block 30000: nothing sounding then.
    // Free-running from 30000: the grid starts at the stop, so a note at once.
    std::vector<std::int64_t> onAt;
    for (const auto& o : on)
        onAt.push_back (o.sample);
    CHECK (onAt == std::vector<std::int64_t> { 0, 6000, 12000, 18000, 24000, 30000, 36000, 42000, 48000, 54000, 60000, 66000, 72000 });
    // The pattern restarts at the stop and at the start: 60 first again.
    CHECK (on[5].note == 60);
    CHECK (on[10].note == 60);
    // Every note ends: offs at +3000, but the note started at 54000 by the free clock
    // ends at the restart block (60000) or at its gate (57000), whichever first.
    for (std::size_t i = 0; i + 1 < on.size(); ++i)
    {
        INFO ("note " << i);
        REQUIRE (i < off.size());
        CHECK (off[i].note == on[i].note);
        CHECK (off[i].sample == on[i].sample + 3000);
    }
}

TEST_CASE ("Arp transport: a stop in the middle of a note ends it at the stop", "[arp][transport]")
{
    Rig r;
    r.transport = [&] (std::int64_t start) {
        HostClock::Transport t;
        t.hasTempo = t.hasPosition = true;
        t.bpm = 120.0;
        t.ppq = (double) start / 24000.0;
        t.playing = start < 4000;
        return t;
    };
    r.blockSize = [] { return 1000; };
    r.settings = arp (ArpMode::up, 1, 2); // 8th = 12000, gate 6000
    r.key (0, 60);                         // held throughout
    r.run (20000);
    const std::vector<Out> want {
        { 0, Kind::on, 60, 1.0f },      // host playing
        { 4000, Kind::off, 60, 0.0f },  // stop at 4000, inside the gate: ends at once
        { 4000, Kind::on, 60, 1.0f },   // the free clock starts at the stop with the first note
        { 10000, Kind::off, 60, 0.0f }, // its gate: half an 8th
        { 16000, Kind::on, 60, 1.0f },
    };
    CHECK (r.out == want);
}

TEST_CASE ("Arp transport: a loop jump ends the sounding note and restarts the pattern", "[arp][transport][loop]")
{
    Rig r;
    // At 28000 the host jumps back to sample position 3000 (a loop starting off the
    // grid): the jump falls inside the gate of the note started at 24000, and the
    // next step of the restarted pattern is 9000 samples later.
    r.settings = arp (ArpMode::up, 1, 2); // 8th = 12000, gate 6000; steps at 0, 12000, 24000 (gate to 30000)
    r.transport = [&r] (std::int64_t start) {
        HostClock::Transport t;
        t.hasTempo = t.hasPosition = t.playing = true;
        t.bpm = 120.0;
        t.ppq = (double) (start < 28000 ? start : 3000 + (start - 28000)) / 24000.0;
        return t;
    };
    r.blockSize = [] { return 1000; }; // 28000 is a block boundary
    for (int n : { 60, 64, 67, 71 })
        r.key (0, n);
    r.run (56000);
    const auto& o = r.out;
    // 0: on 60, 6000 off, 12000 on 64, 18000 off, 24000 on 67; 28000 jump: off 67 at once
    // (its gate end would be at 31000 on the new grid); the pattern restarts at the next
    // step, 37000 (position 12000).
    const std::vector<Out> want {
        { 0, Kind::on, 60, 1.0f },      { 6000, Kind::off, 60, 0.0f },  { 12000, Kind::on, 64, 1.0f },
        { 18000, Kind::off, 64, 0.0f }, { 24000, Kind::on, 67, 1.0f },  { 28000, Kind::off, 67, 0.0f },
        { 37000, Kind::on, 60, 1.0f },  { 43000, Kind::off, 60, 0.0f }, { 49000, Kind::on, 64, 1.0f },
        { 55000, Kind::off, 64, 0.0f },
    };
    CHECK (o == want);
}

TEST_CASE ("Arp hold: latches, relatches after all keys are up, adds while a key is down, releases when off", "[arp][hold]")
{
    Rig r;
    r.settings = arp (ArpMode::up, 1, 6, true);
    r.key (0, 60, 1000);
    r.key (0, 64, 1000);
    // All keys up at 1000; the arpeggio keeps going.
    // 25000: a new key with no key down -> replaces the latched set.
    r.key (25000, 70, 40000);
    // 37000: while 70 is down, 72 joins.
    r.key (37000, 72, 38000);
    // 60000: Hold off -> latched keys go; the sounding note ends at its gate, nothing more.
    auto off = r.settings;
    off.hold = false;
    r.set (60000, off);
    r.run (80000);
    const auto on = r.only (Kind::on);
    std::vector<std::pair<std::int64_t, int>> got;
    for (const auto& x : on)
        got.push_back ({ x.sample, x.note });
    // The pattern position carries on when 72 joins (position 2 of [70, 72] is 70).
    const std::vector<std::pair<std::int64_t, int>> want {
        { 0, 60 },     { 6000, 64 },  { 12000, 60 }, { 18000, 64 }, { 24000, 60 },
        { 30000, 70 }, { 36000, 70 }, { 42000, 70 }, { 48000, 72 }, { 54000, 70 },
    };
    CHECK (got == want);
    // The last note (70 at 54000) ends at its gate, 57000; nothing follows.
    CHECK (r.out.back() == Out { 57000, Kind::off, 70, 0.0f });
    CHECK (r.arp.keyCount() == 0);
}

TEST_CASE ("Arp hold: relatch keeps keys still held by the sustain pedal", "[arp][hold][sustain]")
{
    Rig r;
    r.settings = arp (ArpMode::up, 1, 6, true); // 16th: steps every 6000
    r.key (0, 60, 1000);  // released with the pedal up: latched by Hold only
    r.key (0, 64, 2000);  // released with the pedal down: kept by the pedal
    r.inputs.push_back ({ 1500, In::pedal, 1 });
    r.key (7000, 70);     // all keys up: relatch drops 60, keeps 64
    r.run (40000);
    std::set<int> after;
    for (const auto& o : r.only (Kind::on))
        if (o.sample > 7000)
            after.insert (o.note);
    CHECK (after == std::set<int> { 64, 70 });
}

TEST_CASE ("Arp sustain pedal: keeps released keys in the arpeggio until it comes up", "[arp][sustain]")
{
    Rig r;
    r.settings = arp (ArpMode::up, 1, 6);
    r.inputs.push_back ({ 0, In::pedal, 1 });
    r.key (0, 60, 100);
    r.key (0, 64, 100);
    r.inputs.push_back ({ 20000, In::pedal, 0 });
    r.run (40000);
    CHECK (r.notesOn() == std::vector<int> { 60, 64, 60, 64 }); // 0, 6000, 12000, 18000; pedal up at 20000
    for (const auto& o : r.out)
        CHECK (o.kind != Kind::sustain); // the engine's sustain stays up while the arp runs
}

TEST_CASE ("Arp off: keys, pedal and Hold pass straight to the engine", "[arp][off]")
{
    Rig r;
    r.settings = {}; // off
    r.inputs.push_back ({ 10, In::pedal, 1 });
    r.key (20, 60, 30, 0.5f);
    r.inputs.push_back ({ 40, In::pedal, 0 });
    ArpSettings hold;
    hold.hold = true;
    r.set (50, hold);
    r.set (60, {});
    r.run (100);
    const std::vector<Out> want {
        { 10, Kind::sustain, 1, 0.0f }, { 20, Kind::on, 60, 0.5f },     { 30, Kind::off, 60, 0.0f },
        { 40, Kind::sustain, 0, 0.0f }, { 50, Kind::sustain, 1, 0.0f }, { 60, Kind::sustain, 0, 0.0f },
    };
    CHECK (r.out == want);
}

TEST_CASE ("Arp off: a 17th key drops the oldest key and releases its note", "[arp][off][limits]")
{
    Rig r;
    r.settings = {}; // off
    for (int i = 0; i <= Arpeggiator::kMaxKeys; ++i)
        r.key (10 * i, 40 + i, 1000 + 10 * i);
    r.run (2000);
    // Key 40 is dropped when the 17th key arrives (all 16 still down): its note ends then,
    // before the new note starts. Its own note-off later is passed on too (harmless).
    std::vector<Out> want;
    for (int i = 0; i <= Arpeggiator::kMaxKeys; ++i)
    {
        if (i == Arpeggiator::kMaxKeys)
            want.push_back ({ 10 * i, Kind::off, 40, 0.0f });
        want.push_back ({ 10 * i, Kind::on, 40 + i, 1.0f });
    }
    for (int i = 0; i <= Arpeggiator::kMaxKeys; ++i)
        want.push_back ({ 1000 + 10 * i, Kind::off, 40 + i, 0.0f });
    CHECK (r.out == want);
}

TEST_CASE ("Arp off with Hold: released keys pile up (16 at most) and the arp, switched on, plays them all (U-ARP-3, #202)", "[arp][off][hold]")
{
    // Arp off, Hold on: 18 keys, each pressed and released before the next, so
    // every key after the first arrives with no key down. With the arp off that
    // must not relatch (relatch is an arpeggio rule): the released keys stay in
    // the list. The 17th and 18th keys drop the oldest (40, then 41), and their
    // notes are released in the engine. Switching the arp on then plays the 16
    // keys that remain, Up from 42 to 57.
    Rig r;
    ArpSettings held;
    held.hold = true; // arp off
    r.settings = held;
    const int keys = Arpeggiator::kMaxKeys + 2;
    for (int i = 0; i < keys; ++i)
        r.key (100 * i, 40 + i, 100 * i + 50, 0.5f);
    const std::int64_t onAt = 6000 * 4; // free of the host grid: steps every 6000
    auto on = arp (ArpMode::up, 1, 6, true);
    r.set (onAt, on);
    r.run (onAt + 6000 * Arpeggiator::kMaxKeys);

    std::vector<Out> before, after;
    for (const auto& o : r.out)
        (o.sample < onAt ? before : after).push_back (o);
    // Arp off: every key and release passes to the engine, Hold sustains it there.
    std::vector<Out> wantBefore { { 0, Kind::sustain, 1, 0.0f } };
    for (int i = 0; i < keys; ++i)
    {
        if (i >= Arpeggiator::kMaxKeys)
            wantBefore.push_back ({ 100 * i, Kind::off, 40 + i - Arpeggiator::kMaxKeys, 0.0f }); // dropped
        wantBefore.push_back ({ 100 * i, Kind::on, 40 + i, 0.5f });
        wantBefore.push_back ({ 100 * i + 50, Kind::off, 40 + i, 0.0f });
    }
    CHECK (before == wantBefore);

    // Arp on at a step: the engine's sustain goes up, every kept key's played
    // note is released there, then the arpeggio plays all 16, one per step.
    REQUIRE (after.size() >= 1 + 16 + 2 * 16);
    CHECK (after[0] == Out { onAt, Kind::sustain, 0, 0.0f });
    for (int i = 0; i < Arpeggiator::kMaxKeys; ++i)
        CHECK (after[(size_t) 1 + (size_t) i] == Out { onAt, Kind::off, 42 + i, 0.0f });
    std::vector<int> played;
    for (const auto& o : after)
        if (o.kind == Kind::on)
            played.push_back (o.note);
    std::vector<int> want;
    for (int i = 0; i < Arpeggiator::kMaxKeys; ++i)
        want.push_back (42 + i);
    CHECK (played == want);
    CHECK (r.arp.keyCount() == Arpeggiator::kMaxKeys);
}

TEST_CASE ("Arp velocity: each arpeggiated note takes its key's velocity", "[arp][velocity]")
{
    Rig r;
    r.settings = arp (ArpMode::up, 2);
    r.key (0, 60, -1, 0.25f);
    r.key (0, 64, -1, 0.75f);
    r.run (4 * 6000);
    const auto on = r.only (Kind::on);
    REQUIRE (on.size() == 4);
    CHECK (on[0].velocity == 0.25f);
    CHECK (on[1].velocity == 0.75f);
    CHECK (on[2].velocity == 0.25f); // 72: octave copy of 60
    CHECK (on[3].velocity == 0.75f);
}

TEST_CASE ("Arp switching: mode change, disable, enable and All Notes Off end notes correctly", "[arp][switch]")
{
    SECTION ("mode change in a gate: the same note ends at its gate, the new pattern starts from its first note")
    {
        Rig r;
        r.settings = arp (ArpMode::up, 1);
        for (int n : kThree)
            r.key (0, n);
        r.set (7000, arp (ArpMode::down, 1)); // during the second note (64, gate to 9000)
        r.run (24000);
        const std::vector<Out> want {
            { 0, Kind::on, 60, 1.0f },     { 3000, Kind::off, 60, 0.0f }, { 6000, Kind::on, 64, 1.0f },
            { 9000, Kind::off, 64, 0.0f }, { 12000, Kind::on, 67, 1.0f }, { 15000, Kind::off, 67, 0.0f },
            { 18000, Kind::on, 64, 1.0f }, { 21000, Kind::off, 64, 0.0f },
        };
        CHECK (r.out == want);
    }
    SECTION ("disable: the arpeggiated note ends at once; held keys are not restarted, new keys play normally")
    {
        Rig r;
        r.settings = arp (ArpMode::up, 1);
        r.key (0, 60, 20000);
        r.key (0, 64);
        r.set (7000, {});
        r.key (21000, 67, 22000);
        r.run (24000);
        const std::vector<Out> want {
            { 0, Kind::on, 60, 1.0f },      { 3000, Kind::off, 60, 0.0f }, { 6000, Kind::on, 64, 1.0f },
            { 7000, Kind::off, 64, 0.0f },  { 20000, Kind::off, 60, 0.0f }, // passed through, harmless
            { 21000, Kind::on, 67, 1.0f },  { 22000, Kind::off, 67, 0.0f },
        };
        CHECK (r.out == want);
    }
    SECTION ("enable: played notes are released and the arpeggio takes the keys over")
    {
        Rig r;
        r.key (0, 60);
        r.key (0, 64);
        r.set (1000, arp (ArpMode::up, 1));
        r.run (7000);
        // Following the host: the arpeggio starts at the next step (6000).
        const std::vector<Out> want {
            { 0, Kind::on, 60, 1.0f },     { 0, Kind::on, 64, 1.0f }, { 1000, Kind::off, 60, 0.0f },
            { 1000, Kind::off, 64, 0.0f }, { 6000, Kind::on, 60, 1.0f },
        };
        CHECK (r.out == want);
    }
    SECTION ("All Notes Off: the sounding note ends, latched keys are forgotten")
    {
        Rig r;
        r.settings = arp (ArpMode::up, 1, 6, true);
        r.key (0, 60, 10);
        r.inputs.push_back ({ 1000, In::clear });
        r.run (20000);
        const std::vector<Out> want { { 0, Kind::on, 60, 1.0f }, { 1000, Kind::off, 60, 0.0f }, { 1000, Kind::allOff, -1, 0.0f } };
        CHECK (r.out == want);
        CHECK (r.arp.keyCount() == 0);
    }
    SECTION ("clock value change: the new rate's grid ends the sounding note and goes on")
    {
        Rig r;
        r.settings = arp (ArpMode::up, 1, 6); // 16th
        r.key (0, 60);
        r.set (1000, arp (ArpMode::up, 1, 1)); // quarter: steps at 24000 multiples, gate ends at 12000 + 24000 k
        r.blockSize = [] { return 4096; }; // the change is inside a block that holds the new grid's step at 0
        r.run (50000);
        // The note started on the 16th grid ends at the next tick of the new grid (12000).
        const std::vector<Out> want {
            { 0, Kind::on, 60, 1.0f }, { 12000, Kind::off, 60, 0.0f }, { 24000, Kind::on, 60, 1.0f },
            { 36000, Kind::off, 60, 0.0f }, { 48000, Kind::on, 60, 1.0f },
        };
        CHECK (r.out == want);
    }
}

TEST_CASE ("Arp fuzz: random MIDI, settings and transport never leave a note stuck", "[arp][fuzz]")
{
    // Seeds 41-60 also switch Arp Beat Sync (#202); 1-40 keep their streams.
    for (std::uint32_t seed = 1; seed <= 60; ++seed)
    {
        INFO ("seed " << seed);
        std::mt19937 rng (seed);
        auto uni = [&rng] (int lo, int hi) { return std::uniform_int_distribution<int> (lo, hi) (rng); };
        Rig r (uni (0, 1) ? 44100.0 : 96000.0, 60.0 + uni (0, 190));
        // Transport: random play / stop / jumps every so often.
        std::map<std::int64_t, std::pair<bool, double>> segments; // start -> (playing, ppq at start)
        const std::int64_t total = 48000LL * 8;
        for (std::int64_t s = 0; s < total; s += uni (2000, 60000))
            segments[s] = { uni (0, 2) != 0, uni (0, 64) / 4.0 };
        r.transport = [&segments, &r] (std::int64_t start) {
            auto it = std::prev (segments.upper_bound (start));
            HostClock::Transport t;
            t.hasTempo = t.hasPosition = true;
            t.bpm = r.bpm;
            t.playing = it->second.first;
            t.ppq = it->second.second + (double) (start - it->first) * r.bpm / (60.0 * r.sr);
            return t;
        };
        r.blockSize = [&uni] { return uni (1, 1500); };
        std::set<int> down;
        ArpSettings s;
        for (std::int64_t t = 0; t < total - 48000; t += uni (0, 3000))
        {
            const int what = uni (0, 99);
            if (what < 5 && ! down.empty())
            {
                // Note On with velocity 0 = Note Off.
                auto it = down.begin();
                std::advance (it, uni (0, (int) down.size() - 1));
                r.key (t, *it, -1, 0.0f);
                down.erase (it);
            }
            else if (what < 40)
            {
                const int n = uni (0, 3) == 0 ? uni (100, 127) : uni (40, 80); // high keys: octave copies past 127
                r.key (t, n, -1, uni (1, 127) / 127.0f);
                down.insert (n);
            }
            else if (what < 75 && ! down.empty())
            {
                auto it = down.begin();
                std::advance (it, uni (0, (int) down.size() - 1));
                r.inputs.push_back ({ t, In::keyOff, *it });
                down.erase (it);
            }
            else if (what < 82)
                r.inputs.push_back ({ t, In::pedal, uni (0, 1) });
            else if (what < 98)
            {
                s.on = uni (0, 3) != 0;
                s.mode = static_cast<ArpMode> (uni (0, 4));
                s.octaves = uni (1, 3);
                s.clockValue = uni (0, 9);
                s.hold = uni (0, 2) == 0;
                if (seed > 40)
                    s.beatSync = uni (0, 1) != 0;
                r.set (t, s);
            }
            else
            {
                r.inputs.push_back ({ t, In::clear });
                down.clear();
            }
        }
        // Wind down: every key up, pedal up, Hold off, then two seconds (a half note at 60 BPM).
        const std::int64_t end = total - 48000;
        for (int n : down)
            r.inputs.push_back ({ end, In::keyOff, n });
        r.inputs.push_back ({ end, In::pedal, 0 });
        s.hold = false;
        r.set (end, s);
        r.run (total + (std::int64_t) (r.sr * 2.5));

        // Replay the output into a model of the engine's gate and sustain.
        std::set<int> gate, sustained;
        bool sustain = false;
        for (const auto& o : r.out)
        {
            switch (o.kind)
            {
                case Kind::on:
                    REQUIRE (o.note >= 0);
                    REQUIRE (o.note <= 127);
                    gate.insert (o.note);
                    sustained.erase (o.note);
                    break;
                case Kind::off:
                    if (gate.erase (o.note) && sustain)
                        sustained.insert (o.note);
                    break;
                case Kind::sustain:
                    sustain = o.note != 0;
                    if (! sustain)
                        sustained.clear();
                    break;
                case Kind::allOff:
                    gate.clear();
                    sustained.clear();
                    break;
            }
        }
        CHECK (gate.empty());
        CHECK (sustained.empty());
        CHECK_FALSE (sustain);
        CHECK (r.arp.soundingNote() == -1);
        CHECK (r.arp.keyCount() == 0);

        // The same output into a real engine while unison, voice count, key mode
        // and chord memory change at random: every voice must be idle at the end.
        SynthEngine e;
        e.prepare (r.sr, 2048);
        SynthParams p;
        p.ampEnv = { 0.001f, 0.05f, 0.7f, 0.05f };
        e.setParams (p);
        std::vector<float> l (2048), rr (2048);
        std::int64_t at = 0;
        auto renderTo = [&] (std::int64_t to) {
            while (at < to)
            {
                const int n = (int) std::min<std::int64_t> (2048, to - at);
                e.render (l.data(), rr.data(), n);
                at += n;
            }
        };
        std::int64_t nextChange = uni (0, 20000);
        for (const auto& o : r.out)
        {
            renderTo (o.sample);
            while (nextChange <= o.sample)
            {
                p.unison.on = uni (0, 1) != 0;
                p.unison.voices = uni (1, 6);
                p.unison.chord = uni (0, 2) == 0;
                p.unison.keyMode = uni (0, 5);
                p.unison.chordMemory.size = uni (0, 6);
                for (auto& cn : p.unison.chordMemory.notes)
                    cn = uni (30, 127);
                e.setParams (p);
                nextChange += uni (1000, 40000);
            }
            switch (o.kind)
            {
                case Kind::on: e.noteOn (o.note, o.velocity); break;
                case Kind::off: e.noteOff (o.note); break;
                case Kind::sustain: e.setSustain (o.note != 0); break;
                case Kind::allOff: e.allNotesOff(); break;
            }
        }
        renderTo (at + (std::int64_t) r.sr); // release 50 ms; a second is plenty
        CHECK (e.activeVoiceCount() == 0);
    }
}

TEST_CASE ("Arp into the engine: unison stacks and chord memory play each arpeggiated note", "[arp][engine]")
{
    struct EngineSink
    {
        SynthEngine& e;
        void noteOn (int n, float v) { e.noteOn (n, v); }
        void noteOff (int n) { e.noteOff (n); }
        void sustain (bool d) { e.setSustain (d); }
    };
    auto run = [] (SynthParams p, auto&& check) {
        SynthEngine e;
        e.prepare (48000.0, 512);
        p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.01f };
        e.setParams (p);
        HostClock c;
        c.prepare (48000.0);
        Arpeggiator a;
        EngineSink sink { e };
        std::vector<float> l (6000), rr (6000);
        HostClock::Transport t;
        t.hasTempo = t.hasPosition = t.playing = true;
        t.bpm = 120.0;
        for (int b = 0; b < 3; ++b) // one 16th step per 6000-sample block
        {
            t.ppq = b * 0.25;
            c.beginBlock (t, 6000);
            ArpSettings s;
            s.on = true;
            a.beginBlock (c, s, sink);
            if (b == 0)
            {
                a.keyOn (60, 0.8f, 0, sink);
                a.keyOn (67, 0.8f, 0, sink);
            }
            int pos = 0;
            for (int tk = a.nextTickOffset(); tk < 6000; tk = a.nextTickOffset())
            {
                e.render (l.data(), rr.data(), tk - pos);
                pos = tk;
                a.processTick (sink);
                if (tk == 0)
                    check (b, e);
            }
            e.render (l.data(), rr.data(), 6000 - pos);
        }
    };
    SECTION ("unison: every stack voice plays the arpeggiated note")
    {
        SynthParams p;
        p.unison.on = true;
        p.unison.voices = 4;
        run (p, [] (int b, const SynthEngine& e) {
            const int note = b % 2 == 0 ? 60 : 67;
            for (int v = 0; v < 4; ++v)
            {
                CHECK (e.getVoice (v).isGateOn());
                CHECK (e.getVoice (v).getNote() == note);
            }
            CHECK_FALSE (e.getVoice (4).isGateOn());
        });
    }
    SECTION ("chord memory: each arpeggiated note plays the stored chord moved to it")
    {
        SynthParams p;
        p.unison.on = true;
        p.unison.chord = true;
        p.unison.chordMemory.size = 3;
        p.unison.chordMemory.notes = { 48, 52, 55, 60, 60, 60 }; // C major triad, lowest note 48
        run (p, [] (int b, const SynthEngine& e) {
            const int root = b % 2 == 0 ? 60 : 67;
            CHECK (e.getVoice (0).getNote() == root);
            CHECK (e.getVoice (1).getNote() == root + 4);
            CHECK (e.getVoice (2).getNote() == root + 7);
            for (int v = 0; v < 3; ++v)
                CHECK (e.getVoice (v).isGateOn());
        });
    }
}

TEST_CASE ("Arp tick list never overruns, even with an enormous block", "[arp][limits]")
{
    Rig r (44100.0, 250.0);
    r.settings = arp (ArpMode::up, 1, 9); // 32nd: 1/16-quarter ticks, 661.5 samples
    r.key (0, 60);
    r.blockSize = [] { return 1 << 20; }; // ~1585 ticks in one block: capped at kMaxTicks
    r.run (1 << 20);
    const auto on = r.only (Kind::on);
    CHECK (on.size() == Arpeggiator::kMaxTicks / 2);
    // Then normal blocks resume the grid without a burst.
    Rig n (44100.0, 250.0);
    n.settings = r.settings;
    n.key (0, 60);
    n.run (44100);
    CHECK (n.only (Kind::on).size() == 34); // a step every 1323 samples: 0 … 33 x 1323
}

// ---- Arp Beat Sync (OM p.39, #202 item 3) ----------------------------------
// The manual: with Beat Sync on, notes played during the arpeggio start only on
// the beat of the clock value, where before (off) they retriggered wherever the
// key fell. In Nocturne "off" is the behaviour before #202: free-running, the
// first key after none (or a relatch) starts the grid on the key. "On": the
// grid stays the clock's own (PPQ multiples of the step), so the key waits for
// its next step. Following the host the arpeggio has always waited for the
// next step of the bar grid, so Beat Sync changes nothing there.

namespace
{
HostClock::Transport stoppedAt90 (std::int64_t)
{
    HostClock::Transport t;
    t.hasTempo = true;
    t.bpm = 90.0;
    t.hasPosition = true;
    t.ppq = 123.456; // ignored while stopped
    t.playing = false;
    return t;
}

ArpSettings synced (ArpSettings s, bool on = true)
{
    s.beatSync = on;
    return s;
}

std::vector<std::int64_t> onTimes (const Rig& r)
{
    std::vector<std::int64_t> v;
    for (const auto& o : r.only (Kind::on))
        v.push_back (o.sample);
    return v;
}
} // namespace

TEST_CASE ("Arp beat sync: free-running, a key waits for the clock's beat instead of starting the grid", "[arp][beatsync][free]")
{
    // 8th notes at 90 BPM, 48 kHz: a step every 16000 samples on the free clock,
    // which starts at position 0 (nothing played before). Keys at 1001, released
    // at 40000; a new chord at 50000, held.
    for (int bs : { 1, 64, 333, 1024 })
        for (bool beatSync : { false, true })
        {
            INFO ("block " << bs << ", beat sync " << beatSync);
            Rig r (48000.0, 90.0);
            r.transport = stoppedAt90;
            r.blockSize = [bs] { return bs; };
            r.settings = synced (arp (ArpMode::up, 1, 2), beatSync);
            r.key (1001, 62, 40000);
            r.key (1001, 65, 40000);
            r.key (50000, 67);
            r.key (50000, 70);
            r.run (100000);
            const auto on = r.only (Kind::on);
            if (! beatSync)
            {
                // Before #202 (and with Beat Sync off): each chord starts the grid on its key.
                CHECK (onTimes (r) == std::vector<std::int64_t> { 1001, 17001, 33001, 50000, 66000, 82000, 98000 });
            }
            else
            {
                // On: every note on the 16000-sample beat, the first ones waiting for it.
                CHECK (onTimes (r) == std::vector<std::int64_t> { 16000, 32000, 64000, 80000, 96000 });
                // Gates are still half a step.
                const auto off = r.only (Kind::off);
                REQUIRE (off.size() >= 4);
                CHECK (off[0].sample == 24000);
                CHECK (off[2].sample == 72000);
            }
            // Each chord starts its pattern from its first note either way.
            REQUIRE (on.size() >= 4);
            CHECK (on[0].note == 62);
            CHECK (on[1].note == 65);
            CHECK (on[beatSync ? 2 : 3].note == 67);
            CHECK (on[beatSync ? 3 : 4].note == 70);
        }
}

TEST_CASE ("Arp beat sync: a relatch with Hold stays on the beat", "[arp][beatsync][hold]")
{
    Rig r (48000.0, 90.0);
    r.transport = stoppedAt90;
    r.blockSize = [] { return 512; };
    r.settings = synced (arp (ArpMode::up, 1, 2, true)); // 8th, Hold on
    r.key (0, 60, 100);
    r.key (40000, 72, 40100); // relatch between steps 32000 and 48000
    r.run (70000);
    const auto on = r.only (Kind::on);
    REQUIRE (on.size() == 5);
    CHECK (onTimes (r) == std::vector<std::int64_t> { 0, 16000, 32000, 48000, 64000 });
    CHECK (on[2].note == 60);
    CHECK (on[3].note == 72); // the new latch from the next beat, not at its key
    CHECK (on[4].note == 72);
}

TEST_CASE ("Arp beat sync: switching the arp on with keys held waits for the beat", "[arp][beatsync][switch]")
{
    Rig r (48000.0, 90.0);
    r.transport = stoppedAt90;
    r.blockSize = [] { return 700; };
    ArpSettings off = synced (arp (ArpMode::up, 1, 2));
    off.on = false;
    r.settings = off;
    r.key (100, 60);
    r.set (20000, synced (arp (ArpMode::up, 1, 2))); // on mid-block, between 16000 and 32000
    r.run (50000);
    // The key sounded as a played note at 100, is released at the switch, and the
    // arpeggio starts on the next beat (without Beat Sync it would start at 20000).
    const std::vector<Out> want {
        { 100, Kind::on, 60, 1.0f },    { 20000, Kind::off, 60, 0.0f }, { 32000, Kind::on, 60, 1.0f },
        { 40000, Kind::off, 60, 0.0f }, { 48000, Kind::on, 60, 1.0f },
    };
    CHECK (r.out == want);
}

TEST_CASE ("Arp beat sync: turned on mid-arpeggio, the arpeggio moves onto the beat; off, it stays until the next key", "[arp][beatsync][switch]")
{
    for (int bs : { 1000, 1 << 17 }) // the switch mid-block, also inside one block for the whole run
    {
        INFO ("block " << bs);
        Rig r (48000.0, 90.0);
        r.transport = stoppedAt90;
        r.blockSize = [bs] { return bs; };
        r.settings = arp (ArpMode::up, 1, 2);            // off: the grid starts on the key at 1001
        r.key (1001, 60);                                // held throughout
        r.set (20500, synced (arp (ArpMode::up, 1, 2))); // mid-block: back on the clock's beat
        r.set (52500, arp (ArpMode::up, 1, 2));          // off again: the grid stays where it is
        r.run (100000);
        // 1001, 17001 (anchored on the key); from 20500 the beat grid: 32000, 48000,
        // and after Beat Sync goes off the grid is kept: 64000, 80000, 96000.
        CHECK (onTimes (r) == std::vector<std::int64_t> { 1001, 17001, 32000, 48000, 64000, 80000, 96000 });
        // As for a clock value change, the sounding note ends at the new grid's next
        // tick: the note from 17001 at 24000 (its own gate end would be 25001).
        const auto off = r.only (Kind::off);
        REQUIRE (off.size() >= 3);
        CHECK (off[1].sample == 24000);
        CHECK (off[2].sample == 40000);
    }
}

TEST_CASE ("Arp beat sync: after a transport stop the arpeggio carries on on the host's grid", "[arp][beatsync][transport]")
{
    for (bool beatSync : { false, true })
    {
        INFO ("beat sync " << beatSync);
        Rig r;
        r.transport = [&] (std::int64_t start) {
            HostClock::Transport t;
            t.hasTempo = t.hasPosition = true;
            t.bpm = 120.0;
            t.ppq = (double) start / 24000.0;
            t.playing = start < 4000;
            return t;
        };
        r.blockSize = [] { return 1000; };
        r.settings = synced (arp (ArpMode::up, 1, 2), beatSync); // 8th = 12000, gate 6000
        r.key (0, 60);
        r.run (40000);
        if (! beatSync)
        {
            // The behaviour before #202: the free clock's grid starts at the stop.
            const std::vector<Out> want {
                { 0, Kind::on, 60, 1.0f },     { 4000, Kind::off, 60, 0.0f },  { 4000, Kind::on, 60, 1.0f },
                { 10000, Kind::off, 60, 0.0f }, { 16000, Kind::on, 60, 1.0f }, { 22000, Kind::off, 60, 0.0f },
                { 28000, Kind::on, 60, 1.0f },  { 34000, Kind::off, 60, 0.0f },
            };
            CHECK (r.out == want);
        }
        else
        {
            // On: the stop still ends the note, but the next one waits for the beat
            // of the free clock, which runs on from the host position (12000, 24000 …).
            const std::vector<Out> want {
                { 0, Kind::on, 60, 1.0f },      { 4000, Kind::off, 60, 0.0f },  { 12000, Kind::on, 60, 1.0f },
                { 18000, Kind::off, 60, 0.0f }, { 24000, Kind::on, 60, 1.0f },  { 30000, Kind::off, 60, 0.0f },
                { 36000, Kind::on, 60, 1.0f },
            };
            CHECK (r.out == want);
        }
    }
}

TEST_CASE ("Arp beat sync: following the host it changes nothing", "[arp][beatsync][timing]")
{
    // A random workload on the host's grid (keys, releases, Hold, mode, rate,
    // a loop jump), played with Beat Sync off and on: identical output.
    for (std::uint32_t seed = 1; seed <= 12; ++seed)
    {
        INFO ("seed " << seed);
        std::vector<Out> outs[2];
        for (int b = 0; b < 2; ++b)
        {
            std::mt19937 rng (seed);
            auto uni = [&rng] (int lo, int hi) { return std::uniform_int_distribution<int> (lo, hi) (rng); };
            Rig r (48000.0, 60.0 + uni (0, 190));
            const std::int64_t jump = uni (50000, 150000);
            r.transport = [&r, jump] (std::int64_t start) {
                HostClock::Transport t;
                t.hasTempo = t.hasPosition = t.playing = true;
                t.bpm = r.bpm;
                const auto pos = start < jump ? start : start - jump / 2; // a loop back
                t.ppq = (double) pos * r.bpm / (60.0 * r.sr);
                return t;
            };
            r.blockSize = [&uni] { return uni (1, 1500); };
            ArpSettings s = synced (arp (ArpMode::up), b == 1);
            r.settings = s;
            for (std::int64_t t = 0; t < 200000; t += uni (100, 6000))
            {
                const int what = uni (0, 9);
                if (what < 6)
                    r.key (t, uni (48, 72), t + uni (100, 20000));
                else
                {
                    s.mode = static_cast<ArpMode> (uni (0, 4));
                    s.clockValue = uni (0, 9);
                    s.hold = uni (0, 3) == 0;
                    r.set (t, s);
                }
            }
            r.run (240000);
            outs[b] = r.out;
        }
        REQUIRE (outs[0].size() > 10);
        CHECK (outs[0] == outs[1]);
    }
}
