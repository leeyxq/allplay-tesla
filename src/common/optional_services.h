#pragma once

// Session switches live in root-owned /run. Never restore them on rootd startup.
#define ALLPLAY_USB_FLAG "/run/allplay-usb.enabled"
