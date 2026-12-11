// nocturne_render — offline render CLI for the JUCE-free engine.
// Usage: nocturne_render <out.wav> [sampleRate] [chord|scale]
// Writes 32-bit float stereo WAV. Used by tools/analysis and regression tests.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "dsp/voices/SynthEngine.h"

namespace
{
void put32 (FILE* f, uint32_t v) { std::fwrite (&v, 4, 1, f); }
void put16 (FILE* f, uint16_t v) { std::fwrite (&v, 2, 1, f); }

bool writeWav (const char* path, const std::vector<float>& interleaved, uint32_t sr)
{
    FILE* f = std::fopen (path, "wb");
    if (! f)
        return false;
    const uint32_t dataBytes = (uint32_t) (interleaved.size() * sizeof (float));
    std::fwrite ("RIFF", 1, 4, f);
    put32 (f, 36 + dataBytes);
    std::fwrite ("WAVEfmt ", 1, 8, f);
    put32 (f, 16);
    put16 (f, 3); // IEEE float
    put16 (f, 2);
    put32 (f, sr);
    put32 (f, sr * 2 * 4);
    put16 (f, 8);
    put16 (f, 32);
    std::fwrite ("data", 1, 4, f);
    put32 (f, dataBytes);
    std::fwrite (interleaved.data(), 1, dataBytes, f);
    return std::fclose (f) == 0;
}
} // namespace

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf (stderr, "usage: %s <out.wav> [sampleRate] [chord|scale]\n", argv[0]);
        return 2;
    }
    const uint32_t sr = argc > 2 ? (uint32_t) std::strtoul (argv[2], nullptr, 10) : 48000u;
    const std::string pattern = argc > 3 ? argv[3] : "chord";
    if (sr < 22050 || sr > 384000)
    {
        std::fprintf (stderr, "error: sample rate out of range\n");
        return 2;
    }

    nocturne::dsp::SynthEngine engine;
    const int block = 128;
    engine.prepare (sr, block);
    nocturne::dsp::SynthParams p;
    p.osc2.level = 0.6f;
    p.osc2.fineCents = 7.0f;
    p.lpfCutoffHz = 1200.0f;
    p.lpfResonance = 0.3f;
    p.lpfEnvAmount = 0.4f;
    p.filterEnv = { 0.01f, 0.6f, 0.2f, 0.5f };
    p.ampEnv = { 0.01f, 0.5f, 0.8f, 0.6f };
    engine.setParams (p);

    const int total = (int) sr * 4;
    std::vector<float> out ((size_t) total * 2);
    std::vector<float> l (block), r (block);
    const int chord[] = { 48, 55, 60, 64, 67, 71 };
    for (int pos = 0; pos < total; pos += block)
    {
        const double t = (double) pos / sr;
        if (pattern == "chord")
        {
            if (pos == 0)
                for (int n : chord)
                    engine.noteOn (n, 0.8f);
            if (t >= 2.5 && t < 2.5 + (double) block / sr)
                engine.allNotesOff();
        }
        else
        {
            const int step = (int) (t / 0.25);
            const int prevStep = (int) ((t - (double) block / sr) / 0.25);
            if (pos == 0 || step != prevStep)
            {
                engine.allNotesOff();
                if (step < 13)
                    engine.noteOn (48 + step, 0.9f);
            }
        }
        const int n = std::min (block, total - pos);
        engine.render (l.data(), r.data(), n);
        for (int i = 0; i < n; ++i)
        {
            out[(size_t) (pos + i) * 2] = l[(size_t) i];
            out[(size_t) (pos + i) * 2 + 1] = r[(size_t) i];
        }
    }
    // Sanity gate: fail on non-finite, silent or clipping output so CI cannot pass on garbage.
    double peak = 0.0;
    for (float v : out)
    {
        if (! std::isfinite (v))
        {
            std::fprintf (stderr, "error: non-finite sample in render\n");
            return 3;
        }
        peak = std::max (peak, (double) std::abs (v));
    }
    if (peak < 1.0e-3 || peak > 1.0)
    {
        std::fprintf (stderr, "error: render peak %.6f outside (0.001, 1.0]\n", peak);
        return 3;
    }
    if (! writeWav (argv[1], out, sr))
    {
        std::fprintf (stderr, "error: could not write %s\n", argv[1]);
        return 1;
    }
    std::printf ("wrote %s (%u Hz, %d samples, peak %.3f)\n", argv[1], sr, total, peak);
    return 0;
}
