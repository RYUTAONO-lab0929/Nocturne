// Nocturne panel background (NOC-GUI-002, #51): the varnished walnut frame on
// four sides and the piano-black panel face inside it, with a restrained gloss,
// the frame's shadow on the face, the gold footer rule and the script logotype.
//
// Everything is drawn procedurally from the DesignSystem tokens (no photo
// assets). The walnut grain comes from a fixed-seed generator, so the same size
// always gives the same pixels on a given platform (std::sin and the float path
// rasteriser may differ in the last bit between libm / CPU implementations).
//
// The background is drawn once into an image of exactly the physical pixel size
// the component covers, round(w × scale) × round(h × scale), and kept. draw()
// renders only when the logical size or that physical pixel size changed since
// the last call; otherwise it only blits the cached image with the inverse of
// the context's scale, so each image pixel lands on one device pixel (no
// resampling, also at fractional scales such as 1.1 or 1.333), provided the
// component's origin is on a whole device pixel. On a Retina display (scale 2)
// the cache holds 2 × the logical pixels, so the wood stays sharp.
//
// Message thread only (asserted).
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "DesignSystem.h"

namespace nocturne::gui
{
class PanelRenderer final
{
public:
    struct Options
    {
        juce::Font logoFont { juce::FontOptions {} }; // the script face at type::logoHeight
        juce::String logoText { "Nocturne" };
        int footerHeight = metrics::footerHeight;     // the footer band holds the rule and the logotype
    };

    explicit PanelRenderer (Options);

    /** Fills `bounds` (logical pixels) with the background. Renders the cache
        first only if `bounds`' size or the physical pixel size it covers at the
        context's scale differ from the cached ones; otherwise this is a single
        1:1 image blit. */
    void draw (juce::Graphics&, juce::Rectangle<int> bounds);

    /** The cached image for a logical width × height at `scale` physical pixels
        per logical pixel. Its size is round(width × scale) × round(height × scale);
        it is rendered now only if the cache holds another logical size or another
        such pixel size (a scale change too small to change the pixel size reuses
        it). An empty size gives an invalid image. */
    const juce::Image& prepare (int width, int height, float scale);

    /** How many times the background has been rendered (not blitted). */
    int getRenderCount() const noexcept { return renderCount; }
    /** The scale the cached image was rendered at. */
    float getCachedScale() const noexcept { return cachedScale; }

    /** The largest physical scale the cache is rendered at (#56 review): at
        200 % on a 2x display the cache is 5440 x 4064 px, 88 MB. Beyond it the
        4x image is enlarged on the blit rather than rendered larger. */
    static constexpr float maxRenderScale = 4.0f;

    /** The scale draw() uses for a context's physical pixel scale: limited to
        0.25…maxRenderScale (1 for a non-finite value). */
    static float sanitiseScale (float physicalScale) noexcept;

    /** The physical pixel size of a logical width × height at `scale`. */
    static juce::Rectangle<int> physicalSize (int width, int height, float scale) noexcept
    {
        return { juce::roundToInt ((float) width * scale), juce::roundToInt ((float) height * scale) };
    }

    /** Paints the whole background for a logical width × height into `g`
        (whatever transform `g` has). Deterministic; no caching. */
    static void paint (juce::Graphics&, int width, int height, const Options&);

    /** A new software image of the background at `scale` (uncached). */
    static juce::Image renderImage (int width, int height, float scale, const Options&);

    /** Where the logotype is drawn (logical pixels): right-aligned in the footer's
        control band, just wide enough for the text. */
    static juce::Rectangle<int> logoArea (int width, int height, const Options&);

    /** The panel face: `bounds` inside the walnut frame. */
    static juce::Rectangle<int> faceArea (juce::Rectangle<int> bounds) noexcept
    {
        return bounds.reduced (metrics::frameThickness);
    }

private:
    Options options;
    juce::Image cache;
    int cachedWidth = 0, cachedHeight = 0;       // logical
    juce::Rectangle<int> cachedPixels;            // physical
    float cachedScale = 0.0f;
    int renderCount = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelRenderer)
};
} // namespace nocturne::gui
