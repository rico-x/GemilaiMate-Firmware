#pragma once
// ST77916 over QSPI on the ESP-IDF SPI master, with two internal DMA strip buffers.
// Framing as the factory esp_lcd_st77916 driver: register writes are opcode 0x02 + (reg << 8) with the data on one
// line; pixels are opcode 0x32 + (RAMWR << 8) with the data on four lines. CS is a plain GPIO so one window can
// span several DMA transactions; the transaction that ends a window raises it from the SPI interrupt.

#include "St77916InitSequences.h"
#include <cstddef>
#include <cstdint>
#include <display/drivers/common/ScaledLvglDisplay.h>
#include <driver/spi_master.h>
#include <esp_err.h>

namespace guition {

struct QspiPins {
    int8_t cs, sck, d0, d1, d2, d3, rst;
};

class St77916Qspi final : public gm_display::StripSink {
  public:
    struct Config {
        QspiPins pins;
        uint32_t clockHz;
        uint8_t madctl;             // rotation/mirror bits, RGB order
        const St77916InitCmd *init; // vendor list, ends with sleep out
        size_t initCount;
        size_t stripPixels; // pixels per DMA strip buffer
    };

    // Reset, vendor init, clears the RAM to black and turns the display on (backlight is separate).
    esp_err_t begin(const Config &config);
    // Sleep in: waits for pixels in flight, display off, sleep in. Wake: sleep out, 120 ms, display on.
    esp_err_t setSleep(bool sleep);
    // Reads a display register over the one-line read opcode (0x0B); diagnostics only, the panel need not answer.
    esp_err_t readRegister(uint8_t reg, uint8_t *out, size_t len);

    size_t stripCapacityPixels() const override { return stripPixels; }
    bool beginWindow(int x, int y, int w, int h) override;
    uint16_t *acquireStrip() override;
    bool submitStrip(uint16_t *strip, int rows, bool last) override;

    bool finishFrame() override { return drain(); }

    uint32_t busErrors() const { return errors; }
    const char *lastError() const { return lastErrorWhere; }

  private:
    static constexpr int STRIPS = 2;
    struct Slot {
        spi_transaction_ext_t trans;
        uint16_t *buf;
        bool busy;
    };

    esp_err_t writeRegister(uint8_t reg, const uint8_t *data, size_t len);
    esp_err_t fillBlack();
    bool waitOldest();
    bool drain();
    void fail(const char *where, esp_err_t err);
    static void postTransfer(spi_transaction_t *t);

    spi_device_handle_t dev = nullptr;
    Slot slots[STRIPS]{};
    int nextSlot = 0;
    int oldestSlot = 0;
    int inFlight = 0;
    int windowW = 0;
    bool windowFirst = false;
    size_t stripPixels = 0;
    uint8_t *regBuf = nullptr; // DMA-capable copy of register parameters
    int8_t csPin = -1;
    uint32_t errors = 0;
    const char *lastErrorWhere = "";
};

} // namespace guition
