#ifndef PDMMICROPHONE_H
#define PDMMICROPHONE_H

#include <cstddef>
#include <cstdint>
#include <driver/i2s.h>

// The on-board microphone: 16 kHz, 16 bit, mono. Holds about 5 KB of internal memory while open. Use from one task.
class PdmMicrophone {
  public:
    esp_err_t begin();
    void end();
    bool isOpen() const { return open; }
    // Waits up to 200 ms for the next `samples` samples (one DMA buffer).
    bool read(int16_t *block, size_t samples);
    // DMA buffers overwritten before they were read, since the last call.
    uint32_t takeLost();
    uint32_t getDmaErrors() const { return dmaErrors; }

  private:
    QueueHandle_t events = nullptr;
    bool open = false;
    uint32_t dmaErrors = 0;
};

#endif // PDMMICROPHONE_H
