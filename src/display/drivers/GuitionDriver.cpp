#include "GuitionDriver.h"

#include <Arduino.h>
#include <SD_MMC.h>
#include <Wire.h>
#include <algorithm>
#include <cstring>
#include <display/drivers/GuitionJC3636W518C/GuitionConfig.h>
#include <display/drivers/GuitionJC3636W518C/GuitionPins.h>
#include <esp_log.h>

GuitionDriver *GuitionDriver::instance = nullptr;

static const char *TAG = "Guition";

namespace {
constexpr int VIRTUAL_SIZE = 480; // the EEZ UI
constexpr int PANEL_SIZE = 360;
constexpr int MAX_BRIGHTNESS = 16; // UI levels, as LilyGo and AMOLED

// MADCTL per GUITION_ROTATION, as the factory demo's setRotation(): swapXY = MV, mirrorX = MX, mirrorY = MY.
constexpr uint8_t MADCTL_MY = 0x80, MADCTL_MX = 0x40, MADCTL_MV = 0x20;
constexpr uint8_t MADCTL_BY_ROTATION[4] = {0, MADCTL_MX | MADCTL_MV, MADCTL_MX | MADCTL_MY, MADCTL_MY | MADCTL_MV};

#if GUITION_PANEL_INIT == 1
constexpr const guition::St77916InitCmd *PANEL_INIT = guition::ST77916_INIT_FACTORY_V1;
constexpr size_t PANEL_INIT_COUNT = sizeof(guition::ST77916_INIT_FACTORY_V1) / sizeof(guition::St77916InitCmd);
#elif GUITION_PANEL_INIT == 2
constexpr const guition::St77916InitCmd *PANEL_INIT = guition::ST77916_INIT_FACTORY_V2;
constexpr size_t PANEL_INIT_COUNT = sizeof(guition::ST77916_INIT_FACTORY_V2) / sizeof(guition::St77916InitCmd);
#else
#error "GUITION_PANEL_INIT must be 1 or 2"
#endif

constexpr auto SCALE_FILTER = static_cast<gm_scale43::Filter>(GUITION_SCALE_FILTER);
// Contact stamps older than this belong to an earlier touch (a release interrupt after the last read).
constexpr uint32_t MAX_CONTACT_AGE_MS = 300;
constexpr uint32_t WAKE_PREVIEW_MS = 5000;
// Above the UI loop (priority 1 on core 1), so a register read is not held up by a frame being rendered.
constexpr UBaseType_t TOUCH_TASK_PRIORITY = 5;
constexpr BaseType_t TOUCH_TASK_CORE = 1;
} // namespace

#if GUITION_DISPLAY_BENCH
#include <esp_heap_caps.h>
#include <esp_timer.h>
// Times the scaler on this chip: a full 480x480 frame read from PSRAM (as in operation) and the same amount of work
// from a strip in internal RAM, which separates the memory cost from the arithmetic. Runs once at boot.
static void benchScaler() {
    constexpr int W = 480, BLOCK_ROWS = 4, STRIP_SRC_ROWS = BLOCK_ROWS * 4, OUT_W = 360;
    auto *frame = static_cast<uint16_t *>(heap_caps_malloc(W * W * 2, MALLOC_CAP_SPIRAM));
    auto *strip = static_cast<uint16_t *>(heap_caps_malloc(W * STRIP_SRC_ROWS * 2, MALLOC_CAP_INTERNAL));
    auto *out = static_cast<uint16_t *>(heap_caps_malloc(OUT_W * BLOCK_ROWS * 3 * 2, MALLOC_CAP_DMA));
    if (!frame || !strip || !out) {
        ESP_LOGE(TAG, "scaler bench: no memory");
    } else {
        uint32_t x = 12345;
        for (int i = 0; i < W * W; ++i)
            frame[i] = static_cast<uint16_t>((x = x * 1103515245u + 12345u) >> 16);
        memcpy(strip, frame, W * STRIP_SRC_ROWS * 2);
        using gm_scale43::BoxKernel;
        using gm_scale43::Filter;
        struct Variant {
            const char *name;
            gm_display::ScaleFn fn;
        };
        const Variant variants[] = {
            {"nearest", &gm_scale43::scaleBlocks<Filter::Nearest, true>},
            {"bilinear", &gm_scale43::scaleBlocks<Filter::Bilinear, true>},
            {"box/block", &gm_scale43::scaleBoxWith<BoxKernel::Blocks, true>},
            {"box/rows", &gm_scale43::scaleBoxWith<BoxKernel::Rows, true>},
            {"box/cols", &gm_scale43::scaleBoxWith<BoxKernel::Cols, true>},
        };
        for (const Variant &v : variants) {
            int64_t best[2] = {INT64_MAX, INT64_MAX};
            for (int rep = 0; rep < 3; ++rep) {
                int64_t t0 = esp_timer_get_time();
                for (int br = 0; br < W / 4; br += BLOCK_ROWS) // full frame from PSRAM, strip by strip
                    v.fn(frame + static_cast<size_t>(br) * 4 * W, W, W, BLOCK_ROWS, out, OUT_W);
                int64_t t1 = esp_timer_get_time();
                for (int br = 0; br < W / 4; br += BLOCK_ROWS) // same work from internal RAM
                    v.fn(strip, W, W, BLOCK_ROWS, out, OUT_W);
                int64_t t2 = esp_timer_get_time();
                best[0] = std::min(best[0], t1 - t0);
                best[1] = std::min(best[1], t2 - t1);
            }
            ESP_LOGI(TAG, "scaler bench %-9s full frame: %6lld us from PSRAM, %6lld us from internal RAM", v.name,
                     static_cast<long long>(best[0]), static_cast<long long>(best[1]));
        }
    }
    heap_caps_free(frame);
    heap_caps_free(strip);
    heap_caps_free(out);
}
#endif

// Lists what answers on the touch bus. The schematic has no orientation sensor (only the CST816 at 0x15), so the
// screen is turned by hand; a board revision with one would show up here.
static void logI2cBus(TwoWire &wire) {
    char found[64] = "";
    size_t used = 0;
    int count = 0;
    for (uint8_t address = 0x08; address < 0x78; ++address) {
        wire.beginTransmission(address);
        if (wire.endTransmission() != 0)
            continue;
        ++count;
        if (used < sizeof(found))
            used += snprintf(found + used, sizeof(found) - used, " 0x%02X", address);
    }
    ESP_LOGI(TAG, "I2C bus SDA %d / SCL %d: %d device(s)%s", guition::TP_SDA, guition::TP_SCL, count, found);
}

void GuitionDriver::init() {
    ESP_LOGI(TAG, "GUITION JC3636W518C: ST77916 init %d, QSPI %d Hz, rotation %d, filter %s, strip %d rows", GUITION_PANEL_INIT,
             GUITION_QSPI_HZ, GUITION_ROTATION, gm_scale43::filterName(SCALE_FILTER), GUITION_STRIP_ROWS);

    // Backlight first and dark: the panel shows its RAM noise until the clear below and the first frame.
    ledcSetup(GUITION_BL_LEDC_CHANNEL, GUITION_BL_PWM_HZ, 8);
    ledcAttachPin(guition::LCD_BL, GUITION_BL_LEDC_CHANNEL);
    ledcWrite(GUITION_BL_LEDC_CHANNEL, 0);

    guition::St77916Qspi::Config cfg{};
    cfg.pins = {guition::LCD_CS, guition::LCD_SCK, guition::LCD_D0, guition::LCD_D1,
                guition::LCD_D2, guition::LCD_D3,  guition::LCD_RST};
    cfg.clockHz = GUITION_QSPI_HZ;
    cfg.madctl = MADCTL_BY_ROTATION[GUITION_ROTATION];
    cfg.init = PANEL_INIT;
    cfg.initCount = PANEL_INIT_COUNT;
    cfg.stripPixels = static_cast<size_t>(PANEL_SIZE) * GUITION_STRIP_ROWS;
    const uint32_t t0 = millis();
    const esp_err_t panelErr = panel.begin(cfg);
    panelOk = panelErr == ESP_OK;
    if (panelOk) {
        // Read-back is diagnostic only: the QSPI read framing is not documented for this panel.
        uint8_t id[3] = {}, power = 0;
        const esp_err_t idErr = panel.readRegister(0x04, id, sizeof(id));
        panel.readRegister(0x0A, &power, 1);
        ESP_LOGI(TAG, "panel up in %lu ms; RDDID %02X %02X %02X (%s), power mode 0x%02X",
                 static_cast<unsigned long>(millis() - t0), id[0], id[1], id[2], esp_err_to_name(idErr), power);
    } else {
        // Keep running: the web UI, BLE and OTA still work, and OTA or USB is how a bad image gets replaced.
        ESP_LOGE(TAG, "panel init failed at '%s' (%s); continuing without a picture", panel.lastError(),
                 esp_err_to_name(panelErr));
    }

    touchOk =
        panelOk && touch.begin(Wire, {guition::TP_SDA, guition::TP_SCL, guition::TP_RST, guition::TP_INT, guition::TP_ADDR});
    if (panelOk && !touchOk)
        ESP_LOGE(TAG, "touch controller not found, the UI will not react to touch");
    else if (touchOk) {
        logI2cBus(Wire);
        touch.start(TOUCH_TASK_PRIORITY, TOUCH_TASK_CORE); // from here only the reader task uses the bus
    }

    if (!lvglDisplay.begin(VIRTUAL_SIZE, VIRTUAL_SIZE, panel, &gm_scale43::scaleBlocks<SCALE_FILTER, true>)) {
        for (int i = 0; i < 20; ++i) {
            ESP_LOGE(TAG, "no PSRAM for the %dx%d frame buffer", VIRTUAL_SIZE, VIRTUAL_SIZE);
            delay(1000);
        }
        ESP.restart();
    }
    gm_display::TouchTransform transform;
    transform.swapXY = GUITION_TOUCH_SWAP_XY;
    transform.mirrorX = GUITION_TOUCH_MIRROR_X;
    transform.mirrorY = GUITION_TOUCH_MIRROR_Y;
    transform.rotation = GUITION_ROTATION;
    if (touchOk)
        lvglDisplay.attachTouch(readTouch, this, transform);
    if (panelOk)
        lv_timer_create(servicePanel, 500, this);
    else
        lvglDisplay.setOutputEnabled(false);
#if GUITION_DISPLAY_BENCH
    benchScaler();
#if GUITION_DISPLAY_BENCH == 2
    ESP_LOGW(TAG, "bench build: redrawing a centred 160x160 area continuously");
    lvglDisplay.setContinuousRefresh(true, 160);
#else
    ESP_LOGW(TAG, "bench build: redrawing the whole screen continuously");
    lvglDisplay.setContinuousRefresh(true);
#endif
#endif
#if GUITION_DISPLAY_DIAG_MS > 0
    lv_timer_create(diagTimer, GUITION_DISPLAY_DIAG_MS, this);
#endif
}

gm_display::TouchSample GuitionDriver::readTouch(void *ctx, int16_t &x, int16_t &y, uint32_t &contactMs) {
    using gm_display::TouchSample;
    auto *self = static_cast<GuitionDriver *>(ctx);
    if (!self->panelOk || !self->touchOk)
        return TouchSample::Cancel;

    uint32_t stamp = 0;
    const auto sample = self->touch.read(x, y, stamp);
    const bool newPress = self->wakeArmed && sample == TouchSample::Pressed;
    if (sample != TouchSample::Idle)
        self->wakeArmed = sample == TouchSample::Released;

    if (self->brightness <= 0) {
        // A dark standby screen can only be lit. Never dispatch that gesture to a hidden button.
        if (newPress && self->requestedLevel == 0 && !self->preview) {
            self->preview = true;
            self->previewStart = millis();
            self->applyBrightness();
        }
        return TouchSample::Cancel;
    }
    if (sample == TouchSample::Pressed)
        contactMs = stamp != 0 && millis() - stamp < MAX_CONTACT_AGE_MS ? stamp : 0;
    return sample;
}

bool GuitionDriver::touchDiagnostics(gm_display::TouchDiagnostics &out) {
    if (!touchOk)
        return false;
    const auto reader = touch.stats();
    const auto &flow = lvglDisplay.touchStats();
    out.chipId = touch.chipId();
    out.firmware = touch.firmware();
    out.interrupts = touch.interruptCount();
    out.reads = reader.reads;
    out.i2cErrors = reader.i2cErrors;
    out.recovered = reader.recovered;
    out.failedReads = reader.failedReads;
    out.contacts = reader.contacts;
    out.polledContacts = reader.polledContacts;
    out.irqLatencyAvgUs = reader.irqLatencyCount ? static_cast<uint32_t>(reader.irqLatencySumUs / reader.irqLatencyCount) : 0;
    out.irqLatencyMaxUs = reader.irqLatencyMaxUs;
    out.shortTaps = touch.latch().shortTaps;
    out.missed = touch.latch().missed;
    out.uiPolls = flow.polls;
    out.uiPollAvgMs = flow.polls > 1 ? static_cast<uint32_t>(flow.pollSumMs / (flow.polls - 1)) : 0;
    out.uiPollMaxMs = flow.pollMaxMs;
    out.presses = flow.presses;
    out.releases = flow.releases;
    out.cancels = flow.cancels;
    out.blocked = flow.blocked;
    out.pressToRefreshLastMs = flow.pressToRefreshLastMs;
    out.pressToRefreshMaxMs = flow.pressToRefreshMaxMs;
    return true;
}

void GuitionDriver::diagTimer(lv_timer_t *timer) {
    auto *self = static_cast<GuitionDriver *>(timer->user_data);
    self->lvglDisplay.logStats(TAG);
    gm_display::TouchDiagnostics t;
    self->touchDiagnostics(t);
    ESP_LOGI(TAG,
             "touch %s chip 0x%02X fw 0x%02X: %lu contacts (%lu short, %lu missed, %lu by poll), %lu interrupts, "
             "%lu I2C errors (%lu recovered, %lu cancelled); LVGL %lu presses, %lu releases, %lu cancels, %lu blocked, "
             "poll %lu ms avg %lu max; panel bus errors %lu",
             self->touchOk ? "ok" : "missing", t.chipId, t.firmware, static_cast<unsigned long>(t.contacts),
             static_cast<unsigned long>(t.shortTaps), static_cast<unsigned long>(t.missed),
             static_cast<unsigned long>(t.polledContacts), static_cast<unsigned long>(t.interrupts),
             static_cast<unsigned long>(t.i2cErrors), static_cast<unsigned long>(t.recovered),
             static_cast<unsigned long>(t.failedReads), static_cast<unsigned long>(t.presses),
             static_cast<unsigned long>(t.releases), static_cast<unsigned long>(t.cancels), static_cast<unsigned long>(t.blocked),
             static_cast<unsigned long>(t.uiPollAvgMs), static_cast<unsigned long>(t.uiPollMaxMs),
             static_cast<unsigned long>(self->panel.busErrors()));
}

void GuitionDriver::setBacklight(int level) {
    // Linear like the LilyGo backlight steps; 255 is fully on with the Arduino LEDC wrapper.
    const uint32_t duty = level >= MAX_BRIGHTNESS ? 255 : static_cast<uint32_t>(level) * 16;
    ledcWrite(GUITION_BL_LEDC_CHANNEL, duty);
}

void GuitionDriver::setBrightness(int level) {
    level = level < 0 ? 0 : (level > MAX_BRIGHTNESS ? MAX_BRIGHTNESS : level);
    if (!panelOk || (level == requestedLevel && brightness >= 0))
        return;
    requestedLevel = level;
    preview = false;
    applyBrightness();
}

void GuitionDriver::applyBrightness() {
    const int level = preview ? previousLevel : requestedLevel;
    if (level == brightness)
        return;
    if (level == 0) {
        lvglDisplay.setOutputEnabled(false);
        setBacklight(0);
        brightness = 0;
        // Even a failed sleep command can leave the panel partially off.
        needsWake = true;
        panel.setSleep(true);
        return;
    }
    if (needsWake) {
        if (panel.setSleep(false) != ESP_OK)
            return; // still dark, input blocked; servicePanel will retry
        needsWake = false;
        lvglDisplay.setOutputEnabled(true);
    }
    setBacklight(level);
    previousLevel = brightness = level;
}

void GuitionDriver::servicePanel(lv_timer_t *timer) {
    auto *self = static_cast<GuitionDriver *>(timer->user_data);
    if (self->preview && millis() - self->previewStart >= WAKE_PREVIEW_MS)
        self->preview = false;
    self->applyBrightness();
    // A partial repaint cannot recover a failed transfer. Require a whole frame.
    if (self->brightness > 0 && !self->lvglDisplay.hasFrame())
        self->lvglDisplay.invalidateAll();
}

bool GuitionDriver::installSDCard() {
#if GUITION_SD_BUS_WIDTH == 4
    SD_MMC.setPins(guition::SD_CLK, guition::SD_CMD, guition::SD_D0, guition::SD_D1, guition::SD_D2, guition::SD_D3);
    const bool oneBit = false;
#else
    // DAT3 high selects SD mode at power-up; the board pulls it up, drive it too since 1-bit mode leaves it alone.
    pinMode(guition::SD_D3, OUTPUT);
    digitalWrite(guition::SD_D3, HIGH);
    SD_MMC.setPins(guition::SD_CLK, guition::SD_CMD, guition::SD_D0);
    const bool oneBit = true;
#endif
    // maxOpenFiles 10 as the other boards: shot history is served from SD while logging. [GM-90]
    if (!SD_MMC.begin("/sdcard", oneBit, false, BOARD_MAX_SDMMC_FREQ, 10)) {
        ESP_LOGW(TAG, "no microSD card (or it failed to mount)");
        return false;
    }
    ESP_LOGI(TAG, "microSD type %d, %llu MB, %d-bit", SD_MMC.cardType(), SD_MMC.cardSize() / (1024 * 1024), oneBit ? 1 : 4);
    return true;
}
