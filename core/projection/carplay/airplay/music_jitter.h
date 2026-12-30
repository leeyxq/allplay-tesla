#pragma once
#include <algorithm>
#include <chrono>
#include <cstddef>

namespace core::airplay {
// Keep the original eight-packet reorder window. Only the extension beyond
// that window can expire by time. A sparse burst must never lose a packet
// just because a 60 ms timer fired while the phone was between bursts.
struct MusicJitter {
    using Clock = std::chrono::steady_clock;
    static constexpr size_t baseline = 8;
    static constexpr size_t limit = 16;
    Clock::time_point deadline{};
    bool wait(size_t pending, Clock::time_point now, unsigned queuedMs) {
        if (pending <= baseline) return true;
        // With less than two polling intervals in reserve beyond a 20 ms
        // wait, use the original policy and feed the decoder immediately.
        if (pending > limit || queuedMs < 40) return false;
        // Freeze the deadline so newly arriving packets cannot prolong it.
        if (deadline == Clock::time_point{})
            deadline = now + std::chrono::milliseconds(std::min(queuedMs / 2, 60u));
        return now < deadline;
    }
    void clear() { deadline = {}; }
};
}
