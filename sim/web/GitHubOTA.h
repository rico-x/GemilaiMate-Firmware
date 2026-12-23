// Host shim for GitHubOTA: firmware OTA is unavailable in the simulator.
#pragma once

#include "../../lib/OTA/src/ReleaseChannel.h" // std-only: the WebUI reports gm_ota checks in the sim too
#include "WString.h"
#include <cstdint>
#include <functional>

class OtaSender;

constexpr uint8_t PHASE_FAILED = 5;
constexpr uint8_t PHASE_STALE = 6;
using phase_callback_t = std::function<void(uint8_t phase)>;
using progress_callback_t = std::function<void(uint8_t phase, int progress)>;

class GitHubOTA {
  public:
    struct Release {
        String version;
        String directory;
        bool available = false;
        String sha256;
        uint8_t check = 0;
        bool blocked = false;
        String asset;
        uint32_t protocol = 0;
    };

    GitHubOTA(const String &, bool, const String &, const String &, phase_callback_t, progress_callback_t, bool = true) {}

    void init() {}
    void checkForUpdates() {}
    bool isUpdateAvailable(bool = false) const { return false; }
    Release getRelease(bool) const { return {}; }
    void update(bool, OtaSender *, const String &, const String &) {}
    void setNightly(bool) {}
    Release getVanillaRelease() const { return {}; }
    void installVanillaDisplay(const String &) {}
    void setControllerVersion(const String &, bool) {}
    Release getControllerSwitch() const { return {}; }
    void switchController(OtaSender *, const String &, const String &) {}
};
