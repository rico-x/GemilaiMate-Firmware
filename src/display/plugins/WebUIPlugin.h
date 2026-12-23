#ifndef WEBUIPLUGIN_H
#define WEBUIPLUGIN_H

#define ELEGANTOTA_USE_ASYNC_WEBSERVER 1

#include "GitHubOTA.h"
#include <ArduinoJson.h>
#include <DNSServer.h>
#include <ESPAsyncWebServer.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <display/core/Plugin.h>
#include <display/plugins/WebSocketHandler.h>
#include <display/util/PsramAllocator.h>

constexpr size_t UPDATE_CHECK_INTERVAL = 30 * 60 * 1000;
constexpr size_t DNS_PERIOD = 50;

const String LOCAL_URL = "http://4.4.4.1/";
// Each display variant uses its own OTA asset from the GemilaiMate release.
// The vanilla asset is the official GaggiMate image for a rollback; GaggiMate publishes none for the 8 MB headless.
#if defined(GM_COMPACT_STANDALONE)
// Controller and headless WebUI in one image, no official counterpart.
constexpr char OTA_DISPLAY_FIRMWARE[] = "gemilaimate-compact-standalone-firmware.bin";
constexpr char OTA_VANILLA_DISPLAY_FIRMWARE[] = "";
#elif defined(GUITION_JC3636W518C)
// No official GaggiMate image runs on this board, so no rollback to it.
constexpr char OTA_DISPLAY_FIRMWARE[] = "gemilaimate-guition-jc3636w518c-firmware.bin";
constexpr char OTA_VANILLA_DISPLAY_FIRMWARE[] = "";
#elif defined(GAGGIMATE_HEADLESS_8M)
constexpr char OTA_DISPLAY_FIRMWARE[] = "gemilaimate-headless-8m-firmware.bin";
constexpr char OTA_VANILLA_DISPLAY_FIRMWARE[] = "";
#elif defined(GAGGIMATE_HEADLESS)
constexpr char OTA_DISPLAY_FIRMWARE[] = "gemilaimate-headless-firmware.bin";
constexpr char OTA_VANILLA_DISPLAY_FIRMWARE[] = "display-headless-firmware.bin";
#else
constexpr char OTA_DISPLAY_FIRMWARE[] = "gemilaimate-display-firmware.bin";
constexpr char OTA_VANILLA_DISPLAY_FIRMWARE[] = "display-firmware.bin";
#endif

class ProfileManager;
class MachineProfileStore;

class WebUIPlugin : public Plugin {
  public:
    WebUIPlugin();
    void setup(Controller *controller, PluginManager *pluginManager) override;
    void loop() override;

  private:
    void setupServer();
    void start();
    void stop();

    // OTA requests arrive over the WebSocket but are executed here, where GitHubOTA lives
    void handleOTASettings(JsonDocument &request);
    void handleOTAStart(JsonDocument &request);
    bool updateAllowed() const;

    // HTTP handlers
    // Serves the web UI from the firmware-embedded, memory-mapped flash blob
    // (catch-all for any path not claimed by an explicit route). [GM-106]
    void serveWebAsset(AsyncWebServerRequest *request);
    void handleMachineProfiles(AsyncWebServerRequest *request);
    void handleSettings(AsyncWebServerRequest *request) const;
    void handleBLEScaleList(AsyncWebServerRequest *request);
    void handleBLEScaleScan(AsyncWebServerRequest *request);
    void handleBLEScaleConnect(AsyncWebServerRequest *request);
    void handleBLEScaleInfo(AsyncWebServerRequest *request);
    void handleBLEScaleForget(AsyncWebServerRequest *request);
    void handleControllerForget(AsyncWebServerRequest *request);
    void updateOTAStatus();
    void updateOTAProgress(uint8_t phase, int progress);

    // Core dump download
    void handleCoreDumpDownload(AsyncWebServerRequest *request);

    // Profile images on the SD card (pre-converted 300x300 RGB565 from the web UI)
    void handleProfileImage(AsyncWebServerRequest *request);
    void handleProfileImageBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total);

    GitHubOTA *ota = nullptr;
    AsyncWebServer server;
    WebSocketHandler wsHandler;
    Controller *controller = nullptr;
    PluginManager *pluginManager = nullptr;
    std::unique_ptr<DNSServer> dnsServer;
    ProfileManager *profileManager = nullptr;
    MachineProfileStore *machineProfiles = nullptr;

    unsigned long lastUpdateCheck = 0;
    std::atomic<bool> otaRefreshRequested{false};
    long lastDns = 0;
    enum class UpdateComponent { None, Display, Controller, ControllerSwitch, VanillaDisplay };
    std::atomic<UpdateComponent> updateComponent{UpdateComponent::None};
    // The offer the user chose (req:ota-start, AsyncTCP task), installed by loop(): set and read under updateMutex.
    std::mutex updateMutex;
    String updateVersion;
    String updateSha256;
    bool apMode = false;
    bool serverRunning = false;
    bool pluginHooksRegistered = false;

    // One upload at a time; a new upload takes over a stale one whose client went away.
    AsyncWebServerRequest *imageUploadRequest = nullptr;
    File imageUploadFile;
    String imageUploadError;
};

#endif // WEBUIPLUGIN_H
