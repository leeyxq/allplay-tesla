#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <vector>

namespace music_buffer {
using Clock = std::chrono::steady_clock;

// Target is playable stereo PCM, not an unconditional sleep. A regular
// 18-packet AAC burst at 48 kHz (384 ms) covers even the highest target.
struct Reserve {
    static constexpr auto maxWait = std::chrono::milliseconds(75);
    static constexpr unsigned samplesPerMs = 48 * 2;
    unsigned targetMs = 200;
    Clock::time_point stable{};
    bool ready(size_t samples) const { return samples >= samplesPerMs * targetMs; }
    void update(Clock::time_point now, bool xrun) {
        if (xrun) {
            targetMs = std::min(320u, targetMs + 40);
            stable = now;
        } else if (targetMs > 200 && now - stable >= std::chrono::seconds(30)) {
            targetMs -= 40;
            stable = now;
        }
    }
};

// RTP counts samples per input channel. Only bridge short, integral AAC-LC
// gaps; a seek, a timestamp reset or a long outage must never grow the queue.
struct Gap {
    uint32_t next = 0;
    bool valid = false;
    int16_t tail[2]{};
    unsigned fill(std::vector<int16_t>& pcm, uint32_t sample, int count, int hz) {
        if (pcm.size() < 2 || hz <= 0) return 0;
        const uint32_t missing = sample - next;
        const bool bridge = valid && count == 1024 && missing && missing <= 3*1024 && missing % 1024 == 0;
        next = sample + count;
        valid = count == 1024;
        if (bridge) {
            const size_t frames = (missing * 48000u + hz/2) / hz;
            const int fade = int(std::min<size_t>(240, pcm.size()/2));
            pcm.insert(pcm.begin(), frames*2, 0);
            for (int i = 0; i < fade; ++i) {
                for (int c = 0; c < 2; ++c) {
                    pcm[2*i+c] = int16_t(int(tail[c]) * (fade-1-i) / fade);
                    auto& v = pcm[2*(frames+i)+c];
                    v = int16_t(int(v) * (i+1) / fade);
                }
            }
        }
        tail[0] = pcm[pcm.size()-2];
        tail[1] = pcm.back();
        return bridge ? missing / 1024 : 0;
    }
};
}
