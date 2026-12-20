#include "St77916Qspi.h"

#include <algorithm>
#include <cstring>
#include <driver/gpio.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <soc/soc.h>

namespace guition {

static const char *TAG = "ST77916";

// QSPI opcodes (factory esp_lcd_st77916.c)
constexpr uint8_t OP_WRITE_CMD = 0x02;
constexpr uint8_t OP_READ_CMD = 0x0B;
constexpr uint8_t OP_WRITE_COLOR = 0x32;
// MIPI DCS commands
constexpr uint8_t CMD_SLPIN = 0x10;
constexpr uint8_t CMD_SLPOUT = 0x11;
constexpr uint8_t CMD_INVON = 0x21;
constexpr uint8_t CMD_DISPOFF = 0x28;
constexpr uint8_t CMD_DISPON = 0x29;
constexpr uint8_t CMD_CASET = 0x2A;
constexpr uint8_t CMD_RASET = 0x2B;
constexpr uint8_t CMD_RAMWR = 0x2C;
constexpr uint8_t CMD_MADCTL = 0x36;
constexpr uint8_t CMD_COLMOD = 0x3A;
constexpr uint8_t COLMOD_RGB565 = 0x55;
constexpr int PANEL_SIZE = 360;
constexpr TickType_t DMA_TIMEOUT = pdMS_TO_TICKS(200);

// Marks the transaction that ends a window: CS goes high from the SPI interrupt as soon as it is out.
// One panel per board, so the pin lives here for the interrupt.
static int closeWindowTag;
static volatile int8_t windowCsPin = -1;

void St77916Qspi::postTransfer(spi_transaction_t *t) {
    if (t->user == &closeWindowTag && windowCsPin >= 0)
        gpio_set_level(static_cast<gpio_num_t>(windowCsPin), 1);
}

void St77916Qspi::fail(const char *where, esp_err_t err) {
    ++errors;
    lastErrorWhere = where;
    ESP_LOGE(TAG, "%s: %s", where, esp_err_to_name(err));
}

esp_err_t St77916Qspi::begin(const Config &config) {
    const QspiPins &p = config.pins;
    csPin = p.cs;
    windowCsPin = p.cs;
    stripPixels = config.stripPixels;

    gpio_config_t out = {};
    out.pin_bit_mask = (1ULL << p.cs) | (p.rst >= 0 ? (1ULL << p.rst) : 0);
    out.mode = GPIO_MODE_OUTPUT;
    if (esp_err_t err = gpio_config(&out); err != ESP_OK) {
        fail("CS/RST GPIO", err);
        return err;
    }
    gpio_set_level(static_cast<gpio_num_t>(p.cs), 1);

    spi_bus_config_t bus = {};
    bus.data0_io_num = p.d0;
    bus.data1_io_num = p.d1;
    bus.sclk_io_num = p.sck;
    bus.data2_io_num = p.d2;
    bus.data3_io_num = p.d3;
    bus.data4_io_num = -1;
    bus.data5_io_num = -1;
    bus.data6_io_num = -1;
    bus.data7_io_num = -1;
    bus.max_transfer_sz = static_cast<int>(stripPixels * sizeof(uint16_t));
    bus.flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_QUAD;
    if (esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO); err != ESP_OK) {
        fail("QSPI bus init", err);
        return err;
    }
    spi_device_interface_config_t devcfg = {};
    devcfg.command_bits = 8;
    devcfg.address_bits = 24;
    devcfg.mode = 0;
    devcfg.clock_speed_hz = static_cast<int>(config.clockHz);
    devcfg.spics_io_num = -1; // driven by hand: a window spans several transactions
    devcfg.queue_size = STRIPS;
    devcfg.flags = SPI_DEVICE_HALFDUPLEX;
    devcfg.post_cb = postTransfer;
    if (esp_err_t err = spi_bus_add_device(SPI2_HOST, &devcfg, &dev); err != ESP_OK) {
        fail("QSPI add device", err);
        return err;
    }
    ESP_LOGI(TAG, "QSPI on SPI2, requested %lu kHz, actual %d kHz", static_cast<unsigned long>(config.clockHz / 1000),
             spi_get_actual_clock(APB_CLK_FREQ, static_cast<int>(config.clockHz), 128) / 1000);

    regBuf = static_cast<uint8_t *>(heap_caps_malloc(16, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    for (Slot &s : slots) {
        s.buf = static_cast<uint16_t *>(heap_caps_malloc(stripPixels * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
        s.busy = false;
        if (s.buf == nullptr || regBuf == nullptr) {
            fail("DMA strip buffers", ESP_ERR_NO_MEM);
            return ESP_ERR_NO_MEM;
        }
    }

    if (p.rst >= 0) { // hardware reset as the factory driver: 10 ms low, 120 ms to settle
        gpio_set_level(static_cast<gpio_num_t>(p.rst), 0);
        vTaskDelay(pdMS_TO_TICKS(10));
        gpio_set_level(static_cast<gpio_num_t>(p.rst), 1);
        vTaskDelay(pdMS_TO_TICKS(120));
    }

    // Same order as esp_lcd_st77916: MADCTL and COLMOD, then the vendor list (ends with sleep out).
    const uint8_t madctl = config.madctl, colmod = COLMOD_RGB565;
    esp_err_t err = writeRegister(CMD_MADCTL, &madctl, 1);
    if (err == ESP_OK)
        err = writeRegister(CMD_COLMOD, &colmod, 1);
    for (size_t i = 0; err == ESP_OK && i < config.initCount; ++i) {
        const St77916InitCmd &c = config.init[i];
        uint8_t data = 0;
        // A vendor MADCTL/COLMOD would undo ours; the factory driver skips them the same way.
        if (c.cmd == CMD_MADCTL || c.cmd == CMD_COLMOD)
            continue;
        err = writeRegister(c.cmd, c.len ? c.data : &data, c.len);
        if (c.delayMs)
            vTaskDelay(pdMS_TO_TICKS(c.delayMs));
    }
    if (err != ESP_OK) {
        fail("vendor init", err);
        return err;
    }
    // IPS glass needs inversion on (both factory lists set it; the demos set it again).
    if ((err = writeRegister(CMD_INVON, nullptr, 0)) != ESP_OK || (err = fillBlack()) != ESP_OK ||
        (err = writeRegister(CMD_DISPON, nullptr, 0)) != ESP_OK) {
        fail("display on", err);
        return err;
    }
    return ESP_OK;
}

esp_err_t St77916Qspi::writeRegister(uint8_t reg, const uint8_t *data, size_t len) {
    if (dev == nullptr || regBuf == nullptr)
        return ESP_ERR_INVALID_STATE;
    if (!drain())
        return ESP_ERR_TIMEOUT;
    if (len > 16)
        return ESP_ERR_INVALID_SIZE;
    spi_transaction_t t = {};
    t.cmd = OP_WRITE_CMD;
    t.addr = static_cast<uint32_t>(reg) << 8;
    if (len) {
        std::memcpy(regBuf, data, len);
        t.tx_buffer = regBuf;
        t.length = len * 8;
    }
    gpio_set_level(static_cast<gpio_num_t>(csPin), 0);
    const esp_err_t err = spi_device_polling_transmit(dev, &t);
    gpio_set_level(static_cast<gpio_num_t>(csPin), 1);
    return err;
}

esp_err_t St77916Qspi::readRegister(uint8_t reg, uint8_t *out, size_t len) {
    if (dev == nullptr)
        return ESP_ERR_INVALID_STATE;
    if (!drain())
        return ESP_ERR_TIMEOUT;
    if (len > 4)
        return ESP_ERR_INVALID_SIZE;
    spi_transaction_t t = {};
    t.flags = SPI_TRANS_USE_RXDATA;
    t.cmd = OP_READ_CMD;
    t.addr = static_cast<uint32_t>(reg) << 8;
    t.rxlength = len * 8;
    gpio_set_level(static_cast<gpio_num_t>(csPin), 0);
    const esp_err_t err = spi_device_polling_transmit(dev, &t);
    gpio_set_level(static_cast<gpio_num_t>(csPin), 1);
    if (err == ESP_OK)
        std::memcpy(out, t.rx_data, len);
    return err;
}

esp_err_t St77916Qspi::fillBlack() {
    if (!beginWindow(0, 0, PANEL_SIZE, PANEL_SIZE))
        return ESP_FAIL;
    const int rowsPerStrip = static_cast<int>(stripPixels / PANEL_SIZE);
    for (int y = 0; y < PANEL_SIZE; y += rowsPerStrip) {
        const int rows = std::min(rowsPerStrip, PANEL_SIZE - y);
        uint16_t *strip = acquireStrip();
        if (strip == nullptr)
            return ESP_ERR_TIMEOUT;
        std::memset(strip, 0, static_cast<size_t>(rows) * PANEL_SIZE * sizeof(uint16_t));
        if (!submitStrip(strip, rows, y + rows >= PANEL_SIZE))
            return ESP_FAIL;
    }
    return drain() ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t St77916Qspi::setSleep(bool sleep) {
    esp_err_t err;
    if (sleep) {
        if ((err = writeRegister(CMD_DISPOFF, nullptr, 0)) == ESP_OK)
            err = writeRegister(CMD_SLPIN, nullptr, 0);
        vTaskDelay(pdMS_TO_TICKS(5));
    } else {
        if ((err = writeRegister(CMD_SLPOUT, nullptr, 0)) == ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(120));
            err = writeRegister(CMD_DISPON, nullptr, 0);
        }
    }
    if (err != ESP_OK)
        fail(sleep ? "sleep in" : "sleep out", err);
    return err;
}

bool St77916Qspi::beginWindow(int x, int y, int w, int h) {
    if (dev == nullptr || slots[STRIPS - 1].buf == nullptr) // init failed: the UI runs on without a picture
        return false;
    if (!drain())
        return false;
    const int x2 = x + w - 1, y2 = y + h - 1;
    const uint8_t caset[4] = {static_cast<uint8_t>(x >> 8), static_cast<uint8_t>(x), static_cast<uint8_t>(x2 >> 8),
                              static_cast<uint8_t>(x2)};
    const uint8_t raset[4] = {static_cast<uint8_t>(y >> 8), static_cast<uint8_t>(y), static_cast<uint8_t>(y2 >> 8),
                              static_cast<uint8_t>(y2)};
    esp_err_t err = writeRegister(CMD_CASET, caset, 4);
    if (err == ESP_OK)
        err = writeRegister(CMD_RASET, raset, 4);
    if (err != ESP_OK) {
        fail("window", err);
        return false;
    }
    windowW = w;
    windowFirst = true;
    return true;
}

bool St77916Qspi::waitOldest() {
    spi_transaction_t *done = nullptr;
    const esp_err_t err = spi_device_get_trans_result(dev, &done, DMA_TIMEOUT);
    if (err != ESP_OK) {
        fail("DMA wait", err);
        return false;
    }
    slots[oldestSlot].busy = false;
    oldestSlot = (oldestSlot + 1) % STRIPS;
    --inFlight;
    return true;
}

bool St77916Qspi::drain() {
    while (inFlight > 0)
        if (!waitOldest())
            return false;
    return true;
}

uint16_t *St77916Qspi::acquireStrip() {
    Slot &s = slots[nextSlot];
    while (s.busy)
        if (!waitOldest())
            return nullptr;
    return s.buf;
}

bool St77916Qspi::submitStrip(uint16_t *strip, int rows, bool last) {
    Slot &s = slots[nextSlot];
    if (strip != s.buf || s.busy || rows <= 0 || static_cast<size_t>(windowW) * rows > stripPixels)
        return false; // the DMA would read past the strip buffer
    std::memset(&s.trans, 0, sizeof(s.trans));
    spi_transaction_t &t = s.trans.base;
    t.flags = SPI_TRANS_MODE_QIO;
    if (windowFirst) {
        t.cmd = OP_WRITE_COLOR;
        t.addr = static_cast<uint32_t>(CMD_RAMWR) << 8;
        windowFirst = false;
        gpio_set_level(static_cast<gpio_num_t>(csPin), 0); // nothing in flight: beginWindow drained the queue
    } else { // continuation of the same RAMWR: no command or address phase, CS stays low
        t.flags |= SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_VARIABLE_DUMMY;
    }
    t.tx_buffer = strip;
    t.length = static_cast<size_t>(windowW) * rows * 16;
    t.user = last ? &closeWindowTag : nullptr;
    const esp_err_t err = spi_device_queue_trans(dev, &t, DMA_TIMEOUT);
    if (err != ESP_OK) {
        fail("DMA queue", err);
        gpio_set_level(static_cast<gpio_num_t>(csPin), 1);
        return false;
    }
    s.busy = true;
    ++inFlight;
    nextSlot = (nextSlot + 1) % STRIPS;
    return true;
}

} // namespace guition
