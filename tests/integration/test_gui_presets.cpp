// Integration tests: the preset slot, the footer's preset strip and the preset
// browser (NOC-GUI-006, #55). Every test points the processor's preset folders
// at its own temporary folder; the test binary's default folders are under the
// build tree (NOCTURNE_PRESET_ROOT_OVERRIDE), never the real user folder.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>

#include "gui/NocturneEditor.h"
#include "gui/NocturnePanel.h"
#include "gui/PanelSections.h"
#include "gui/PresetBar.h"
#include "gui/PresetBrowser.h"
#include "plugin/PluginProcessor.h"
#include "state/ParameterSchema.h"
#include "state/PresetLibrary.h"
#include "state/StateFormat.h"

using namespace nocturne;
using gui::NocturneEditor;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

/** factory/ and user/ under a fresh temporary folder, deleted at the end. */
struct TempRoots
{
    juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getNonexistentChildFile ("nocturne-preset-test", "", false);
    juce::File factory = dir.getChildFile ("factory");
    juce::File user = dir.getChildFile ("user");
    TempRoots() { dir.createDirectory(); }
    ~TempRoots() { dir.deleteRecursively(); }
    void use (NocturneProcessor& p) const { p.getPresetManager().setRoots (factory, user); }
};

juce::File presetFile (const juce::File& dir, const juce::String& stem)
{
    return dir.getChildFile (stem + juce::String (std::string (state::kPresetExtension)));
}

/** Writes a preset whose LP cutoff is `cutoff` (and otherwise the defaults). */
void writePreset (const juce::File& dir, const juce::String& stem, const juce::String& name, float cutoff)
{
    auto v = state::defaults();
    v[*state::indexOf (pid::lpfCutoff)] = cutoff;
    dir.createDirectory();
    REQUIRE (presetFile (dir, stem).replaceWithText (juce::String (state::writePresetText (v, name.toStdString()))));
}

/** Dispatches a key press the way a ComponentPeer does: the focused component
    first, then each parent until one uses it. Returns the one that did. */
juce::Component* dispatchKey (juce::Component& focused, const juce::KeyPress& key)
{
    for (auto* c = &focused; c != nullptr; c = c->getParentComponent())
        if (c->keyPressed (key))
            return c;
    return nullptr;
}

juce::RangedAudioParameter& paramOf (NocturneProcessor& p, const char* id) { return *p.getState().getParameter (id); }
float hostValue (NocturneProcessor& p, const char* id) { return p.getState().getRawParameterValue (id)->load(); }

juce::MemoryBlock saveState (NocturneProcessor& p)
{
    juce::MemoryBlock mb;
    p.getStateInformation (mb);
    return mb;
}
void loadState (NocturneProcessor& p, const juce::MemoryBlock& mb) { p.setStateInformation (mb.getData(), (int) mb.getSize()); }

std::unique_ptr<juce::XmlElement> stateXml (NocturneProcessor& p)
{
    const auto mb = saveState (p);
    return juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
}

juce::MemoryBlock fromXml (const juce::XmlElement& xml)
{
    juce::MemoryBlock mb;
    juce::AudioProcessor::copyXmlToBinary (xml, mb);
    return mb;
}

struct HostListener final : juce::AudioProcessorListener
{
    int nonParameterChanges = 0;
    int parameterChanges = 0;
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { ++parameterChanges; }
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override
    {
        nonParameterChanges += d.nonParameterStateChanged ? 1 : 0;
    }
};

std::unique_ptr<NocturneEditor> makeEditor (NocturneProcessor& p)
{
    std::unique_ptr<juce::AudioProcessorEditor> e (p.createEditor());
    auto* ed = dynamic_cast<NocturneEditor*> (e.get());
    REQUIRE (ed != nullptr);
    e.release();
    return std::unique_ptr<NocturneEditor> (ed);
}

/** A click on an enabled, visible button (what a mouse click or Space does). */
void click (juce::Button& b)
{
    INFO ("button " << b.getComponentID());
    REQUIRE (b.isEnabled());
    REQUIRE (b.isVisible());
    REQUIRE (b.onClick != nullptr);
    b.onClick();
}

// ---- snapshot helpers (same tolerance as test_gui_editor.cpp, GUI_DESIGN_SYSTEM.md)
juce::Image renderOffscreen (juce::Component& c)
{
    juce::Image img (juce::Image::ARGB, c.getWidth(), c.getHeight(), true, juce::SoftwareImageType {});
    juce::Graphics g (img);
    c.paintEntireComponent (g, false);
    return img;
}

void writePng (const juce::Image& img, const juce::File& f)
{
    f.getParentDirectory().createDirectory();
    f.deleteFile();
    juce::FileOutputStream out (f);
    REQUIRE (out.openedOk());
    REQUIRE (juce::PNGImageFormat().writeImageToStream (img, out));
}

void checkSnapshot (const juce::Image& actualIn, const char* name)
{
    const auto actual = actualIn.convertedToFormat (juce::Image::ARGB);
    const auto ref = juce::File (NOCTURNE_SOURCE_DIR).getChildFile ("tests/fixtures/gui").getChildFile (name);
    if (juce::SystemStats::getEnvironmentVariable ("NOCTURNE_UPDATE_SNAPSHOTS", {}) == "1")
    {
        writePng (actual, ref);
        FAIL_CHECK ("Reference rewritten: " << ref.getFullPathName() << " (re-run without NOCTURNE_UPDATE_SNAPSHOTS)");
        return; // fails on purpose, but lets the next snapshot be written in the same run
    }
    REQUIRE (ref.existsAsFile());
    const auto expected = juce::ImageFileFormat::loadFrom (ref).convertedToFormat (juce::Image::ARGB);
    REQUIRE (expected.getBounds() == actual.getBounds());
    double sum = 0.0;
    long over = 0;
    juce::Image diff (juce::Image::ARGB, actual.getWidth(), actual.getHeight(), true, juce::SoftwareImageType {});
    for (int y = 0; y < actual.getHeight(); ++y)
        for (int x = 0; x < actual.getWidth(); ++x)
        {
            const auto a = actual.getPixelAt (x, y), b = expected.getPixelAt (x, y);
            const int d[] = { std::abs (a.getRed() - b.getRed()), std::abs (a.getGreen() - b.getGreen()),
                              std::abs (a.getBlue() - b.getBlue()), std::abs (a.getAlpha() - b.getAlpha()) };
            sum += d[0] + d[1] + d[2] + d[3];
            if (*std::max_element (std::begin (d), std::end (d)) > 24)
            {
                ++over;
                diff.setPixelAt (x, y, juce::Colours::red);
            }
        }
    const double meanAbs = sum / (4.0 * actual.getWidth() * actual.getHeight());
    INFO ("snapshot " << name << ": mean |diff| " << meanAbs << ", pixels over threshold " << over);
    if (over > 0 || meanAbs > 0.05)
    {
        const juce::File dir (NOCTURNE_TEST_OUTPUT_DIR);
        writePng (actual, dir.getChildFile (juce::String ("actual_") + name));
        writePng (diff, dir.getChildFile (juce::String ("diff_") + name));
    }
    CHECK (over == 0);
    CHECK (meanAbs <= 0.05);
}

/** The standard test library: Factory (Amber, Breeze), User (Cinder), User/Bass (Drone). */
void fillLibrary (const TempRoots& t)
{
    writePreset (t.factory, "amber", "Amber", 40.0f);
    writePreset (t.factory, "breeze", "Breeze", 60.0f);
    writePreset (t.user, "cinder", "Cinder", 80.0f);
    writePreset (t.user.getChildFile ("Bass"), "drone", "Drone", 100.0f);
}

const char* const kCutoff = pid::lpfCutoff;
} // namespace

// ============================================================== folders

TEST_CASE ("Presets: the test build never reaches the real user folder", "[preset]")
{
    JuceSession s;
    const auto user = PresetManager::defaultUserRoot().getFullPathName();
    const auto factory = PresetManager::defaultFactoryRoot().getFullPathName();
    CHECK (user.contains ("test-presets"));
    CHECK (factory.contains ("test-presets"));
    CHECK_FALSE (user.contains ("Application Support"));
    // Constructing a processor and an editor reads nothing from disk: the library
    // is scanned only when it is first used.
    NocturneProcessor p;
    auto editor = makeEditor (p);
    CHECK (p.getPresetManager().getStatus().hasPreset == false);
}

// ============================================================== processor: load / save / state

TEST_CASE ("Presets: save and load round-trip every parameter bit-exactly through the state path", "[preset]")
{
    JuceSession s;
    TempRoots t;
    NocturneProcessor a;
    t.use (a);
    std::mt19937 rng (55);
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        if (! state::isActionParam (i))
            paramOf (a, state::kParams[i].id).setValueNotifyingHost (std::uniform_real_distribution<float> (0.0f, 1.0f) (rng));
    dsp::SeqPattern seq;
    seq.length = 2;
    seq.steps[0].addNote (60, 99);
    seq.steps[1] = dsp::SeqStep::makeTie();
    a.setSequence (seq);
    const auto saved = a.getCurrentValues();

    const auto r = a.getPresetManager().saveAs ("Round Trip");
    REQUIRE (r.ok);
    CHECK (presetFile (t.user, "Round Trip").existsAsFile());

    // The file holds exactly the processor's values.
    const auto file = state::PresetLibrary::readPreset (presetFile (t.user, "Round Trip").getFullPathName().toStdString());
    REQUIRE (file.ok);
    CHECK (std::memcmp (file.values.data(), saved.data(), sizeof (saved)) == 0);

    // Another instance loads it: every parameter bit-identical, and the sequence.
    NocturneProcessor b;
    t.use (b);
    const auto loaded = b.getPresetManager().loadByName ("Round Trip");
    REQUIRE (loaded.ok);
    const auto got = b.getCurrentValues();
    for (std::size_t i = 0; i < state::kParamCount; ++i)
    {
        INFO ("parameter " << state::kParams[i].id << ": " << saved[i] << " vs " << got[i]);
        CHECK (std::memcmp (&got[i], &saved[i], sizeof (float)) == 0);
    }
    CHECK (b.getSequence() == seq);
    CHECK_FALSE (b.getPresetManager().isModified());
}

TEST_CASE ("Presets: a load sets every parameter and the sequence, clears undo, keeps MIDI learn, and tells the host once", "[preset]")
{
    JuceSession s;
    TempRoots t;
    fillLibrary (t);
    NocturneProcessor p;
    t.use (p);
    p.getMidiLearn().assign (20, (int) *state::indexOf (kCutoff));

    // An undoable gesture first.
    auto& res = paramOf (p, pid::lpfRes);
    res.beginChangeGesture();
    res.setValueNotifyingHost (0.9f);
    res.endChangeGesture();
    REQUIRE (p.getParameterUndo().canUndo());
    dsp::SeqPattern seq;
    seq.length = 1;
    seq.steps[0].addNote (40, 50);
    p.setSequence (seq);

    HostListener host;
    p.addListener (&host);
    const auto r = p.getPresetManager().loadByName ("Cinder");
    p.removeListener (&host);
    REQUIRE (r.ok);
    CHECK (hostValue (p, kCutoff) == 80.0f);
    CHECK (hostValue (p, pid::lpfRes) == state::defaultValue (*state::indexOf (pid::lpfRes))); // every parameter
    CHECK (p.getSequence() == dsp::SeqPattern {});                                            // the preset's (empty) sequence
    CHECK_FALSE (p.getParameterUndo().canUndo()); // a load is not an undo step: the history is cleared
    CHECK (p.getMidiLearn().paramFor (20) == (int) *state::indexOf (kCutoff)); // not part of a preset
    CHECK (host.nonParameterChanges == 1);   // the slot changed: once
    CHECK (host.parameterChanges > 0);       // the values reach the host as parameter changes

    const auto st = p.getPresetManager().getStatus();
    CHECK (st.hasPreset);
    CHECK (st.name == "Cinder");
    CHECK (st.bankName == "User");
    CHECK (st.bank == 2); // Factory, User, User/Bass
    CHECK (st.program == 1);
    CHECK (st.fileKey == "user:cinder.nocturnepreset");

    // A preset that went bad since the scan: nothing applied, a message.
    presetFile (t.factory, "amber").replaceWithText ("NOCTURNE-PRESET 99\nname Amber\n");
    const auto bad = p.getPresetManager().loadByName ("Amber");
    CHECK_FALSE (bad.ok);
    CHECK (bad.message.contains ("newer Nocturne"));
    CHECK (hostValue (p, kCutoff) == 80.0f);
    CHECK (p.getPresetManager().getStatus().name == "Cinder");
}

TEST_CASE ("Presets: the modified flag follows edits, undo back, the sequence, and save", "[preset]")
{
    JuceSession s;
    TempRoots t;
    fillLibrary (t);
    NocturneProcessor p;
    t.use (p);
    auto& pm = p.getPresetManager();
    CHECK_FALSE (pm.isModified()); // no preset: nothing to differ from
    REQUIRE (pm.loadByName ("Cinder").ok);
    CHECK_FALSE (pm.isModified());

    auto& cutoff = paramOf (p, kCutoff);
    const float original = cutoff.getValue();
    cutoff.setValueNotifyingHost (0.25f); // automation or a knob
    CHECK (pm.isModified());
    cutoff.setValueNotifyingHost (original);
    CHECK_FALSE (pm.isModified()); // back where the preset was

    // An action parameter (Chord Learn) is not part of the sound.
    paramOf (p, pid::chordLearn).setValueNotifyingHost (1.0f);
    CHECK_FALSE (pm.isModified());
    paramOf (p, pid::chordLearn).setValueNotifyingHost (0.0f);

    dsp::SeqPattern seq;
    seq.length = 1;
    seq.steps[0].addNote (64, 64);
    p.setSequence (seq);
    CHECK (pm.isModified());

    // Save writes over the user preset and clears the flag.
    REQUIRE (pm.save().ok);
    CHECK_FALSE (pm.isModified());
    const auto reread = state::PresetLibrary::readPreset (presetFile (t.user, "cinder").getFullPathName().toStdString());
    REQUIRE (reread.ok);
    CHECK (reread.sequence == seq);

    // Saving a factory preset (read-only) saves a user copy of the same name.
    REQUIRE (pm.loadByName ("Amber").ok);
    cutoff.setValueNotifyingHost (0.5f);
    const auto r = pm.save();
    REQUIRE (r.ok);
    CHECK (pm.getStatus().bankName == "User");
    CHECK (presetFile (t.user, "Amber").existsAsFile());
    CHECK_FALSE (pm.isModified());
}

TEST_CASE ("Presets: name and number persist in the session; old sessions load without a preset", "[preset][state]")
{
    JuceSession s;
    TempRoots t;
    fillLibrary (t);
    NocturneProcessor p;
    t.use (p);
    REQUIRE (p.getPresetManager().loadByName ("Drone").ok);
    paramOf (p, pid::lpfRes).setValueNotifyingHost (0.7f); // edited after loading

    const auto xml = stateXml (p);
    REQUIRE (xml != nullptr);
    const auto* pe = xml->getChildByName ("PRESET");
    REQUIRE (pe != nullptr);
    CHECK (pe->getStringAttribute ("name") == "Drone");
    CHECK (pe->getStringAttribute ("bank") == "User/Bass");
    CHECK (pe->getIntAttribute ("bankNumber") == 3);
    CHECK (pe->getIntAttribute ("program") == 1);
    CHECK (pe->getStringAttribute ("file") == "user:Bass/drone.nocturnepreset");
    CHECK (pe->getStringAttribute ("modified") == "1");

    // Restore into a fresh instance: same slot, still modified, and the host is not told.
    NocturneProcessor q;
    t.use (q);
    HostListener host;
    q.addListener (&host);
    loadState (q, fromXml (*xml));
    q.removeListener (&host);
    CHECK (host.nonParameterChanges == 0);
    auto st = q.getPresetManager().getStatus();
    CHECK (st.hasPreset);
    CHECK (st.name == "Drone");
    CHECK (st.bankName == "User/Bass");
    CHECK (st.bank == 3);
    CHECK (st.program == 1);
    CHECK (q.getPresetManager().isModified());
    // It is found in the library again: next goes on from it (wraps to the first).
    CHECK (q.getPresetManager().currentRef() == state::PresetRef { 2, 0 });
    REQUIRE (q.getPresetManager().next().ok);
    CHECK (q.getPresetManager().getStatus().name == "Amber");

    // Unmodified: restores unmodified.
    REQUIRE (p.getPresetManager().loadByName ("Breeze").ok);
    NocturneProcessor r;
    t.use (r);
    loadState (r, saveState (p));
    CHECK (r.getPresetManager().getStatus().name == "Breeze");
    CHECK_FALSE (r.getPresetManager().isModified());

    // A session from before #55 (no PRESET element) loads, with no preset.
    auto old = stateXml (p);
    old->removeChildElement (old->getChildByName ("PRESET"), true);
    old->setAttribute ("stateVersion", 3);
    paramOf (r, kCutoff).setValueNotifyingHost (0.1f);
    loadState (r, fromXml (*old));
    CHECK_FALSE (r.getPresetManager().getStatus().hasPreset);
    CHECK (hostValue (r, kCutoff) == 60.0f); // the values did load
    // An instance without a preset writes no PRESET element (as before #55).
    CHECK (stateXml (r)->getChildByName ("PRESET") == nullptr);

    // Junk is lenient: a bad name drops the slot; a file key outside the folders is not followed.
    auto junk = stateXml (p);
    junk->getChildByName ("PRESET")->setAttribute ("name", "");
    loadState (r, fromXml (*junk));
    CHECK_FALSE (r.getPresetManager().getStatus().hasPreset);
    junk->getChildByName ("PRESET")->setAttribute ("name", "Escape");
    junk->getChildByName ("PRESET")->setAttribute ("program", "x7");
    // A key that resolves to a listed preset is followed ...
    junk->getChildByName ("PRESET")->setAttribute ("file", "factory:amber.nocturnepreset");
    loadState (r, fromXml (*junk));
    CHECK (r.getPresetManager().currentRef() == state::PresetRef { 0, 0 });
    // ... but not when it climbs out of its folder or is absolute, even though
    // both of these name the same listed file.
    const auto amber = presetFile (t.factory, "amber").getFullPathName();
    for (const auto& key : { juce::String ("user:../factory/amber.nocturnepreset"), "user:" + amber, "factory:" + amber,
                             juce::String ("factory:sub/../../factory/amber.nocturnepreset") })
    {
        INFO (key);
        junk->getChildByName ("PRESET")->setAttribute ("file", key);
        loadState (r, fromXml (*junk));
        CHECK (r.getPresetManager().getStatus().name == "Escape");
        CHECK (r.getPresetManager().getStatus().program == 0);
        CHECK_FALSE (r.getPresetManager().currentRef().valid());
    }
}

// ============================================================== GUI: footer strip

TEST_CASE ("Preset strip: the arrows and the name drive the library; the displays follow", "[gui][preset]")
{
    JuceSession s;
    TempRoots t;
    fillLibrary (t);
    NocturneProcessor p;
    t.use (p);
    auto editor = makeEditor (p);
    auto& panel = editor->getPanel();
    auto& bar = panel.getPresetBar();

    // No preset yet.
    CHECK (bar.getBankDisplay().getText() == "--");
    CHECK (bar.getProgramDisplay().getText() == "---");
    CHECK (bar.getShownName() == "No Preset");

    click (bar.getNextButton()); // from nothing: the first preset
    CHECK (p.getPresetManager().getStatus().name == "Amber");
    CHECK (hostValue (p, kCutoff) == 40.0f);
    CHECK (bar.getBankDisplay().getText() == "1");
    CHECK (bar.getProgramDisplay().getText() == "1");
    CHECK (bar.getShownName() == "Amber");
    click (bar.getNextButton());
    CHECK (bar.getShownName() == "Breeze");
    CHECK (bar.getProgramDisplay().getText() == "2");
    click (bar.getNextButton());
    CHECK (bar.getShownName() == "Cinder");
    CHECK (bar.getBankDisplay().getText() == "2");
    CHECK (hostValue (p, kCutoff) == 80.0f);
    click (bar.getNextButton());
    click (bar.getNextButton()); // wraps
    CHECK (bar.getShownName() == "Amber");
    click (bar.getPrevButton()); // wraps back
    CHECK (bar.getShownName() == "Drone");
    CHECK (bar.getBankDisplay().getText() == "3");
    CHECK (bar.getBankDisplay().getAccessibleText() == "3 (User/Bass)");

    // An edit lights the program display's point and marks the name.
    paramOf (p, kCutoff).setValueNotifyingHost (0.3f);
    editor->refresh(); // the editor's timer
    CHECK (bar.getProgramDisplay().getText() == "1.");
    CHECK (bar.getProgramDisplay().getCells().back().point);
    CHECK (bar.getShownName() == "Drone *");
    CHECK (bar.getProgramDisplay().getAccessibleText() == "1, edited");

    // A preset that went bad: the arrow shows the reason in red and changes nothing.
    presetFile (t.factory, "amber").replaceWithText ("garbage"); // after the scan
    click (bar.getNextButton());
    CHECK (bar.getShownName().contains ("not a Nocturne preset"));
    CHECK (p.getPresetManager().getStatus().name == "Drone");
    // It stays for errorRefreshes editor refreshes (about 3 s), then the name is back.
    for (int i = 1; i < gui::PresetBar::errorRefreshes; ++i)
        editor->refresh();
    CHECK (bar.getShownName().contains ("not a Nocturne preset"));
    editor->refresh();
    CHECK (bar.getShownName() == "Drone *");

    // The name opens the browser.
    CHECK (panel.getPresetBrowser() == nullptr);
    click (bar.getNameButton());
    REQUIRE (panel.getPresetBrowser() != nullptr);
    CHECK (panel.getPresetBrowser()->isVisible());

    // Accessibility: titled, described, keyboard-focusable buttons.
    for (juce::Button* b : { &bar.getPrevButton(), &bar.getNextButton(), &bar.getNameButton() })
    {
        CHECK (b->getTitle().isNotEmpty());
        CHECK (b->getDescription().isNotEmpty());
        CHECK (b->getWantsKeyboardFocus());
        CHECK (b->isAccessible()); // a juce::Button: the button role
    }
    CHECK (bar.getBankDisplay().getTitle() == "Bank");
    CHECK (bar.getProgramDisplay().getTitle() == "Program");
}

TEST_CASE ("Preset strip: disabled without a preset manager, and with an empty library", "[gui][preset]")
{
    JuceSession s;
    TempRoots t;
    NocturneProcessor p;
    t.use (p);
    auto editor = makeEditor (p);
    auto& bar = editor->getPanel().getPresetBar();
    click (bar.getNextButton()); // nothing to load
    CHECK (bar.getShownName() == "No presets");
    CHECK_FALSE (p.getPresetManager().getStatus().hasPreset);

    gui::PresetBar orphan (nullptr, editor->getPanel().getNocturneLookAndFeel());
    CHECK_FALSE (orphan.getPrevButton().isEnabled());
    CHECK_FALSE (orphan.getNextButton().isEnabled());
    CHECK_FALSE (orphan.getNameButton().isEnabled());
}

// ============================================================== GUI: browser

TEST_CASE ("Preset browser: every button does its action; factory presets are read-only", "[gui][preset]")
{
    JuceSession s;
    TempRoots t;
    fillLibrary (t);
    NocturneProcessor p;
    t.use (p);
    auto editor = makeEditor (p);
    auto& panel = editor->getPanel();
    panel.openPresetBrowser();
    auto* br = panel.getPresetBrowser();
    REQUIRE (br != nullptr);
    CHECK (br->getBounds() == panel.getLocalBounds()); // over the whole panel
    CHECK (br->getBankList().getListBoxModel()->getNumRows() == 3);
    CHECK (br->getMessage().getText() == "4 presets");

    // Factory bank: Load works; Rename and Delete are disabled.
    br->selectBank (0);
    br->selectProgram (1);
    CHECK (br->getNameField().getText() == "Breeze");
    CHECK_FALSE (br->getButton (gui::PresetBrowser::renameId).isEnabled());
    CHECK_FALSE (br->getButton (gui::PresetBrowser::deleteId).isEnabled());
    click (br->getButton (gui::PresetBrowser::loadId));
    CHECK (p.getPresetManager().getStatus().name == "Breeze");
    CHECK (hostValue (p, kCutoff) == 60.0f);
    CHECK (br->getMessage().getText() == "Loaded Breeze");
    CHECK (br->getPresetList().getListBoxModel()->getNameForRow (1) == "2 Breeze, current");
    CHECK (br->getBankList().getListBoxModel()->getNameForRow (0) == "Factory, 2 presets, read-only");
    CHECK (panel.getPresetBar().getShownName() == "Breeze");

    // Save As from a factory bank goes into "User".
    paramOf (p, kCutoff).setValueNotifyingHost (0.4f);
    const float edited = hostValue (p, kCutoff);
    br->getNameField().setText ("Fog Bank", true);
    click (br->getButton (gui::PresetBrowser::saveAsId));
    CHECK (presetFile (t.user, "Fog Bank").existsAsFile());
    CHECK (p.getPresetManager().getStatus().name == "Fog Bank");
    CHECK (p.getPresetManager().getStatus().bankName == "User");
    CHECK (br->getSelectedBank() == 1);
    CHECK_FALSE (p.getPresetManager().isModified());
    // The same name again is refused, with the reason in red.
    click (br->getButton (gui::PresetBrowser::saveAsId));
    CHECK (br->isMessageError());
    CHECK (br->getMessage().getText().contains ("already exists"));

    // The name field keeps to 64 bytes of UTF-8, not 64 characters.
    juce::String wide;
    for (int i = 0; i < 40; ++i)
        wide += juce::String::charToString ((juce::juce_wchar) 0xe9); // two bytes each
    br->getNameField().setText (wide, true);
    // onTextChange is posted: run the message loop until it has cut the text (2 s at most, #214).
    for (int i = 0; i < 200 && br->getNameField().getText().getNumBytesAsUTF8() > 64; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
    CHECK (br->getNameField().getText().getNumBytesAsUTF8() == 64);
    CHECK (br->getNameField().getText().length() == 32);
    CHECK (br->isMessageError());
    br->getNameField().setText (juce::String::repeatedString ("n", 64), true);
    juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
    CHECK (br->getNameField().getText().length() == 64);

    // Save writes over the current user preset.
    paramOf (p, kCutoff).setValueNotifyingHost (0.9f);
    click (br->getButton (gui::PresetBrowser::saveId));
    CHECK_FALSE (br->isMessageError());
    const auto saved = state::PresetLibrary::readPreset (presetFile (t.user, "Fog Bank").getFullPathName().toStdString());
    REQUIRE (saved.ok);
    CHECK (saved.values[*state::indexOf (kCutoff)] == hostValue (p, kCutoff));
    CHECK (saved.values[*state::indexOf (kCutoff)] != edited);

    // Rename the selected user preset.
    br->selectBank (1);
    const auto fog = p.getPresetManager().getLibrary().findByName ("Fog Bank");
    br->selectProgram (fog.program);
    br->getNameField().setText ("Fog Lifting", true);
    click (br->getButton (gui::PresetBrowser::renameId));
    CHECK_FALSE (presetFile (t.user, "Fog Bank").existsAsFile());
    CHECK (presetFile (t.user, "Fog Lifting").existsAsFile());
    CHECK (p.getPresetManager().getStatus().name == "Fog Lifting"); // it was the current one
    CHECK (br->getNameField().getText() == "Fog Lifting");

    // Delete asks first: the first press only arms it.
    const auto cinder = p.getPresetManager().getLibrary().findByName ("Cinder");
    br->selectBank (cinder.bank);
    br->selectProgram (cinder.program);
    auto& del = br->getButton (gui::PresetBrowser::deleteId);
    click (del);
    CHECK (br->isDeleteArmed());
    CHECK (del.getButtonText() == "Confirm Delete");
    CHECK (presetFile (t.user, "cinder").existsAsFile());
    br->selectProgram (cinder.program == 0 ? 1 : 0); // another selection disarms
    CHECK_FALSE (br->isDeleteArmed());
    br->selectProgram (cinder.program);
    click (del);
    click (del);
    CHECK_FALSE (presetFile (t.user, "cinder").existsAsFile());
    CHECK_FALSE (p.getPresetManager().getLibrary().findByName ("Cinder").valid());
    CHECK (presetFile (t.factory, "amber").existsAsFile());

    // Keyboard: Return on a preset loads it, Escape closes.
    br->selectBank (0);
    br->selectProgram (0);
    auto* rows = br->getPresetList().getListBoxModel();
    REQUIRE (rows != nullptr);
    CHECK_FALSE (rows->getNameForRow (0).endsWith (", current"));
    CHECK (br->getPresetList().keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
    CHECK (p.getPresetManager().getStatus().name == "Amber");
    CHECK (rows->getNameForRow (0) == "1 Amber, current"); // the row follows the load
    CHECK (br->getPresetList().keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
    CHECK (br->getSelectedProgram() == 1);
    // Escape is pressed with the preset list focused: the list does not use it,
    // so it travels up the parents (as the peer dispatches it) to the browser.
    CHECK_FALSE (br->getPresetList().keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (dispatchKey (br->getPresetList(), juce::KeyPress (juce::KeyPress::escapeKey)) == br);
    CHECK_FALSE (br->isVisible());

    // Close and reopen: the current preset is selected; bad files are reported.
    presetFile (t.user, "broken").replaceWithText ("NOCTURNE-PRESET 3\nname Broken\nlpf_cutoff 1,5\n");
    panel.openPresetBrowser();
    CHECK (br->isVisible());
    CHECK (br->getSelectedBank() == 0);
    CHECK (br->getSelectedProgram() == 0);
    CHECK (br->isMessageError());
    CHECK (br->getMessage().getText() == "1 file could not be read: broken.nocturnepreset: bad value on line 3");
    click (br->getButton (gui::PresetBrowser::closeId));
    CHECK_FALSE (br->isVisible());

    // Accessibility of the parts.
    for (juce::Component* c : std::initializer_list<juce::Component*> { &br->getBankList(), &br->getPresetList(), &br->getNameField() })
    {
        CHECK (c->getTitle().isNotEmpty());
        CHECK (c->getDescription().isNotEmpty());
        CHECK (c->getWantsKeyboardFocus());
    }
    for (const char* id : { gui::PresetBrowser::loadId, gui::PresetBrowser::saveId, gui::PresetBrowser::saveAsId,
                            gui::PresetBrowser::renameId, gui::PresetBrowser::deleteId, gui::PresetBrowser::closeId })
        CHECK (br->getButton (id).getDescription().isNotEmpty());
}

TEST_CASE ("Preset browser: the footer arrows update an open browser", "[gui][preset]")
{
    JuceSession s;
    TempRoots t;
    fillLibrary (t);
    NocturneProcessor p;
    t.use (p);
    auto editor = makeEditor (p);
    auto& panel = editor->getPanel();
    panel.openPresetBrowser();
    auto* br = panel.getPresetBrowser();
    click (panel.getPresetBar().getNextButton());
    click (panel.getPresetBar().getNextButton());
    editor->refresh();
    CHECK (br->getSelectedBank() == 0);
    CHECK (br->getPresetList().getListBoxModel()->getNameForRow (1) == "2 Breeze, current");
}

// ============================================================== snapshots

TEST_CASE ("Preset strip and browser snapshots", "[gui][preset][snapshot]")
{
    JuceSession s;
    TempRoots t;
    fillLibrary (t);
    writePreset (t.factory.getChildFile ("Pads"), "evening", "Evening Haze", 70.0f);
    NocturneProcessor p;
    t.use (p);
    gui::NocturnePanel panel (p, p.getState(), gui::kPanelSections, false);
    REQUIRE (p.getPresetManager().loadByName ("Drone").ok);
    paramOf (p, pid::lpfRes).setValueNotifyingHost (0.6f); // edited: the point is lit
    panel.refreshPresets();
    {
        const auto full = renderOffscreen (panel);
        const auto area = panel.getPresetBar().getBounds().expanded (8);
        checkSnapshot (full.getClippedImage (area).createCopy(), "preset_footer.png");
    }
    panel.openPresetBrowser();
    auto* br = panel.getPresetBrowser();
    REQUIRE (br != nullptr);
    {
        const auto full = renderOffscreen (panel);
        checkSnapshot (full.getClippedImage (br->getPlateBounds().expanded (8)).createCopy(), "preset_browser.png");
    }
}
