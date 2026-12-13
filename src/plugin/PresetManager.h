// Nocturne — the plug-in's preset slot and library (NOC-GUI-006, #55).
//
// Owns the PresetLibrary (state/PresetLibrary.h) and the "current preset":
// its name, bank, program number and file, and whether the sound has been
// edited since it was loaded or saved. The editor's footer and browser drive
// it; the processor saves the slot in its state (the optional PRESET element,
// docs/specs/STATE_FORMAT.md).
//
// Folders: the user folder is
//   <userApplicationDataDirectory>/Application Support/Nocturne/Presets  (macOS:
//   ~/Library/Application Support/Nocturne/Presets), created on the first save;
// factory presets are read from the plug-in bundle's Resources/Presets
// (none ship yet, #60). Both are injectable (setRoots); a build that defines
// NOCTURNE_PRESET_ROOT_OVERRIDE (the test binary) uses <override>/Factory and
// <override>/User instead, so no test can reach the real folder. Nothing is
// read from disk before the library is first used (construction is free).
//
// Loading a preset sets every parameter and the step sequence through the
// processor's state path (the same one a session restore takes): MIDI-learn
// mappings and the editor size are not part of a preset and stay. Like a
// session restore it clears the undo history (ParameterUndo): a load is not an
// undo step. The parameter changes reach the host as parameter changes (a
// preset load is a real edit of the project); the slot itself is reported as
// a non-parameter state change once per load, save, rename or delete. A
// session restore reports nothing.
//
// "Modified": the current values and sequence differ from those taken right
// after the last load or save (so undoing every edit clears it again). A
// session saved while modified restores as modified until the next load or
// save, since the preset's own values are not in the session.
//
// Threads: actions and isModified() on the message thread (asserted in debug
// builds); getStatus(), writeState() and restoreState() on any thread (a
// mutex the audio thread never takes). Known race, the same class as two
// overlapping applyProgram calls: a host restoring a session on another
// thread while the user loads a preset on the message thread. Each applies
// whole, the later one's values win, and the slot (name, modified) may then
// describe the other one until the next load; no memory is shared unsafely.
#pragma once

#include <functional>
#include <mutex>

#include <juce_audio_processors/juce_audio_processors.h>

#include "state/PresetLibrary.h"

namespace nocturne
{
class PresetManager
{
public:
    /** What the manager needs from the processor. */
    struct Host
    {
        std::function<state::ParamValues()> currentValues;
        std::function<dsp::SeqPattern()> currentSequence;
        /** Applies a program through the state path (message thread). */
        std::function<void (const state::ParamValues&, const dsp::SeqPattern&)> applyProgram;
        /** Tells the host that non-parameter state changed. */
        std::function<void()> stateChanged;
    };

    struct Status
    {
        bool hasPreset = false;
        juce::String name;     // empty without a preset
        juce::String bankName; // "Factory/Pads", "User", ...
        int bank = 0;          // 1-based bank number in the library; 0: none
        int program = 0;       // 1-based program number in its bank; 0: none
        juce::String fileKey;  // "user:Bass/Low.nocturnepreset" (see STATE_FORMAT.md)
        bool stickyModified = false; // restored as modified from a session
    };

    struct Result
    {
        bool ok = false;
        juce::String message; // what happened, or why not
    };

    explicit PresetManager (Host);

    static juce::File defaultUserRoot();
    static juce::File defaultFactoryRoot();

    /** Message thread. The library is rescanned at its next use. */
    void setRoots (const juce::File& factoryRoot, const juce::File& userRoot);
    /** The library, scanned the first time (message thread). */
    state::PresetLibrary& getLibrary();
    /** Rescans the folders and finds the current preset again (message thread). */
    void rescan();

    // Actions (message thread).
    Result load (state::PresetRef);
    Result loadByName (const juce::String& name);
    Result loadFlatIndex (int index);
    Result next();
    Result previous();
    /** Writes over the current preset if it is a user preset, else saves it as
        a new user preset of the same name ("Init" without one). */
    Result save();
    /** A new user preset in `userBank` (-1: the "User" bank). */
    Result saveAs (const juce::String& name, int userBank = -1);
    Result rename (state::PresetRef, const juce::String& newName);
    Result remove (state::PresetRef);

    /** Where the current preset is in the library (invalid: not listed). */
    state::PresetRef currentRef();
    Status getStatus() const;
    /** True when the sound differs from the loaded / saved preset (message thread). */
    bool isModified();
    /** Counts every change of the slot (load, save, rename, delete, restore). */
    std::uint32_t getRevision() const noexcept { return revision.load(); }
    const juce::String& getLastMessage() const noexcept { return lastMessage; }

    // State (any thread).
    void writeState (juce::ValueTree& root) const;
    /** Restores the slot from a session's PRESET element (nullptr: none, as in
        sessions before #55). Call after the values are applied: the values now
        current become the reference for "modified". Reports nothing to the host. */
    void restoreState (const juce::XmlElement* presetElement);

    static constexpr const char* stateTag = "PRESET";

private:
    Result finish (bool ok, const juce::String& message);
    void takeReference();
    void setCurrent (state::PresetRef, const state::LoadResult* loaded);
    juce::String keyFor (const std::filesystem::path&) const;
    std::filesystem::path pathFor (const juce::String& key) const;

    Host host;
    state::PresetLibrary library;
    bool scanned = false;
    juce::String lastMessage;
    std::atomic<std::uint32_t> revision { 0 };

    mutable std::mutex mutex; // guards the members below
    Status status;
    state::ParamValues reference {};
    dsp::SeqPattern referenceSequence;
    bool haveReference = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetManager)
};
} // namespace nocturne
