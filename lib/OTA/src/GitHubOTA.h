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

    GitHubOTA(const String &displayVersion, bool controllerNightly, const String &displayAsset,
              const phase_callback_t &phaseCallback, const progress_callback_t &progressCallback);

    void init();
    void checkForUpdates();
    Release getRelease(bool controller) const;
    bool isUpdateAvailable(bool controller = false) const;
    void update(bool controller, bool display, OtaSender *controllerLink);
    void setControllerNightly(bool nightly);
    void setControllerVersion(const String &version);

  private:
    bool flashDisplayFirmware(const String &url);
    Release checkRelease(bool controller, bool nightly);
    void setPhase(uint8_t phase);

    String displayVersion;
    String controllerVersion;
    String displayAsset;
    Release displayRelease;
    Release controllerRelease;
    bool controllerNightly;
    mutable std::mutex releaseMutex;
    WiFiClientSecure _wifi_client;
    ControllerOTA _controller_ota;
    phase_callback_t _phase_callback;
    progress_callback_t _progress_callback;
};

#endif
