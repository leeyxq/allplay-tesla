#include "rootd_power.h"
#include <assert.h>

static void station_startup(void) {
    RootdRadio r = {0};
    RootdStationWait *w = &r.station_wait;
    assert(!rootd_wait_station(w, STA_DOWN, 10));  // no router, no delay
    assert(!rootd_wait_station(w, STA_UNKNOWN, 11));
    assert(!rootd_wait_station(w, STA_READY, 12));
    assert(rootd_wait_station(w, STA_NO_IPV4, 100));
    assert(rootd_wait_station(w, STA_DOWN, 1000));
    assert(rootd_wait_station(w, STA_UNKNOWN, 8099));
    assert(!rootd_wait_station(w, STA_NO_IPV4, 8100) && !w->until);

    // A pre-suspend connection may not have its VLAN back at wake + 5 s.
    w->expected = true;
    assert(rootd_wait_station(w, STA_DOWN, 10000));
    assert(rootd_wait_station(w, STA_NO_IPV4, 11000));
    assert(!rootd_wait_station(w, STA_READY, 12000));
    assert(!w->expected && !w->until && !r.ap_attempts);
    assert(rootd_wait_station(w, STA_NO_IPV4, 13000));
    rootd_radio_request(&r, WAKE_BT, false);
    assert(w->until == 21000);
    rootd_radio_request(&r, WAKE_AP, false);
    assert(!w->until && !w->expected);
    assert(rootd_wait_station(w, STA_NO_IPV4, 15000));
    assert(rootd_radio_step(&r, 15100, true, false, false) == POWER_PAUSE);
    assert(!w->until);
    assert(rootd_wait_station(w, STA_NO_IPV4, 17000));
    rootd_radio_ap_ready(&r);
    assert(!w->until);

    RootdApCommand cmd = {.pending = true, .on = true, .queued = true};
    assert(rootd_ap_progress(&cmd, 0, 1000, true) == AP_START_ON);
    assert(rootd_ap_progress(&cmd, 0, 8000, true) == AP_START_ON);
    assert(!cmd.retried && !cmd.deadline);
    // An AP brought up by the vehicle during the wait needs no second request.
    assert(rootd_ap_progress(&cmd, 1, 8500, true) == AP_CONFIRMED && !cmd.pending);

    // An off immediately followed by on still needs an explicit on.
    cmd = (RootdApCommand){.pending = true, .on = true, .queued = true, .supersedes_off = true};
    assert(rootd_ap_progress(&cmd, 1, 8500, true) == AP_START_ON);
    for (int suspend = 0; suspend < 2; ++suspend) {
        r = (RootdRadio){0};
        rootd_radio_request(&r, WAKE_AP, true);
        r.manual_ap = (RootdApCommand){.pending = true, .on = true, .queued = true};
        assert(rootd_wait_station(&r.station_wait, STA_NO_IPV4, 1000));
        if (suspend) {
            assert(rootd_radio_step(&r, 2000, false, true, false) == POWER_PAUSE);
            assert(rootd_radio_step(&r, 3000, false, false, false) == POWER_RESUME);
        } else {
            rootd_radio_request(&r, WAKE_AP, false);
        }
        assert(!r.station_wait.until && !r.manual_ap.pending && !r.manual_ap.queued);
        assert(!(r.wanted & WAKE_AP) && !(r.repair & WAKE_AP));
        assert(rootd_ap_progress(&r.manual_ap, 0, 15000, true) == AP_WAIT);
    }
}

int main(void) {
    station_startup();
    RootdPower p = {0};
    assert(rootd_power_step(&p, 0, false, false, false) == POWER_SAME);
    assert(rootd_power_step(&p, 100, true, false, false) == POWER_PAUSE);
    assert(rootd_power_step(&p, 90099, false, false, false) == POWER_SAME && p.paused);
    assert(rootd_power_step(&p, 90100, false, false, false) == POWER_CONTINUE);
    assert(!p.deferred && !p.paused);
    for (long long n = 1; n <= 100; ++n) {
        long long t = n * 200000;
        assert(rootd_power_step(&p, t, false, false, true) == POWER_PAUSE);
        assert(rootd_power_step(&p, t+1, true, false, true) == POWER_SAME);
        assert(rootd_power_step(&p, t+5, false, true, true) == POWER_SAME);
        assert(rootd_power_step(&p, t+95000, false, false, true) == POWER_SAME && p.paused);
        assert(rootd_power_step(&p, t+95001, false, false, false) == POWER_RESUME);
        assert(rootd_power_step(&p, t+95002, false, false, false) == POWER_SAME && !p.paused);
        // Ordinary driver wake with no panel report. No marker required.
        assert(rootd_power_step(&p, t+96000, false, true, false) == POWER_PAUSE);
        assert(rootd_power_step(&p, t+96999, false, false, false) == POWER_SAME && p.paused);
        assert(rootd_power_step(&p, t+97000, false, false, false) == POWER_RESUME);
        assert(!p.deferred && !p.paused);
        assert(rootd_power_step(&p, t+98000, false, false, true) == POWER_PAUSE);
        assert(rootd_power_step(&p, t+99000, false, false, false) == POWER_CONTINUE);
    }
    for (unsigned i = 0; i < 100; ++i) {
        RootdRadio r = {0};
        rootd_radio_request(&r, WAKE_BT, true);
        rootd_radio_request(&r, WAKE_AP, true);
        assert(rootd_radio_step(&r, 0, false, true, false) == POWER_PAUSE);
        assert(rootd_radio_step(&r, 1000, false, false, false) == POWER_RESUME);
        assert(r.bt_due == 2000 && r.ap_due == 5000 && r.repair == 3);
        long long late = 1500 + i;
        assert(rootd_radio_step(&r, late, false, false, true) == POWER_PAUSE);
        r.ap_attempts = 2;
        if (i % 3 == 1) rootd_radio_request(&r, WAKE_AP, false);
        if (i % 3 == 2) rootd_radio_request(&r, WAKE_BT, false);
        assert(rootd_radio_step(&r, 200000, false, false, true) == POWER_SAME);
        assert(rootd_radio_step(&r, 210000, false, false, false) == POWER_CONTINUE);
        assert(r.repair == (i % 3 == 0 ? 3u : i % 3) && !r.watch);
        assert(r.repair_until == 91000 + 210000 - late);
        assert(r.ap_attempts == (i % 3 == 1 ? 0 : 2));
        r.exhausted = r.repair;
        r.repair = 0;
        assert(rootd_radio_step(&r, 211000, true, false, false) == POWER_PAUSE);
        assert(rootd_radio_step(&r, 301000, false, false, false) == POWER_CONTINUE);
        assert(!r.repair && r.exhausted && !r.watch);
    }
    RootdRadio r = {0};
    rootd_radio_request(&r, WAKE_AP, true);
    rootd_radio_step(&r, 1000, false, true, true);
    rootd_radio_request(&r, WAKE_AP, false);
    assert(rootd_radio_step(&r, 9000, false, false, false) == POWER_RESUME);
    assert(!r.repair && !r.watch && !r.wanted);
    r = (RootdRadio){.repair = WAKE_AP | WAKE_BT, .watch = WAKE_AP, .ap_attempts = 3};
    rootd_radio_ap_ready(&r);
    assert(r.repair == WAKE_BT && r.ap_attempts == 3);
    assert(!rootd_ap_retry_allowed(r.ap_attempts, 90000, 20000));
    r.watch = 0;
    rootd_radio_ap_ready(&r);
    assert(!r.ap_attempts);
    RootdApCommand cmd = rootd_ap_command(true, 0);
    assert(rootd_ap_progress(&cmd, 0, 14999, true) == AP_WAIT);
    assert(rootd_ap_progress(&cmd, 0, 15000, true) == AP_RETRY_ON);
    assert(rootd_ap_progress(&cmd, 0, 30000, true) == AP_TIMEOUT);
    assert(!cmd.pending && rootd_ap_progress(&cmd, 0, 50000, true) == AP_WAIT);
    cmd = rootd_ap_command(true, 0);
    assert(rootd_ap_progress(&cmd, -1, 15000, true) == AP_TIMEOUT);
    cmd = rootd_ap_command(true, 0);
    assert(rootd_ap_progress(&cmd, 0, 15000, false) == AP_TIMEOUT);
    cmd = rootd_ap_command(true, 0);
    assert(rootd_ap_progress(&cmd, 0, 90000, true) == AP_TIMEOUT);
    cmd = rootd_ap_command(false, 100);
    assert(rootd_ap_progress(&cmd, 1, 5000, true) == AP_WAIT);
    assert(rootd_ap_progress(&cmd, 0, 5100, true) == AP_CONFIRMED && !cmd.pending);
    assert(rootd_ap_retry_allowed(2, 90000, 89999));
    assert(!rootd_ap_retry_allowed(3, 90000, 50000));
    assert(!rootd_ap_retry_allowed(1, 90000, 90000));
    assert(rootd_ap_cycle_allowed(0, 0, 90000));
    assert(!rootd_ap_cycle_allowed(3, 90000, 1000));
    assert(!rootd_ap_cycle_allowed(0, 90000, 70000));
}
