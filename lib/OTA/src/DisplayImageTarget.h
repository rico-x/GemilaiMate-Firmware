#pragma once
// Which display board an OTA image is for. Images for a board that must not take any other image carry a target
// descriptor in .rodata_custom_desc, which ESP-IDF links right after esp_app_desc_t at the start of the first
// segment: a fixed offset in the image file and in the partition it was written to. The GUITION JC3636W518C and the
// Compact Standalone builds are marked; every other display image (GemilaiMate LilyGo/AMOLED/Waveshare, headless and
// the official GaggiMate rollback image) is not. A marked device installs only images with its own marker, an unmarked
// one refuses every marked image. scripts/write_release_manifest.sh checks the same markers per asset.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gm_ota {

// esp_image_header_t (24) + esp_image_segment_header_t (8) + esp_app_desc_t (256); GitHubOTA.cpp asserts it.
constexpr size_t IMAGE_TARGET_OFFSET = 0x120;
constexpr size_t IMAGE_TARGET_SIZE = 32;
// NUL-padded to IMAGE_TARGET_SIZE in the image.
constexpr char GUITION_JC3636W518C_TARGET[] = "GM-TARGET:guition-jc3636w518c:1";
// It drives heaters and a pump: no display board may run it, and a display image would leave the machine without control.
constexpr char COMPACT_STANDALONE_TARGET[] = "GM-TARGET:compact-standalone:1";
constexpr char IMAGE_TARGET_PREFIX[] = "GM-TARGET:";
static_assert(sizeof(GUITION_JC3636W518C_TARGET) <= IMAGE_TARGET_SIZE && sizeof(COMPACT_STANDALONE_TARGET) <= IMAGE_TARGET_SIZE,
              "target descriptor too long");

// Marker of the running build, nullptr for an unmarked one.
#if defined(GM_COMPACT_STANDALONE)
constexpr const char *DEVICE_TARGET = COMPACT_STANDALONE_TARGET;
#elif defined(GUITION_JC3636W518C)
constexpr const char *DEVICE_TARGET = GUITION_JC3636W518C_TARGET;
#else
constexpr const char *DEVICE_TARGET = nullptr;
#endif

inline bool isMarkedImage(const uint8_t *descriptor, size_t len) {
    constexpr size_t prefix = sizeof(IMAGE_TARGET_PREFIX) - 1;
    return len >= prefix && std::memcmp(descriptor, IMAGE_TARGET_PREFIX, prefix) == 0;
}

// descriptor: IMAGE_TARGET_SIZE bytes read at IMAGE_TARGET_OFFSET of the new image. The terminating NUL is compared too.
inline bool imageFitsDevice(const uint8_t *descriptor, size_t len, const char *deviceTarget) {
    if (deviceTarget == nullptr)
        return !isMarkedImage(descriptor, len);
    const size_t size = std::strlen(deviceTarget) + 1;
    return len >= size && std::memcmp(descriptor, deviceTarget, size) == 0;
}

} // namespace gm_ota
