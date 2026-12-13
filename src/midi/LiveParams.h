// Nocturne — the parameter values the audio thread plays (NOC-MIDI-001, #57).
//
// A mirror of the host parameters that received CC / NRPN values write into
// directly, on the audio thread, at the MIDI event's position. The sound then
// follows MIDI without waiting for the message thread, so offline renders and
// hosts without a message loop behave like realtime, and the result does not
// depend on the block size (voice parameters change at the event's sample;
// see PluginProcessor for the per-block parts).
//
// The host parameter (written later on the message thread, ParamMailbox) stays
// the stored value. At the start of every block, sync() copies a host value
// into the mirror when it changed since the last block (the host, the editor,
// automation or a state restore moved it), unless a received MIDI value for
// that parameter is still pending. MIDI wins while its value is pending
// (about one timer period): a host or editor write in that window is skipped
// here, and the message thread then replaces the host value with the MIDI
// one, so host and mirror end up equal. This also covers the message thread
// catching up with an older MIDI value while a newer one is pending: the
// mirror never steps back. A state restore always wins (requestFullSync).
//
// JUCE-free, allocation-free, lock-free. sync() and set() run on the audio
// thread only; the mirror is atomic so tests and the message thread may read it.
#pragma once

#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace nocturne::midi
{
template <std::size_t N>
class LiveParams
{
public:
    /** Construction: bind slot i to the host parameter's value. */
    void bind (std::size_t i, const std::atomic<float>* hostValue) noexcept
    {
        if (i >= N)
            return;
        host[i] = hostValue;
        const float v = hostValue != nullptr ? hostValue->load() : 0.0f;
        seen[i] = std::bit_cast<std::uint32_t> (v);
        live[i].store (v, std::memory_order_relaxed);
    }

    /** The value the engine reads (pointer stays valid for the object's life). */
    std::atomic<float>* get (std::size_t i) noexcept { return i < N ? &live[i] : nullptr; }
    float value (std::size_t i) const noexcept { return i < N ? live[i].load (std::memory_order_relaxed) : 0.0f; }

    /** Audio thread: a received CC / NRPN value. */
    void set (std::size_t i, float v) noexcept
    {
        if (i < N)
            live[i].store (v, std::memory_order_relaxed);
    }

    /** Any thread: the next sync() copies every host value, changed or not
        (after a state restore, which must win over earlier MIDI values). */
    void requestFullSync() noexcept { fullSync.store (true, std::memory_order_release); }

    /** Audio thread, start of a block. `pending (i)` is true while a MIDI
        value for i still waits for the message thread. */
    template <typename PendingFn>
    void sync (PendingFn&& pending) noexcept
    {
        const bool all = fullSync.exchange (false, std::memory_order_acq_rel);
        for (std::size_t i = 0; i < N; ++i)
        {
            if (host[i] == nullptr)
                continue;
            const float h = host[i]->load (std::memory_order_relaxed);
            const auto bits = std::bit_cast<std::uint32_t> (h);
            if (all)
            {
                seen[i] = bits;
                live[i].store (h, std::memory_order_relaxed);
                continue;
            }
            if (bits == seen[i])
                continue;
            seen[i] = bits;
            if (! pending (i))
                live[i].store (h, std::memory_order_relaxed);
        }
    }

private:
    std::array<std::atomic<float>, N> live {};
    std::array<const std::atomic<float>*, N> host {};
    std::array<std::uint32_t, N> seen {};
    std::atomic<bool> fullSync { false };
};
} // namespace nocturne::midi
