#ifndef ESP_GITHUB_OTA_H
#define ESP_GITHUB_OTA_H

#include "ControllerOTA.h"
#include "ReleaseChannel.h"
#include <WiFiClientSecure.h>
#include <mutex>

constexpr uint8_t PHASE_IDLE = 0;
constexpr uint8_t PHASE_DISPLAY_FW = 1;
constexpr uint8_t PHASE_DISPLAY_FS = 2;
constexpr uint8_t PHASE_CONTROLLER_FW = 3;
constexpr uint8_t PHASE_FINISHED = 4;
constexpr uint8_t PHASE_FAILED = 5;
// Nothing was written: the update on offer is no longer the one the user chose. The WebUI shows the new offer.
constexpr uint8_t PHASE_STALE = 6;

using phase_callback_t = std::function<void(uint8_t phase)>;
using progress_callback_t = std::function<void(uint8_t phase, int progress)>;

class GitHubOTA {
  public:
    struct Release {
        String version;
        String directory;
        bool available = false;
        String sha256;         // of the image to install; empty for a stable display release without manifest.txt
        uint8_t check = 0;     // controller: gm_ota::ControllerCheck of version
        bool blocked = false;  // controller: newer than the installed one, but check rules it out
        String asset;          // controller: the image in directory
        uint32_t protocol = 0; // controller: the protocol of the image, 0 when unknown
    };

    // vanillaAsset: the official GaggiMate image for this display variant, empty when GaggiMate has none.
    // separateController: false when the controller is part of the display image (Compact Standalone), nothing to check.
    GitHubOTA(const String &displayVersion, bool nightly, const String &displayAsset, const String &vanillaAsset,
              const phase_callback_t &phaseCallback, const progress_callback_t &progressCallback, bool separateController = true);

    void init();
    void checkForUpdates();
    Release getRelease(bool controller) const;
    bool isUpdateAvailable(bool controller = false) const;
    // Installs exactly the image the user chose (version and SHA-256 from the offer shown) or nothing: when the
    // offer changed meanwhile, or the download is another build, it ends with PHASE_STALE.
    void update(bool controller, OtaSender *controllerLink, const String &version, const String &sha256);
    // The other controller build: GemilaiMate's for a controller on the GaggiMate firmware, and the GaggiMate release to
    // go back to for one on the GemilaiMate firmware. Offered whatever its version, but never without being chosen.
    Release getControllerSwitch() const;
    void switchController(OtaSender *controllerLink, const String &version, const String &sha256);
    // Official GaggiMate display firmware to roll back to; version is empty when there is none for this variant.
    Release getVanillaRelease() const;
    // Flashes the official GaggiMate display firmware. Coming back to GemilaiMate then needs a USB flash.
    void installVanillaDisplay(const String &version);
    // One channel for both: Nightly follows the GemilaiMate nightly and, for a controller on the GaggiMate firmware, the
    // GaggiMate nightly.
    void setNightly(bool nightly);
    // ownBuild: the connected controller runs the GemilaiMate build (gm_proto::ADDON_GEMILAIMATE_BUILD).
    void setControllerVersion(const String &version, bool ownBuild);

  private:
    bool flashDisplayFirmware(const String &url, const String &sha256);
    void finishDisplayFlash(bool ok);
    // Version (stable only) and directory of what the channel offers; an empty directory when it is out of reach.
    Release locateRelease(bool controller, bool nightly);
    Release checkDisplay(Release release, bool nightly);
    Release checkOfficialController(Release release, bool nightly);
    Release checkOwnController(Release release, bool nightly);
    // With releaseMutex held: what the connected controller is offered.
    void evaluateControllers();
    void install(const Release &release, bool controller, OtaSender *controllerLink, const String &version, const String &sha256);
    // The rollback target from GitHub's release list; false while the list is out of reach.
    bool checkVanillaRelease(Release &release);
    // The published image no longer is the one checked: forget it so the next check offers what is there now.
    void forgetRelease(bool controller);
    void setPhase(uint8_t phase);

    String displayVersion;
    String controllerVersion;   // empty until a controller connected
    bool ownController = false; // it runs the GemilaiMate build
    String displayAsset;
    String vanillaAsset;
    Release displayRelease;
    Release vanillaRelease;
    Release officialControllerRelease; // as checked, before the comparison with the installed controller
    Release ownControllerRelease;
    Release controllerRelease; // the update for the connected controller
    Release controllerSwitch;
    bool nightly;
    const bool separateController;
    bool imageChanged = false; // the last display flash got other bytes than the release listed
    static constexpr unsigned long VANILLA_CHECK_INTERVAL_MS = 6UL * 60 * 60 * 1000;
    bool vanillaChecked = false;
    unsigned long lastVanillaCheck = 0;
    mutable std::mutex releaseMutex;
    WiFiClientSecure _wifi_client;
    ControllerOTA _controller_ota;
    phase_callback_t _phase_callback;
    progress_callback_t _progress_callback;
};

#endif
