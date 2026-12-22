#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

// One bounded PSRAM area borrowed for the lifetime of the logger. If RAM or space runs
// out, discard this log instead of falling back to flash or publishing a truncated file.
class DeferredShot {
  public:
    void begin(uint8_t *storage, size_t capacity) {
        data = storage;
        available = capacity;
        used = 0;
    }

    void write(const uint8_t *bytes, size_t len) {
        if (!data || len > available - used) {
            data = nullptr;
            return;
        }
        memcpy(data + used, bytes, len);
        used += len;
    }

    template <class Writer> bool finish(const uint8_t *header, size_t len, Writer store) {
        if (!data || len > used)
            return false;
        memcpy(data, header, len);
        auto *complete = data;
        data = nullptr;
        return store(complete, used);
    }

  private:
    uint8_t *data = nullptr;
    size_t available = 0;
    size_t used = 0;
};
