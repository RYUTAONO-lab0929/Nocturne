// Nocturne panel background (NOC-GUI-002, #51): the varnished walnut frame on
// four sides and the piano-black panel face inside it, with a restrained gloss,
// the frame's shadow on the face, the gold footer rule and the script logotype.
//
// Everything is drawn procedurally from the DesignSystem tokens (no photo
// assets). The walnut grain comes from a fixed-seed generator, so the same size
// always gives the same pixels, on every machine.
//
// The background is drawn once into an image per (logical size, physical pixel
// scale) and kept. draw() renders only when the size or the scale changed since
// the last call; otherwise it only blits the cached image. On a Retina display
// (scale 2) the cache holds 2 × the logical pixels, so the wood stays sharp.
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
        first only if `bounds`' size or the context's physical pixel scale differ
        from the cached ones; otherwise this is a single image blit. */
    void draw (juce::Graphics&, juce::Rectangle<int> bounds);

    /** The cached image for a logical width × height at `scale` physical pixels
        per logical pixel, rendered now if the cache holds another size or scale.
        Its size is round(width × scale) × round(height × scale). An empty size
        gives an invalid image. */
    const juce::Image& prepare (int width, int height, float scale);

    /** How many times the background has been rendered (not blitted). */
    int getRenderCount() const noexcept { return renderCount; }
    float getCachedScale() const noexcept { return cachedScale; }

    /** The scale draw() uses for a context's physical pixel scale: rounded to
        1/100 and limited to 0.25…8, so float jitter never forces a re-render. */
    static float quantiseScale (float physicalScale) noexcept;

    /** Paints the whole background for a logical width × height into `g`
        (whatever transform `g` has). Deterministic; no caching. */
    static void paint (juce::Graphics&, int width, int height, const Options&);

    /** A new software image of the background at `scale` (uncached). */
    static juce::Image renderImage (int width, int height, float scale, const Options&);

    /** The panel face: `bounds` inside the walnut frame. */
    static juce::Rectangle<int> faceArea (juce::Rectangle<int> bounds) noexcept
    {
        return bounds.reduced (metrics::frameThickness);
    }

private:
    Options options;
    juce::Image cache;
    int cachedWidth = 0, cachedHeight = 0;
    float cachedScale = 0.0f;
    int renderCount = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelRenderer)
};
} // namespace nocturne::gui
