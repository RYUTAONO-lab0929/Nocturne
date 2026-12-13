// Panel renderer tests (NOC-GUI-002, #51): the walnut frame and piano-black face
// follow the size and scale they are drawn at, rendering is deterministic (on
// this platform), the cache is blitted 1:1 also at fractional scales, and
// the editor renders the background once per size and scale and afterwards
// only blits it (no rendering in paint(), and no heap allocation beyond the one
// JUCE's software renderer makes for any image blit).
//
// The reference images (panel_renderer_1x.png / _2x.png) are checked in
// test_gui_editor.cpp with the other snapshots.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdlib>
#include <new>
#include <set>

#include "gui/DesignSystem.h"
#include "gui/NocturneEditor.h"
#include "gui/NocturnePanel.h"
#include "gui/PanelRenderer.h"
#include "gui/PanelSections.h"
#include "plugin/PluginProcessor.h"

using namespace nocturne;

//==============================================================================
// Heap allocation counter for the paint test: counts operator new calls made by
// the thread that armed it, while armed. Everything else just forwards to malloc.
namespace
{
thread_local bool allocCounterArmed = false;
thread_local long allocCount = 0;
} // namespace

void* operator new (std::size_t n)
{
    if (allocCounterArmed)
        ++allocCount;
    if (auto* p = std::malloc (n == 0 ? 1 : n))
        return p;
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n) { return ::operator new (n); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct AllocationProbe
{
    AllocationProbe()
    {
        allocCount = 0;
        allocCounterArmed = true;
    }
    ~AllocationProbe() { allocCounterArmed = false; }
    long count() const { return allocCount; }
};

gui::PanelRenderer::Options optionsFor (gui::NocturneLookAndFeel& lnf)
{
    return { lnf.scriptFont (gui::type::logoHeight) };
}

/** Renders `c` offscreen with the software renderer at `scale` physical pixels per logical pixel. */
juce::Image renderOffscreen (juce::Component& c, float scale = 1.0f)
{
    juce::Image img (juce::Image::ARGB, juce::roundToInt ((float) c.getWidth() * scale),
                     juce::roundToInt ((float) c.getHeight() * scale), true, juce::SoftwareImageType {});
    juce::Graphics g (img);
    g.addTransform (juce::AffineTransform::scale (scale));
    c.paintEntireComponent (g, false);
    return img;
}

/** As renderOffscreen, but through the platform's native graphics context
    (CoreGraphics on macOS), which resamples any blit that is not 1:1. */
juce::Image renderNative (juce::Component& c, float scale)
{
    juce::Image img (juce::Image::ARGB, juce::roundToInt ((float) c.getWidth() * scale),
                     juce::roundToInt ((float) c.getHeight() * scale), true, juce::NativeImageType {});
    {
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (scale));
        c.paintEntireComponent (g, false);
    }
    return img;
}

/** Walnut: a dark, warm brown (red > green >= blue, clearly not grey, not black). */
bool isWood (juce::Colour c)
{
    const int r = c.getRed(), gr = c.getGreen(), b = c.getBlue();
    return r > gr && gr >= b && r >= 0x20 && r <= 0xd0 && r - b >= 12;
}

/** Piano black: very dark and neutral. */
bool isNearBlack (juce::Colour c)
{
    const int r = c.getRed(), gr = c.getGreen(), b = c.getBlue();
    return std::max ({ r, gr, b }) <= 0x30 && std::abs (r - b) <= 6 && std::abs (r - gr) <= 6;
}

juce::Colour at (const juce::Image& img, float scale, float x, float y)
{
    return img.getPixelAt (juce::roundToInt (x * scale), juce::roundToInt (y * scale));
}

bool samePixels (const juce::Image& a, const juce::Image& b)
{
    if (a.getBounds() != b.getBounds())
        return false;
    const juce::Image::BitmapData da (a, juce::Image::BitmapData::readOnly);
    const juce::Image::BitmapData db (b, juce::Image::BitmapData::readOnly);
    for (int y = 0; y < a.getHeight(); ++y)
        for (int x = 0; x < a.getWidth(); ++x)
            if (da.getPixelColour (x, y) != db.getPixelColour (x, y))
                return false;
    return true;
}

void collectControls (juce::Component& root, std::vector<juce::Component*>& out)
{
    for (auto* child : root.getChildren())
    {
        out.push_back (child);
        if (dynamic_cast<juce::GroupComponent*> (child) != nullptr)
            collectControls (*child, out);
    }
}
} // namespace

TEST_CASE ("Panel frame and face follow the size and scale they are rendered at", "[gui][panel]")
{
    JuceSession s;
    gui::NocturneLookAndFeel lnf;
    gui::PanelRenderer renderer (optionsFor (lnf));
    const float t = (float) gui::metrics::frameThickness;

    struct Case
    {
        int w, h;
        float scale;
    };
    for (const auto& c : { Case { 1360, 1016, 1.0f }, Case { 900, 600, 1.0f }, Case { 700, 520, 2.0f },
                           Case { 1360, 1016, 1.5f }, Case { 2000, 1300, 1.0f } })
    {
        INFO ("size " << c.w << " x " << c.h << " at scale " << c.scale);
        const auto& img = renderer.prepare (c.w, c.h, c.scale);
        REQUIRE (img.isValid());
        CHECK (img.getWidth() == juce::roundToInt ((float) c.w * c.scale));
        CHECK (img.getHeight() == juce::roundToInt ((float) c.h * c.scale));
        CHECK (renderer.getCachedScale() == c.scale);

        const auto w = (float) c.w, h = (float) c.h;
        // Walnut in the middle of each of the four frame pieces…
        for (auto p : { juce::Point<float> (t * 0.5f, h * 0.5f), juce::Point<float> (w - t * 0.5f, h * 0.37f),
                        juce::Point<float> (w * 0.5f, t * 0.5f), juce::Point<float> (w * 0.63f, h - t * 0.5f),
                        juce::Point<float> (t * 0.5f, t * 0.5f), juce::Point<float> (w - t * 0.5f, h - t * 0.5f) })
        {
            const auto px = at (img, c.scale, p.x, p.y);
            INFO ("frame sample at " << p.toString() << " = " << px.toDisplayString (true));
            CHECK (isWood (px));
        }
        // …and piano black on the face, also just inside the frame's shadow.
        const float in = t + gui::metrics::faceShadowDepth + 2.0f;
        for (auto p : { juce::Point<float> (w * 0.5f, h * 0.5f), juce::Point<float> (in, h * 0.5f),
                        juce::Point<float> (w - in, h * 0.5f), juce::Point<float> (w * 0.3f, in),
                        juce::Point<float> (w * 0.2f, h - in) })
        {
            const auto px = at (img, c.scale, p.x, p.y);
            INFO ("face sample at " << p.toString() << " = " << px.toDisplayString (true));
            CHECK (isNearBlack (px));
        }
        // The frame ends where faceArea says the face begins.
        CHECK (gui::PanelRenderer::faceArea ({ c.w, c.h }) == juce::Rectangle<int> (c.w, c.h).reduced ((int) t));
        CHECK (isWood (at (img, c.scale, t - 1.5f, h * 0.5f)));
        CHECK_FALSE (isWood (at (img, c.scale, t + 1.5f, h * 0.5f)));
    }
}

TEST_CASE ("Walnut grain is procedural, not a flat fill", "[gui][panel]")
{
    JuceSession s;
    gui::NocturneLookAndFeel lnf;
    const auto img = gui::PanelRenderer::renderImage (1360, 1016, 1.0f, optionsFor (lnf));
    // Along the middle of the top rail, the brightness varies with the grain.
    double sum = 0.0, sumSq = 0.0;
    std::set<int> levels;
    const int y = gui::metrics::frameThickness / 2;
    const int x0 = gui::metrics::frameThickness, x1 = 1360 - gui::metrics::frameThickness;
    for (int x = x0; x < x1; ++x)
    {
        const auto v = (double) img.getPixelAt (x, y).getRed();
        sum += v;
        sumSq += v * v;
        levels.insert ((int) v);
    }
    const double n = x1 - x0, mean = sum / n, sd = std::sqrt (sumSq / n - mean * mean);
    INFO ("top rail red channel: mean " << mean << ", sd " << sd << ", " << levels.size() << " levels");
    CHECK (sd > 3.0);
    CHECK (levels.size() > 15);
}

TEST_CASE ("Panel rendering is deterministic", "[gui][panel]")
{
    JuceSession s;
    gui::NocturneLookAndFeel lnf;
    const auto opts = optionsFor (lnf);
    for (float scale : { 1.0f, 2.0f })
    {
        INFO ("scale " << scale);
        const auto a = gui::PanelRenderer::renderImage (640, 400, scale, opts);
        const auto b = gui::PanelRenderer::renderImage (640, 400, scale, opts);
        CHECK (samePixels (a, b));

        // The cache (native image type) holds exactly the software-rendered pixels,
        // also from a second, independent renderer.
        gui::PanelRenderer r1 (opts), r2 (opts);
        CHECK (samePixels (r1.prepare (640, 400, scale).convertedToFormat (juce::Image::ARGB), a));
        CHECK (samePixels (r2.prepare (640, 400, scale).convertedToFormat (juce::Image::ARGB), a));
    }
}

TEST_CASE ("Editor renders the panel once per size and scale and reuses it on repaint", "[gui][panel]")
{
    JuceSession s;
    NocturneProcessor p;
    gui::NocturnePanel editor (p, p.getState(), gui::kPanelSections, false);
    auto& panel = editor.getPanelRenderer();
    CHECK (editor.getWidth() == 1360);
    CHECK (editor.getHeight() == 1016);
    CHECK (editor.isOpaque());

    CHECK (panel.getRenderCount() == 0); // nothing is rendered before the first paint
    const auto first = renderOffscreen (editor);
    CHECK (panel.getRenderCount() == 1);
    CHECK (panel.getCachedScale() == 1.0f);
    for (int i = 0; i < 3; ++i) // repaints blit the cache
        CHECK (samePixels (renderOffscreen (editor), first));
    CHECK (panel.getRenderCount() == 1);

    // Changing only the height, or only the width, re-renders too, and the frame follows.
    editor.setSize (1360, 1080);
    const auto taller = renderOffscreen (editor);
    CHECK (panel.getRenderCount() == 2);
    CHECK (panel.prepare (1360, 1080, 1.0f).getHeight() == 1080);
    CHECK (panel.getRenderCount() == 2);
    CHECK (isWood (taller.getPixelAt (680, 1080 - gui::metrics::frameThickness / 2)));   // bottom rail moved down
    CHECK_FALSE (isWood (taller.getPixelAt (680, 1016 - gui::metrics::frameThickness / 2)));
    editor.setSize (1420, 1080);
    const auto wider = renderOffscreen (editor);
    CHECK (panel.getRenderCount() == 3);
    CHECK (isWood (wider.getPixelAt (1420 - gui::metrics::frameThickness / 2, 540)));     // right cheek moved right
    CHECK_FALSE (isWood (wider.getPixelAt (1360 - gui::metrics::frameThickness / 2, 540)));

    // A resize re-renders once, at the new size; a later repaint does not.
    editor.setSize (1500, 1100);
    const auto resized = renderOffscreen (editor);
    CHECK (panel.getRenderCount() == 4);
    renderOffscreen (editor);
    CHECK (panel.getRenderCount() == 4);
    CHECK (isWood (resized.getPixelAt (1500 - gui::metrics::frameThickness / 2, 550)));
    CHECK (isWood (resized.getPixelAt (750, 1100 - gui::metrics::frameThickness / 2)));

    // A scale change (a Retina display) re-renders at the physical resolution.
    const auto retina = renderOffscreen (editor, 2.0f);
    CHECK (panel.getRenderCount() == 5);
    CHECK (panel.getCachedScale() == 2.0f);
    CHECK (panel.prepare (1500, 1100, 2.0f).getWidth() == 3000);
    CHECK (panel.getRenderCount() == 5);
    renderOffscreen (editor, 2.0f);
    CHECK (panel.getRenderCount() == 5);
    // At 2x the frame is still frameThickness logical pixels: 2 × as many physical ones.
    CHECK (isWood (retina.getPixelAt (2 * gui::metrics::frameThickness - 3, 1100)));
    CHECK_FALSE (isWood (retina.getPixelAt (2 * gui::metrics::frameThickness + 3, 1100)));

    // A scale change too small to change the physical pixel size does not re-render…
    renderOffscreen (editor, 2.0001f); // 3000.15 x 2200.11 -> 3000 x 2200
    CHECK (panel.getRenderCount() == 5);
    // …one that does, does.
    renderOffscreen (editor, 2.004f); // 3006 x 2204
    CHECK (panel.getRenderCount() == 6);
    renderOffscreen (editor, 1.0f);
    CHECK (panel.getRenderCount() == 7);
}

TEST_CASE ("At fractional scales the cache is the exact physical size and is blitted 1:1", "[gui][panel]")
{
    // Through the software renderer and through the native context (CoreGraphics
    // on macOS). The software renderer treats a transform within 0.2 % of a pure
    // translation as one, so only the native context catches a blit that is a
    // hair off 1:1 (e.g. one stretched to the bounds: 1813 px into 1812.88).
    JuceSession s;
    NocturneProcessor p;
    gui::NocturnePanel editor (p, p.getState(), gui::kPanelSections, false);
    auto& panel = editor.getPanelRenderer();
    for (bool native : { false, true })
    for (float scale : { 1.1f, 1.25f, 1.333f, 1.5f, 1.75f })
    {
        INFO ("scale " << scale << (native ? ", native context" : ", software context"));
        const auto shot = native ? renderNative (editor, scale) : renderOffscreen (editor, scale);
        // Read before prepare(): the paint above must have cached exactly this
        // physical size, so prepare() reuses it (#207 review: the count used to be
        // read after prepare(), which made the check below vacuous).
        const auto renders = panel.getRenderCount();
        const auto& cached = panel.prepare (1360, 1016, scale);
        CHECK (cached.getWidth() == juce::roundToInt (1360.0f * scale));
        CHECK (cached.getHeight() == juce::roundToInt (1016.0f * scale));
        CHECK (cached.getBounds() == shot.getBounds());
        // Wherever no child draws (the frame, all four sides), the editor's pixels are
        // the cached pixels unchanged: any resampling would blend neighbouring grain.
        const int t = (int) std::floor ((float) gui::metrics::frameThickness * scale) - 1;
        // Only device pixels the editor covers fully: at 1.333 its right edge is at
        // 1812.88, so column 1812 is drawn with 88 % coverage by design.
        const int fullW = (int) std::floor (1360.0f * scale), fullH = (int) std::floor (1016.0f * scale);
        int compared = 0, equal = 0;
        for (int x = 0; x < fullW; x += 3)
            for (int y : { 1, t / 2, t - 1, fullH - 2, fullH - t / 2 })
            {
                ++compared;
                equal += cached.getPixelAt (x, y) == shot.getPixelAt (x, y) ? 1 : 0;
            }
        for (int y = 0; y < fullH; y += 3)
            for (int x : { 1, t / 2, fullW - 2, fullW - t / 2 })
            {
                ++compared;
                equal += cached.getPixelAt (x, y) == shot.getPixelAt (x, y) ? 1 : 0;
            }
        CHECK (equal == compared);
        CHECK (panel.getRenderCount() == renders);
    }
}

TEST_CASE ("A scale change that moves the physical width by one pixel re-renders", "[gui][panel]")
{
    // #207 review: the cache is keyed on the rounded physical size, so a scale
    // change of +-1 device pixel in width (height unchanged) must re-render, and
    // the new cache must be exactly that size.
    JuceSession s;
    gui::NocturneLookAndFeel lnf;
    gui::PanelRenderer renderer (optionsFor (lnf));
    constexpr int w = 1360, h = 1016;
    REQUIRE (renderer.prepare (w, h, 1.0f).getWidth() == w);
    REQUIRE (renderer.getRenderCount() == 1);

    struct Step
    {
        float scale;
        int width;
    };
    // 1360 * 1.00044 = 1360.6 -> 1361 (1016 * 1.00044 = 1016.45 -> 1016);
    // 1360 * 0.99956 = 1359.4 -> 1359 (1016 * 0.99956 = 1015.55 -> 1016).
    int expectedRenders = 1;
    for (const auto& step : { Step { 1.00044f, w + 1 }, Step { 1.0f, w }, Step { 0.99956f, w - 1 }, Step { 1.0f, w } })
    {
        INFO ("scale " << step.scale);
        const auto& img = renderer.prepare (w, h, step.scale);
        ++expectedRenders;
        CHECK (img.getWidth() == step.width);
        CHECK (img.getHeight() == h);
        CHECK (renderer.getRenderCount() == expectedRenders);
        // A repeat at the same scale is a blit, not a render.
        renderer.prepare (w, h, step.scale);
        CHECK (renderer.getRenderCount() == expectedRenders);
    }

    // The same through the editor's paint(): one device pixel wider re-renders.
    NocturneProcessor p;
    gui::NocturnePanel editor (p, p.getState(), gui::kPanelSections, false);
    auto& panel = editor.getPanelRenderer();
    renderOffscreen (editor, 1.0f);
    const auto before = panel.getRenderCount();
    const auto wider = renderOffscreen (editor, 1.00044f);
    CHECK (wider.getWidth() == w + 1);
    CHECK (panel.getRenderCount() == before + 1);
    CHECK (panel.prepare (w, h, 1.00044f).getWidth() == w + 1);
    CHECK (panel.getRenderCount() == before + 1);
}

TEST_CASE ("The cache is held in the platform's native image type", "[gui][panel]")
{
    JuceSession s;
    gui::NocturneLookAndFeel lnf;
    gui::PanelRenderer renderer (optionsFor (lnf));
    const auto& img = renderer.prepare (400, 300, 2.0f);
    REQUIRE (img.isValid());
    const auto type = img.getPixelData()->createType();
    const auto native = juce::NativeImageType().create (juce::Image::ARGB, 1, 1, false)->createType();
    const auto software = juce::SoftwareImageType().create (juce::Image::ARGB, 1, 1, false)->createType();
    INFO ("native image type id " << native->getTypeID() << ", software " << software->getTypeID() << ", cache "
                                  << type->getTypeID());
    if (native->getTypeID() == software->getTypeID())
        WARN ("the native image type is the software type on this platform; nothing to convert");
    CHECK (type->getTypeID() == native->getTypeID());
}

TEST_CASE ("Editor paint() neither renders nor allocates once the panel is cached", "[gui][panel]")
{
    JuceSession s;
    NocturneProcessor p;
    gui::NocturnePanel editor (p, p.getState(), gui::kPanelSections, false);
    for (float scale : { 1.0f, 2.0f })
    {
        INFO ("scale " << scale);
        renderOffscreen (editor, scale); // warms the cache for this scale
        const auto renders = editor.getPanelRenderer().getRenderCount();

        juce::Image target (juce::Image::ARGB, juce::roundToInt (1360 * scale), juce::roundToInt (1016 * scale), true,
                            juce::SoftwareImageType {});
        juce::Graphics g (target);
        g.addTransform (juce::AffineTransform::scale (scale));
        // JUCE's software renderer itself allocates one clip-region object per image
        // blit, so the floor is what one plain drawImage of a same-sized image costs.
        // paint() may cost no more than that: any rendering (image, paths, gradients)
        // or a per-paint copy of the image would allocate far more.
        const juce::Image other (juce::Image::ARGB, target.getWidth(), target.getHeight(), true,
                                 juce::SoftwareImageType {});
        long blitFloor = -1, allocations = -1;
        {
            AllocationProbe probe;
            g.drawImageTransformed (other, juce::AffineTransform::scale (1.0f / scale));
            blitFloor = probe.count();
        }
        {
            AllocationProbe probe;
            editor.paint (g);
            allocations = probe.count();
        }
        INFO ("one image blit allocates " << blitFloor << " time(s); paint() allocated " << allocations);
        CHECK (blitFloor <= 1);
        CHECK (allocations <= blitFloor);
        CHECK (editor.getPanelRenderer().getRenderCount() == renders);
        // …and it really drew the background.
        CHECK (isWood (at (target, scale, 5.0f, 500.0f)));
        CHECK (isNearBlack (at (target, scale, 680.0f, (float) gui::metrics::frameThickness + 8.0f)));
    }
}

TEST_CASE ("Sections and the footer read-out sit on the face, clear of the walnut frame", "[gui][panel]")
{
    JuceSession s;
    NocturneProcessor p;
    for (bool showUnlisted : { false, true })
    {
        gui::NocturnePanel editor (p, p.getState(), gui::kPanelSections, showUnlisted);
        const auto face = gui::PanelRenderer::faceArea (editor.getLocalBounds());
        std::vector<juce::Component*> parts;
        collectControls (editor, parts);
        REQUIRE (parts.size() > 10);
        for (auto* c : parts)
        {
            const auto r = editor.getLocalArea (c->getParentComponent(), c->getBounds());
            INFO ("component '" << c->getComponentID() << "' " << c->getName() << " at " << r.toString());
            CHECK (face.contains (r));
        }
        CHECK (face.contains (editor.getReadout().getBounds()));
    }
}
