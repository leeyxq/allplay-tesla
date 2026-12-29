#pragma once

#include <stdbool.h>

// Main-thread policy, monotonic milliseconds. A suspend marker by itself
// must never cause a radio restore. A real wake can be maintenance-only.
typedef struct {
    long long freeze_until, wake_time;
    bool paused, deferred;
} RootdPower;

enum PowerChange { POWER_SAME, POWER_PAUSE, POWER_CONTINUE, POWER_RESUME };

static inline enum PowerChange rootd_power_step(RootdPower *p, long long now,
                                                bool marker, bool resumed, bool quiet) {
    if (marker) p->freeze_until = now + 90000;
    if (resumed) {
        p->freeze_until = 0;
        p->wake_time = now;
        p->deferred = true;
    }
    // Give the verified input link a chance to publish the new panel state.
    // This expires before the old 2 s / 5 s radio deadlines on a normal wake.
    bool pause = quiet || now < p->freeze_until || (p->deferred && now - p->wake_time < 1000);
    bool was = p->paused;
    p->paused = pause;
    if (pause) return was ? POWER_SAME : POWER_PAUSE;
    if (p->deferred) {
        p->deferred = false;
        return POWER_RESUME;
    }
    return was ? POWER_CONTINUE : POWER_SAME;
}

// A failed repair must not keep the wake window alive indefinitely.
static inline bool rootd_repair_expired(long long deadline, long long now) {
    return deadline > 0 && now >= deadline;
}

static inline bool rootd_ap_retry_allowed(unsigned attempts, long long deadline, long long now) {
    return attempts < 3 && !rootd_repair_expired(deadline, now);
}

// Never start the off half of a recovery cycle with no time or attempts
// left for the on half. A native AP can take 13 seconds to settle.
static inline bool rootd_ap_cycle_allowed(unsigned attempts, long long deadline, long long now) {
    return rootd_ap_retry_allowed(attempts, deadline, now + 20000);
}
