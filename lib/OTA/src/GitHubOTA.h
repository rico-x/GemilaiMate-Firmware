#ifndef ESP_GITHUB_OTA_H
#define ESP_GITHUB_OTA_H

#include "ControllerOTA.h"
#include <WiFiClientSecure.h>
#include <mutex>

constexpr uint8_t PHASE_IDLE = 0;
constexpr uint8_t PHASE_DISPLAY_FW = 1;
constexpr uint8_t PHASE_DISPLAY_FS = 2;
constexpr uint8_t PHASE_CONTROLLER_FW = 3;
constexpr uint8_t PHASE_FINISHED = 4;
constexpr uint8_t PHASE_FAILED = 5;

using phase_callback_t = std::function<void(uint8_t phase)>;
using progress_callback_t = std::function<void(uint8_t phase, int progress)>;

class GitHubOTA {
  public:
    struct Release {
        String version;
        String directory;
        bool available = false;
    };

    // vanillaAsset: the official GaggiMate image for this display variant, empty when GaggiMate has none.
    GitHubOTA(const String &displayVersion, bool nightly, const String &displayAsset, const String &vanillaAsset,
              const phase_callback_t &phaseCallback, const progress_callback_t &progressCallback);

    void init();
    void checkForUpdates();
    Release getRelease(bool controller) const;
    bool isUpdateAvailable(bool controller = false) const;
    void update(bool controller, bool display, OtaSender *controllerLink);
    // Official GaggiMate display firmware to roll back to; version is empty when there is none for this variant.
    Release getVanillaRelease() const;
    // Flashes the official GaggiMate display firmware. Coming back to GemilaiMate then needs a USB flash.
    void installVanillaDisplay();
    // One channel for both: Nightly follows the GemilaiMate display nightly and the GaggiMate controller nightly.
    void setNightly(bool nightly);
    void setControllerVersion(const String &version);

  private:
    bool flashDisplayFirmware(const String &url);
    void finishDisplayFlash(bool ok);
    Release checkRelease(bool controller, bool nightly);
    void setPhase(uint8_t phase);

    String displayVersion;
    String controllerVersion;
    String displayAsset;
    String vanillaAsset;
    Release displayRelease;
    Release vanillaRelease;
    Release controllerRelease;
    bool nightly;
    mutable std::mutex releaseMutex;
    WiFiClientSecure _wifi_client;
    ControllerOTA _controller_ota;
    phase_callback_t _phase_callback;
    progress_callback_t _progress_callback;
};

#endif
