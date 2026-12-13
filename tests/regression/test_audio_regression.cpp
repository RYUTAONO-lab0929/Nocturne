// Audio regression tests (NOC-QA-002, #62): seeded, feature-based, non-circular.
//
// The structure of every expectation is independent of the code under test:
// 12-TET pitch arithmetic, Fourier series of ideal waveforms, closed-form
// responses of a 4-pole cascade and a 2-pole SVF, the exponential-segment
// envelope law, analytic gain staging, symmetry of the pan law and statistics
// of the seeded random sources. The design constants inside those formulas
// (LPF k = 4.2 res and G = 1 + 0.5 k / 4.2, HPF d = 2 - 1.9 res, attack target
// 1.3, bus -11 dB, mixer x 0.5, key-track pivot C4, 2x LPF core rate) are
// pinned from their cited INFERRED sources: a constant that changes is caught,
// a constant that was wrong from the start is pinned, not verified.
// Nothing is compared with a stored render. Tolerances and their reasons:
// tests/regression/README.md (keep the two in step).
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdio>
#include <cstdint>
#include <memory>
#include <vector>

#include "AudioFeatures.h"
#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;
using namespace nocturne::regression;

namespace
{
constexpr double kSr = 48000.0;

/** Reference patch: one sawtooth on Osc 1, filter wide open, no modulation,
    Slop off, an amp envelope that is at full level within 1 ms, Normal quality
    (the plug-in default). */
SynthParams basePatch()
{
    SynthParams p;
    p.oscQuality = 1;
    p.osc1 = { 0.0f, 0.0f, 0.5f, 0.5f, 0.8f };
    p.osc2.level = 0.0f;
    p.lpfCutoffHz = 20000.0f; // clamped to 0.45 x rate by the LPF
    p.lpfResonance = 0.0f;
    p.hpfCutoffHz = 20.0f;
    p.filterEnv = { 0.0005f, 0.001f, 0.0f, 0.001f };
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.05f };
    p.masterVolume = 1.0f;
    return p;
}

struct Event
{
    double t; // seconds
    int note; // MIDI note
    float velocity; // 0 = note off
};

struct Stereo
{
    std::vector<float> l, r;
};

/** Renders `seconds` with sample-accurate events. stereo = false renders the
    engine's mono path (right aliases left). */
Stereo render (const SynthParams& p, std::vector<Event> events, double seconds, double sr = kSr,
               int block = 256, bool stereo = false)
{
    SynthEngine e;
    e.prepare (sr, block);
    e.setParams (p);
    const auto n = (size_t) std::lround (seconds * sr);
    Stereo out { std::vector<float> (n, 0.0f), std::vector<float> (n, 0.0f) };
    size_t pos = 0, next = 0;
    while (pos < n)
    {
        while (next < events.size() && (size_t) std::lround (events[next].t * sr) <= pos)
        {
            const auto& ev = events[next++];
            if (ev.velocity > 0.0f)
                e.noteOn (ev.note, ev.velocity);
            else
                e.noteOff (ev.note);
        }
        size_t len = std::min ((size_t) block, n - pos);
        if (next < events.size())
            len = std::min (len, (size_t) std::lround (events[next].t * sr) - pos);
        float* l = out.l.data() + pos;
        e.render (l, stereo ? out.r.data() + pos : l, (int) len);
        pos += len;
    }
    if (! stereo)
        out.r = out.l;
    return out;
}

std::vector<float> renderMono (const SynthParams& p, int note, double seconds, double sr = kSr)
{
    return render (p, { { 0.0, note, 1.0f } }, seconds, sr).l;
}

size_t at (double seconds, double sr = kSr) { return (size_t) std::lround (seconds * sr); }

/** Linear response of four equal TPT one-pole stages with global feedback k,
    i.e. the bilinear transform (pre-warped at fc) of G / ((1 + s/wc)^4 + k),
    run at the LPF core rate `coreRate`. G = 1 + 0.5 k / 4.2 is the pass-band
    compensation (LpfModels.h, INFERRED). */
double ladderDb (double f, double fc, double k, double coreRate)
{
    const double w = std::tan (kPiR * f / coreRate) / std::tan (kPiR * fc / coreRate);
    // (1 + j w)^4 + k
    const double re1 = 1.0, im1 = w;
    double re = 1.0, im = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        const double nr = re * re1 - im * im1;
        im = re * im1 + im * re1;
        re = nr;
    }
    re += k;
    return toDb ((1.0 + 0.5 * k / 4.2) / std::hypot (re, im));
}

/** Linear response of the 2-pole state-variable HPF (TPT, bilinear transform
    pre-warped at fc): s^2 / (s^2 + d s + 1) with damping d = 2 - 1.9 x
    resonance (Q 0.5 .. 10), at the rate it runs at (2x the host rate when it
    precedes the oversampled LPF, the default order). Textbook form; the
    damping law is the design's (INFERRED, LadderLowpass.h). */
double hpfDb (double f, double fc, float res, double rate)
{
    const double w = std::tan (kPiR * f / rate) / std::tan (kPiR * fc / rate);
    const double d = 2.0 - 1.9 * res;
    return toDb (w * w / std::hypot (1.0 - w * w, d * w));
}

/** f0 of a steady tone from 0.2 s to the end. */
double measuredF0 (const std::vector<float>& x, double nominal, double sr = kSr)
{
    return Spectrum (x, at (0.2, sr), x.size(), sr).fundamental (nominal);
}
} // namespace

// ------------------------------------------------------------ extractors
TEST_CASE ("feature extractors read known signals", "[regression][features]")
{
    // Band-limited sawtooth by additive synthesis: harmonic k has amplitude A/k.
    const double f0 = 261.6255653, amp = 0.3;
    std::vector<float> saw ((size_t) kSr);
    for (size_t i = 0; i < saw.size(); ++i)
    {
        double s = 0.0;
        for (int k = 1; k <= 40; ++k)
            s += amp / k * std::sin (2.0 * kPiR * k * f0 * (double) i / kSr + 0.1 * k);
        saw[i] = (float) s;
    }
    const Spectrum sp (saw, 0, saw.size(), kSr);
    CHECK (std::abs (cents (sp.fundamental (f0 * 1.01), f0)) < 0.005);
    const auto h = sp.harmonics (f0, 8);
    for (int k = 1; k <= 8; ++k)
        CHECK (std::abs (toDb (h[(size_t) k - 1] / (amp / k))) < 0.01);

    // Exponential decay: -40 dB in 0.5 s (-80 dB/s), RMS envelope of a 1 kHz sine.
    std::vector<float> dec ((size_t) kSr);
    for (size_t i = 0; i < dec.size(); ++i)
        dec[i] = (float) (std::pow (10.0, -80.0 * (double) i / kSr / 20.0) * std::sin (2.0 * kPiR * 1000.0 * (double) i / kSr));
    const auto env = rmsEnvelope (dec, kSr, 96, 48); // 2 ms frames = 2 periods
    const double slope = decaySlopeDbPerSec (env, 0.0, env.level[0], 5.0, 35.0);
    CHECK (std::abs (slope / -80.0 - 1.0) < 0.002);

    // Correlation: identical / inverted.
    std::vector<float> inv (saw);
    for (auto& v : inv)
        v = -v;
    CHECK (correlation (saw, saw, 0, saw.size()) > 0.999999);
    CHECK (correlation (saw, inv, 0, saw.size()) < -0.999999);
}

// ------------------------------------------------------------ pitch
TEST_CASE ("pitch: 12-TET at A4 = 440 Hz within 0.1 cent across the keyboard (Slop off)", "[regression][pitch]")
{
    const auto p = basePatch();
    for (int note : { 28, 45, 57, 69, 81, 96 })
    {
        const auto x = renderMono (p, note, 0.7);
        const double err = cents (measuredF0 (x, noteHz (note)), noteHz (note));
        INFO ("note " << note << ": " << err << " cents");
        CHECK (std::abs (err) < 0.1);
    }
}

TEST_CASE ("pitch: coarse, fine, bend, Osc 2 and sub offsets add as intervals", "[regression][pitch]")
{
    SECTION ("Osc 1 +7 semitones +10 cents")
    {
        auto p = basePatch();
        p.osc1.semitones = 7.0f;
        p.osc1.fineCents = 10.0f;
        const double want = noteHz (60.0 + 7.1);
        CHECK (std::abs (cents (measuredF0 (renderMono (p, 60, 0.7), want), want)) < 0.1);
    }
    SECTION ("Osc 2 alone, -12 semitones -25 cents")
    {
        auto p = basePatch();
        p.osc1.level = 0.0f;
        p.osc2 = { -12.0f, -25.0f, 0.5f, 0.5f, 0.8f };
        const double want = noteHz (69.0 - 12.25);
        CHECK (std::abs (cents (measuredF0 (renderMono (p, 69, 0.7), want), want)) < 0.1);
    }
    SECTION ("pitch bend +2 semitones")
    {
        auto p = basePatch();
        p.pitchBendSemis = 2.0f;
        const double want = noteHz (59.0);
        CHECK (std::abs (cents (measuredF0 (renderMono (p, 57, 0.7), want), want)) < 0.1);
    }
    SECTION ("sub oscillator one octave below Osc 1")
    {
        auto p = basePatch();
        p.osc1.level = 0.0f;
        p.subLevel = 0.8f;
        const double want = noteHz (69.0 - 12.0);
        CHECK (std::abs (cents (measuredF0 (renderMono (p, 69, 0.7), want), want)) < 0.1);
    }
}

// ------------------------------------------------------------ level
TEST_CASE ("level: analytic gain staging of one sawtooth voice", "[regression][level]")
{
    // Sawtooth of peak 1: harmonic k has amplitude 2/(pi k) (RMS 1/sqrt(3) when
    // unlimited); summed here up to Nyquist, each partial through the textbook
    // responses of the open LPF and the 20 Hz HPF. Then the mixer: level 0.8 x
    // 0.5 (peak 0.4, below the 0.55 knee, so linear); VCA: sustain 1 x Amp Env
    // Amount 1 x velocity gain 1; bus -11 dB (0.2818); Master Volume 1.
    const double f0 = noteHz (45);
    double power = 0.0;
    for (int k = 1; k * f0 < 0.5 * kSr; ++k)
    {
        const double a = 2.0 / (kPiR * k)
                         * std::pow (10.0, (hpfDb (k * f0, 20.0, 0.0f, 2.0 * kSr) + ladderDb (k * f0, 0.45 * kSr, 0.0, 2.0 * kSr)) / 20.0);
        power += 0.5 * a * a;
    }
    const double busGain = std::pow (10.0, -11.0 / 20.0); // the -11 dB staging of docs/architecture/HEADROOM.md
    const double expected = std::sqrt (power) * 0.8 * 0.5 * busGain;
    const auto p = basePatch();
    const auto x = renderMono (p, 45, 0.7);
    const double ref = rms (x, at (0.2), x.size());
    const double dev = toDb (ref / expected);
    INFO ("saw RMS " << toDb (ref) << " dBFS, analytic " << toDb (expected) << " dBFS");
    CHECK (std::abs (dev) < 0.1);

    // Linear laws below the mixer knee: each halving is -6.02 dB.
    auto halved = [&] (auto edit) {
        auto q = basePatch();
        edit (q);
        const auto y = renderMono (q, 45, 0.7);
        return toDb (rms (y, at (0.2), y.size()) / ref);
    };
    CHECK (std::abs (halved ([] (SynthParams& q) { q.masterVolume = 0.5f; }) + 6.0206) < 0.05);
    CHECK (std::abs (halved ([] (SynthParams& q) { q.osc1.level = 0.4f; }) + 6.0206) < 0.05);
    CHECK (std::abs (halved ([] (SynthParams& q) { q.ampEnvAmount = 0.5f; }) + 6.0206) < 0.05);
}

// ------------------------------------------------------------ waveforms
TEST_CASE ("waveforms: harmonic series of saw, triangle, square and 25 % pulse", "[regression][waveform]")
{
    // Fourier series of the ideal waveforms, relative to the fundamental:
    // saw 1/k; triangle odd 1/k^2; square odd 1/k; pulse duty d |sin(pi k d)| / k.
    // A3: harmonic 9 at 1980 Hz. The open LPF (0.45 x rate) takes 0.05 dB off
    // there and the HPF at 20 Hz (2-pole, Q 0.5) 0.035 dB off the fundamental;
    // both are removed with their textbook responses (filtersDb).
    const int note = 57;
    const double f0 = noteHz (note);
    auto filtersDb = [] (double f) { return hpfDb (f, 20.0, 0.0f, 2.0 * kSr) + ladderDb (f, 0.45 * kSr, 0.0, 2.0 * kSr); };
    auto measure = [&] (float shape, float pw) {
        auto p = basePatch();
        p.osc1.shape = shape;
        p.osc1.pulseWidth = pw;
        const auto x = renderMono (p, note, 0.7);
        const Spectrum sp (x, at (0.2), x.size(), kSr);
        const auto h = sp.harmonics (sp.fundamental (f0), 9);
        std::vector<double> rel;
        for (size_t k = 0; k < h.size(); ++k) // undo the HPF's tilt, so rel is the oscillator's own series
            rel.push_back (toDb (h[k] / h[0]) - (filtersDb ((double) (k + 1) * f0) - filtersDb (f0)));
        return rel;
    };
    auto expectDb = [] (double ratio) { return toDb (ratio); };

    SECTION ("sawtooth")
    {
        const auto r = measure (0.5f, 0.5f);
        for (int k = 2; k <= 9; ++k)
        {
            INFO ("harmonic " << k << ": " << r[(size_t) k - 1] << " dB");
            CHECK (std::abs (r[(size_t) k - 1] - expectDb (1.0 / k)) < 0.1);
        }
    }
    SECTION ("triangle")
    {
        const auto r = measure (0.0f, 0.5f);
        for (int k = 2; k <= 9; ++k)
        {
            INFO ("harmonic " << k << ": " << r[(size_t) k - 1] << " dB");
            if (k % 2 == 1)
                CHECK (std::abs (r[(size_t) k - 1] - expectDb (1.0 / (k * k))) < 0.1);
            else
                CHECK (r[(size_t) k - 1] < -50.0);
        }
    }
    SECTION ("square (pulse, width 0.5)")
    {
        const auto r = measure (1.0f, 0.5f);
        for (int k = 2; k <= 9; ++k)
        {
            INFO ("harmonic " << k << ": " << r[(size_t) k - 1] << " dB");
            if (k % 2 == 1)
                CHECK (std::abs (r[(size_t) k - 1] - expectDb (1.0 / k)) < 0.1);
            else
                CHECK (r[(size_t) k - 1] < -40.0);
        }
    }
    SECTION ("pulse, width 0.25: harmonic 4 and 8 vanish")
    {
        const auto r = measure (1.0f, 0.25f);
        const double h1 = std::sin (kPiR * 0.25);
        for (int k = 2; k <= 9; ++k)
        {
            INFO ("harmonic " << k << ": " << r[(size_t) k - 1] << " dB");
            if (k % 4 == 0)
                CHECK (r[(size_t) k - 1] < -40.0);
            else
                CHECK (std::abs (r[(size_t) k - 1] - expectDb (std::abs (std::sin (kPiR * k * 0.25)) / k / h1)) < 0.1);
        }
    }
}

// ------------------------------------------------------------ low-pass filter
namespace
{
/** Measured LPF response at the harmonics of a 55 Hz sawtooth: harmonic
    amplitudes with cutoff fc over the same render with the filter open (the
    oscillator, mixer, HPF and VCA cancel in the ratio). Small signal (Osc
    level 0.1) so the OTA stages stay linear. */
std::vector<double> lpfResponseDb (float fc, float res, int count, int note = 33, float keyTrack = 0.0f)
{
    auto p = basePatch();
    p.osc1.level = 0.1f;
    p.lpfKeyTrack = keyTrack;
    const auto open = renderMono (p, note, 0.7);
    p.lpfCutoffHz = fc;
    p.lpfResonance = res;
    const auto shut = renderMono (p, note, 0.7);
    const double f0 = noteHz (note);
    const auto a = Spectrum (open, at (0.2), open.size(), kSr).harmonics (f0, count);
    const auto b = Spectrum (shut, at (0.2), shut.size(), kSr).harmonics (f0, count);
    std::vector<double> db;
    for (int k = 0; k < count; ++k)
        db.push_back (toDb (b[(size_t) k] / a[(size_t) k]));
    return db;
}

/** Frequency where a response falls through `levelDb`, interpolated in log frequency between harmonics. */
double crossing (const std::vector<double>& db, double f0, double levelDb)
{
    for (size_t k = 1; k < db.size(); ++k)
        if (db[k - 1] >= levelDb && db[k] < levelDb)
        {
            const double u = (db[k - 1] - levelDb) / (db[k - 1] - db[k]);
            return f0 * std::exp2 (std::log2 ((double) k) + u * (std::log2 ((double) k + 1) - std::log2 ((double) k)));
        }
    return -1.0;
}
} // namespace

TEST_CASE ("LPF: small-signal response matches a 4-pole cascade with feedback", "[regression][filter]")
{
    // The open render is not perfectly flat (the open LPF sits at 0.45 x rate):
    // correct the reference by its own theoretical response.
    const double coreRate = 2.0 * kSr; // the LPF core runs at 2x below 176.4 kHz
    const double fOpen = 0.45 * kSr;
    const double f0 = noteHz (33);
    for (float res : { 0.0f, 0.5f })
    {
        const auto db = lpfResponseDb (1000.0f, res, 70);
        const double k = 4.2 * res;
        int compared = 0;
        for (int h = 1; h <= 70; ++h)
        {
            const double f = h * f0;
            const double theory = ladderDb (f, 1000.0, k, coreRate) - ladderDb (f, fOpen, 0.0, coreRate);
            if (theory < -45.0)
                continue;
            ++compared;
            INFO ("res " << res << " harmonic " << h << " (" << f << " Hz): measured " << db[(size_t) h - 1]
                         << " dB, theory " << theory << " dB");
            CHECK (std::abs (db[(size_t) h - 1] - theory) < 0.2);
        }
        CHECK (compared > 30);
    }
    // Four equal poles, no feedback: -12.04 dB exactly at the cutoff.
    const double fc = crossing (lpfResponseDb (1000.0f, 0.0f, 40), f0, -12.04);
    INFO ("-12 dB point " << fc << " Hz");
    CHECK (std::abs (fc / 1000.0 - 1.0) < 0.01);
}

TEST_CASE ("HPF: small-signal response matches a 2-pole state-variable high-pass", "[regression][filter]")
{
    const double f0 = noteHz (33);
    auto p = basePatch();
    p.osc1.level = 0.1f;
    const auto open = renderMono (p, 33, 0.7);
    const auto a = Spectrum (open, at (0.2), open.size(), kSr).harmonics (f0, 40);
    for (float res : { 0.0f, 0.6f })
    {
        p.hpfCutoffHz = 400.0f;
        p.hpfResonance = res;
        const auto x = renderMono (p, 33, 0.7);
        const auto b = Spectrum (x, at (0.2), x.size(), kSr).harmonics (f0, 40);
        for (int h = 1; h <= 40; ++h)
        {
            const double f = h * f0;
            const double theory = hpfDb (f, 400.0, res, 2.0 * kSr) - hpfDb (f, 20.0, 0.0f, 2.0 * kSr);
            const double meas = toDb (b[(size_t) h - 1] / a[(size_t) h - 1]);
            INFO ("res " << res << " harmonic " << h << " (" << f << " Hz): measured " << meas << " dB, theory " << theory << " dB");
            CHECK (std::abs (meas - theory) < 0.1);
        }
    }
}

TEST_CASE ("LPF: brightness rises with cutoff; key tracking moves the cutoff 1 oct/oct", "[regression][filter]")
{
    // A sawtooth's power falls as 1/k^2, so its centroid up to harmonic K is
    // f0 * sum(1/k) / sum(1/k^2) ~ f0 * (ln K + 0.577) / 1.645: each octave of
    // cutoff (K doubles) adds f0 * ln 2 / (pi^2 / 6) = 0.421 f0. A brick wall
    // would give exactly that; a 24 dB/oct slope approaches it from below.
    const double f0 = noteHz (33);
    const double perOctave = f0 * std::log (2.0) / (kPiR * kPiR / 6.0);
    double last = -1.0;
    for (float fc : { 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f })
    {
        auto p = basePatch();
        p.lpfCutoffHz = fc;
        const auto x = renderMono (p, 33, 0.7);
        const double c = harmonicCentroid (Spectrum (x, at (0.2), x.size(), kSr).harmonics (f0, 300), f0);
        INFO ("cutoff " << fc << " Hz: centroid " << c << " Hz, step " << (c - last) / perOctave << " x 0.421 f0");
        if (last > 0.0)
        {
            CHECK (c - last > 0.6 * perOctave);
            CHECK (c - last < 1.15 * perOctave);
        }
        last = c;
    }
    // Key track 1: the cutoff follows the note at 1 oct/oct around C4 (the
    // pivot, Voice.h): knob 500 Hz is 250 Hz at C3 and 1 kHz at C5. The response
    // at each note's harmonics matches the cascade at that cutoff.
    for (int note : { 48, 60, 72 })
    {
        const double fcNote = 500.0 * std::exp2 ((note - 60) / 12.0);
        const auto db = lpfResponseDb (500.0f, 0.0f, 12, note, 1.0f);
        for (int h = 1; h <= 12; ++h)
        {
            const double f = h * noteHz (note);
            const double theory = ladderDb (f, fcNote, 0.0, 2.0 * kSr) - ladderDb (f, 0.45 * kSr, 0.0, 2.0 * kSr);
            if (theory < -45.0)
                continue; // the 4-pole skirt is below the small-signal level's useful range
            INFO ("note " << note << " harmonic " << h << ": measured " << db[(size_t) h - 1] << " dB, theory " << theory << " dB");
            CHECK (std::abs (db[(size_t) h - 1] - theory) < 0.2);
        }
    }
}

// ------------------------------------------------------------ envelopes
namespace
{
// A5 sawtooth: 2-period RMS frames (2.27 ms) every period (1.14 ms) have no ripple.
constexpr int kEnvNote = 81;
Envelope ampEnvelope (const std::vector<float>& x, double sr = kSr)
{
    const double period = sr / noteHz (kEnvNote);
    return rmsEnvelope (x, sr, (size_t) std::lround (2.0 * period), (size_t) std::lround (period));
}
} // namespace

TEST_CASE ("envelopes: attack, decay and release times follow the knob", "[regression][envelope]")
{
    // Envelope law (AdsrEnvelope.h, INFERRED): exponential segments. Decay and
    // release reach 1 % (-40 dB) of their span in the set time; attack aims at
    // 1.3 and reaches full level in the set time, so 99 % of full level comes at
    // ln(1.3/0.31)/ln(1.3/0.3) = 0.978 of it.
    SECTION ("attack 200 ms")
    {
        auto p = basePatch();
        p.ampEnv = { 0.2f, 0.001f, 1.0f, 0.05f };
        const auto x = renderMono (p, kEnvNote, 0.6);
        const auto e = ampEnvelope (x);
        const double full = rms (x, at (0.4), at (0.6));
        const double t99 = firstCrossing (e, 0.0, 0.99 * full);
        const double expected = 0.2 * std::log (1.3 / 0.31) / std::log (1.3 / 0.3);
        INFO ("99 % at " << t99 << " s, expected " << expected << " s");
        CHECK (std::abs (t99 / expected - 1.0) < 0.02);
        const double t50 = firstCrossing (e, 0.0, 0.5 * full);
        const double expected50 = 0.2 * std::log (1.3 / 0.8) / std::log (1.3 / 0.3);
        INFO ("50 % at " << t50 << " s, expected " << expected50 << " s");
        CHECK (std::abs (t50 / expected50 - 1.0) < 0.03);
    }
    SECTION ("decay 300 ms to sustain 0")
    {
        auto p = basePatch();
        p.ampEnv = { 0.0005f, 0.3f, 0.0f, 0.05f };
        const auto x = renderMono (p, kEnvNote, 0.5);
        const auto e = ampEnvelope (x);
        double top = 0.0;
        for (double v : e.level)
            top = std::max (top, v);
        const double slope = decaySlopeDbPerSec (e, 0.0, top, 5.0, 35.0);
        INFO ("decay slope " << slope << " dB/s");
        CHECK (std::abs (slope / (-40.0 / 0.3) - 1.0) < 0.02);
    }
    SECTION ("release 500 ms from sustain 0.6")
    {
        auto p = basePatch();
        p.ampEnv = { 0.0005f, 0.001f, 0.6f, 0.5f };
        const auto x = render (p, { { 0.0, kEnvNote, 1.0f }, { 0.3, kEnvNote, 0.0f } }, 1.0).l;
        const auto e = ampEnvelope (x);
        const double held = rms (x, at (0.1), at (0.3));
        const double slope = decaySlopeDbPerSec (e, 0.3, held, 5.0, 35.0);
        INFO ("release slope " << slope << " dB/s");
        CHECK (std::abs (slope / (-40.0 / 0.5) - 1.0) < 0.02);
    }
}

TEST_CASE ("pitch and envelope timing do not depend on the sample rate", "[regression][pitch][envelope]")
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        auto p = basePatch();
        p.ampEnv = { 0.0005f, 0.001f, 0.6f, 0.4f };
        const auto x = render (p, { { 0.0, kEnvNote, 1.0f }, { 0.5, kEnvNote, 0.0f } }, 1.0, sr).l;
        const double f = Spectrum (x, at (0.1, sr), at (0.5, sr), sr).fundamental (noteHz (kEnvNote));
        const double slope = decaySlopeDbPerSec (ampEnvelope (x, sr), 0.5, rms (x, at (0.1, sr), at (0.5, sr)), 5.0, 35.0);
        INFO (sr << " Hz: pitch " << cents (f, noteHz (kEnvNote)) << " cents, release " << slope << " dB/s");
        CHECK (std::abs (cents (f, noteHz (kEnvNote))) < 0.1);
        CHECK (std::abs (slope / (-40.0 / 0.4) - 1.0) < 0.02);
    }
}

// ------------------------------------------------------------ LFO
TEST_CASE ("LFO: tremolo runs at the Rate setting", "[regression][lfo]")
{
    for (float rate : { 2.0f, 7.5f })
    {
        auto p = basePatch();
        p.lfo.shape = 0; // triangle
        p.lfo.rateHz = rate;
        p.lfo.initialAmount = 0.5f;
        p.lfo.toAmp = true;
        const auto x = renderMono (p, kEnvNote, 2.2);
        const auto e = ampEnvelope (x);
        // The envelope as a signal sampled once per hop; its strongest
        // component is the tremolo rate.
        std::vector<float> env (e.level.begin(), e.level.end());
        const double hopRate = 1.0 / (e.t[1] - e.t[0]);
        double m = 0.0;
        for (float v : env)
            m += v;
        m /= (double) env.size();
        for (auto& v : env)
            v = (float) (v - m);
        const auto from = (size_t) std::lround (0.2 * hopRate);
        const double f = Spectrum (env, from, env.size(), hopRate).peakFrequency (0.7 * rate, 1.3 * rate);
        INFO ("rate " << rate << " Hz: measured " << f << " Hz");
        CHECK (std::abs (f / rate - 1.0) < 0.005);
    }
}

// ------------------------------------------------------------ stereo
TEST_CASE ("stereo: Pan Spread places voices hard left/right and stays mono compatible", "[regression][stereo]")
{
    auto p = basePatch();
    p.panSpread = 1.0f;
    const std::vector<Event> two { { 0.0, 57, 1.0f }, { 0.0, 64, 1.0f } };
    const auto wide = render (p, two, 0.5, kSr, 256, true);
    p.panSpread = 0.0f;
    const auto centred = render (p, two, 0.5, kSr, 256, true);

    const size_t a = at (0.1), b = wide.l.size();
    // Spread 0: both channels carry the same signal, sample for sample.
    CHECK (centred.l == centred.r);
    // Spread 1: the first note is alone on the left, the second on the right.
    const double f57 = noteHz (57), f64 = noteHz (64);
    const Spectrum sl (wide.l, a, b, kSr), sr (wide.r, a, b, kSr);
    INFO ("left: A3 " << toDb (sl.amplitude (f57)) << " dB, E4 " << toDb (sl.amplitude (f64)) << " dB");
    INFO ("right: A3 " << toDb (sr.amplitude (f57)) << " dB, E4 " << toDb (sr.amplitude (f64)) << " dB");
    CHECK (toDb (sl.amplitude (f57) / sl.amplitude (f64)) > 60.0);
    CHECK (toDb (sr.amplitude (f64) / sr.amplitude (f57)) > 60.0);
    // Mono compatibility: L + R of the spread render is the centred render.
    double err = 0.0, ref = 0.0;
    for (size_t i = a; i < b; ++i)
    {
        const double d = (double) wide.l[i] + wide.r[i] - centred.l[i];
        err += d * d;
        ref += (double) centred.l[i] * centred.l[i];
    }
    INFO ("mono-sum error " << toDb (std::sqrt (err / ref)) << " dB");
    CHECK (toDb (std::sqrt (err / ref)) < -100.0);
    // The two notes are different signals: low correlation between the channels.
    CHECK (std::abs (correlation (wide.l, wide.r, a, b)) < 0.2);

    // Global Mono centres everything whatever Pan Spread says.
    p.panSpread = 1.0f;
    p.monoOutput = true;
    const auto mono = render (p, two, 0.5, kSr, 256, true);
    CHECK (mono.l == mono.r);
}

// ------------------------------------------------------------ silence, DC
TEST_CASE ("silence, DC and noise floor", "[regression][noise]")
{
    auto p = basePatch();
    p.osc1.shape = 1.0f;
    p.osc1.pulseWidth = 0.1f; // a 10 % pulse carries DC of 0.8 x level
    p.noiseLevel = 0.3f;
    const auto x = render (p, { { 0.1, 45, 1.0f }, { 0.8, 45, 0.0f } }, 1.2).l;
    // Nothing before the first note: exact digital silence.
    CHECK (peakAbs (x, 0, at (0.1)) == 0.0);
    // The 2-pole HPF blocks DC: the mean over whole seconds of tone is tiny next to its RMS.
    const double tone = rms (x, at (0.3), at (0.8));
    const double dc = std::abs (mean (x, at (0.3), at (0.8)));
    INFO ("DC " << toDb (dc / tone) << " dB re RMS");
    CHECK (toDb (dc / tone) < -40.0);
    // After the release (50 ms) and the filter latency: exact silence again, and no NaN.
    CHECK (peakAbs (x, at (1.0), x.size()) == 0.0);
    bool finite = true;
    for (float v : x)
        finite = finite && std::isfinite (v);
    CHECK (finite);

    // All Sound Off cuts a sounding note at once.
    SynthEngine e;
    e.prepare (kSr, 256);
    e.setParams (basePatch());
    e.noteOn (57, 1.0f);
    std::vector<float> buf (4800);
    e.render (buf.data(), buf.data(), 4800);
    REQUIRE (rms (buf, 0, buf.size()) > 0.01);
    e.allSoundOff();
    e.render (buf.data(), buf.data(), 4800);
    CHECK (peakAbs (buf, 0, buf.size()) == 0.0);
}

// ------------------------------------------------------------ seeded randomness
namespace
{
/** Every random source on: Slop + Vintage, random LFO to pitch and cutoff,
    noise, a 3-note chord, Pan Spread. */
SynthParams randomPatch()
{
    auto p = basePatch();
    p.osc2 = { 7.0f, 3.0f, 0.2f, 0.4f, 0.5f };
    p.noiseLevel = 0.2f;
    p.slop = 0.8f;
    p.vintage = true;
    p.lfo.shape = 4;
    p.lfo.rateHz = 6.0f;
    p.lfo.initialAmount = 0.2f;
    p.lfo.toFreq1 = p.lfo.toLpf = true;
    p.lpfCutoffHz = 2500.0f;
    p.lpfResonance = 0.4f;
    p.panSpread = 0.7f;
    return p;
}
} // namespace

TEST_CASE ("determinism: seeded random sources render identically, at any block size", "[regression][determinism]")
{
    const std::vector<Event> chord { { 0.0, 48, 0.9f }, { 0.05, 55, 0.7f }, { 0.1, 63, 1.0f }, { 0.6, 55, 0.0f } };
    const auto a = render (randomPatch(), chord, 1.0, kSr, 256, true);
    const auto b = render (randomPatch(), chord, 1.0, kSr, 256, true);
    CHECK (a.l == b.l);
    CHECK (a.r == b.r);
    REQUIRE (rms (a.l, 0, a.l.size()) > 1.0e-3);
    for (int block : { 32, 100, 2048 })
    {
        const auto c = render (randomPatch(), chord, 1.0, kSr, block, true);
        INFO ("block " << block);
        CHECK (c.l == a.l);
        CHECK (c.r == a.r);
    }
}

TEST_CASE ("determinism: two engines alive at once render identically", "[regression][determinism]")
{
    // Both on the heap at different addresses and rendered interleaved, so a
    // seed taken from the object's address or from state shared between
    // instances (a static counter, a global RNG) shows up as a difference.
    auto a = std::make_unique<SynthEngine>();
    const std::vector<char> spacer (4096, 0);
    auto b = std::make_unique<SynthEngine>();
    REQUIRE (a.get() != b.get());
    for (auto* e : { a.get(), b.get() })
    {
        e->prepare (kSr, 256);
        e->setParams (randomPatch());
        e->noteOn (48, 0.9f);
        e->noteOn (55, 0.7f);
        e->noteOn (63, 1.0f);
    }
    std::vector<float> al (256), ar (256), bl (256), br (256);
    bool same = true;
    double energy = 0.0;
    for (int blk = 0; blk < (int) (0.8 * kSr / 256); ++blk)
    {
        a->render (al.data(), ar.data(), 256);
        b->render (bl.data(), br.data(), 256);
        same = same && al == bl && ar == br;
        for (float v : al)
            energy += (double) v * v;
    }
    CHECK (same);
    CHECK (energy > 0.0);
}

TEST_CASE ("slop: seeded drift is zero when off and scales with slop squared", "[regression][slop]")
{
    // SlopDrift.h (INFERRED): detune = OU(unit variance) x 25 cents x slop^2,
    // the same seeded OU path at every Slop amount. So the pitch deviation
    // track at slop 0.5 is 4x the one at 0.25, frame by frame.
    const int note = 69;
    auto track = [&] (float slop) {
        auto p = basePatch();
        p.slop = slop;
        const auto x = renderMono (p, note, 3.0);
        std::vector<double> c;
        for (double t = 0.2; t + 0.2 <= 3.0; t += 0.2)
            c.push_back (cents (Spectrum (x, at (t), at (t + 0.2), kSr).fundamental (noteHz (note)), noteHz (note)));
        return c;
    };
    const auto off = track (0.0f), quarter = track (0.25f), half = track (0.5f);
    double maxOff = 0.0, num = 0.0, den = 0.0, rmsHalf = 0.0;
    for (size_t i = 0; i < off.size(); ++i)
    {
        maxOff = std::max (maxOff, std::abs (off[i]));
        num += half[i] * quarter[i];
        den += quarter[i] * quarter[i];
        rmsHalf += half[i] * half[i];
    }
    rmsHalf = std::sqrt (rmsHalf / (double) half.size());
    const double ratio = num / den; // least-squares gain from the 0.25 track to the 0.5 track
    INFO ("slop off: max " << maxOff << " cents; slop 0.5 RMS " << rmsHalf << " cents; ratio " << ratio);
    CHECK (maxOff < 0.05);
    CHECK (std::abs (ratio / 4.0 - 1.0) < 0.02);
    // Stationary RMS at 0.5 is 25 x 0.25 = 6.25 cents; one 2.8 s path of a
    // 1 s-correlated process lands well inside 0.1x..3x of it.
    CHECK (rmsHalf > 0.6);
    CHECK (rmsHalf < 19.0);
}
