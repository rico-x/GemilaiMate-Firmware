#pragma once
// Which display board an OTA image is for. Images for a board that must not take any other image carry a target
// descriptor in .rodata_custom_desc, which ESP-IDF links right after esp_app_desc_t at the start of the first
// segment: a fixed offset in the image file and in the partition it was written to. Today only the GUITION
// JC3636W518C build is marked; every other display image (GemilaiMate LilyGo/AMOLED/Waveshare, headless and the
// official GaggiMate rollback image) is unmarked, so the rule is symmetric: a GUITION device installs only marked
// images, every other device refuses them. scripts/write_release_manifest.sh checks the same marker per asset.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gm_ota {

// esp_image_header_t (24) + esp_image_segment_header_t (8) + esp_app_desc_t (256); GitHubOTA.cpp asserts it.
constexpr size_t IMAGE_TARGET_OFFSET = 0x120;
constexpr size_t IMAGE_TARGET_SIZE = 32;
// NUL-padded to IMAGE_TARGET_SIZE in the image.
constexpr char GUITION_JC3636W518C_TARGET[] = "GM-TARGET:guition-jc3636w518c:1";
static_assert(sizeof(GUITION_JC3636W518C_TARGET) <= IMAGE_TARGET_SIZE, "target descriptor too long");

inline bool isGuitionImage(const uint8_t *descriptor, size_t len) {
    return len >= sizeof(GUITION_JC3636W518C_TARGET) &&
           std::memcmp(descriptor, GUITION_JC3636W518C_TARGET, sizeof(GUITION_JC3636W518C_TARGET)) == 0;
}

// descriptor: IMAGE_TARGET_SIZE bytes read at IMAGE_TARGET_OFFSET of the new image.
inline bool imageFitsDevice(const uint8_t *descriptor, size_t len, bool guitionDevice) {
    return isGuitionImage(descriptor, len) == guitionDevice;
}

} // namespace gm_ota
