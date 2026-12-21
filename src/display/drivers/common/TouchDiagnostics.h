#pragma once
// Touch counters since boot for Settings -> Diagnostics, so missed taps can be measured on a running display
// without a serial monitor (opening the USB port resets the ESP32).

#include <cstdint>

namespace gm_display {

struct TouchDiagnostics {
    uint8_t chipId = 0, firmware = 0;
    // Touch controller reader
    uint32_t interrupts = 0;                           // touch interrupts
    uint32_t reads = 0;                                // successful register reads
    uint32_t i2cErrors = 0;                            // failed transfers, retries included
    uint32_t recovered = 0;                            // failed reads fixed by the immediate retry
    uint32_t failedReads = 0;                          // reads that failed twice: the gesture was cancelled
    uint32_t contacts = 0;                             // finger-down events
    uint32_t polledContacts = 0;                       // contacts found by the fallback poll instead of an interrupt
    uint32_t irqLatencyAvgUs = 0, irqLatencyMaxUs = 0; // interrupt to finished register read
    // Hand-over to LVGL
    uint32_t shortTaps = 0; // contacts over before LVGL polled; delivered as one press
    uint32_t missed = 0;    // contacts lost: more than one between two LVGL polls
    uint32_t uiPolls = 0;
    uint32_t uiPollAvgMs = 0, uiPollMaxMs = 0;
    uint32_t presses = 0;  // presses LVGL received
    uint32_t releases = 0; // presses that ended with a release
    uint32_t cancels = 0;  // presses cut off: I2C error, screen going dark
    uint32_t blocked = 0;  // contacts held back until the finger lifted (no frame yet, after an error)
    uint32_t pressToRefreshLastMs = 0, pressToRefreshMaxMs = 0; // contact to the end of the next refresh
};

} // namespace gm_display
