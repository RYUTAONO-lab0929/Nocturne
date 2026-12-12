// Nocturne effects framework (NOC-FX-001). Two slots in series, A then B; reverbs
// only in B; per-slot Mix, Param 1, Param 2 and Clock Sync; one On/Off switch with
// true bypass (DOCUMENTED, OM p.28-31; see docs/research/EFFECTS_MODEL.md).
//
// Nocturne choices (INFERRED, documented in docs/specs/EFFECTS.md):
// - Mix is a linear dry/wet crossfade inside each slot: out = dry + (wet - dry) * mix.
// - Off, and types whose algorithm is not implemented yet, pass the signal through.
// - Switching On/Off, a slot's type, or Mix is ramped (no clicks); once the chain
//   is Off and its fade has finished, process() returns without touching the
//   buffers, so the output is bit-identical to the dry path (true bypass).
// - Turning the chain on, or changing a slot's type, starts the effect from
//   silence (reset), so no stale tail from an earlier setting is heard.
// All memory is allocated in prepare(); process() never allocates.
// Threading: setSlot()/setEnabled() are not lock-free with respect to process();
// call them on the audio thread (e.g. at the start of the block).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace nocturne::dsp::fx
{
/** Effect types in manual order (OM p.29-30). Index order is a Nocturne choice:
    the NRPN select ranges in the manual conflict with the type lists. */
enum class Type
{
    off = 0,
    bbd, ddl, chorus, phaser1, phaser2, phaser3, ringMod, flanger1, flanger2, // A and B
    hall, room, plate, spring,                                                // B only
    count
};
inline constexpr int kTypeCount = static_cast<int> (Type::count);
inline constexpr int kSlotATypeCount = static_cast<int> (Type::hall); // Off + 9 (OM p.29)
inline constexpr int kSlotBTypeCount = kTypeCount;                    // Off + 13 (OM p.30)

inline bool isReverb (Type t) noexcept { return t >= Type::hall && t < Type::count; }
inline bool allowedInSlot (int slot, Type t) noexcept
{
    return t >= Type::off && t < Type::count && ! (slot == 0 && isReverb (t));
}

/** Values the panel sends to one slot. Ranges follow the NRPN table (OM p.80). */
struct SlotParams
{
    Type type = Type::off;
    float mix = 0.0f;    // 0..1 (panel 0-127)
    float param1 = 0.0f; // 0..1 (panel 0-255)
    float param2 = 0.0f; // 0..1 (panel 0-127)
    bool sync = false;   // delays: time follows the clock (OM p.31)
};

/** Musical clock handed to effects (from HostClock). */
struct Clock
{
    double bpm = 120.0;
    /** Lowest MIDI note held (key or sustain pedal) at any moment of the
        block, -1 if none: the ring modulator's low-note tracking reads it
        (NOC-FX-RING). Per block, so tracking follows notes at block rate. */
    int lowestNote = -1;
};

/** One effect algorithm. Implementations allocate in prepare() only. */
class Processor
{
public:
    virtual ~Processor() = default;
    virtual void prepare (double sampleRate, int maxBlock) = 0;
    /** Clear all internal state (delay lines, filters) to silence. */
    virtual void reset() noexcept = 0;
    /** Replace l/r (n samples) with the fully wet signal. */
    virtual void process (float* l, float* r, int n, const SlotParams& p, const Clock& c) noexcept = 0;
};

/** Creates the processor for a type, or nullptr if it is not implemented (pass-through). */
using Factory = std::function<std::unique_ptr<Processor> (Type)>;

/** Linear ramp that lands exactly on its target (needed for bit-exact end states). */
class Ramp
{
public:
    void prepare (double sampleRate, double seconds, float initial) noexcept
    {
        steps = std::max (1, static_cast<int> (std::lround (seconds * sampleRate)));
        snap (initial);
    }
    void snap (float v) noexcept { current = target = v; remaining = 0; }
    void setTarget (float t) noexcept
    {
        if (t == target)
            return;
        target = t;
        remaining = steps;
        step = (target - current) / static_cast<float> (steps);
    }
    float next() noexcept
    {
        if (remaining > 0 && --remaining == 0)
            current = target;
        else if (remaining > 0)
            current += step;
        return current;
    }
    bool isSteady() const noexcept { return remaining == 0; }
    float value() const noexcept { return current; }
    float getTarget() const noexcept { return target; }

private:
    int steps = 1, remaining = 0;
    float current = 0.0f, target = 0.0f, step = 0.0f;
};

class EffectsChain
{
public:
    static constexpr double kFadeSeconds = 0.010; // On/Off, type change and Mix ramps

    /** Allocates every processor the factory provides, for both slots, and scratch
        buffers. The factory is kept, so a later prepare() without one (new sample
        rate or block size) rebuilds the same effects. */
    void prepare (double sampleRate, int maxBlock, const Factory& newFactory = {})
    {
        if (newFactory)
            factory = newFactory;
        maxBlockSize = std::max (1, maxBlock);
        for (int s = 0; s < 2; ++s)
        {
            auto& slot = slots[(size_t) s];
            for (int t = 0; t < kTypeCount; ++t)
            {
                auto& proc = slot.procs[(size_t) t];
                proc.reset();
                if (factory && t != 0 && allowedInSlot (s, static_cast<Type> (t)))
                    proc = factory (static_cast<Type> (t));
                if (proc)
                    proc->prepare (sampleRate, maxBlockSize);
            }
            slot.dryL.assign ((size_t) maxBlockSize, 0.0f);
            slot.dryR.assign ((size_t) maxBlockSize, 0.0f);
            slot.active = slot.wanted.type;
            slot.mix.prepare (sampleRate, kFadeSeconds, slot.wanted.mix);
            slot.level.prepare (sampleRate, kFadeSeconds, 1.0f);
        }
        chainDryL.assign ((size_t) maxBlockSize, 0.0f);
        chainDryR.assign ((size_t) maxBlockSize, 0.0f);
        enable.prepare (sampleRate, kFadeSeconds, on ? 1.0f : 0.0f);
        resetAll();
    }

    /** Global On/Off (OM p.28, p.31). */
    void setEnabled (bool shouldBeOn) noexcept
    {
        // From fully off: start from silence with the current settings (no stale
        // tails, no 10 ms of a type chosen before the switch). Turning back on in
        // the middle of the fade-out keeps the running state, so nothing clicks.
        if (shouldBeOn && ! on && enable.value() == 0.0f)
        {
            resetAll();
            for (auto& s : slots)
            {
                s.active = s.wanted.type;
                s.level.snap (1.0f);
                s.mix.snap (s.wanted.mix);
            }
        }
        on = shouldBeOn;
        enable.setTarget (on ? 1.0f : 0.0f);
    }
    bool isEnabled() const noexcept { return on; }

    /** Panel values for slot 0 (A) or 1 (B). A type not allowed in the slot
        (a reverb in A, or out of range) is treated as Off; returns false then. */
    bool setSlot (int slot, SlotParams p) noexcept
    {
        if (slot < 0 || slot > 1)
            return false;
        const bool ok = allowedInSlot (slot, p.type);
        if (! ok)
            p.type = Type::off;
        p.mix = std::clamp (std::isfinite (p.mix) ? p.mix : 0.0f, 0.0f, 1.0f);
        p.param1 = std::clamp (std::isfinite (p.param1) ? p.param1 : 0.0f, 0.0f, 1.0f);
        p.param2 = std::clamp (std::isfinite (p.param2) ? p.param2 : 0.0f, 0.0f, 1.0f);
        auto& s = slots[(size_t) slot];
        s.wanted = p;
        s.mix.setTarget (p.mix);
        return ok;
    }
    const SlotParams& getSlot (int slot) const noexcept { return slots[(size_t) std::clamp (slot, 0, 1)].wanted; }
    Type activeType (int slot) const noexcept { return slots[(size_t) std::clamp (slot, 0, 1)].active; }
    bool isImplemented (Type t) const noexcept { return slots[1].procs[(size_t) t] != nullptr; }

    /** True when the last process() call left the buffers untouched. */
    bool isBypassed() const noexcept { return ! on && enable.isSteady() && enable.value() == 0.0f; }

    /** In-place stereo processing, any n (split internally into maxBlock pieces). */
    void process (float* l, float* r, int n, const Clock& clock = {}) noexcept
    {
        if (isBypassed() || chainDryL.empty())
            return; // true bypass: bit-identical dry path (also before prepare())
        for (int start = 0; start < n; start += maxBlockSize)
            processBlock (l + start, r + start, std::min (maxBlockSize, n - start), clock);
    }

private:
    struct Slot
    {
        std::array<std::unique_ptr<Processor>, kTypeCount> procs;
        SlotParams wanted;
        Type active = Type::off;
        Ramp mix, level; // level ducks the wet part while the type changes
        std::vector<float> dryL, dryR;
    };

    void resetAll() noexcept
    {
        for (auto& s : slots)
            for (auto& p : s.procs)
                if (p)
                    p->reset();
    }

    void processBlock (float* l, float* r, int n, const Clock& clock) noexcept
    {
        std::copy (l, l + n, chainDryL.begin());
        std::copy (r, r + n, chainDryR.begin());
        for (int s = 0; s < 2; ++s)
            processSlot (slots[(size_t) s], l, r, n, clock);
        for (int i = 0; i < n; ++i)
        {
            const float g = enable.next();
            l[i] = chainDryL[(size_t) i] + (l[i] - chainDryL[(size_t) i]) * g;
            r[i] = chainDryR[(size_t) i] + (r[i] - chainDryR[(size_t) i]) * g;
        }
    }

    void processSlot (Slot& s, float* l, float* r, int n, const Clock& clock) noexcept
    {
        // Type change: duck the wet part to 0, switch and reset, bring it back.
        if (s.wanted.type != s.active)
        {
            if (s.procs[(size_t) s.active] == nullptr)
                s.level.snap (0.0f); // nothing audible to fade out
            s.level.setTarget (0.0f);
            if (s.level.value() == 0.0f && s.level.isSteady())
            {
                s.active = s.wanted.type;
                if (auto& p = s.procs[(size_t) s.active])
                    p->reset();
                s.level.setTarget (1.0f);
            }
        }
        else
            s.level.setTarget (1.0f);

        auto* proc = s.procs[(size_t) s.active].get();
        if (proc == nullptr) // Off or not implemented: wet == dry, nothing to mix
        {
            for (int i = 0; i < n; ++i)
            {
                s.mix.next();
                s.level.next();
            }
            return;
        }
        std::copy (l, l + n, s.dryL.begin());
        std::copy (r, r + n, s.dryR.begin());
        SlotParams p = s.wanted;
        p.type = s.active;
        proc->process (l, r, n, p, clock);
        for (int i = 0; i < n; ++i)
        {
            const float w = s.mix.next() * s.level.next();
            l[i] = s.dryL[(size_t) i] + (l[i] - s.dryL[(size_t) i]) * w;
            r[i] = s.dryR[(size_t) i] + (r[i] - s.dryR[(size_t) i]) * w;
        }
    }

    std::array<Slot, 2> slots;
    Factory factory;
    std::vector<float> chainDryL, chainDryR;
    Ramp enable;
    bool on = false;
    int maxBlockSize = 512;
};

// ---------------------------------------------------------------- delay sync
/** Synced delay lengths in beats, in the order printed in the manual (OM p.31).
    The manual prints 1 beat for "4t" and 1/2 beat for "8t"; read as typos and
    corrected to triplets (2/3 and 1/3 beat) — INFERRED. */
inline constexpr double kDelaySyncBeats[] = { 4.0, 3.0, 2.0, 2.0 / 3.0, 1.5, 1.0, 0.75, 0.5, 1.0 / 3.0, 0.375, 0.25 };
inline constexpr int kDelaySyncCount = static_cast<int> (sizeof (kDelaySyncBeats) / sizeof (kDelaySyncBeats[0]));

/** Param 1 (0..1) -> sync division index: equal ranges (mapping UNVERIFIED, INFERRED). */
inline int delaySyncIndex (float param1) noexcept
{
    const float p = std::clamp (std::isfinite (param1) ? param1 : 0.0f, 0.0f, 1.0f);
    return std::min (kDelaySyncCount - 1, static_cast<int> (p * kDelaySyncCount));
}

/** Synced delay time in seconds, at most 1 s: longer values are halved until
    they fit (DOCUMENTED, OM p.31). */
inline double delaySyncSeconds (int index, double bpm) noexcept
{
    const double beats = kDelaySyncBeats[std::clamp (index, 0, kDelaySyncCount - 1)];
    double t = beats * 60.0 / std::clamp (std::isfinite (bpm) ? bpm : 120.0, 30.0, 250.0);
    while (t > 1.0)
        t *= 0.5;
    return t;
}
} // namespace nocturne::dsp::fx
