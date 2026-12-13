#include "PresetManager.h"

namespace nocturne
{
namespace
{
std::filesystem::path toPath (const juce::File& f)
{
    return f == juce::File() ? std::filesystem::path() : std::filesystem::path (f.getFullPathName().toStdString());
}

juce::String fromStd (const std::string& s) { return juce::String::fromUTF8 (s.data(), (int) s.size()); }
} // namespace

PresetManager::PresetManager (Host h) : host (std::move (h))
{
    library.setRoots (toPath (defaultFactoryRoot()), toPath (defaultUserRoot()));
}

juce::File PresetManager::defaultUserRoot()
{
#ifdef NOCTURNE_PRESET_ROOT_OVERRIDE
    return juce::File (NOCTURNE_PRESET_ROOT_OVERRIDE).getChildFile ("User");
#else
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    base = base.getChildFile ("Application Support"); // ~/Library/Application Support
   #endif
    return base.getChildFile ("Nocturne").getChildFile ("Presets");
#endif
}

juce::File PresetManager::defaultFactoryRoot()
{
#ifdef NOCTURNE_PRESET_ROOT_OVERRIDE
    return juce::File (NOCTURNE_PRESET_ROOT_OVERRIDE).getChildFile ("Factory");
#else
    // Inside the plug-in bundle: Contents/MacOS/<binary> -> Contents/Resources/Presets.
    const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    return exe.getParentDirectory().getParentDirectory().getChildFile ("Resources").getChildFile ("Presets");
#endif
}

void PresetManager::setRoots (const juce::File& factoryRoot, const juce::File& userRoot)
{
    JUCE_ASSERT_MESSAGE_THREAD
    library.setRoots (toPath (factoryRoot), toPath (userRoot));
    scanned = false;
}

state::PresetLibrary& PresetManager::getLibrary()
{
    if (! scanned)
        rescan();
    return library;
}

void PresetManager::rescan()
{
    JUCE_ASSERT_MESSAGE_THREAD
    library.scan();
    scanned = true;
    // The current preset's numbers follow the library (files may have come or gone).
    const auto ref = currentRef();
    const std::scoped_lock lock (mutex);
    if (ref.valid())
    {
        status.bank = ref.bank + 1;
        status.program = ref.program + 1;
        status.bankName = fromStd (library.banks()[(std::size_t) ref.bank].name);
    }
    ++revision;
}

state::PresetRef PresetManager::currentRef()
{
    juce::String key;
    {
        const std::scoped_lock lock (mutex);
        if (! status.hasPreset)
            return {};
        key = status.fileKey;
    }
    const auto path = pathFor (key);
    if (path.empty())
        return {};
    if (! scanned)
    {
        library.scan();
        scanned = true;
    }
    return library.findByPath (path);
}

PresetManager::Status PresetManager::getStatus() const
{
    const std::scoped_lock lock (mutex);
    return status;
}

juce::String PresetManager::keyFor (const std::filesystem::path& p) const
{
    for (auto [root, prefix] : { std::pair { library.userRoot(), "user:" }, std::pair { library.factoryRoot(), "factory:" } })
    {
        if (root.empty())
            continue;
        const auto rel = p.lexically_relative (root);
        if (! rel.empty() && *rel.begin() != "..")
            return juce::String (prefix) + fromStd (rel.generic_string());
    }
    return {};
}

std::filesystem::path PresetManager::pathFor (const juce::String& key) const
{
    const bool user = key.startsWith ("user:");
    if (! user && ! key.startsWith ("factory:"))
        return {};
    const auto rel = std::filesystem::path (key.fromFirstOccurrenceOf (":", false, false).toStdString()).lexically_normal();
    if (rel.empty() || rel.is_absolute())
        return {};
    for (const auto& part : rel)
        if (part == "..")
            return {}; // a session cannot point outside the preset folders
    const auto& root = user ? library.userRoot() : library.factoryRoot();
    return root.empty() ? std::filesystem::path() : root / rel;
}

PresetManager::Result PresetManager::finish (bool ok, const juce::String& message)
{
    lastMessage = message;
    return { ok, message };
}

void PresetManager::takeReference()
{
    // After the values are in: they are what the preset sounds like here.
    const auto values = host.currentValues ? host.currentValues() : state::defaults();
    const auto seq = host.currentSequence ? host.currentSequence() : dsp::SeqPattern {};
    const std::scoped_lock lock (mutex);
    reference = values;
    referenceSequence = seq;
    haveReference = true;
}

void PresetManager::setCurrent (state::PresetRef ref, const state::LoadResult* loaded)
{
    const auto* e = library.entry (ref);
    jassert (e != nullptr);
    if (e == nullptr)
        return;
    {
        const std::scoped_lock lock (mutex);
        status.hasPreset = true;
        status.name = fromStd (loaded != nullptr ? loaded->name : e->name);
        status.bankName = fromStd (library.banks()[(std::size_t) ref.bank].name);
        status.bank = ref.bank + 1;
        status.program = ref.program + 1;
        status.fileKey = keyFor (e->path);
        status.stickyModified = false;
    }
    takeReference();
    ++revision;
    if (host.stateChanged)
        host.stateChanged();
}

PresetManager::Result PresetManager::load (state::PresetRef ref)
{
    JUCE_ASSERT_MESSAGE_THREAD
    auto& lib = getLibrary();
    const auto loaded = lib.load (ref);
    if (! loaded.ok)
        return finish (false, "Could not load " + fromStd (loaded.error));
    if (host.applyProgram)
        host.applyProgram (loaded.values, loaded.sequence);
    setCurrent (ref, &loaded);
    return finish (true, "Loaded " + fromStd (loaded.name));
}

PresetManager::Result PresetManager::loadByName (const juce::String& name)
{
    const auto ref = getLibrary().findByName (name.toStdString());
    if (! ref.valid())
        return finish (false, "No preset named \"" + name + "\"");
    return load (ref);
}

PresetManager::Result PresetManager::loadFlatIndex (int index)
{
    const auto ref = getLibrary().fromFlatIndex (index);
    if (! ref.valid())
        return finish (false, "No preset number " + juce::String (index + 1));
    return load (ref);
}

PresetManager::Result PresetManager::next()
{
    const auto ref = getLibrary().next (currentRef());
    if (! ref.valid())
        return finish (false, "No presets");
    return load (ref);
}

PresetManager::Result PresetManager::previous()
{
    const auto ref = getLibrary().previous (currentRef());
    if (! ref.valid())
        return finish (false, "No presets");
    return load (ref);
}

PresetManager::Result PresetManager::save()
{
    JUCE_ASSERT_MESSAGE_THREAD
    auto& lib = getLibrary();
    const auto ref = currentRef();
    if (ref.valid() && lib.banks()[(std::size_t) ref.bank].isUser())
    {
        const auto r = lib.overwrite (ref, host.currentValues(), host.currentSequence());
        if (! r.ok)
            return finish (false, "Could not save: " + fromStd (r.error));
        setCurrent (r.ref, nullptr);
        return finish (true, "Saved " + getStatus().name);
    }
    const auto name = getStatus().name;
    return saveAs (name.isNotEmpty() ? name : juce::String ("Init"));
}

PresetManager::Result PresetManager::saveAs (const juce::String& name, int userBank)
{
    JUCE_ASSERT_MESSAGE_THREAD
    auto& lib = getLibrary();
    const auto r = lib.saveAs (userBank, name.toStdString(), host.currentValues(), host.currentSequence());
    if (! r.ok)
        return finish (false, "Could not save: " + fromStd (r.error));
    setCurrent (r.ref, nullptr);
    return finish (true, "Saved " + getStatus().name);
}

PresetManager::Result PresetManager::rename (state::PresetRef ref, const juce::String& newName)
{
    JUCE_ASSERT_MESSAGE_THREAD
    auto& lib = getLibrary();
    const bool wasCurrent = ref.valid() && currentRef() == ref;
    const auto r = lib.rename (ref, newName.toStdString());
    if (! r.ok)
        return finish (false, "Could not rename: " + fromStd (r.error));
    if (wasCurrent)
    {
        // Same values, new name and file: keep "modified" as it was.
        const std::scoped_lock lock (mutex);
        const auto* e = library.entry (r.ref);
        status.name = fromStd (e->name);
        status.fileKey = keyFor (e->path);
        status.bankName = fromStd (library.banks()[(std::size_t) r.ref.bank].name);
        status.bank = r.ref.bank + 1;
        status.program = r.ref.program + 1;
    }
    rescan(); // numbers of the others may have moved
    if (wasCurrent && host.stateChanged)
        host.stateChanged();
    return finish (true, "Renamed to " + newName.trim());
}

PresetManager::Result PresetManager::remove (state::PresetRef ref)
{
    JUCE_ASSERT_MESSAGE_THREAD
    auto& lib = getLibrary();
    const auto* e = lib.entry (ref);
    if (e == nullptr)
        return finish (false, "No preset selected");
    const auto name = fromStd (e->name);
    const bool wasCurrent = currentRef() == ref;
    const auto r = lib.remove (ref);
    if (! r.ok)
        return finish (false, "Could not delete: " + fromStd (r.error));
    if (wasCurrent)
    {
        // The sound stays; it is no longer a preset in the library.
        const std::scoped_lock lock (mutex);
        status = {};
        haveReference = false;
    }
    rescan();
    if (wasCurrent && host.stateChanged)
        host.stateChanged();
    return finish (true, "Deleted " + name);
}

bool PresetManager::isModified()
{
    const auto values = host.currentValues ? host.currentValues() : state::defaults();
    const auto seq = host.currentSequence ? host.currentSequence() : dsp::SeqPattern {};
    const std::scoped_lock lock (mutex);
    if (! status.hasPreset)
        return false;
    if (status.stickyModified)
        return true;
    if (! haveReference)
        return false;
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        if (! state::isActionParam (i) && values[i] != reference[i])
            return true;
    return seq != referenceSequence;
}

void PresetManager::writeState (juce::ValueTree& root) const
{
    const bool modified = const_cast<PresetManager*> (this)->isModified();
    const std::scoped_lock lock (mutex);
    if (! status.hasPreset)
        return; // as before #55: no element
    juce::ValueTree p (stateTag);
    p.setProperty ("name", status.name, nullptr);
    p.setProperty ("bank", status.bankName, nullptr);
    p.setProperty ("bankNumber", status.bank, nullptr);
    p.setProperty ("program", status.program, nullptr);
    p.setProperty ("file", status.fileKey, nullptr);
    p.setProperty ("modified", modified ? 1 : 0, nullptr);
    root.appendChild (p, nullptr);
}

void PresetManager::restoreState (const juce::XmlElement* e)
{
    Status restored;
    if (e != nullptr)
    {
        // Lenient, like the rest of a session: a bad name drops the slot, bad
        // numbers become 0 (not shown), a bad file key just is not found.
        const auto name = e->getStringAttribute ("name");
        const auto number = [e] (const char* attr) {
            const auto t = e->getStringAttribute (attr).trim();
            return t.isNotEmpty() && t.length() <= 4 && t.containsOnly ("0123456789") ? t.getIntValue() : 0;
        };
        if (state::detail::isValidName (name.toStdString()))
        {
            restored.hasPreset = true;
            restored.name = name;
            restored.bankName = e->getStringAttribute ("bank").substring (0, 256);
            restored.bank = number ("bankNumber");
            restored.program = number ("program");
            restored.fileKey = e->getStringAttribute ("file").substring (0, 1024);
            restored.stickyModified = e->getStringAttribute ("modified").trim() == "1";
        }
    }
    {
        const std::scoped_lock lock (mutex);
        status = restored;
    }
    takeReference();
    ++revision;
}
} // namespace nocturne
