#include "WifiStaWatchdogPlugin.h"
#include "../core/Controller.h"
#include "../core/Settings.h"
#include <WiFi.h>
#include <esp_log.h>
#include <esp_wifi.h>

static constexpr char LOG_TAG[] = "WifiStaWd";

void WifiStaWatchdogPlugin::setup(Controller *c, PluginManager *pluginManager) {
    controller = c;
    ssid = controller->getSettings().getWifiSsid();
    pass = controller->getSettings().getWifiPassword();
    armed = ssid.length() > 0 && pass.length() > 0;
    lastConnectedMs = millis();
    lastReassocMs = 0;

    // Suspend during OTA: a forced WiFi.begin() mid-download would brick the
    // pull.  NetworkWatchdog already gates its WiFi.reconnect() the same way.
    pluginManager->on("ota:update:start", [this](Event const &) { updating = true; });
    pluginManager->on("ota:update:end", [this](Event const &) { updating = false; });

    ESP_LOGI(LOG_TAG, "armed=%d grace=%lums backoff=%lums", armed, STA_DOWN_GRACE_MS, STA_REASSOC_BACKOFF_MS);
}

void WifiStaWatchdogPlugin::loop() {
    if (!armed || updating)
        return;

    const unsigned long now = millis();
    const wifi_mode_t mode = WiFi.getMode();
    if (mode == WIFI_MODE_APSTA) {
        searchHomeNetwork(now);
        return;
    }
    behindAccessPoint = false;
    if (mode == WIFI_MODE_AP || mode == WIFI_MODE_NULL)
        return;

    if (WiFi.status() == WL_CONNECTED) {
        lastConnectedMs = now;
        return;
    }

    if (now - lastConnectedMs < STA_DOWN_GRACE_MS)
        return;
    if (lastReassocMs != 0 && now - lastReassocMs < STA_REASSOC_BACKOFF_MS)
        return;

    forceReassoc();
    lastReassocMs = now;
}

void WifiStaWatchdogPlugin::searchHomeNetwork(unsigned long now) {
    lastConnectedMs = now; // the grace period starts when the access point is closed
    if (!behindAccessPoint) {
        behindAccessPoint = true;
        homeSearch = HomeNetworkSearch(now);
    }
    if (!homeSearch.elapsed(now))
        return;
    // An attempt takes the radio away from the access point and the controller link, and a successful one closes the access
    // point. Not under a connected phone, during its network scan, or while the machine is working.
    const bool busy = WiFi.softAPgetStationNum() > 0 || WiFi.scanComplete() == WIFI_SCAN_RUNNING || controller->isActive() ||
                      controller->isAutotuning();
    if (!homeSearch.next(now, busy, WiFi.status() != WL_NO_SSID_AVAIL))
        return;
    ESP_LOGI(LOG_TAG, "Looking for the home network from the access point");
    WiFi.begin(ssid.c_str(), pass.c_str()); // Controller::loop() takes over once there is an IP address
}

void WifiStaWatchdogPlugin::forceReassoc() {
    // The SDK's auto-reconnect path consults a fixed reason-code whitelist
    // (WiFiGeneric::_isReconnectableReason); on unlisted codes (UniFi vendor
    // 168, ASSOC_LEAVE, etc) it stops retrying entirely.  An explicit
    // disconnect+begin re-enters the connect path regardless of reason.
    wifi_ap_record_t ap{};
    const bool haveAp = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
    ESP_LOGW(LOG_TAG, "STA down %lums; forcing reconnect (status=%d)", millis() - lastConnectedMs, (int)WiFi.status());
    if (haveAp) {
        ESP_LOGW(LOG_TAG, "  last AP: bssid=%02x:%02x:%02x:%02x:%02x:%02x rssi=%d ch=%u", ap.bssid[0], ap.bssid[1], ap.bssid[2],
                 ap.bssid[3], ap.bssid[4], ap.bssid[5], ap.rssi, ap.primary);
    }

    WiFi.disconnect(false); // reset state machine, keep stored wifi_config_t
    delay(50);
    WiFi.begin(ssid.c_str(), pass.c_str());
}
