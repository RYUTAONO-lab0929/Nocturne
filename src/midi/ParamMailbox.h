// Nocturne — audio-thread to message-thread parameter mailbox (NOC-MIDI-001, #57).
//
// One slot per parameter: the audio thread posts the latest received value
// (wait-free: two atomic stores, no allocation, no lock), the message thread
// takes every slot that changed and writes it to the host parameter. A burst
// of values for one parameter between two takes collapses to the newest one,
// so the mailbox cannot overflow and never drops the final value.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>

namespace nocturne::midi
{
template <std::size_t N>
class ParamMailbox
{
public:
    /** Audio thread. */
    void post (std::size_t index, float value) noexcept
    {
        if (index >= N)
            return;
        slots[index].value.store (value, std::memory_order_relaxed);
        slots[index].pending.store (true, std::memory_order_release);
    }

    /** Audio thread: the value posted and not yet taken, so a CC 96 / 97 step
        builds on the previous step even before the message thread ran. */
    bool peek (std::size_t index, float& value) const noexcept
    {
        if (index >= N || ! slots[index].pending.load (std::memory_order_acquire))
            return false;
        value = slots[index].value.load (std::memory_order_relaxed);
        return true;
    }

    /** Message thread: calls fn (index, value) for every pending slot; returns how many. */
    template <typename Fn>
    int take (Fn&& fn)
    {
        int n = 0;
        for (std::size_t i = 0; i < N; ++i)
            if (slots[i].pending.exchange (false, std::memory_order_acq_rel))
            {
                // A post racing in after the exchange sets pending again: the
                // newer value is written now and once more at the next take.
                fn (i, slots[i].value.load (std::memory_order_relaxed));
                ++n;
            }
        return n;
    }

    /** Drops everything pending (any thread; used before a state restore). */
    void clear() noexcept
    {
        for (auto& s : slots)
            s.pending.store (false, std::memory_order_release);
    }

private:
    struct Slot
    {
        std::atomic<float> value { 0.0f };
        std::atomic<bool> pending { false };
    };
    std::array<Slot, N> slots {};
};
} // namespace nocturne::midi
