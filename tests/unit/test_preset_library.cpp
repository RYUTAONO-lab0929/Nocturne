// Tests for the preset library (NOC-GUI-006, #55): scanning, banks, bad files,
// prev / next, save / load, rename and delete. Every test works in its own
// temporary folder; none touches the real user preset folder.
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <cmath>
#include <limits>
#include <random>
#include <string>

#include "state/PresetLibrary.h"

using namespace nocturne;
using namespace nocturne::state;
namespace fs = std::filesystem;

namespace
{
/** A fresh folder under the system temp folder, removed again at the end. */
struct TempDir
{
    fs::path path;
    TempDir()
    {
        static std::atomic<int> counter { 0 };
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / ("nocturne-presets-" + std::to_string (stamp) + "-" + std::to_string (counter++));
        fs::create_directories (path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all (path, ec);
    }
};

void writeFile (const fs::path& p, const std::string& text)
{
    fs::create_directories (p.parent_path());
    std::ofstream out (p, std::ios::binary);
    out << text;
}

std::string readFile (const fs::path& p)
{
    std::ifstream in (p, std::ios::binary);
    return { std::istreambuf_iterator<char> (in), std::istreambuf_iterator<char>() };
}

std::string preset (const std::string& name, float cutoff = 100.0f)
{
    auto v = defaults();
    v[*indexOf (pid::lpfCutoff)] = cutoff;
    return writePresetText (v, name);
}

std::string ext (const std::string& stem) { return stem + std::string (kPresetExtension); }

std::vector<std::string> bankNames (const PresetLibrary& lib)
{
    std::vector<std::string> names;
    for (const auto& b : lib.banks())
        names.push_back (b.name);
    return names;
}

std::vector<std::string> presetNames (const PresetBank& b)
{
    std::vector<std::string> names;
    for (const auto& p : b.presets)
        names.push_back (p.name);
    return names;
}

bool hasIssue (const PresetLibrary& lib, const std::string& file, const std::string& text)
{
    for (const auto& i : lib.issues())
        if (i.path.filename() == file && i.error.find (text) != std::string::npos)
            return true;
    return false;
}

/** Random values inside every parameter's range (continuous: any float). */
ParamValues randomValues (std::mt19937& rng)
{
    ParamValues v = defaults();
    for (std::size_t i = 0; i < kParamCount; ++i)
    {
        const auto& s = kParams[i];
        std::uniform_real_distribution<float> d (s.min, s.max);
        float x = d (rng);
        if (s.kind != Kind::continuous)
            x = std::round (x);
        v[i] = isActionParam (i) ? 0.0f : x;
    }
    return v;
}
} // namespace

TEST_CASE ("Preset library: nested banks, sorted, bad files reported and skipped", "[preset][library]")
{
    TempDir tmp;
    const auto factory = tmp.path / "factory";
    const auto user = tmp.path / "user";
    writeFile (factory / ext ("zeta"), preset ("Zeta"));
    writeFile (factory / ext ("alpha"), preset ("alpha"));
    writeFile (factory / "Pads" / ext ("one"), preset ("Dusk Pad"));
    writeFile (factory / "Pads" / "Strings" / ext ("two"), preset ("Mist Strings"));
    writeFile (user / ext ("mine"), preset ("My Sound"));
    writeFile (user / "Bass" / ext ("b"), preset ("Low"));
    // Five folders deep: one level too many.
    writeFile (user / "a" / "b" / "c" / "d" / "e" / ext ("deep"), preset ("Too Deep"));
    writeFile (user / "a" / "b" / "c" / "d" / ext ("ok"), preset ("Deep Enough"));
    // Bad files: corrupt, wrong version, oversized, empty, a bad value, invalid UTF-8.
    writeFile (user / ext ("corrupt"), "\x89PNG\r\n\x1a\n garbage");
    writeFile (user / ext ("future"), "NOCTURNE-PRESET 99\nname Later\n");
    writeFile (user / ext ("huge"), std::string (kMaxPresetBytes + 1, 'x'));
    writeFile (user / ext ("empty"), "");
    writeFile (user / ext ("badvalue"), "NOCTURNE-PRESET 3\nname Bad\nlpf_cutoff nan\n");
    writeFile (user / ext ("badname"), "NOCTURNE-PRESET 3\nname \xff\xfe\n");
    // Ignored: other extensions, hidden and temporary files, a folder named like a preset.
    writeFile (user / "notes.txt", "hello");
    writeFile (user / ("." + ext ("hidden") + ".tmp"), preset ("Hidden"));
    fs::create_directories (user / ext ("folder"));

    PresetLibrary lib (factory, user);
    REQUIRE_NOTHROW (lib.scan());

    CHECK (bankNames (lib)
           == std::vector<std::string> { "Factory", "Factory/Pads", "Factory/Pads/Strings", "User", "User/a/b/c/d", "User/Bass" });
    CHECK (presetNames (lib.banks()[0]) == std::vector<std::string> { "alpha", "Zeta" }); // case-folded order
    CHECK_FALSE (lib.banks()[0].isUser());
    CHECK (lib.banks()[3].isUser());
    CHECK (presetNames (lib.banks()[3]) == std::vector<std::string> { "My Sound" });
    CHECK (presetNames (lib.banks()[4]) == std::vector<std::string> { "Deep Enough" });
    CHECK (lib.numPresets() == 7);
    CHECK (lib.userRootBank() == 3);

    CHECK (hasIssue (lib, ext ("corrupt"), "not a Nocturne preset"));
    CHECK (hasIssue (lib, ext ("future"), "newer Nocturne"));
    CHECK (hasIssue (lib, ext ("huge"), "the limit is 64 KiB")); // refused before it is read
    CHECK (hasIssue (lib, ext ("empty"), "empty file"));
    CHECK (hasIssue (lib, ext ("badvalue"), "bad value"));
    CHECK (hasIssue (lib, ext ("badname"), "bad name"));
    CHECK (hasIssue (lib, "e", "deeper than"));
    CHECK (lib.issues().size() == 7);
    for (const auto& i : lib.issues()) // every message names the file
        if (i.path.extension() == kPresetExtension)
            CHECK (i.error.rfind (i.path.filename().string() + ": ", 0) == 0);

    // A corrupt file is reported by load() too, with nothing applied.
    const auto bad = PresetLibrary::readPreset (user / ext ("future"));
    CHECK_FALSE (bad.ok);
    CHECK (bad.error == ext ("future") + ": preset needs a newer Nocturne (version 99)");
}

TEST_CASE ("Preset library: missing or odd roots never crash", "[preset][library]")
{
    TempDir tmp;
    PresetLibrary none (tmp.path / "no-factory", tmp.path / "no-user");
    none.scan();
    CHECK (bankNames (none) == std::vector<std::string> { "User" }); // always somewhere to save
    CHECK (none.numPresets() == 0);
    CHECK (none.issues().empty());
    CHECK_FALSE (none.next ({}).valid());
    CHECK_FALSE (none.previous ({}).valid());
    CHECK_FALSE (none.load ({ 0, 0 }).ok);

    writeFile (tmp.path / "afile", "x"); // a root that is a file
    PresetLibrary odd (tmp.path / "afile", {});
    REQUIRE_NOTHROW (odd.scan());
    CHECK (odd.banks().empty());

    PresetLibrary empty;
    REQUIRE_NOTHROW (empty.scan());
    CHECK (empty.banks().empty());
    CHECK_FALSE (empty.saveAs (-1, "X", defaults(), {}).ok); // no user folder
}

TEST_CASE ("Preset library: the scan stops after the per-root limit", "[preset][library]")
{
    TempDir tmp;
    for (std::size_t i = 0; i < kMaxPresetsPerRoot + 3; ++i)
        writeFile (tmp.path / "f" / ext ("p" + std::to_string (i)), "NOCTURNE-PRESET 3\nname P" + std::to_string (i) + "\n");
    PresetLibrary lib (tmp.path / "f", {});
    lib.scan();
    CHECK (lib.numPresets() == (int) kMaxPresetsPerRoot);
    REQUIRE (lib.issues().size() == 1);
    CHECK (lib.issues()[0].error.find ("more than") != std::string::npos);
}

TEST_CASE ("Preset values round-trip bit-exactly through a file", "[preset][library]")
{
    std::mt19937 rng (55);
    // The writer picks enough decimals for every float to read back identical.
    std::uniform_real_distribution<float> any (-300.0f, 300.0f);
    for (int i = 0; i < 20000; ++i)
    {
        const float v = i % 3 == 0 ? any (rng) * 1e-3f : any (rng);
        double back = 0.0;
        const auto text = detail::formatFloatExact (v);
        REQUIRE (detail::parseNumber (text, back));
        INFO (text);
        REQUIRE (static_cast<float> (back) == v);
        if (std::fabs (v) >= 1e-3f)
            REQUIRE (text.find ('e') == std::string::npos); // plain decimals where they suffice
    }
    CHECK (detail::formatFloatExact (73.125f) == "73.125"); // short values unchanged
    CHECK (detail::formatFloatExact (0.1f) == "0.1");
    CHECK (detail::formatFloatExact (0.0f) == "0");

    // Tiny values, subnormals, large values and negative zero round-trip too
    // (exponent form when no fixed form of up to 12 decimals does).
    const float special[] = { 1e-40f, -1e-40f, 1.4e-45f, std::numeric_limits<float>::denorm_min(),
                              std::numeric_limits<float>::min(), -std::numeric_limits<float>::min(),
                              1e-7f, 1.5e-5f, -3.3e-9f, 123456.78f, 9.99e6f, 3.0e38f,
                              std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -0.0f };
    for (float v : special)
    {
        const auto text = detail::formatFloatExact (v);
        INFO (text);
        double back = 0.0;
        REQUIRE (detail::parseNumber (text, back));
        const float f = static_cast<float> (back);
        CHECK (std::memcmp (&f, &v, sizeof (float)) == 0);
    }
    CHECK (detail::formatFloatExact (-0.0f) == "-0");
    CHECK (detail::formatFloatExact (1e-40f).find ('e') != std::string::npos);
    std::uniform_real_distribution<float> expo (-45.0f, 38.0f);
    for (int i = 0; i < 20000; ++i)
    {
        const float v = (i % 2 ? -1.0f : 1.0f) * std::pow (10.0f, expo (rng));
        if (! std::isfinite (v))
            continue;
        const auto text = detail::formatFloatExact (v);
        INFO (text);
        double back = 0.0;
        REQUIRE (detail::parseNumber (text, back));
        const float f = static_cast<float> (back);
        REQUIRE (std::memcmp (&f, &v, sizeof (float)) == 0);
    }

    TempDir tmp;
    PresetLibrary lib ({}, tmp.path);
    lib.scan();
    for (int round = 0; round < 50; ++round)
    {
        const auto values = randomValues (rng);
        dsp::SeqPattern seq;
        seq.length = 3;
        seq.steps[0] = dsp::SeqStep::makeTie();
        seq.steps[1].addNote (60 + round % 20, 100);
        seq.steps[1].addNote (90, 1 + round);
        const auto name = "Round " + std::to_string (round);
        const auto saved = lib.saveAs (-1, name, values, seq);
        REQUIRE (saved.ok);
        const auto loaded = lib.load (saved.ref);
        REQUIRE (loaded.ok);
        CHECK (loaded.name == name);
        CHECK (std::memcmp (loaded.values.data(), values.data(), sizeof (values)) == 0);
        CHECK (loaded.sequence == seq);
    }
}

TEST_CASE ("Preset library: prev / next wrap around over all banks", "[preset][library]")
{
    TempDir tmp;
    writeFile (tmp.path / "f" / ext ("a"), preset ("A"));
    writeFile (tmp.path / "f" / ext ("b"), preset ("B"));
    writeFile (tmp.path / "u" / "X" / ext ("c"), preset ("C"));
    PresetLibrary lib (tmp.path / "f", tmp.path / "u");
    lib.scan();
    // Banks: Factory (A, B), User (empty), User/X (C).
    REQUIRE (bankNames (lib) == std::vector<std::string> { "Factory", "User", "User/X" });
    const PresetRef a { 0, 0 }, b { 0, 1 }, c { 2, 0 };
    CHECK (lib.next ({}) == a);
    CHECK (lib.previous ({}) == c);
    CHECK (lib.next (a) == b);
    CHECK (lib.next (b) == c); // skips the empty bank
    CHECK (lib.next (c) == a); // wraps
    CHECK (lib.previous (a) == c);
    CHECK (lib.previous (c) == b);
    CHECK (lib.flatIndex (c) == 2);
    CHECK (lib.fromFlatIndex (1) == b);
    CHECK_FALSE (lib.fromFlatIndex (3).valid());
    CHECK (lib.next ({ 5, 9 }) == a); // a stale reference starts over
    CHECK (lib.findByName ("C") == c);
    CHECK (lib.findByName ("b") == b); // case-folded fallback
    CHECK_FALSE (lib.findByName ("A", 2).valid());
    CHECK_FALSE (lib.findByName ("nothing").valid());
}

TEST_CASE ("Preset library: save as, overwrite, rename and delete touch user presets only", "[preset][library]")
{
    TempDir tmp;
    const auto factoryFile = tmp.path / "f" / ext ("fac");
    writeFile (factoryFile, preset ("Factory One", 50));
    const auto factoryText = readFile (factoryFile);
    PresetLibrary lib (tmp.path / "f", tmp.path / "u");
    lib.scan();
    const PresetRef fac { 0, 0 };
    REQUIRE (lib.entry (fac)->name == "Factory One");

    auto v = defaults();
    v[*indexOf (pid::lpfCutoff)] = 77.5f;

    // Factory presets are read-only.
    CHECK_FALSE (lib.saveAs (0, "Into Factory", v, {}).ok);
    CHECK_FALSE (lib.overwrite (fac, v, {}).ok);
    const auto r1 = lib.rename (fac, "Renamed");
    CHECK_FALSE (r1.ok);
    CHECK (r1.error.find ("read-only") != std::string::npos);
    CHECK_FALSE (lib.remove (fac).ok);
    CHECK (readFile (factoryFile) == factoryText);

    // Save As into the user bank, then a name clash (case-folded) is refused.
    auto saved = lib.saveAs (-1, "  Night Mist ", v, {});
    REQUIRE (saved.ok);
    const auto file = tmp.path / "u" / ext ("Night Mist");
    CHECK (fs::exists (file));
    CHECK (lib.entry (saved.ref)->name == "Night Mist"); // trimmed
    const auto clash = lib.saveAs (-1, "night mist", v, {});
    CHECK_FALSE (clash.ok);
    CHECK (clash.error.find ("already exists") != std::string::npos);
    CHECK_FALSE (lib.saveAs (-1, "", v, {}).ok);
    CHECK_FALSE (lib.saveAs (-1, std::string (65, 'n'), v, {}).ok);
    CHECK_FALSE (lib.saveAs (-1, "Tab\there", v, {}).ok);
    CHECK_FALSE (lib.saveAs (-1, "NIGHT MIST", v, {}).ok);
    CHECK (lib.banks()[(std::size_t) lib.userRootBank()].presets.size() == 1);

    // Overwrite keeps name and file.
    saved.ref = lib.findByName ("night mist");
    v[*indexOf (pid::lpfCutoff)] = 12.0f;
    const auto over = lib.overwrite (saved.ref, v, {});
    REQUIRE (over.ok);
    CHECK (lib.load (over.ref).values[*indexOf (pid::lpfCutoff)] == 12.0f);

    // Rename: new file and name, values kept, old file gone; a clash is refused.
    REQUIRE (lib.saveAs (-1, "Other", defaults(), {}).ok);
    const auto ren = lib.rename (lib.findByName ("night mist"), "Morning/Dew");
    REQUIRE (ren.ok);
    CHECK (lib.entry (ren.ref)->name == "Morning/Dew");
    CHECK (lib.entry (ren.ref)->path.filename() == ext ("Morning_Dew"));
    CHECK_FALSE (fs::exists (file));
    CHECK (lib.load (ren.ref).values[*indexOf (pid::lpfCutoff)] == 12.0f);
    CHECK_FALSE (lib.rename (ren.ref, "other").ok);
    CHECK (lib.rename (ren.ref, "morning/dew").ok); // its own name in another case

    // Delete: the user file goes, the factory one stays.
    const auto del = lib.remove (lib.findByName ("Other"));
    REQUIRE (del.ok);
    CHECK_FALSE (fs::exists (tmp.path / "u" / ext ("Other")));
    CHECK_FALSE (lib.findByName ("Other").valid());
    CHECK (fs::exists (factoryFile));
    CHECK_FALSE (lib.remove ({ 9, 9 }).ok);
    // No temporary files are left behind.
    for (const auto& e : fs::recursive_directory_iterator (tmp.path))
        CHECK (e.path().filename().string().find (".tmp") == std::string::npos);
}

TEST_CASE ("Preset file names are safe for every file system", "[preset][library]")
{
    CHECK (PresetLibrary::fileNameFor ("Night Mist") == ext ("Night Mist"));
    CHECK (PresetLibrary::fileNameFor ("a/b\\c:d*e?f\"g<h>i|j") == ext ("a_b_c_d_e_f_g_h_i_j"));
    CHECK (PresetLibrary::fileNameFor ("..hidden.") == ext ("hidden"));
    CHECK (PresetLibrary::fileNameFor ("...") == ext ("Preset"));
    CHECK (PresetLibrary::fileNameFor ("Br\xC3\xBCme") == ext ("Br\xC3\xBCme")); // UTF-8 kept
}

TEST_CASE ("Preset library: a name clash is found whatever the file is called", "[preset][library]")
{
    TempDir tmp;
    writeFile (tmp.path / "u" / ext ("a"), preset ("Night Mist"));
    PresetLibrary lib ({}, tmp.path / "u");
    lib.scan();
    REQUIRE (lib.numPresets() == 1);
    const auto clash = lib.saveAs (-1, "night mist", defaults(), {});
    CHECK_FALSE (clash.ok);
    CHECK (clash.error.find ("already exists") != std::string::npos);
    CHECK_FALSE (fs::exists (tmp.path / "u" / ext ("night mist")));
    REQUIRE (lib.saveAs (-1, "Other", defaults(), {}).ok);
    CHECK_FALSE (lib.rename (lib.findByName ("Other"), "NIGHT MIST").ok);
    CHECK (lib.numPresets() == 2);
}

TEST_CASE ("Preset library: symbolic links and hidden files are skipped", "[preset][library]")
{
    TempDir tmp;
    const auto outside = tmp.path / "outside";
    writeFile (outside / ext ("far"), preset ("Far Away"));
    writeFile (tmp.path / "u" / ext ("real"), preset ("Real"));
    writeFile (tmp.path / "u" / ext (".x"), preset ("Hidden"));
    writeFile (tmp.path / "u" / ".cache" / ext ("y"), preset ("Hidden Folder"));
    std::error_code ec;
    fs::create_directory_symlink (outside, tmp.path / "u" / "Linked", ec);
    REQUIRE_FALSE (ec);
    fs::create_symlink (outside / ext ("far"), tmp.path / "u" / ext ("link"), ec);
    REQUIRE_FALSE (ec);
    PresetLibrary lib ({}, tmp.path / "u");
    lib.scan();
    CHECK (bankNames (lib) == std::vector<std::string> { "User" });
    CHECK (presetNames (lib.banks()[0]) == std::vector<std::string> { "Real" });
    CHECK (lib.issues().empty());
    CHECK_FALSE (lib.findByName ("Far Away").valid());
    CHECK_FALSE (lib.findByName ("Hidden").valid());
}

TEST_CASE ("Preset library: the scan stops after the per-root entry limit", "[preset][library]")
{
    TempDir tmp;
    // Many folders and non-preset files, few presets: the entry cap applies.
    for (int i = 0; i < 30; ++i)
        writeFile (tmp.path / "f" / ("d" + std::to_string (i)) / "notes.txt", "x");
    writeFile (tmp.path / "f" / ext ("p"), preset ("P"));
    PresetLibrary lib (tmp.path / "f", {});
    lib.setLimits ({ kMaxPresetsPerRoot, 20 });
    lib.scan();
    CHECK (lib.numPresets() <= 1);
    REQUIRE (lib.issues().size() == 1);
    CHECK (lib.issues()[0].error.find ("files and folders") != std::string::npos);
    lib.setLimits ({});
    lib.scan();
    CHECK (lib.numPresets() == 1);
    CHECK (lib.issues().empty());
}

TEST_CASE ("Preset library: a failed write leaves no temporary file", "[preset][library]")
{
    TempDir tmp;
    const auto file = tmp.path / "u" / ext ("Keep");
    writeFile (file, preset ("Keep"));
    PresetLibrary lib ({}, tmp.path / "u");
    lib.scan();
    const auto ref = lib.findByName ("Keep");
    REQUIRE (ref.valid());
    // The target turns into a folder: the final rename fails.
    fs::remove (file);
    fs::create_directories (file / "inside");
    const auto r = lib.overwrite (ref, defaults(), {});
    CHECK_FALSE (r.ok);
    CHECK (r.error.find ("cannot write") != std::string::npos);
    CHECK (fs::is_directory (file));
    for (const auto& e : fs::recursive_directory_iterator (tmp.path))
        CHECK (e.path().filename().string().find (".tmp") == std::string::npos);
}
