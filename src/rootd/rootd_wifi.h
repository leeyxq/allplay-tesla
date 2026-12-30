#pragma once

#include "hotspot.h"
#include "rootd_state.h"

// 1 = TCU (takes precedence), 0 = onboard path, -1 = platform unavailable.
int rootd_wifi_tcu(void);

// Both links use the same passive snapshot. Only a confirmed AP can populate out.
WifiDevice rootd_wifi_probe(int enabled, long long now_ms, Hotspot *out, WifiStation *station);
