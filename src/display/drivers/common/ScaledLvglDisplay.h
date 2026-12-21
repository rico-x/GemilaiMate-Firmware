#pragma once
// LVGL display at a virtual resolution 4/3 of the panel's, e.g. the 480x480 EEZ UI on a 360x360 panel.
// LVGL renders dirty areas into one PSRAM buffer at 480x480; a rounder grows every area to whole 4x4 blocks,
// so each flush scales on its own (Scale43.h) into small strips that the panel driver streams out by DMA.
// Touch points come in panel pixels and leave in virtual pixels; mirroring and rotation happen here, once.
// Reusable by any panel that can take a window of rows in strips (StripSink).

#include "Scale43.h"
#include "TouchSample.h"
#include "TouchTransform.h"
#include <cstdint>
#include <lvgl.h>

namespace gm_display {

class StripSink {
  public:
    virtual ~StripSink() = default;
    // Pixels one strip buffer holds.
    virtual size_t stripCapacityPixels() const = 0;
    // Opens a physical window; the rows follow top to bottom in strips. False on a bus error.
    virtual bool beginWindow(int x, int y, int w, int h) = 0;
    // A free strip buffer, waiting for the DMA to release one; nullptr on a bus error.
    virtual uint16_t *acquireStrip() = 0;
    // Sends w * rows pixels of the strip; last closes the window once it is out. Returns at once, the DMA runs on.
    virtual bool submitStrip(uint16_t *strip, int rows, bool last) = 0;
    // Wait for the first complete frame before accepting input. Synchronous sinks need no fence.
    virtual bool finishFrame() { return true; }
};

// One instantiation of gm_scale43::scaleBlocks, picked at build time with the byte order the sink wants.
using ScaleFn = void (*)(const uint16_t *src, size_t srcStride, int srcWidth, int blockRows, uint16_t *dst, size_t dstStride);

// Reads one point in panel pixels (0..physical-1). contactMs: when a new contact first
// raised the controller's interrupt (millis), 0 if unknown or not new; only feeds the latency figure.
using TouchReader = TouchSample (*)(void *ctx, int16_t &x, int16_t &y, uint32_t &contactMs);

struct ScaledDisplayStats {
    uint32_t refreshes = 0; // LVGL refresh cycles
    uint32_t flushes = 0;   // areas sent
    uint64_t pixelsOut = 0; // physical pixels sent
    uint64_t scaleUs = 0;   // time spent scaling
    uint64_t waitUs = 0;    // time spent waiting for a free strip (DMA behind)
    uint64_t flushUs = 0;   // whole flush callbacks
    uint32_t maxFlushUs = 0;
    uint32_t sinkErrors = 0;
    uint32_t misaligned = 0;   // areas the rounder did not align (should stay 0)
    uint32_t maxRefreshMs = 0; // longest render + flush of one refresh
    uint32_t touchReads = 0;
    uint32_t lastPressToRefreshMs = 0; // first contact (touch interrupt) to the end of the next refresh
    uint32_t maxPressToRefreshMs = 0;
};

// What reached LVGL since boot; logStats() leaves these alone.
struct TouchFlowStats {
    uint32_t polls = 0;
    uint64_t pollSumMs = 0; // gaps between polls, for the average
    uint32_t pollMaxMs = 0; // longest gap: LVGL busy rendering
    uint32_t presses = 0;   // presses LVGL received
    uint32_t releases = 0;  // presses that ended with a release
    uint32_t cancels = 0;   // presses cut off (I2C error, screen going dark)
    uint32_t blocked = 0;   // contacts held back by the guard until the finger lifted
    uint32_t pressToRefreshLastMs = 0, pressToRefreshMaxMs = 0;
};

class ScaledLvglDisplay {
  public:
    // virtualWidth/Height must be multiples of 4; the panel is 3/4 of that.
    bool begin(int virtualWidth, int virtualHeight, StripSink &sink, ScaleFn scale);
    // Keeps LVGL redrawing the real UI to measure the frame rate (bench builds only): the whole screen when areaSize
    // is 0 (worst case), else a centred areaSize x areaSize square, about one gauge or readout changing.
    void setContinuousRefresh(bool on, int areaSize = 0);
    void attachTouch(TouchReader reader, void *ctx, const TouchTransform &transform);
    // Repaints everything on the next refresh, e.g. after the panel wakes.
    void invalidateAll();
    void setOutputEnabled(bool enabled);
    bool hasFrame() const { return frameReady; }
    // Turns the picture and the touch 180 degrees on the panel (screen mounted upside down) and repaints.
    void setFlipped(bool on);
    bool isFlipped() const { return flipped; }

    lv_disp_t *display() const { return disp; }
    const ScaledDisplayStats &stats() const { return counters; }
    const TouchFlowStats &touchStats() const { return touchFlow; }
    // Logs and resets the window counters: fps, per-flush times, heap and PSRAM.
    void logStats(const char *tag);

  private:
    static void flushCb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color);
    static void rounderCb(lv_disp_drv_t *drv, lv_area_t *area);
    static void monitorCb(lv_disp_drv_t *drv, uint32_t timeMs, uint32_t px);
    static void touchCb(lv_indev_drv_t *drv, lv_indev_data_t *data);
    static void benchTick(lv_timer_t *timer);
    void blockInput();
    void flush(const lv_area_t *area, const uint16_t *src);

    lv_disp_draw_buf_t drawBuf{};
    lv_disp_drv_t dispDrv{};
    lv_indev_drv_t indevDrv{};
    lv_disp_t *disp = nullptr;
    StripSink *sink = nullptr;
    ScaleFn scale = nullptr;
    lv_timer_t *benchTimer = nullptr;
    int benchArea = 0;
    int vw = 0, vh = 0, pw = 0, ph = 0;

    bool outputEnabled = true;
    bool frameReady = false;
    lv_indev_t *pointer = nullptr;
    TouchGuard guard;
    TouchReader touchReader = nullptr;
    void *touchCtx = nullptr;
    TouchTransform touchTransform; // baseTransform, plus 180 degrees while flipped
    TouchTransform baseTransform;
    bool flipped = false;
    int16_t lastX = 0, lastY = 0;
    uint32_t pressStampMs = 0; // contact of a press LVGL has seen, waiting for the next refresh; 0: none
    bool wasPressed = false;
    bool rawPressed = false; // the reader's last sample, before the guard
    uint32_t lastPollMs = 0;
    TouchFlowStats touchFlow;

    ScaledDisplayStats counters;
    uint32_t windowStartMs = 0;
};

} // namespace gm_display
