#include "music_buffer.h"
#include "airplay/music_jitter.h"
#include <cassert>

int main() {
    using namespace std::chrono_literals;
    using namespace music_buffer;
    const auto t = Clock::time_point{};
    Reserve reserve;
    assert(reserve.targetMs == 200 && Reserve::maxWait == 75ms);
    for (unsigned i = 1; i <= 9; ++i) {
        reserve.update(t + i*1s, true);
        assert(reserve.targetMs == std::min(320u, 200 + i*40));
        assert(reserve.ready(17*1024*2)); // even before counting the current block
        assert(!reserve.ready(1024*2));
        assert(!reserve.ready(reserve.targetMs * 96 - 1));
        assert(reserve.ready(reserve.targetMs * 96));
    }
    reserve.update(t + 38s, false);
    assert(reserve.targetMs == 320);
    for (int i = 1; i <= 5; ++i) {
        reserve.update(t + 9s + i*30s, false);
        assert(reserve.targetMs == unsigned(std::max(200, 320 - i*40)));
    }

    core::airplay::MusicJitter jitter;
    assert(jitter.wait(1,t,0) && jitter.wait(1,t+80ms,0));
    assert(jitter.wait(8,t+384ms,0));
    // The extended wait starts when a ninth packet would have forced
    // the original implementation to skip. No extension by later arrivals.
    assert(!jitter.wait(9,t+385ms,0) && !jitter.wait(9,t+385ms,39));
    assert(jitter.wait(9,t+385ms,40) && jitter.wait(10,t+395ms,40));
    assert(!jitter.wait(10,t+405ms,384));
    jitter.clear();
    assert(jitter.wait(9,t,90) && jitter.wait(16,t+44ms,90));
    assert(!jitter.wait(16,t+45ms,90));
    jitter.clear();
    assert(jitter.wait(16,t,384) && !jitter.wait(17,t+1ms,384));
    assert(!jitter.wait(16,t+5ms,21)); // playout needs the packets now
    assert(!jitter.wait(16,t+60ms,384));

    Gap g;
    std::vector<int16_t> block(2048, 24000);
    assert(!g.fill(block, 0xfffffc00u, 1024, 48000));
    assert(!g.fill(block, 0, 1024, 48000)); // timestamp wrap
    block.assign(2048, -24000);
    assert(g.fill(block, 2048, 1024, 48000) == 1);
    assert(block.size() == 4096 && block[0] == 23900 && block[478] == 0);
    assert(block[2047] == 0 && block[2048] == -100 && block.back() == -24000);
    block.assign(2048, 16000);
    assert(g.fill(block, 6144, 1024, 48000) == 3 && block.size() == 8192);
    block.assign(2048, 0);
    assert(!g.fill(block, 11264, 1024, 48000)); // long outage
    assert(!g.fill(block, 77, 1024, 48000)); // seek
    assert(!g.fill(block, 1102, 1024, 48000)); // fractional gap
    assert(block.size() == 2048);
    g = {};
    assert(!g.fill(block, 0, 1024, 44100));
    assert(g.fill(block, 2048, 1024, 44100) == 1 && block.size() == 2048+2*1115);
}
