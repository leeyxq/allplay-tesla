#pragma once

#include <stdbool.h>
#include "rootd_state.h"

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

// Main thread only. Keep the pre-suspend intent separate from the live
// values published to the UI while the two services are coming back.
enum { WAKE_BT = 1u, WAKE_AP = 2u };

// Let the station finish association/DHCP before asking the TCU to start
// its AP. No station power commands, sleeps or changes to an existing AP.
// One fixed deadline per attempt, even if the VLAN disappears mid-lease.
typedef struct {
    long long until;
    bool expected;
} RootdStationWait;

// A queued start has not been sent to ConnMan. A pending off can still
// take effect even when the latest AP probe already reports on.
typedef struct {
    bool pending, on, retried;
    long long deadline;
    bool queued, supersedes_off;
} RootdApCommand;

static inline bool rootd_wait_station(RootdStationWait *w, WifiStation station, long long t) {
    if (station == STA_READY || (w->until && t >= w->until)) {
        *w = (RootdStationWait){0};
        return false;
    }
    if (!w->until && (w->expected || station == STA_NO_IPV4)) w->until = t + 8000;
    return w->until != 0;
}

typedef struct {
    unsigned wanted, repair, watch;
    bool ap_off_requested, ap_cycled, ap_restart, ap_link_repair;
    unsigned ap_attempts;
    RootdPower power;
    unsigned deferred, exhausted;
    long long repair_until, watch_until, bt_due, ap_due, ap_bad_since;
    long long paused_at;
    RootdStationWait station_wait;
    RootdApCommand manual_ap;
} RootdRadio;

static inline void rootd_radio_request(RootdRadio *r, unsigned bit, bool on) {
    // A new switch command supersedes only that switch's automatic work.
    r->repair &= ~bit;
    r->watch &= ~bit;
    r->deferred &= ~bit;
    r->exhausted &= ~bit;
    if (on) r->wanted |= bit;
    else r->wanted &= ~bit;
    if (bit == WAKE_AP) {
        r->station_wait = (RootdStationWait){0};
        r->manual_ap = (RootdApCommand){0};
        r->ap_off_requested = !on;
        r->ap_restart = r->ap_cycled = r->ap_link_repair = false;
        r->ap_bad_since = r->ap_due = 0;
        r->ap_attempts = 0;
    }
}

// A late quiet report can arrive after POWER_RESUME but before the
// first AP check. Preserve unfinished repairs and their remaining budget.
// A normal display transition on its own never starts a radio repair.
static inline enum PowerChange rootd_radio_step(RootdRadio *r, long long t,
                                                bool marker, bool resumed, bool quiet) {
    if (resumed) r->deferred = r->wanted;
    enum PowerChange change = rootd_power_step(&r->power, t, marker, resumed, quiet);
    if (change == POWER_PAUSE) {
        // A manual start cancelled before dispatch is not a pre-sleep AP.
        if (r->manual_ap.queued && !r->manual_ap.retried) {
            r->wanted &= ~WAKE_AP;
            r->deferred &= ~WAKE_AP;
        }
        r->manual_ap = (RootdApCommand){0};
        r->station_wait = (RootdStationWait){0};
        r->paused_at = t;
    } else if (change == POWER_CONTINUE) {
        r->repair &= r->wanted;
        r->watch = 0;
        r->ap_bad_since = 0;
        if (r->repair && r->repair_until > 0)
            r->repair_until += t - r->paused_at;
    } else if (change == POWER_RESUME) {
        r->watch = r->repair = r->deferred & r->wanted;
        r->deferred = r->exhausted = 0;
        r->repair_until = t + 90000;
        r->watch_until = t + 30000;
        r->bt_due = r->power.wake_time + 2000;
        r->ap_due = r->power.wake_time + 5000;
        r->ap_bad_since = 0;
        r->ap_cycled = r->ap_restart = r->ap_link_repair = false;
        r->ap_attempts = 0;
    }
    return change;
}

// A momentarily healthy link during the 30 s watch is not a new wake.
// Keep attempts across flapping observations until this recovery is over.
static inline void rootd_radio_ap_ready(RootdRadio *r) {
    r->station_wait = (RootdStationWait){0};
    r->ap_bad_since = 0;
    r->ap_restart = r->ap_link_repair = false;
    r->repair &= ~WAKE_AP;
    if (!(r->watch & WAKE_AP)) r->ap_attempts = 0;
}

// Manual commands are confirmed by the normal main-loop AP probe. Unknown
// state is never evidence that an on request needs to be reissued.
enum ApAction { AP_WAIT, AP_CONFIRMED, AP_START_ON, AP_RETRY_ON, AP_TIMEOUT };

static inline RootdApCommand rootd_ap_command(bool on, long long t) {
    RootdApCommand cmd = {.pending = true, .on = on, .deadline = t + (on ? 15000 : 5000)};
    return cmd;
}

static inline enum ApAction rootd_ap_progress(RootdApCommand *cmd, int observed,
                                               long long t, bool allow_retry) {
    if (!cmd->pending) return AP_WAIT;
    if (observed == (int)cmd->on && !cmd->supersedes_off) {
        *cmd = (RootdApCommand){0};
        return AP_CONFIRMED;
    }
    if (cmd->queued) return AP_START_ON;
    if (t < cmd->deadline) return AP_WAIT;
    if (allow_retry && cmd->on && !cmd->retried && observed == 0 &&
        t < cmd->deadline + 5000) {
        cmd->retried = true;
        cmd->deadline = t + 15000;
        return AP_RETRY_ON;
    }
    *cmd = (RootdApCommand){0};
    return AP_TIMEOUT;
}
