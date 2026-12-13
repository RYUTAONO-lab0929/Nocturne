// Nocturne — the preset library (NOC-GUI-006, #55). JUCE-free (std::filesystem).
//
// Two roots, both injectable (tests use a temporary folder, never the real
// one):
//   factory  read-only presets shipped with the plug-in (empty until #60)
//   user     the user's presets (~/Library/Application Support/Nocturne/Presets
//            in the plug-in, PresetManager); created on the first save
//
// Every folder under a root that holds presets is a bank, named after its
// path: "Factory", "Factory/Pads", "User", "User/Live Set/Bass" (nested up to
// kMaxBankDepth folders). The "User" bank (the user root itself) is always
// listed, even when empty, so there is somewhere to save. Banks are ordered
// factory first, then user, by name; presets within a bank by name (ASCII
// case folded), then file name.
//
// A preset is one file in the strict format of StateFormat.h
// (docs/specs/STATE_FORMAT.md) with the extension kPresetExtension; the name
// shown is the file's `name` line. Other files are ignored. A file that is
// too large, unreadable, corrupt or from a newer version is not listed; it is
// reported in issues() with the reason, and the scan goes on. The scan never
// throws (every filesystem call takes an error_code). Symbolic links (to files
// or folders) and hidden entries (names starting with '.') are skipped, so
// nothing outside the roots is listed or written through. A scan stops after
// limits().files preset files or limits().entries entries (files and folders)
// per root, whichever comes first, and reports it.
//
// Writing (save as, overwrite, rename, delete) works on user banks only;
// every factory preset is read-only. Files are written to a temporary file
// in the same folder (a unique hidden name per write, so two instances never
// share one) and renamed over the target, so a crash of the plug-in or host
// never leaves a half-written preset. There is no fsync: after a power loss
// the newest write may be lost or empty (an empty file is then reported and
// skipped). After every write the library rescans.
//
// Message thread only (the plug-in never touches it on the audio thread).
#pragma once

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "StateFormat.h"

namespace nocturne::state
{
inline constexpr std::string_view kPresetExtension = ".nocturnepreset";
inline constexpr int kMaxBankDepth = 4;                // folders below a root
inline constexpr std::size_t kMaxPresetsPerRoot = 4096;  // preset files read per root and scan
inline constexpr std::size_t kMaxEntriesPerRoot = 65536; // entries (files and folders) visited per root and scan

enum class PresetOrigin
{
    factory,
    user
};

struct PresetEntry
{
    std::string name; // the file's name line
    std::filesystem::path path;
};

struct PresetBank
{
    std::string name; // "Factory", "Factory/Pads", "User", "User/Bass"
    PresetOrigin origin = PresetOrigin::user;
    std::filesystem::path dir;
    std::vector<PresetEntry> presets;
    bool isUser() const noexcept { return origin == PresetOrigin::user; }
};

/** A preset's place in the library: bank index and program index, both 0-based. */
struct PresetRef
{
    int bank = -1;
    int program = -1;
    bool valid() const noexcept { return bank >= 0 && program >= 0; }
    bool operator== (const PresetRef&) const = default;
};

struct ScanIssue
{
    std::filesystem::path path;
    std::string error;
};

struct PresetResult
{
    bool ok = false;
    std::string error;
    PresetRef ref; // the preset written / renamed (when ok)
};

class PresetLibrary
{
public:
    PresetLibrary() = default;
    PresetLibrary (std::filesystem::path factoryRoot, std::filesystem::path userRoot)
        : factory (std::move (factoryRoot)), user (std::move (userRoot))
    {
    }

    struct Limits
    {
        std::size_t files = kMaxPresetsPerRoot;
        std::size_t entries = kMaxEntriesPerRoot;
    };
    /** Scan limits per root (tests lower them). */
    void setLimits (Limits l) noexcept { scanLimits = l; }
    const Limits& limits() const noexcept { return scanLimits; }

    void setRoots (std::filesystem::path factoryRoot, std::filesystem::path userRoot)
    {
        factory = std::move (factoryRoot);
        user = std::move (userRoot);
        bankList.clear();
        issueList.clear();
    }
    const std::filesystem::path& factoryRoot() const noexcept { return factory; }
    const std::filesystem::path& userRoot() const noexcept { return user; }

    /** Rebuilds the bank list from disk. Never throws; problems go to issues(). */
    void scan()
    {
        bankList.clear();
        issueList.clear();
        if (! factory.empty())
            scanRoot (factory, PresetOrigin::factory, "Factory");
        if (! user.empty())
            scanRoot (user, PresetOrigin::user, "User");
        const auto key = [] (const PresetBank& b) { return std::make_pair (b.origin == PresetOrigin::user, fold (b.name)); };
        std::stable_sort (bankList.begin(), bankList.end(), [&] (const auto& a, const auto& b) { return key (a) < key (b); });
        for (auto& b : bankList)
            std::stable_sort (b.presets.begin(), b.presets.end(), [] (const PresetEntry& a, const PresetEntry& b) {
                return std::make_pair (fold (a.name), a.path.filename().string())
                       < std::make_pair (fold (b.name), b.path.filename().string());
            });
    }

    const std::vector<PresetBank>& banks() const noexcept { return bankList; }
    const std::vector<ScanIssue>& issues() const noexcept { return issueList; }

    int numPresets() const noexcept
    {
        int n = 0;
        for (const auto& b : bankList)
            n += (int) b.presets.size();
        return n;
    }

    const PresetEntry* entry (PresetRef r) const noexcept
    {
        if (r.bank < 0 || r.bank >= (int) bankList.size())
            return nullptr;
        const auto& p = bankList[(std::size_t) r.bank].presets;
        return r.program >= 0 && r.program < (int) p.size() ? &p[(std::size_t) r.program] : nullptr;
    }
    const PresetBank* bank (int index) const noexcept
    {
        return index >= 0 && index < (int) bankList.size() ? &bankList[(std::size_t) index] : nullptr;
    }

    /** The bank of the user root ("User"; listed whenever a user root is set), or -1. */
    int userRootBank() const noexcept
    {
        for (int i = 0; i < (int) bankList.size(); ++i)
            if (bankList[(std::size_t) i].isUser() && bankList[(std::size_t) i].dir == user)
                return i;
        return -1;
    }

    /** All presets in order (banks, then programs): position of `r`, or -1. */
    int flatIndex (PresetRef r) const noexcept
    {
        if (entry (r) == nullptr)
            return -1;
        int n = 0;
        for (int b = 0; b < r.bank; ++b)
            n += (int) bankList[(std::size_t) b].presets.size();
        return n + r.program;
    }
    PresetRef fromFlatIndex (int index) const noexcept
    {
        if (index < 0)
            return {};
        for (int b = 0; b < (int) bankList.size(); ++b)
        {
            const int n = (int) bankList[(std::size_t) b].presets.size();
            if (index < n)
                return { b, index };
            index -= n;
        }
        return {};
    }

    /** The next / previous preset over all banks, wrapping around at the ends.
        From no preset (or one no longer listed): the first / the last. */
    PresetRef next (PresetRef r) const noexcept { return step (r, +1); }
    PresetRef previous (PresetRef r) const noexcept { return step (r, -1); }

    /** The first preset called `name` (exact, else ASCII case folded), in
        `inBank` only when that is >= 0. */
    PresetRef findByName (std::string_view name, int inBank = -1) const
    {
        for (int pass = 0; pass < 2; ++pass)
            for (int b = 0; b < (int) bankList.size(); ++b)
            {
                if (inBank >= 0 && b != inBank)
                    continue;
                const auto& ps = bankList[(std::size_t) b].presets;
                for (int i = 0; i < (int) ps.size(); ++i)
                    if (pass == 0 ? ps[(std::size_t) i].name == name : fold (ps[(std::size_t) i].name) == fold (name))
                        return { b, i };
            }
        return {};
    }

    PresetRef findByPath (const std::filesystem::path& path) const
    {
        for (int b = 0; b < (int) bankList.size(); ++b)
        {
            const auto& ps = bankList[(std::size_t) b].presets;
            for (int i = 0; i < (int) ps.size(); ++i)
                if (ps[(std::size_t) i].path == path)
                    return { b, i };
        }
        // The same file under another spelling (a case-insensitive file system).
        std::error_code ec;
        for (int b = 0; b < (int) bankList.size(); ++b)
        {
            const auto& ps = bankList[(std::size_t) b].presets;
            for (int i = 0; i < (int) ps.size(); ++i)
                if (std::filesystem::equivalent (ps[(std::size_t) i].path, path, ec))
                    return { b, i };
        }
        return {};
    }

    /** Reads and strictly parses a listed preset (again: the file may have
        changed since the scan). `ok` false with a message on any problem. */
    LoadResult load (PresetRef r) const
    {
        const auto* e = entry (r);
        if (e == nullptr)
        {
            LoadResult fail;
            fail.error = "no such preset";
            return fail;
        }
        return readPreset (e->path);
    }

    /** Reads and strictly parses one preset file: size-limited, never throws.
        Errors start with the file name. */
    static LoadResult readPreset (const std::filesystem::path& path)
    {
        LoadResult fail;
        std::string text;
        if (! readLimited (path, text, fail.error))
        {
            fail.error = path.filename().string() + ": " + fail.error;
            return fail;
        }
        auto r = parsePresetText (text);
        if (! r.ok)
            r.error = path.filename().string() + ": " + r.error;
        return r;
    }

    /** Saves a new preset in user bank `bankIndex` (-1: the "User" bank).
        Refused when the name is not valid, the bank is a factory bank, or a
        preset of that name (ASCII case folded) or its file already exists
        there. */
    PresetResult saveAs (int bankIndex, std::string_view rawName, const ParamValues& values, const dsp::SeqPattern& seq)
    {
        const auto name = trim (rawName);
        if (! detail::isValidName (name))
            return failure ("the name must be 1 to 64 bytes of text without control characters");
        std::filesystem::path dir;
        if (bankIndex < 0)
            dir = user;
        else if (const auto* b = bank (bankIndex); b != nullptr && b->isUser())
            dir = b->dir;
        else
            return failure ("factory presets are read-only: choose a user bank");
        if (dir.empty())
            return failure ("no user preset folder");
        const auto target = dir / fileNameFor (name);
        if (nameTakenIn (dir, name, {}) || exists (target))
            return failure ("a preset named \"" + name + "\" already exists in this bank");
        if (auto err = writeAtomically (target, writePresetText (values, name, seq)); ! err.empty())
            return failure (err);
        return rescanFor (target);
    }

    /** Writes `values` over a user preset, keeping its name and file. */
    PresetResult overwrite (PresetRef r, const ParamValues& values, const dsp::SeqPattern& seq)
    {
        const auto* e = writable (r);
        if (e == nullptr)
            return failure (entry (r) == nullptr ? "no such preset" : "factory presets are read-only: use Save As");
        const auto path = e->path;
        if (auto err = writeAtomically (path, writePresetText (values, e->name, seq)); ! err.empty())
            return failure (err);
        return rescanFor (path);
    }

    /** Renames a user preset: its name line and its file. Values, sequence and
        bank are kept (the file is re-read strictly first). */
    PresetResult rename (PresetRef r, std::string_view rawName)
    {
        const auto* e = writable (r);
        if (e == nullptr)
            return failure (entry (r) == nullptr ? "no such preset" : "factory presets are read-only");
        const auto name = trim (rawName);
        if (! detail::isValidName (name))
            return failure ("the name must be 1 to 64 bytes of text without control characters");
        const auto oldPath = e->path;
        const auto dir = oldPath.parent_path();
        const auto target = dir / fileNameFor (name);
        std::error_code ec;
        const bool samePlace = target == oldPath || std::filesystem::equivalent (target, oldPath, ec);
        if (nameTakenIn (dir, name, oldPath) || (! samePlace && exists (target)))
            return failure ("a preset named \"" + name + "\" already exists in this bank");
        const auto loaded = readPreset (oldPath);
        if (! loaded.ok)
            return failure (loaded.error);
        if (auto err = writeAtomically (target, writePresetText (loaded.values, name, loaded.sequence)); ! err.empty())
            return failure (err);
        if (! samePlace)
            std::filesystem::remove (oldPath, ec);
        return rescanFor (target);
    }

    /** Deletes a user preset file (permanently; the GUI asks first). */
    PresetResult remove (PresetRef r)
    {
        const auto* e = writable (r);
        if (e == nullptr)
            return failure (entry (r) == nullptr ? "no such preset" : "factory presets are read-only");
        std::error_code ec;
        if (! std::filesystem::remove (e->path, ec) || ec)
            return failure ("could not delete " + e->path.filename().string() + (ec ? ": " + ec.message() : ""));
        scan();
        return { true, {}, {} };
    }

    /** The file name for a preset name: characters that file systems refuse
        ( / \ : * ? " < > | and control characters) become '_', leading dots
        and spaces and trailing dots and spaces go; "Preset" if nothing is left. */
    static std::string fileNameFor (std::string_view name)
    {
        std::string s;
        for (char ch : name)
        {
            const auto c = static_cast<unsigned char> (ch);
            s += (c < 0x20 || c == 0x7f || std::string_view ("/\\:*?\"<>|").find (ch) != std::string_view::npos) ? '_' : ch;
        }
        while (! s.empty() && (s.front() == '.' || s.front() == ' '))
            s.erase (s.begin());
        while (! s.empty() && (s.back() == '.' || s.back() == ' '))
            s.pop_back();
        if (s.empty())
            s = "Preset";
        return s + std::string (kPresetExtension);
    }

    /** ASCII lower case (non-ASCII bytes unchanged). */
    static std::string fold (std::string_view s)
    {
        std::string out (s);
        for (auto& c : out)
            if (c >= 'A' && c <= 'Z')
                c = (char) (c - 'A' + 'a');
        return out;
    }

private:
    static PresetResult failure (std::string why) { return { false, std::move (why), {} }; }

    static std::string trim (std::string_view s)
    {
        while (! s.empty() && s.front() == ' ')
            s.remove_prefix (1);
        while (! s.empty() && s.back() == ' ')
            s.remove_suffix (1);
        return std::string (s);
    }

    static bool exists (const std::filesystem::path& p)
    {
        std::error_code ec;
        return std::filesystem::exists (p, ec);
    }

    static bool hasPresetExtension (const std::filesystem::path& p)
    {
        return fold (p.extension().string()) == kPresetExtension;
    }

    /** Reads at most kMaxPresetBytes; false with a reason otherwise. */
    static bool readLimited (const std::filesystem::path& path, std::string& out, std::string& error)
    {
        std::error_code ec;
        const auto size = std::filesystem::file_size (path, ec);
        if (ec)
        {
            error = "cannot read the file (" + ec.message() + ")";
            return false;
        }
        if (size > kMaxPresetBytes)
        {
            error = "file too large (" + std::to_string (size) + " bytes; the limit is "
                    + std::to_string (kMaxPresetBytes / 1024) + " KiB)";
            return false;
        }
        std::ifstream in (path, std::ios::binary);
        if (! in)
        {
            error = "cannot open the file";
            return false;
        }
        out.assign (std::istreambuf_iterator<char> (in), std::istreambuf_iterator<char>());
        if (in.bad() || out.size() > kMaxPresetBytes) // grew since the size check
        {
            error = out.size() > kMaxPresetBytes ? "file too large" : "read error";
            return false;
        }
        return true;
    }

    /** Writes through a temporary file in the same folder, then renames it over
        `target`. Returns an error message, or empty on success. */
    static std::string writeAtomically (const std::filesystem::path& target, const std::string& text)
    {
        std::error_code ec;
        std::filesystem::create_directories (target.parent_path(), ec);
        if (ec)
            return "cannot create the folder " + target.parent_path().string() + " (" + ec.message() + ")";
        // Hidden (skipped by the scan) and unique per write: a random tag per
        // process plus a counter, so two plug-in instances never share a file.
        static const auto tag = std::to_string (std::random_device {}() % 1000000000u);
        static std::atomic<unsigned> counter { 0 };
        auto tmp = target;
        tmp.replace_filename ("." + target.filename().string() + "." + tag + "-" + std::to_string (counter++) + ".tmp");
        {
            std::ofstream out (tmp, std::ios::binary | std::ios::trunc);
            out.write (text.data(), (std::streamsize) text.size());
            out.close();
            if (! out)
            {
                std::filesystem::remove (tmp, ec);
                return "cannot write " + target.filename().string();
            }
        }
        std::filesystem::rename (tmp, target, ec);
        if (ec)
        {
            std::error_code ignored;
            std::filesystem::remove (tmp, ignored);
            return "cannot write " + target.filename().string() + " (" + ec.message() + ")";
        }
        return {};
    }

    const PresetEntry* writable (PresetRef r) const noexcept
    {
        const auto* e = entry (r);
        return e != nullptr && bankList[(std::size_t) r.bank].isUser() ? e : nullptr;
    }

    /** True if a listed preset in `dir` other than `except` has `name` (folded). */
    bool nameTakenIn (const std::filesystem::path& dir, std::string_view name, const std::filesystem::path& except) const
    {
        for (const auto& b : bankList)
            if (b.dir == dir)
                for (const auto& p : b.presets)
                    if (p.path != except && fold (p.name) == fold (name))
                        return true;
        return false;
    }

    PresetResult rescanFor (const std::filesystem::path& path)
    {
        scan();
        const auto ref = findByPath (path);
        if (! ref.valid())
        {
            // Written, but not listed: report why (e.g. the folder is too deep).
            for (const auto& i : issueList)
                if (i.path == path)
                    return failure (i.error);
            return failure ("the preset was written but is not listed: " + path.string());
        }
        return { true, {}, ref };
    }

    PresetRef step (PresetRef r, int dir) const noexcept
    {
        const int n = numPresets();
        if (n == 0)
            return {};
        const int at = flatIndex (r);
        if (at < 0)
            return fromFlatIndex (dir > 0 ? 0 : n - 1);
        return fromFlatIndex (((at + dir) % n + n) % n);
    }

    PresetBank& bankFor (const std::filesystem::path& dir, PresetOrigin origin, const std::string& name)
    {
        for (auto& b : bankList)
            if (b.dir == dir)
                return b;
        bankList.push_back ({ name, origin, dir, {} });
        return bankList.back();
    }

    void scanRoot (const std::filesystem::path& root, PresetOrigin origin, const std::string& label)
    {
        if (origin == PresetOrigin::user)
            bankFor (root, origin, label); // always listed: the place to save
        std::error_code ec;
        if (! std::filesystem::is_directory (root, ec))
            return;
        std::filesystem::recursive_directory_iterator it (root, std::filesystem::directory_options::skip_permission_denied, ec);
        if (ec)
        {
            issueList.push_back ({ root, "cannot open the folder (" + ec.message() + ")" });
            return;
        }
        std::size_t files = 0, entries = 0;
        for (const std::filesystem::recursive_directory_iterator end; it != end; it.increment (ec))
        {
            if (ec)
            {
                issueList.push_back ({ root, "folder scan stopped (" + ec.message() + ")" });
                break;
            }
            if (++entries > scanLimits.entries)
            {
                issueList.push_back ({ root, "more than " + std::to_string (scanLimits.entries)
                                                 + " files and folders: the rest are not scanned" });
                break;
            }
            const auto& p = it->path();
            const auto fileName = p.filename().string();
            std::error_code typeEc;
            // Hidden entries (our temporary files among them) and symbolic links
            // are skipped: nothing outside the root is listed or written through.
            if ((! fileName.empty() && fileName.front() == '.') || it->is_symlink (typeEc))
            {
                if (it->is_directory (typeEc))
                    it.disable_recursion_pending();
                continue;
            }
            if (it->is_directory (typeEc))
            {
                if (it.depth() + 1 > kMaxBankDepth) // a folder deeper than kMaxBankDepth
                {
                    it.disable_recursion_pending();
                    issueList.push_back ({ p, "folder nested deeper than " + std::to_string (kMaxBankDepth)
                                                  + " levels: not scanned" });
                }
                continue;
            }
            if (! hasPresetExtension (p) || ! it->is_regular_file (typeEc))
                continue;
            if (++files > scanLimits.files)
            {
                issueList.push_back ({ root, "more than " + std::to_string (scanLimits.files) + " presets: the rest are not listed" });
                break;
            }
            auto loaded = readPreset (p);
            if (! loaded.ok)
            {
                issueList.push_back ({ p, loaded.error });
                continue;
            }
            const auto rel = p.parent_path().lexically_relative (root);
            const auto bankName = rel.empty() || rel == "." ? label : label + "/" + rel.generic_string();
            bankFor (p.parent_path(), origin, bankName).presets.push_back ({ loaded.name, p });
        }
    }

    std::filesystem::path factory, user;
    std::vector<PresetBank> bankList;
    std::vector<ScanIssue> issueList;
    Limits scanLimits;
};
} // namespace nocturne::state
