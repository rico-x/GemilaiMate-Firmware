// Host shim for esp_wifi.h: just enough for WifiStaWatchdogPlugin, there is no radio to ask about.
#pragma once

#include "esp_err.h"

typedef struct {
    uint8_t bssid[6];
    uint8_t primary;
    int8_t rssi;
} wifi_ap_record_t;

static inline esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *info) {
    (void)info;
    return ESP_FAIL;
}
