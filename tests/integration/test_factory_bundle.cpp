// The factory presets ship in every built bundle (NOC-PRESET-001, #60).
//
// CMakeLists.txt copies assets/presets/<Bank>/*.nocturnepreset into each bundle's
// Contents/Resources/Presets/<Bank>/, the factory root PresetManager reads in a real
// plug-in (#55). This test checks the VST3, AU and Standalone bundles of this build
// (NOCTURNE_BUNDLE_DIRS; the test target depends on them, so they are current): the
// same files, byte for byte, nothing missing and nothing extra, and a real processor
// whose factory root is a bundle's folder lists and loads them. The user root is a
// temporary folder; the real user folder is never touched.
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "plugin/PluginProcessor.h"
#include "state/PresetLibrary.h"
#include "state/StateFormat.h"

#ifndef NOCTURNE_BUNDLE_DIRS
#error "NOCTURNE_BUNDLE_DIRS must list the built bundles"
#endif

namespace fs = std::filesystem;
using namespace nocturne;

namespace
{
std::map<std::string, std::string> presetFiles (const fs::path& root)
{
    std::map<std::string, std::string> out; // relative path -> contents
    std::error_code ec;
    if (! fs::is_directory (root, ec))
        return out;
    for (const auto& e : fs::recursive_directory_iterator (root, ec))
        if (e.is_regular_file() && e.path().extension() == state::kPresetExtension)
        {
            std::ifstream in (e.path(), std::ios::binary);
            std::ostringstream s;
            s << in.rdbuf();
            out[fs::relative (e.path(), root).generic_string()] = s.str();
        }
    return out;
}

std::vector<fs::path> bundles()
{
    std::vector<fs::path> out;
    std::stringstream s (NOCTURNE_BUNDLE_DIRS);
    for (std::string item; std::getline (s, item, '|');)
        out.emplace_back (item);
    return out;
}
} // namespace

TEST_CASE ("Every bundle ships exactly the factory presets", "[plugin][presets][factory]")
{
    const auto source = presetFiles (fs::path (NOCTURNE_SOURCE_DIR) / "assets" / "presets");
    REQUIRE (source.size() >= 100);
    const auto list = bundles();
    REQUIRE (list.size() == 3);
    for (const auto& bundle : list)
    {
        INFO (bundle.string());
        REQUIRE (fs::is_directory (bundle));
        const auto shipped = presetFiles (bundle / "Contents" / "Resources" / "Presets");
        CHECK (shipped.size() == source.size());
        for (const auto& [rel, text] : source)
        {
            INFO (rel);
            const auto it = shipped.find (rel);
            REQUIRE (it != shipped.end());
            CHECK (it->second == text);
        }
        for (const auto& [rel, text] : shipped)
        {
            INFO ("extra file in the bundle: " << rel);
            CHECK (source.count (rel) == 1);
        }
    }
}

TEST_CASE ("A processor reading a bundle's factory folder lists and loads the factory presets", "[plugin][presets][factory]")
{
    const juce::ScopedJuceInitialiser_GUI init;
    const auto user = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("nocturne-factory-test", "", false);
    user.createDirectory();
    {
        NocturneProcessor p;
        p.prepareToPlay (48000.0, 256);
        const auto factory = juce::File (juce::String (bundles().front().string())).getChildFile ("Contents/Resources/Presets");
        p.getPresetManager().setRoots (factory, user);
        p.getPresetManager().rescan();
        auto& lib = p.getPresetManager().getLibrary();
        CHECK (lib.issues().empty());
        int factoryPresets = 0;
        for (const auto& b : lib.banks())
            if (! b.isUser())
                factoryPresets += (int) b.presets.size();
        CHECK (factoryPresets >= 100);
        const auto r = p.getPresetManager().loadFlatIndex (0);
        CHECK (r.ok);
        const auto st = p.getPresetManager().getStatus();
        CHECK (st.hasPreset);
        CHECK (st.bankName.startsWith ("Factory/"));
        CHECK (st.fileKey.startsWith ("factory:"));
        p.releaseResources();
    }
    user.deleteRecursively();
}
