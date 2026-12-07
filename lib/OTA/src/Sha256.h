#pragma once

#include <Arduino.h>
#include <mbedtls/sha256.h>

// Incremental SHA-256 of a downloaded image, as lowercase hex.
class Sha256 {
  public:
    Sha256() {
        mbedtls_sha256_init(&context);
        reset();
    }
    ~Sha256() { mbedtls_sha256_free(&context); }
    Sha256(const Sha256 &) = delete;
    Sha256 &operator=(const Sha256 &) = delete;

    void reset() { ok = mbedtls_sha256_starts_ret(&context, 0) == 0; }
    void add(const uint8_t *data, size_t length) { ok = ok && mbedtls_sha256_update_ret(&context, data, length) == 0; }
    // Empty when hashing failed.
    String hex() {
        uint8_t digest[32];
        if (!ok || mbedtls_sha256_finish_ret(&context, digest) != 0)
            return "";
        char text[65];
        for (size_t i = 0; i < sizeof(digest); ++i)
            snprintf(text + 2 * i, 3, "%02x", digest[i]);
        return String(text);
    }

  private:
    mbedtls_sha256_context context;
    bool ok = false;
};
