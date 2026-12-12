// Waveshape morph study (NOC-DSP-OSC-005, #18): the tables and plots in
// docs/architecture/OSC_MORPH.md.
// Build: cmake --build --preset dsp-only --target osc_morph
// Usage: ./build/dsp-only/osc_morph [svgDir]   (writes osc_morph_*.svg there)
// Simulation of the models only; no hardware data.
#include <cstdio>
#include <string>

#include "OscMorph.h"

using namespace nocturne::analysis;
using namespace nocturne::analysis::morph;

namespace
{
constexpr Method kMethods[] = { Method::linear, Method::equalPower, Method::aligned, Method::skew };
constexpr const char* kColours[] = { "#c0392b", "#e67e22", "#2980b9", "#111111" };

double db (double x) { return 20.0 * std::log10 (std::max (x, 1e-12)); }

/** Audio-rate shape sweep at N x the base rate, decimated back (as the quality modes do). */
double sweptAliasDb (Method m, double nominalHz, double centre, double depth, int speed, int factor)
{
    const double sr = 48000.0;
    const int bins = fundamentalBins (sr, nominalHz);
    const double hz = bins * sr / kFftSize, w = kTwoPi * speed * hz / (sr * factor);
    const auto hi = render (m, sr * factor, hz, 0.5, kFftSize * factor + 512 * factor,
                            [=] (int n) { return centre + depth * std::sin (w * n); }, 4096 * factor);
    if (factor == 1)
        return measure (std::vector<double> (hi.begin(), hi.begin() + kFftSize), sr, bins).ratioDb;
    Decimator dec (factor);
    std::vector<double> y;
    for (size_t i = 0; i + (size_t) factor <= hi.size(); i += (size_t) factor)
        y.push_back (dec.process (&hi[i]));
    y.erase (y.begin(), y.begin() + 256); // decimator start-up
    y.resize (kFftSize);
    return measure (y, sr, bins).ratioDb;
}

struct Plot
{
    std::string body;
    double x0, y0, w, h, ymin, ymax;
    double X (double v) const { return x0 + v * w; }
    double Y (double v) const { return y0 + h - (v - ymin) / (ymax - ymin) * h; }
    void frame (const char* title, const char* yLabel, double step)
    {
        char b[256];
        for (double v = ymin; v <= ymax + 1e-9; v += step)
        {
            std::snprintf (b, sizeof b, "<line x1=\"%.1f\" x2=\"%.1f\" y1=\"%.1f\" y2=\"%.1f\" stroke=\"#ddd\"/><text x=\"%.1f\" y=\"%.1f\" text-anchor=\"end\" fill=\"#444\">%g</text>\n",
                           X (0), X (1), Y (v), Y (v), X (0) - 6, Y (v) + 4, v);
            body += b;
        }
        for (int i = 0; i <= 4; ++i)
        {
            std::snprintf (b, sizeof b, "<text x=\"%.1f\" y=\"%.1f\" text-anchor=\"middle\" fill=\"#444\">%g</text>\n", X (i / 4.0), y0 + h + 16, i / 4.0);
            body += b;
        }
        std::snprintf (b, sizeof b, "<text x=\"%.1f\" y=\"%.1f\" font-weight=\"bold\">%s</text><text x=\"%.1f\" y=\"%.1f\" fill=\"#444\">%s</text>\n",
                       X (0), y0 - 10, title, X (1), y0 + h + 32, yLabel);
        body += b;
    }
    void line (const std::vector<std::pair<double, double>>& pts, const char* colour, double width = 1.6)
    {
        body += "<polyline fill=\"none\" stroke=\"" + std::string (colour) + "\" stroke-width=\"" + std::to_string (width) + "\" points=\"";
        char b[48];
        for (const auto& [x, y] : pts)
        {
            std::snprintf (b, sizeof b, "%.1f,%.1f ", X (x), Y (std::clamp (y, ymin, ymax)));
            body += b;
        }
        body += "\"/>\n";
    }
};

void writeSvg (const std::string& path, int width, int height, const std::string& body)
{
    if (FILE* f = std::fopen (path.c_str(), "w"))
    {
        std::fprintf (f, "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 %d %d\" font-family=\"sans-serif\" font-size=\"12\">\n<rect width=\"100%%\" height=\"100%%\" fill=\"white\"/>\n%s</svg>\n",
                      width, height, body.c_str());
        std::fclose (f);
    }
}
} // namespace

int main (int argc, char** argv)
{
    std::printf ("Waveshape morph study (NOC-DSP-OSC-005). Naive waveforms, Pulse Width 0.5.\n\n");
    std::printf ("Level and fundamental across Shape 0..1 (101 steps):\n");
    std::printf ("%-34s | %-10s | %-10s | %-14s\n", "method", "min h1", "min RMS", "RMS range (dB)");
    for (const Method m : kMethods)
    {
        double minH1 = 1e9, rmsLo = 1e9, rmsHi = 0.0;
        for (int i = 0; i <= 100; ++i)
        {
            const auto sp = spectrum (m, i / 100.0, 0.5, 4096);
            minH1 = std::min (minH1, sp.h[1]);
            rmsLo = std::min (rmsLo, sp.rms);
            rmsHi = std::max (rmsHi, sp.rms);
        }
        std::printf ("%-34s | %10.3f | %10.3f | %6.1f .. %5.1f\n", methodName (m), minH1, rmsLo, db (rmsLo), db (rmsHi));
    }
    std::printf ("(triangle: h1 0.811, RMS 0.577; saw: h1 0.637, RMS 0.577; square: h1 1.273, RMS 1.000)\n");

    for (const double pw : { 0.1, 0.9 })
    {
        std::printf ("\nmin h1 over Shape 0.5..1 at Pulse Width %.1f:", pw);
        for (const Method m : kMethods)
        {
            double minH1 = 1e9;
            for (int i = 50; i <= 100; ++i)
                minH1 = std::min (minH1, spectrum (m, i / 100.0, pw, 4096).h[1]);
            std::printf ("  %s %.3f;", methodName (m), minH1);
        }
        std::printf ("\n");
    }

    std::printf ("\nHarmonics 1-4 and RMS by shape (adopted method):\n shape    h1    h2    h3    h4   RMS\n");
    for (int i = 0; i <= 10; ++i)
    {
        const auto sp = spectrum (Method::skew, i / 10.0, 0.5, 4096);
        std::printf (" %.1f   %.3f %.3f %.3f %.3f %.3f\n", i / 10.0, sp.h[1], sp.h[2], sp.h[3], sp.h[4], sp.rms);
    }

    const double shapes[] = { 0.0, 0.1, 0.2, 0.3, 0.4, 0.45, 0.5, 0.6, 0.75, 0.9, 1.0 };
    for (const double hz : { 440.0, 1760.0 })
    {
        std::printf ("\nStatic aliasing at %.0f Hz (48 kHz, 1x), dB, by shape:\n%-34s", hz, "method");
        for (const double sh : shapes)
            std::printf (" %6.2f", sh);
        std::printf ("\n");
        for (const Method m : kMethods)
        {
            std::printf ("%-34s", methodName (m));
            for (const double sh : shapes)
                std::printf (" %6.1f", staticAliasDb (m, 48000.0, hz, sh));
            std::printf ("\n");
        }
    }

    struct Sweep { double centre, depth; int speed; const char* name; };
    const Sweep sweeps[] = { { 0.25, 0.25, 1, "0..0.5 at f0" }, { 0.25, 0.25, 4, "0..0.5 at 4 f0" }, { 0.4, 0.1, 1, "0.3..0.5 at f0" },
                             { 0.75, 0.25, 1, "0.5..1 at f0" }, { 0.5, 0.5, 1, "0..1 at f0" }, { 0.5, 0.5, 2, "0..1 at 2 f0" },
                             { 0.51, 0.49, 1, "0.02..1 at f0" }, { 0.45, 0.45, 1, "0..0.9 at f0" } };
    for (const int factor : { 1, 2 })
    {
        std::printf ("\nAudio-rate shape sweeps (sine, phase-locked), f0 = 1245 Hz, 48 kHz, oscillators at %dx, dB:\n", factor);
        std::printf ("%-34s", "method");
        for (const auto& sw : sweeps)
            std::printf (" | %-14s", sw.name);
        std::printf ("\n");
        for (const Method m : kMethods)
        {
            std::printf ("%-34s", methodName (m));
            for (const auto& sw : sweeps)
                std::printf (" | %14.1f", sweptAliasDb (m, 1245.0, sw.centre, sw.depth, sw.speed, factor));
            std::printf ("\n");
        }
    }

    if (argc > 1)
    {
        const std::string dir = argv[1];
        // Fundamental and RMS against shape, one curve per method.
        Plot a { {}, 70, 40, 420, 220, 0.0, 1.4 }, b { {}, 70, 340, 420, 220, -10.0, 2.0 };
        a.frame ("Fundamental (h1) vs Shape", "Shape", 0.2);
        b.frame ("Level (RMS, dB re 0.577) vs Shape", "Shape", 2.0);
        std::string legend;
        int k = 0;
        for (const Method m : kMethods)
        {
            std::vector<std::pair<double, double>> h1, rms;
            for (int i = 0; i <= 200; ++i)
            {
                const auto sp = spectrum (m, i / 200.0, 0.5, 2048);
                h1.push_back ({ i / 200.0, sp.h[1] });
                rms.push_back ({ i / 200.0, db (sp.rms / 0.5773502691896258) });
            }
            a.line (h1, kColours[k], m == Method::skew ? 2.4 : 1.6);
            b.line (rms, kColours[k], m == Method::skew ? 2.4 : 1.6);
            char t[256];
            std::snprintf (t, sizeof t, "<line x1=\"510\" x2=\"535\" y1=\"%d\" y2=\"%d\" stroke=\"%s\" stroke-width=\"2.4\"/><text x=\"542\" y=\"%d\">%s</text>\n",
                           60 + 20 * k, 60 + 20 * k, kColours[k], 64 + 20 * k, methodName (m));
            legend += t;
            ++k;
        }
        writeSvg (dir + "/osc_morph_level.svg", 760, 600, a.body + b.body + legend);

        // One cycle of the adopted wave at nine shapes.
        std::string body;
        for (int i = 0; i <= 8; ++i)
        {
            Plot p { {}, 20.0 + (i % 3) * 245.0, 40.0 + (i / 3) * 150.0, 210, 100, -1.6, 1.6 };
            char t[64];
            std::snprintf (t, sizeof t, "Shape %.3f", i / 8.0);
            p.body += "<text x=\"" + std::to_string (p.X (0)) + "\" y=\"" + std::to_string (p.y0 - 8) + "\" font-weight=\"bold\">" + t + "</text>\n";
            p.body += "<line x1=\"" + std::to_string (p.X (0)) + "\" x2=\"" + std::to_string (p.X (1)) + "\" y1=\"" + std::to_string (p.Y (0)) + "\" y2=\"" + std::to_string (p.Y (0)) + "\" stroke=\"#ddd\"/>\n";
            std::vector<std::pair<double, double>> pts;
            for (int n = 0; n <= 400; ++n)
                pts.push_back ({ n / 400.0, naive (Method::skew, std::min (n / 400.0, 0.99999), i / 8.0, 0.5) });
            p.line (pts, kColours[3], 1.8);
            body += p.body;
        }
        writeSvg (dir + "/osc_morph_waves.svg", 760, 500, body);
        std::printf ("\nWrote %s/osc_morph_level.svg and %s/osc_morph_waves.svg\n", dir.c_str(), dir.c_str());
    }
    return 0;
}
