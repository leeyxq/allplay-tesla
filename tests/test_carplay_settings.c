#include "settings.h"
#include <assert.h>

// Exercise the actual click routing at unit scale. No D-Bus or X server.
int main(void) {
    AllPlaySettings s = {.native=true, .open=true, .restore_seconds=5};
    assert(settings_scroll(&s, 1180, 940, 9999));
    const int y = 846 + 40 - s.scroll_y;
    assert(settings_hit(&s,1180,940,500,y) == SETTINGS_SIM_SHARE_ON);
    assert(settings_hit(&s,1180,940,500,y+80) == SETTINGS_FIXED_SIZE);
    assert(settings_hit(&s,1180,940,500,y+160) == SETTINGS_AUTO_RESTORE);
    assert(settings_hit(&s,1180,940,850,y+240) == SETTINGS_DELAY_DECREASE);
    assert(settings_hit(&s,1180,940,1030,y+240) == SETTINGS_DELAY_INCREASE);
#ifndef ALLPLAY_CARPLAY_ONLY
    assert(settings_hit(&s,1180,940,500,y+320) == SETTINGS_GEOFENCE);
    const int usb_offset = 400;
#else
    const int usb_offset = 320;
#endif
    assert(settings_hit(&s,1180,940,500,y+usb_offset) == SETTINGS_USB_ON);
    s.hotspot_info.value.ssid[0] = 'A';
    s.usb.state = 1;
    assert(settings_scroll(&s,1180,940,9999));
    const int shifted = 846 + 40 - s.scroll_y;
    assert(settings_hit(&s,1180,940,500,shifted+70) == SETTINGS_DISABLED);
    assert(settings_hit(&s,1180,940,500,shifted+144) == SETTINGS_FIXED_SIZE);
    assert(settings_hit(&s,1180,940,500,shifted+usb_offset+64) == SETTINGS_USB_OFF);
    s.usb.wait_until = 1;
    assert(settings_hit(&s,1180,940,500,shifted+usb_offset+64) == SETTINGS_DISABLED);

    AllPlaySettings standalone = {.open=true};
    assert(!settings_scroll(&standalone,1180,940,9999));
    assert(settings_hit(&standalone,1180,940,500,886) == SETTINGS_SIM_SHARE_ON);
    standalone.sim_share.state = 1;
    assert(settings_hit(&standalone,1180,940,500,886) == SETTINGS_SIM_SHARE_OFF);
    standalone.sim_share.state = -1;
    assert(settings_hit(&standalone,1180,940,500,886) == SETTINGS_DISABLED);
}
