// Native-host stand-in, see FreeRTOS.h: mutex semaphores on std::timed_mutex. A test can set
// nativeSemaphoreTakeHook to run once, on the next take, before the mutex is tried: a seam to run another
// thread's work right before a lock is taken.
#pragma once
#include "FreeRTOS.h"
#include <chrono>
#include <functional>
#include <mutex>

struct NativeSemaphore {
    std::timed_mutex mutex;
};
typedef NativeSemaphore *SemaphoreHandle_t;

inline std::function<void()> nativeSemaphoreTakeHook;

inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new NativeSemaphore(); }
inline void vSemaphoreDelete(SemaphoreHandle_t semaphore) { delete semaphore; }
inline BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks) {
    if (nativeSemaphoreTakeHook) {
        auto hook = std::move(nativeSemaphoreTakeHook);
        nativeSemaphoreTakeHook = nullptr;
        hook();
    }
    if (ticks == portMAX_DELAY) {
        semaphore->mutex.lock();
        return pdTRUE;
    }
    return semaphore->mutex.try_lock_for(std::chrono::milliseconds(ticks)) ? pdTRUE : pdFALSE;
}
inline BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore) {
    semaphore->mutex.unlock();
    return pdTRUE;
}
