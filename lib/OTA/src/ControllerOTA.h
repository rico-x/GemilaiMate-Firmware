#ifndef CONTROLLEROTA_H
#define CONTROLLEROTA_H

#include <Arduino.h>
#include <FS.h>
#include <OtaSender.h>
#include <functional>

constexpr char CONTROLLER_FIRMWARE_PATH[] = "/board-firmware.bin";

using ctr_progress_callback_t = std::function<void(int progress)>;

// Downloads the controller image to LittleFS (0-50 %), then hands it to the active link's OtaSender (50-100 %).
class ControllerOTA {
  public:
    ControllerOTA() = default;
    ~ControllerOTA() = default;
    void init(const ctr_progress_callback_t &progress_callback);

    // sha256: the image the release lists; a download with other bytes is never sent to the controller.
    bool update(OtaSender *sender, const String &release_url, const String &sha256);
    // The last update stopped because the downloaded image did not match the listed SHA-256.
    bool imageChanged() const { return lastImageChanged; }

  private:
    bool downloadFile(const String &release_url);
    static bool computeDigests(File &file, uint8_t md5[OtaSender::MD5_LEN], String &sha256);
    bool transfer(OtaSender &sender, const String &sha256);

    ctr_progress_callback_t progressCallback = nullptr;
    bool lastImageChanged = false;
};

#endif // CONTROLLEROTA_H
