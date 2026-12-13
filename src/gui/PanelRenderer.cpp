#include "PanelRenderer.h"

#include <cmath>
#include <cstdint>

namespace nocturne::gui
{
namespace
{
/** xorshift32: a fixed, platform-independent sequence (juce::Random's algorithm
    is not part of its contract, so the grain does not depend on it). */
struct GrainRandom
{
    std::uint32_t state;

    float next01() noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) (state >> 8) * (1.0f / 16777216.0f);
    }

    float range (float lo, float hi) noexcept { return lo + (hi - lo) * next01(); }
};

/** One walnut piece. In its local coordinates the grain runs along x (0…length)
    and y crosses the piece (0…width); `toPanel` maps local to panel coordinates.
    `outerAtZero`: the outside edge of the frame is at local y = 0 (else y = width). */
void drawWalnutPiece (juce::Graphics& g, juce::Rectangle<int> piece, const juce::AffineTransform& toPanel,
                      float length, float width, bool outerAtZero, std::uint32_t seed)
{
    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (piece);
    g.addTransform (toPanel);

    const float outerY = outerAtZero ? 0.0f : width;
    const float innerY = outerAtZero ? width : 0.0f;

    // Base: the rounded, varnished outer edge catches the light, the inner lip falls into shadow.
    {
        juce::ColourGradient base (palette::walnut.interpolatedWith (palette::walnutHighlight, 0.55f), 0.0f, outerY,
                                   palette::walnut.interpolatedWith (palette::walnutDark, 0.55f), 0.0f, innerY, false);
        base.addColour (0.45, palette::walnut);
        g.setGradientFill (base);
        g.fillRect (juce::Rectangle<float> (0.0f, 0.0f, length, width));
    }

    GrainRandom rng { seed };
    // The "figure": a slow common wave all grain lines follow, so they flow together.
    const float p1 = rng.range (0.0f, 6.283f), p2 = rng.range (0.0f, 6.283f), p3 = rng.range (0.0f, 6.283f);
    const auto figure = [=] (float u)
    {
        return 1.6f * std::sin (u * 0.013f + p1) + 0.7f * std::sin (u * 0.041f + p2) + 0.25f * std::sin (u * 0.17f + p3);
    };

    // Grain lines: mostly dark late wood, some lighter early wood.
    const int lines = juce::jmax (4, (int) std::lround (width / 1.1f)) + 2;
    const float pitch = (width + 2.0f) / (float) lines;
    constexpr float step = 5.0f;
    for (int i = 0; i < lines; ++i)
    {
        const float v0 = -1.0f + ((float) i + 0.5f) * pitch + rng.range (-0.3f, 0.3f);
        const float k = rng.range (0.5f, 1.3f);
        const float f = rng.range (0.02f, 0.09f), ph = rng.range (0.0f, 6.283f), a = rng.range (0.1f, 0.45f);
        const bool light = rng.next01() < 0.3f;
        const float alpha = light ? rng.range (0.12f, 0.28f) : rng.range (0.25f, 0.6f);
        const float thickness = light ? rng.range (0.3f, 0.6f) : rng.range (0.35f, 0.95f);

        juce::Path line;
        for (float u = -step; u <= length + step; u += step)
        {
            const float v = v0 + k * figure (u) * 0.35f + a * std::sin (u * f + ph);
            if (u < 0.0f)
                line.startNewSubPath (u, v);
            else
                line.lineTo (u, v);
        }
        g.setColour ((light ? palette::walnutHighlight : palette::walnutDark).withAlpha (alpha));
        g.strokePath (line, juce::PathStrokeType (thickness));
    }

    // Pores: short dark dashes along the grain.
    const int pores = (int) (length * width / 45.0f);
    for (int i = 0; i < pores; ++i)
    {
        const float u = rng.range (0.0f, length), v = rng.range (0.0f, width) + figure (u) * 0.35f;
        const float len = rng.range (1.5f, 4.0f), h = rng.range (0.3f, 0.55f);
        g.setColour (palette::walnutDark.withAlpha (rng.range (0.2f, 0.45f)));
        g.fillEllipse (u, v - h * 0.5f, len, h);
    }

    // Varnish: a sheen on the outer half and a thin specular line near the edge.
    {
        juce::ColourGradient sheen (juce::Colours::white.withAlpha (0.16f), 0.0f, outerY,
                                    juce::Colours::white.withAlpha (0.0f), 0.0f, outerY + (innerY - outerY) * 0.45f, false);
        g.setGradientFill (sheen);
        g.fillRect (juce::Rectangle<float> (0.0f, 0.0f, length, width));
        const float specular = outerAtZero ? 1.6f : width - 1.6f;
        g.setColour (juce::Colours::white.withAlpha (0.16f));
        g.fillRect (juce::Rectangle<float> (0.0f, specular - 0.4f, length, 0.8f));
    }

    // Edges: a dark outline outside, and the dark lip where the wood meets the face.
    g.setColour (palette::walnutDark.withAlpha (0.9f));
    g.fillRect (juce::Rectangle<float> (0.0f, outerAtZero ? 0.0f : width - 0.75f, length, 0.75f));
    g.setColour (palette::walnutDark);
    g.fillRect (juce::Rectangle<float> (0.0f, outerAtZero ? width - 1.0f : 0.0f, length, 1.0f));
}

void drawFrame (juce::Graphics& g, int w, int h)
{
    const int t = metrics::frameThickness;
    const auto ft = (float) t;
    // Rails (grain along x) first; the cheeks run the full height over their ends, like the concept's.
    drawWalnutPiece (g, { 0, 0, w, t }, {}, (float) w, ft, true, 0x5eed0001u);
    drawWalnutPiece (g, { 0, h - t, w, t }, juce::AffineTransform::translation (0.0f, (float) (h - t)), (float) w, ft,
                     false, 0x5eed0002u);
    // Cheeks (grain along y): local (u, v) -> panel (x0 + v, u).
    const auto cheek = [] (float x0) { return juce::AffineTransform (0.0f, 1.0f, x0, 1.0f, 0.0f, 0.0f); };
    drawWalnutPiece (g, { 0, 0, t, h }, cheek (0.0f), (float) h, ft, true, 0x5eed0003u);
    drawWalnutPiece (g, { w - t, 0, t, h }, cheek ((float) (w - t)), (float) h, ft, false, 0x5eed0004u);
}

void drawFace (juce::Graphics& g, juce::Rectangle<float> f)
{
    g.setColour (palette::pianoBlack);
    g.fillRect (f);

    const auto white = juce::Colours::white;
    const float a = metrics::faceGlossAlpha;

    // Lacquer: a soft sheen from the top edge…
    g.setGradientFill (juce::ColourGradient (white.withAlpha (a * 0.5f), 0.0f, f.getY(), white.withAlpha (0.0f), 0.0f,
                                             f.getY() + f.getHeight() * 0.45f, false));
    g.fillRect (f);

    // …and one broad diagonal reflection, as in the concept.
    {
        const juce::Point<float> p0 (f.getX() + f.getWidth() * 0.46f, f.getY());
        const juce::Point<float> p1 = p0 + juce::Point<float> (f.getWidth() * 0.30f, f.getWidth() * 0.10f);
        juce::ColourGradient band (white.withAlpha (0.0f), p0, white.withAlpha (0.0f), p1, false);
        band.addColour (0.30, white.withAlpha (a * 0.3f));
        band.addColour (0.50, white.withAlpha (a));
        band.addColour (0.70, white.withAlpha (a * 0.3f));
        g.setGradientFill (band);
        g.fillRect (f);
    }

    // The frame's shadow on the face, deepest under the top rail.
    const float d = metrics::faceShadowDepth;
    const auto black = juce::Colours::black;
    const auto shade = [&] (juce::Rectangle<float> r, juce::Point<float> from, juce::Point<float> to, float alpha)
    {
        g.setGradientFill (juce::ColourGradient (black.withAlpha (alpha), from, black.withAlpha (0.0f), to, false));
        g.fillRect (r);
    };
    shade (f.withHeight (d), f.getTopLeft(), f.getTopLeft().translated (0.0f, d), 0.65f);
    shade (f.withTrimmedTop (f.getHeight() - d), f.getBottomLeft(), f.getBottomLeft().translated (0.0f, -d), 0.35f);
    shade (f.withWidth (d), f.getTopLeft(), f.getTopLeft().translated (d, 0.0f), 0.45f);
    shade (f.withTrimmedLeft (f.getWidth() - d), f.getTopRight(), f.getTopRight().translated (-d, 0.0f), 0.45f);
}
} // namespace

PanelRenderer::PanelRenderer (Options o) : options (std::move (o)) {}

float PanelRenderer::sanitiseScale (float physicalScale) noexcept
{
    if (! std::isfinite (physicalScale))
        return 1.0f;
    return juce::jlimit (0.25f, maxRenderScale, physicalScale);
}

void PanelRenderer::paint (juce::Graphics& g, int width, int height, const Options& opts)
{
    if (width <= 0 || height <= 0)
        return;

    drawFace (g, faceArea ({ width, height }).toFloat());
    drawFrame (g, width, height);

    // Footer: the gold rule (the panel's section divider above the performance strip) and the logotype.
    const int footerTop = height - opts.footerHeight;
    g.setColour (palette::brassGold.withAlpha (0.6f));
    g.drawHorizontalLine (footerTop + metrics::footerDividerInset, (float) metrics::panelMargin,
                          (float) (width - metrics::panelMargin));

    g.setColour (palette::brassGold);
    g.setFont (opts.logoFont);
    g.drawText (opts.logoText, logoArea (width, height, opts), juce::Justification::centredRight, false);
}

juce::Rectangle<int> PanelRenderer::logoArea (int width, int height, const Options& opts)
{
    // In the footer's control band, at the right, level with the footer knobs and
    // switches (the concept's logotype sits level with its PRESET switch).
    const int top = height - opts.footerHeight + metrics::footerDividerInset + metrics::footerGroupInset
                    + metrics::footerTitleBand;
    const int bottom = juce::jmin (top + metrics::cellHeight - metrics::labelHeight, height - metrics::frameThickness);
    const int textWidth = (int) std::ceil (juce::GlyphArrangement::getStringWidth (opts.logoFont, opts.logoText)) + 4;
    const int right = width - metrics::panelMargin;
    return juce::Rectangle<int>::leftTopRightBottom (juce::jmax (metrics::panelMargin, right - textWidth), top, right,
                                                     juce::jmax (top, bottom));
}

juce::Image PanelRenderer::renderImage (int width, int height, float scale, const Options& opts)
{
    const auto pixels = physicalSize (width, height, scale);
    const int iw = pixels.getWidth(), ih = pixels.getHeight();
    if (width <= 0 || height <= 0 || iw <= 0 || ih <= 0)
        return {};
    juce::Image img (juce::Image::ARGB, iw, ih, true, juce::SoftwareImageType {});
    juce::Graphics g (img);
    g.addTransform (juce::AffineTransform::scale ((float) iw / (float) width, (float) ih / (float) height));
    paint (g, width, height, opts);
    return img;
}

const juce::Image& PanelRenderer::prepare (int width, int height, float scale)
{
    JUCE_ASSERT_MESSAGE_THREAD
    const auto pixels = physicalSize (width, height, scale);
    if (cache.isValid() && width == cachedWidth && height == cachedHeight && pixels == cachedPixels)
        return cache;

    cachedWidth = width;
    cachedHeight = height;
    cachedPixels = pixels;
    cachedScale = scale;
    // Rendered by the software renderer (the same pixels whatever the host's
    // graphics back end), then
    // moved to the platform's native image type so the host blits it cheaply.
    auto img = renderImage (width, height, scale, options);
    cache = img.isValid() ? juce::NativeImageType().convert (img) : juce::Image();
    if (cache.isValid())
        ++renderCount;
    return cache;
}

void PanelRenderer::draw (juce::Graphics& g, juce::Rectangle<int> bounds)
{
    JUCE_ASSERT_MESSAGE_THREAD
    const auto scale = sanitiseScale (g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto& img = prepare (bounds.getWidth(), bounds.getHeight(), scale);
    if (! img.isValid())
        return;
    // The inverse of the cache's scale: one image pixel per device pixel (up to
    // maxRenderScale; beyond it the image is enlarged). The image is the rounded
    // physical size, so it covers the component's pixels exactly.
    g.drawImageTransformed (img, juce::AffineTransform::scale (1.0f / scale)
                                     .translated ((float) bounds.getX(), (float) bounds.getY()));
}
} // namespace nocturne::gui
