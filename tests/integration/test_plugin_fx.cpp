// Integration test: effects parameters reach the chain; Off is bit-exact (NOC-FX-001).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <vector>

#include "dsp/output/MasterVolume.h"
#include "dsp/output/OutputStage.h"
#include "dsp/params/HardwareMapping.h"
#include "plugin/PluginProcessor.h"

using namespace nocturne;
namespace fx = nocturne::dsp::fx;

namespace
{
void setParam (NocturneProcessor& p, const char* id, float value)
{
    auto* param = p.getState().getParameter (id);
    REQUIRE (param != nullptr);
    param->setValueNotifyingHost (param->convertTo0to1 (value));
}

/** Renders a held chord for `blocks` blocks; returns channel 0 of the last block plus the right channel. */
juce::AudioBuffer<float> render (NocturneProcessor& p, int channels, int blocks)
{
    juce::AudioBuffer<float> buf (channels, 256);
    for (int b = 0; b < blocks; ++b)
    {
        juce::MidiBuffer midi;
        if (b == 0)
        {
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
            midi.addEvent (juce::MidiMessage::noteOn (1, 67, 0.8f), 17);
        }
        buf.clear();
        p.processBlock (buf, midi);
    }
    return buf;
}

/** Test stand-in for an effect in slot A's Chorus position: L -> 3 L, R -> R / 2. */
struct Uneven final : fx::Processor
{
    void prepare (double, int) override {}
    void reset() noexcept override {}
    void process (float* l, float* r, int n, const fx::SlotParams&, const fx::Clock&) noexcept override
    {
        for (int i = 0; i < n; ++i)
        {
            l[i] *= 3.0f;
            r[i] *= 0.5f;
        }
    }
};
fx::Factory unevenFactory()
{
    return [] (fx::Type t) -> std::unique_ptr<fx::Processor> {
        return t == fx::Type::chorus ? std::make_unique<Uneven>() : nullptr;
    };
}

void prepare (NocturneProcessor& p, int channels)
{
    p.setPlayConfigDetails (0, channels, 48000.0, 256);
    p.prepareToPlay (48000.0, 256);
}
} // namespace

TEST_CASE ("Effects parameters reach the chain at the start of each block", "[plugin][fx]")
{
    juce::ScopedJuceInitialiser_GUI init;
    NocturneProcessor p;
    prepare (p, 2);
    render (p, 2, 1);
    CHECK_FALSE (p.getEffects().isEnabled()); // default program: effects off
    CHECK (p.getEffects().getSlot (0).type == fx::Type::off);

    setParam (p, pid::fxOn, 1.0f);
    setParam (p, pid::fxAType, 3.0f);  // Chorus
    setParam (p, pid::fxAMix, 127.0f);
    setParam (p, pid::fxAParam1, 51.0f);
    setParam (p, pid::fxAParam2, 0.0f);
    setParam (p, pid::fxASync, 1.0f);
    setParam (p, pid::fxBType, 12.0f); // Plate (slot B only)
    setParam (p, pid::fxBMix, 31.75f);
    setParam (p, pid::fxBParam1, 255.0f);
    setParam (p, pid::fxBParam2, 127.0f);
    render (p, 2, 1);
    const auto& fxc = p.getEffects();
    CHECK (fxc.isEnabled());
    CHECK (fxc.getSlot (0).type == fx::Type::chorus);
    CHECK (fxc.getSlot (0).mix == 1.0f);
    CHECK (fxc.getSlot (0).param1 == Catch::Approx (0.2).margin (0.002));
    CHECK (fxc.getSlot (0).param2 == 0.0f);
    CHECK (fxc.getSlot (0).sync);
    CHECK (fxc.getSlot (1).type == fx::Type::plate);
    CHECK (fxc.getSlot (1).mix == Catch::Approx (0.25).margin (0.002));
    CHECK (fxc.getSlot (1).param1 == 1.0f);
    CHECK (fxc.getSlot (1).param2 == 1.0f);
    CHECK_FALSE (fxc.getSlot (1).sync);

    setParam (p, pid::fxOn, 0.0f);
    render (p, 2, 1);
    CHECK_FALSE (p.getEffects().isEnabled());
}

TEST_CASE ("Effects Off is bit-exact to the dry voices; On with both slots Off passes through", "[plugin][fx]")
{
    juce::ScopedJuceInitialiser_GUI init;
    for (int channels : { 2, 1 })
    {
        INFO ("channels " << channels);
        NocturneProcessor dry, wet;
        prepare (dry, channels);
        prepare (wet, channels);
        // Settings that would change the sound if the chain touched the buffer.
        for (auto* p : { &dry, &wet })
        {
            setParam (*p, pid::fxAType, 0.0f); // slot A Off (every slot-A type is implemented now)
            setParam (*p, pid::fxAMix, 127.0f);
            setParam (*p, pid::fxBType, 0.0f); // slot B Off (every type is implemented now)
            setParam (*p, pid::fxBMix, 127.0f);
        }
        setParam (wet, pid::fxOn, 1.0f); // On, but both slots Off: pass-through
        const auto a = render (dry, channels, 8);
        const auto b = render (wet, channels, 8);
        CHECK (a.getMagnitude (0, 0, 256) > 0.001f); // the voices really play
        for (int ch = 0; ch < channels; ++ch)
            CHECK (std::memcmp (a.getReadPointer (ch), b.getReadPointer (ch), 256 * sizeof (float)) == 0);
        CHECK (dry.getEffects().isBypassed());
        CHECK_FALSE (wet.getEffects().isBypassed());
    }
}

TEST_CASE ("Host blocks longer than prepared are handled (mono fold-back chunks)", "[plugin][fx]")
{
    juce::ScopedJuceInitialiser_GUI init;
    NocturneProcessor p;
    p.setPlayConfigDetails (0, 1, 48000.0, 64);
    p.prepareToPlay (48000.0, 64);
    setParam (p, pid::fxOn, 1.0f);
    juce::AudioBuffer<float> buf (1, 1000);
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
    buf.clear();
    p.processBlock (buf, midi);
    bool finite = true;
    for (int i = 0; i < 1000; ++i)
        finite = finite && std::isfinite (buf.getSample (0, i));
    CHECK (finite);
    CHECK (buf.getMagnitude (0, 900, 100) > 0.0f);
}

TEST_CASE ("Effects Off: processor output is bit-identical to the voices rendered alone", "[plugin][fx]")
{
    // The test chord stays below the output stage's knee (-1 dBFS), where the
    // stage is the identity; above it the processor output would be rounded off.
    juce::ScopedJuceInitialiser_GUI init;
    for (int channels : { 2, 1 })
    {
        INFO ("channels " << channels);
        NocturneProcessor p;
        prepare (p, channels);
        setParam (p, pid::fxAType, 3.0f);
        setParam (p, pid::fxAMix, 127.0f);
        const auto out = render (p, channels, 1);

        // Reference: the engine alone, with the processor's own parameter values
        // (as stored by the host parameters) and the same events.
        state::ParamValues values {};
        for (std::size_t i = 0; i < state::kParamCount; ++i)
            values[i] = p.getState().getRawParameterValue (state::kParams[i].id)->load();
        const auto params = dsp::hw::toSynthParams (state::toHardwareValues (values));
        dsp::SynthEngine e;
        e.prepare (48000.0, 256);
        e.setParams (params);
        std::vector<float> l (256, 0.0f), r (256, 0.0f);
        float* rp = channels > 1 ? r.data() : l.data();
        const float vel = juce::MidiMessage::noteOn (1, 60, 0.8f).getFloatVelocity(); // 7-bit MIDI velocity
        e.noteOn (60, vel);
        e.setParams (params);
        e.render (l.data(), rp, 17);
        e.noteOn (67, vel);
        e.setParams (params);
        e.render (l.data() + 17, rp + 17, 256 - 17);
        CHECK (out.getMagnitude (0, 0, 256) > 0.001f);
        CHECK (std::memcmp (out.getReadPointer (0), l.data(), 256 * sizeof (float)) == 0);
        if (channels > 1)
            CHECK (std::memcmp (out.getReadPointer (1), r.data(), 256 * sizeof (float)) == 0);
    }
}

TEST_CASE ("Distortion: the voices go through fx::Distortion before the effects", "[plugin][fx][dist]")
{
    // NOC-DSP-DIST-001: distortion 127 -> the summed voices processed by
    // fx::Distortion at amount 1, then Master Volume (at the outputs, #150),
    // then the output stage; bit for bit against the engine (its own volume
    // stage off), a standalone Distortion and a standalone MasterVolume.
    // Default 0 is covered by the test above.
    juce::ScopedJuceInitialiser_GUI init;
    for (int channels : { 2, 1 })
    {
        INFO ("channels " << channels);
        NocturneProcessor p;
        setParam (p, pid::distortion, 127.0f); // before prepare: no fade-in
        prepare (p, channels);
        CHECK_FALSE (p.getDistortion().isBypassed());
        const auto out = render (p, channels, 1);

        state::ParamValues values {};
        for (std::size_t i = 0; i < state::kParamCount; ++i)
            values[i] = p.getState().getRawParameterValue (state::kParams[i].id)->load();
        const auto params = dsp::hw::toSynthParams (state::toHardwareValues (values));
        dsp::SynthEngine e;
        e.prepare (48000.0, 256);
        e.setApplyMasterVolume (false);
        e.setParams (params);
        std::vector<float> l (256, 0.0f), r (256, 0.0f);
        float* rp = channels > 1 ? r.data() : l.data();
        const float vel = juce::MidiMessage::noteOn (1, 60, 0.8f).getFloatVelocity();
        e.noteOn (60, vel);
        e.setParams (params);
        e.render (l.data(), rp, 17);
        e.noteOn (67, vel);
        e.setParams (params);
        e.render (l.data() + 17, rp + 17, 256 - 17);
        const std::vector<float> dry = l;
        fx::Distortion d;
        d.setAmount (1.0);
        d.prepare (48000.0);
        d.process (l.data(), rp, 256);
        dsp::MasterVolume vol;
        vol.prepare (48000.0, params.masterVolume);
        vol.process (l.data(), rp, 256);
        dsp::OutputStage::process (l.data(), 256);
        if (channels > 1)
            dsp::OutputStage::process (r.data(), 256);

        CHECK (out.getMagnitude (0, 0, 256) > 0.001f);
        CHECK (std::memcmp (out.getReadPointer (0), l.data(), 256 * sizeof (float)) == 0);
        if (channels > 1)
            CHECK (std::memcmp (out.getReadPointer (1), r.data(), 256 * sizeof (float)) == 0);
        double diff = 0.0; // and it is not the dry signal
        for (int i = 0; i < 256; ++i)
            diff = std::max (diff, (double) std::abs (out.getReadPointer (0)[i] - dry[(size_t) i]));
        CHECK (diff > 0.01);
    }
}

TEST_CASE ("With a real effect: On changes the sound as expected, Off is bit-exact", "[plugin][fx]")
{
    juce::ScopedJuceInitialiser_GUI init;
    for (int channels : { 2, 1 })
    {
        INFO ("channels " << channels);
        NocturneProcessor dry, wet, off;
        wet.setEffectFactory (unevenFactory());
        off.setEffectFactory (unevenFactory());
        for (auto* p : { &dry, &wet, &off })
        {
            prepare (*p, channels);
            setParam (*p, pid::fxAType, 3.0f); // Chorus slot -> Uneven
            setParam (*p, pid::fxAMix, 127.0f);
        }
        setParam (wet, pid::fxOn, 1.0f);
        const auto d = render (dry, channels, 8); // last block: ramps long settled
        const auto w = render (wet, channels, 8);
        const auto o = render (off, channels, 8);
        CHECK (d.getMagnitude (0, 0, 256) > 0.001f);
        // Off with an effect loaded: buffer untouched (true bypass through the plug-in).
        for (int ch = 0; ch < channels; ++ch)
            CHECK (std::memcmp (d.getReadPointer (ch), o.getReadPointer (ch), 256 * sizeof (float)) == 0);
        // On: stereo L x3, R x0.5; mono folds (3 x + 0.5 x) / 2 = 1.75 x.
        bool ok = true;
        for (int i = 0; i < 256; ++i)
        {
            const float x = d.getSample (0, i);
            if (channels == 2)
                ok = ok && std::abs (w.getSample (0, i) - 3.0f * x) <= 1e-6f
                        && std::abs (w.getSample (1, i) - 0.5f * d.getSample (1, i)) <= 1e-6f;
            else
                ok = ok && std::abs (w.getSample (0, i) - 1.75f * x) <= 1e-6f;
        }
        CHECK (ok);
    }
}

TEST_CASE ("Mono: a host block longer than prepared is processed in every chunk", "[plugin][fx]")
{
    juce::ScopedJuceInitialiser_GUI init;
    NocturneProcessor dry, wet;
    wet.setEffectFactory (unevenFactory());
    for (auto* p : { &dry, &wet })
    {
        p->setPlayConfigDetails (0, 1, 48000.0, 64);
        p->prepareToPlay (48000.0, 64);
        setParam (*p, pid::fxAType, 3.0f);
        setParam (*p, pid::fxAMix, 127.0f);
    }
    setParam (wet, pid::fxOn, 1.0f);
    juce::AudioBuffer<float> a (1, 1000), b (1, 1000);
    for (auto [p, buf] : { std::pair { &dry, &a }, std::pair { &wet, &b } })
    {
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
        buf->clear();
        p->processBlock (*buf, midi);
    }
    bool ok = true;
    for (int i = 600; i < 1000; ++i) // past the 10 ms fade-in, in later 64-sample chunks
        ok = ok && std::abs (b.getSample (0, i) - 1.75f * a.getSample (0, i)) <= 1e-6f;
    CHECK (ok);
    CHECK (a.getMagnitude (0, 600, 400) > 0.001f);
}

TEST_CASE ("processBlock before prepareToPlay with Effects On does not crash or hang", "[plugin][fx]")
{
    juce::ScopedJuceInitialiser_GUI init;
    for (int channels : { 2, 1 })
    {
        NocturneProcessor p;
        p.setEffectFactory (unevenFactory());
        p.setPlayConfigDetails (0, channels, 48000.0, 256);
        setParam (p, pid::fxOn, 1.0f);
        setParam (p, pid::fxAType, 3.0f);
        juce::AudioBuffer<float> buf (channels, 256);
        buf.clear();
        juce::MidiBuffer midi;
        p.processBlock (buf, midi);
        CHECK (buf.getMagnitude (0, 0, 256) == 0.0f);
    }
}

TEST_CASE ("Shipped effects (all slot-A types): audible when On, bit-exact dry when Off", "[plugin][fx][ddl][bbd][cho][ph][fl][ring]")
{
    juce::ScopedJuceInitialiser_GUI init;
    for (float type : { 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f }) // BBD, Digital Delay, Chorus, Phasers 1-3, Ring mod, Flangers 1-2
    {
    INFO ("type " << type);
    NocturneProcessor dry, on, off; // default factory: the shipped algorithms
    for (auto* p : { &dry, &on, &off })
    {
        prepare (*p, 2);
        setParam (*p, pid::fxAType, type); // 1 = BBD, 2 = Digital Delay, 3 = Chorus, 4-6 = Phasers, 7 = Ring mod, 8-9 = Flangers
        setParam (*p, pid::fxAMix, 127.0f);
        setParam (*p, pid::fxAParam1, 20.0f); // short time: echoes inside the 2048 rendered samples
        setParam (*p, pid::fxAParam2, 64.0f);
    }
    setParam (on, pid::fxOn, 1.0f);
    const auto d = render (dry, 2, 8);
    const auto w = render (on, 2, 8);
    const auto o = render (off, 2, 8);
    CHECK (on.getEffects().isImplemented (static_cast<dsp::fx::Type> ((int) type)));
    for (int ch = 0; ch < 2; ++ch)
        CHECK (std::memcmp (d.getReadPointer (ch), o.getReadPointer (ch), 256 * sizeof (float)) == 0);
    CHECK (std::memcmp (d.getReadPointer (0), w.getReadPointer (0), 256 * sizeof (float)) != 0);
    bool finite = true;
    for (int i = 0; i < 256; ++i)
        finite = finite && std::isfinite (w.getSample (0, i));
    CHECK (finite);
    CHECK (w.getMagnitude (0, 0, 256) > 0.001f);
    CHECK (on.getTailLengthSeconds() >= 1.0);
    }
}

TEST_CASE ("Hall, room, plate and spring reverbs in slot B: audible when On, bit-exact dry when Off, tail reported", "[plugin][fx][reverb]")
{
    juce::ScopedJuceInitialiser_GUI init;
    for (float type : { 10.0f, 11.0f, 12.0f, 13.0f }) // Hall, Room, Plate, Spring
    {
        INFO ("type " << type);
        NocturneProcessor dry, on, off;
        for (auto* p : { &dry, &on, &off })
        {
            prepare (*p, 2);
            setParam (*p, pid::fxBType, type);
            setParam (*p, pid::fxBMix, 127.0f);
            setParam (*p, pid::fxBParam1, 64.0f);
            setParam (*p, pid::fxBParam2, 64.0f);
        }
        setParam (on, pid::fxOn, 1.0f);
        const auto d = render (dry, 2, 8);
        const auto w = render (on, 2, 8);
        const auto o = render (off, 2, 8);
        CHECK (on.getEffects().isImplemented (static_cast<dsp::fx::Type> ((int) type)));
        for (int ch = 0; ch < 2; ++ch)
            CHECK (std::memcmp (d.getReadPointer (ch), o.getReadPointer (ch), 256 * sizeof (float)) == 0);
        CHECK (std::memcmp (d.getReadPointer (0), w.getReadPointer (0), 256 * sizeof (float)) != 0);
        bool finite = true;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < w.getNumSamples(); ++i)
                finite = finite && std::isfinite (w.getSample (ch, i));
        CHECK (finite);
        CHECK (w.getMagnitude (0, 0, w.getNumSamples()) > 0.001f);
        CHECK (on.getTailLengthSeconds() >= 8.0); // the longest hall
    }
}

TEST_CASE ("The effects see the lowest held note (ring mod tracking context)", "[plugin][fx][ring]")
{
    juce::ScopedJuceInitialiser_GUI init;
    NocturneProcessor p;
    prepare (p, 2);
    juce::AudioBuffer<float> buf (2, 256);
    auto block = [&] (juce::MidiBuffer midi) {
        buf.clear();
        p.processBlock (buf, midi);
        return p.getLastFxClock().lowestNote;
    };
    CHECK (block ({}) == -1);
    juce::MidiBuffer on;
    on.addEvent (juce::MidiMessage::noteOn (1, 64, 0.8f), 0);
    on.addEvent (juce::MidiMessage::noteOn (1, 45, 0.8f), 10);
    on.addEvent (juce::MidiMessage::noteOn (1, 52, 0.8f), 20);
    CHECK (block (on) == 45);
    CHECK (p.getLastFxClock().bpm > 0.0);
    juce::MidiBuffer off;
    off.addEvent (juce::MidiMessage::noteOff (1, 45), 0);
    CHECK (block (off) == 45); // 45 was still held when this block began
    CHECK (block ({}) == 52);
    juce::MidiBuffer allOff;
    allOff.addEvent (juce::MidiMessage::noteOff (1, 52), 0);
    allOff.addEvent (juce::MidiMessage::noteOff (1, 64), 0);
    CHECK (block (allOff) == 52);
    CHECK (block ({}) == -1);
    // a note that starts and ends inside one block still counts
    juce::MidiBuffer shortNote;
    shortNote.addEvent (juce::MidiMessage::noteOn (1, 40, 0.8f), 10);
    shortNote.addEvent (juce::MidiMessage::noteOff (1, 40), 200);
    CHECK (block (shortNote) == 40);
    CHECK (block ({}) == -1);
    // lowest at any moment: 48 held, 36 played and released in the block -> 36
    juce::MidiBuffer hold48;
    hold48.addEvent (juce::MidiMessage::noteOn (1, 48, 0.8f), 0);
    CHECK (block (hold48) == 48);
    juce::MidiBuffer blip36;
    blip36.addEvent (juce::MidiMessage::noteOn (1, 36, 0.8f), 50);
    blip36.addEvent (juce::MidiMessage::noteOff (1, 36), 100);
    CHECK (block (blip36) == 36);
    CHECK (block ({}) == 48);
}
