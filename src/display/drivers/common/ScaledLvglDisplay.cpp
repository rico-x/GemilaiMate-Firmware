#include "ScaledLvglDisplay.h"

#include <algorithm>

#if defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
static int64_t nowUs() { return esp_timer_get_time(); }
static uint32_t nowMs() { return millis(); }
static void *allocFrame(size_t bytes) { return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
#else // desktop simulator
#include <chrono>
#include <cstdio>
#include <cstdlib>
static int64_t nowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static uint32_t nowMs() { return static_cast<uint32_t>(nowUs() / 1000); }
static void *allocFrame(size_t bytes) { return std::malloc(bytes); }
#endif

namespace gm_display {

using gm_scale43::BLOCK_IN;
using gm_scale43::BLOCK_OUT;

constexpr uint32_t TOUCH_READ_PERIOD_MS = 10;

bool ScaledLvglDisplay::begin(int virtualWidth, int virtualHeight, StripSink &stripSink, ScaleFn scaleFn) {
    if (virtualWidth % BLOCK_IN || virtualHeight % BLOCK_IN || scaleFn == nullptr)
        return false;
    vw = virtualWidth;
    vh = virtualHeight;
    pw = gm_scale43::physicalExtent(vw);
    ph = gm_scale43::physicalExtent(vh);
    sink = &stripSink;
    scale = scaleFn;
    // One full-size buffer: every dirty area renders and flushes in one piece, so a 4x4 block never straddles two
    // flushes. The flush only reads it while scaling into the strips, so LVGL gets it back before the DMA ends.
    const size_t pixels = static_cast<size_t>(vw) * vh;
    auto *buf = static_cast<lv_color_t *>(allocFrame(pixels * sizeof(lv_color_t)));
    if (buf == nullptr)
        return false;

    lv_init();
    lv_disp_draw_buf_init(&drawBuf, buf, nullptr, pixels);
    lv_disp_drv_init(&dispDrv);
    dispDrv.hor_res = vw;
    dispDrv.ver_res = vh;
    dispDrv.flush_cb = flushCb;
    dispDrv.rounder_cb = rounderCb;
    dispDrv.monitor_cb = monitorCb;
    dispDrv.draw_buf = &drawBuf;
    dispDrv.full_refresh = 0;
    dispDrv.direct_mode = 0;
    dispDrv.user_data = this;
    disp = lv_disp_drv_register(&dispDrv);
    windowStartMs = nowMs();
    return disp != nullptr;
}

void ScaledLvglDisplay::attachTouch(TouchReader reader, void *ctx, const TouchTransform &transform) {
    touchReader = reader;
    touchCtx = ctx;
    baseTransform = transform;
    touchTransform = transform;
    touchTransform.rotation = static_cast<uint8_t>((transform.rotation + (flipped ? 2 : 0)) & 3);
    lv_indev_drv_init(&indevDrv);
    indevDrv.type = LV_INDEV_TYPE_POINTER;
    indevDrv.read_cb = touchCb;
    indevDrv.user_data = this;
    indevDrv.disp = disp;
    pointer = lv_indev_drv_register(&indevDrv);
    // LVGL's default 30 ms only fires on every second 25 ms UI loop, about 50 ms between polls.
    if (pointer != nullptr && pointer->driver->read_timer != nullptr)
        lv_timer_set_period(pointer->driver->read_timer, TOUCH_READ_PERIOD_MS);
}

void ScaledLvglDisplay::setOutputEnabled(bool enabled) {
    outputEnabled = enabled;
    blockInput();
    if (enabled)
        invalidateAll();
}

void ScaledLvglDisplay::blockInput() {
    frameReady = false;
    guard.block();
    // The full redraw can finish before the next touch poll. Cancel any press now.
    if (wasPressed) {
        lv_indev_wait_release(pointer);
        wasPressed = false;
        pressStampMs = 0;
        ++touchFlow.cancels;
    }
}

void ScaledLvglDisplay::invalidateAll() {
    if (disp != nullptr)
        lv_obj_invalidate(lv_disp_get_scr_act(disp));
}

void ScaledLvglDisplay::setFlipped(bool on) {
    if (flipped == on)
        return;
    flipped = on;
    touchTransform = baseTransform;
    touchTransform.rotation = static_cast<uint8_t>((baseTransform.rotation + (on ? 2 : 0)) & 3);
    invalidateAll();
}

void ScaledLvglDisplay::benchTick(lv_timer_t *timer) {
    auto *self = static_cast<ScaledLvglDisplay *>(timer->user_data);
    if (self->benchArea <= 0) {
        self->invalidateAll();
        return;
    }
    lv_area_t a;
    a.x1 = (self->vw - self->benchArea) / 2;
    a.y1 = (self->vh - self->benchArea) / 2;
    a.x2 = a.x1 + self->benchArea - 1;
    a.y2 = a.y1 + self->benchArea - 1;
    lv_obj_invalidate_area(lv_scr_act(), &a);
}

void ScaledLvglDisplay::setContinuousRefresh(bool on, int areaSize) {
    benchArea = areaSize;
    if (on && benchTimer == nullptr)
        benchTimer = lv_timer_create(benchTick, 1, this);
    else if (!on && benchTimer != nullptr) {
        lv_timer_del(benchTimer);
        benchTimer = nullptr;
    }
}

void ScaledLvglDisplay::rounderCb(lv_disp_drv_t *drv, lv_area_t *area) {
    int x1 = area->x1, y1 = area->y1, x2 = area->x2, y2 = area->y2;
    if (gm_scale43::alignArea(x1, y1, x2, y2, drv->hor_res, drv->ver_res)) {
        area->x1 = x1;
        area->y1 = y1;
        area->x2 = x2;
        area->y2 = y2;
    }
}

void ScaledLvglDisplay::flushCb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color) {
    auto *self = static_cast<ScaledLvglDisplay *>(drv->user_data);
    if (self->outputEnabled)
        self->flush(area, reinterpret_cast<const uint16_t *>(color));
    lv_disp_flush_ready(drv);
}

void ScaledLvglDisplay::flush(const lv_area_t *area, const uint16_t *src) {
    const int64_t start = nowUs();
    const int srcStride = area->x2 - area->x1 + 1; // LVGL packs the area rows tightly in the buffer
    // Whole blocks inside the area. The rounder makes that the whole area; anything else is counted and the
    // partial blocks at the edges are left out rather than read past the area.
    const int bx1 = (area->x1 + BLOCK_IN - 1) / BLOCK_IN, by1 = (area->y1 + BLOCK_IN - 1) / BLOCK_IN;
    const int bx2 = (area->x2 + 1) / BLOCK_IN, by2 = (area->y2 + 1) / BLOCK_IN; // exclusive
    if (bx1 * BLOCK_IN != area->x1 || by1 * BLOCK_IN != area->y1 || bx2 * BLOCK_IN != area->x2 + 1 ||
        by2 * BLOCK_IN != area->y2 + 1)
        ++counters.misaligned;
    if (bx2 <= bx1 || by2 <= by1)
        return;
    src += static_cast<size_t>(by1 * BLOCK_IN - area->y1) * srcStride + (bx1 * BLOCK_IN - area->x1);
    const int blocksWide = bx2 - bx1, blockRows = by2 - by1;
    const int outW = blocksWide * BLOCK_OUT;
    const int srcW = blocksWide * BLOCK_IN;
    const int stripBlockRows = std::max<int>(1, static_cast<int>(sink->stripCapacityPixels() / (outW * BLOCK_OUT)));

    // Flipped: the window mirrors through the panel centre and goes out bottom strip first, each strip reversed. A
    // strip is outW pixels per row with no padding, so reversing it as one run reverses its rows and their pixels.
    const int outH = blockRows * BLOCK_OUT;
    const int wx = flipped ? pw - bx1 * BLOCK_OUT - outW : bx1 * BLOCK_OUT;
    const int wy = flipped ? ph - by1 * BLOCK_OUT - outH : by1 * BLOCK_OUT;
    const bool fullFrame = outW == pw && outH == ph;
    if (!sink->beginWindow(wx, wy, outW, outH)) {
        blockInput();
        ++counters.sinkErrors;
        return;
    }
    int64_t scaleUs = 0, waitUs = 0;
    for (int done = 0; done < blockRows;) {
        const int n = std::min(stripBlockRows, blockRows - done);
        const int br = flipped ? blockRows - done - n : done;
        done += n;
        const int64_t t0 = nowUs();
        uint16_t *strip = sink->acquireStrip();
        const int64_t t1 = nowUs();
        waitUs += t1 - t0;
        if (strip == nullptr) {
            blockInput();
            ++counters.sinkErrors;
            return;
        }
        scale(src + static_cast<size_t>(br) * BLOCK_IN * srcStride, srcStride, srcW, n, strip, outW);
        if (flipped)
            std::reverse(strip, strip + static_cast<size_t>(outW) * n * BLOCK_OUT);
        scaleUs += nowUs() - t1;
        if (!sink->submitStrip(strip, n * BLOCK_OUT, done >= blockRows)) {
            blockInput();
            ++counters.sinkErrors;
            return;
        }
    }
    if (fullFrame && !frameReady) {
        frameReady = sink->finishFrame();
        if (!frameReady)
            ++counters.sinkErrors;
    }
    const uint32_t total = static_cast<uint32_t>(nowUs() - start);
    ++counters.flushes;
    counters.pixelsOut += static_cast<uint64_t>(outW) * blockRows * BLOCK_OUT;
    counters.scaleUs += scaleUs;
    counters.waitUs += waitUs;
    counters.flushUs += total;
    counters.maxFlushUs = std::max(counters.maxFlushUs, total);
}

void ScaledLvglDisplay::monitorCb(lv_disp_drv_t *drv, uint32_t timeMs, uint32_t) {
    auto *self = static_cast<ScaledLvglDisplay *>(drv->user_data);
    ++self->counters.refreshes;
    self->counters.maxRefreshMs = std::max(self->counters.maxRefreshMs, timeMs);
    if (self->pressStampMs != 0) {
        const uint32_t latency = nowMs() - self->pressStampMs;
        self->pressStampMs = 0;
        // A press that changed nothing on screen waits for an unrelated redraw; those are not latency.
        if (latency < 1000) {
            self->counters.lastPressToRefreshMs = latency;
            self->counters.maxPressToRefreshMs = std::max(self->counters.maxPressToRefreshMs, latency);
            self->touchFlow.pressToRefreshLastMs = latency;
            self->touchFlow.pressToRefreshMaxMs = std::max(self->touchFlow.pressToRefreshMaxMs, latency);
        }
    }
}

void ScaledLvglDisplay::touchCb(lv_indev_drv_t *drv, lv_indev_data_t *data) {
    auto *self = static_cast<ScaledLvglDisplay *>(drv->user_data);
    int16_t x = 0, y = 0;
    uint32_t contactMs = 0;
    ++self->counters.touchReads;
    TouchFlowStats &flow = self->touchFlow;
    const uint32_t now = nowMs();
    if (flow.polls++ > 0) {
        const uint32_t gap = now - self->lastPollMs;
        flow.pollSumMs += gap;
        flow.pollMaxMs = std::max(flow.pollMaxMs, gap);
    }
    self->lastPollMs = now;
    const auto sample = self->touchReader ? self->touchReader(self->touchCtx, x, y, contactMs) : TouchSample::Cancel;
    const auto result = self->guard.filter(sample, self->frameReady);
    if (sample == TouchSample::Pressed && !self->rawPressed && result == TouchSample::Cancel)
        ++flow.blocked;
    if (sample != TouchSample::Idle)
        self->rawPressed = sample == TouchSample::Pressed;
    if (result == TouchSample::Cancel && self->wasPressed) {
        // LVGL 8 turns the following REL into PRESS_LOST rather than RELEASED + CLICKED.
        lv_indev_wait_release(self->pointer);
        self->pressStampMs = 0;
        ++flow.cancels;
    }
    const bool pressed = result == TouchSample::Pressed;
    if (pressed && !self->wasPressed)
        ++flow.presses;
    else if (!pressed && self->wasPressed && result != TouchSample::Cancel)
        ++flow.releases;
    if (pressed) {
        mapTouch(x, y, self->pw, self->ph, self->vw, self->vh, self->touchTransform);
        self->lastX = x;
        self->lastY = y;
        if (!self->wasPressed)
            self->pressStampMs = contactMs; // timed to the end of the refresh that follows
    }
    self->wasPressed = pressed;
    data->point.x = self->lastX; // LVGL wants the last point on release too
    data->point.y = self->lastY;
    data->state = pressed ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
}

void ScaledLvglDisplay::logStats(const char *tag) {
    const uint32_t now = nowMs();
    const uint32_t span = std::max<uint32_t>(1, now - windowStartMs);
    const ScaledDisplayStats &c = counters;
    const uint32_t f = std::max<uint32_t>(1, c.flushes);
#if defined(ARDUINO_ARCH_ESP32)
    ESP_LOGI(tag,
             "%.1f refresh/s, %lu flushes, %.2f Mpx/s out; per flush: scale %lu us, wait %lu us, total %lu us "
             "(max %lu us); max refresh %lu ms; press->refresh %lu ms (max %lu); errors %lu, misaligned %lu",
             c.refreshes * 1000.0f / span, static_cast<unsigned long>(c.flushes), c.pixelsOut / (span * 1000.0f),
             static_cast<unsigned long>(c.scaleUs / f), static_cast<unsigned long>(c.waitUs / f),
             static_cast<unsigned long>(c.flushUs / f), static_cast<unsigned long>(c.maxFlushUs),
             static_cast<unsigned long>(c.maxRefreshMs), static_cast<unsigned long>(c.lastPressToRefreshMs),
             static_cast<unsigned long>(c.maxPressToRefreshMs), static_cast<unsigned long>(c.sinkErrors),
             static_cast<unsigned long>(c.misaligned));
    ESP_LOGI(tag, "heap internal free %u (min %u, largest %u), PSRAM free %u (largest %u)",
             heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
#else
    std::printf("[%s] %.1f refresh/s, %u flushes; per flush scale %u us, total %u us; misaligned %u\n", tag,
                c.refreshes * 1000.0f / span, c.flushes, static_cast<unsigned>(c.scaleUs / f),
                static_cast<unsigned>(c.flushUs / f), c.misaligned);
#endif
    const uint32_t sinkErrors = c.sinkErrors, misaligned = c.misaligned, touchReads = c.touchReads;
    counters = ScaledDisplayStats{};
    counters.sinkErrors = sinkErrors; // errors stay cumulative
    counters.misaligned = misaligned;
    counters.touchReads = touchReads;
    windowStartMs = now;
}

} // namespace gm_display
