// Native-host stand-in for the FreeRTOS headers the controller peripherals include, for tests that drive their loop()
// directly: tasks are never started, delays return at once.
#pragma once
#include <cstdint>
#include <mutex>

typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef unsigned int UBaseType_t;
#define pdTRUE 1
#define pdFALSE 0
#define portMAX_DELAY 0xFFFFFFFFu
#define portTICK_PERIOD_MS 1
#define pdMS_TO_TICKS(ms) static_cast<TickType_t>(ms)
#define configMINIMAL_STACK_SIZE 1024
#define configASSERT(x) ((void)0)

// Spinlock critical sections: a recursive mutex, held across threads standing in for cores and interrupts.
struct portMUX_TYPE {
    std::recursive_mutex mutex;
};
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(mux) (mux)->mutex.lock()
#define portEXIT_CRITICAL(mux) (mux)->mutex.unlock()
#define portENTER_CRITICAL_ISR(mux) (mux)->mutex.lock()
#define portEXIT_CRITICAL_ISR(mux) (mux)->mutex.unlock()
