#include "rootd_power.h"
#include <assert.h>

int main(void) {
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
    assert(rootd_ap_retry_allowed(2, 90000, 89999));
    assert(!rootd_ap_retry_allowed(3, 90000, 50000));
    assert(!rootd_ap_retry_allowed(1, 90000, 90000));
    assert(rootd_ap_cycle_allowed(0, 0, 90000));
    assert(!rootd_ap_cycle_allowed(3, 90000, 1000));
    assert(!rootd_ap_cycle_allowed(0, 90000, 70000));
}
