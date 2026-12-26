// Only for the optional Wi-Fi fallback. Copy this file to wifi_secrets.h and fill it in.
// wifi_secrets.h is never committed to Git.
#pragma once
#define WIFI_NAME "your-wifi-name"
#define WIFI_PASSWORD "your-wifi-password"
#define OSC_HOST_IP "192.168.1.50"  // the Mac's address (give it a fixed one in the router)
#define OSC_HOST_PORT 21600         // where the panel sends OSC directly when there is no USB link
