#ifndef PSRAMWSBUFFER_H
#define PSRAMWSBUFFER_H

#include <ESPAsyncWebServer.h>
#include <display/util/InternalHeap.h>
#include <esp_heap_caps.h>

// AsyncWebSocket queues every outgoing message as a
// std::shared_ptr<std::vector<uint8_t>> with no allocator hook, so
// makeBuffer() lands any payload up to MALLOC_INTERNAL_MAX on the scarce
// internal heap — the 500 ms status broadcast alone
// churns it into fragmentation [GM-139]. Dropping the malloc-to-PSRAM
// threshold just while the payload vector is constructed routes it to PSRAM
// instead, with the heap allocator's built-in fallback to internal heap if
// PSRAM is exhausted. The window is a few µs; a concurrent malloc on another
// task at that moment merely lands in PSRAM too, which is harmless.
inline AsyncWebSocketSharedBuffer makePsramWsBuffer(size_t size) {
    heap_caps_malloc_extmem_enable(64);
    auto buffer = std::make_shared<std::vector<uint8_t>>(size);
    heap_caps_malloc_extmem_enable(MALLOC_INTERNAL_MAX);
    return buffer;
}

#endif // PSRAMWSBUFFER_H
