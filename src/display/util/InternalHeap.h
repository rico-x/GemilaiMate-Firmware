#ifndef INTERNALHEAP_H
#define INTERNALHEAP_H

#include <cstddef>

// Largest malloc() that goes to the internal heap; anything bigger is served from PSRAM.
// About 50 KB of internal heap are left next to the display, BLE and Wi-Fi. At the arduino-esp32 default of 4096 the lwIP and
// web server buffers land there: two browser tabs and three downloads took all of it, Wi-Fi could not get a 1.6 KB transmit
// buffer and the network stood still until NetworkWatchdogPlugin reconnected. TCP segments are just under 1.5 KB, so 2048
// does not help. Not below 512, the size of LittleFS's caches: every flash read into PSRAM needs a bounce buffer.
constexpr size_t MALLOC_INTERNAL_MAX = 512;

#endif // INTERNALHEAP_H
