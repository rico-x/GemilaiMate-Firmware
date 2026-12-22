#ifndef PSMDIMMER_H
#define PSMDIMMER_H

#include <Arduino.h>
#include <esp_attr.h>
#include <freertos/FreeRTOS.h>

// Pulse-skip modulation of the pump SSR on the mains zero crossings, the algorithm of the PSM library it replaces
// (gaggimate/PSM.Library): each crossing adds the power to an accumulator, and the SSR conducts for the half-wave in
// which the accumulator overflows the range.
//
// Unlike the library, the zero-cross interrupt decides and writes the control pin inside one critical section on a
// spinlock, and set() takes the same spinlock: on either core, an interrupt that decided on runs wholly before a
// set(0) or sees the 0. And set(0) drives the pin low at once instead of at the next crossing. So after set(0)
// returns, the pin is low and stays low until a power above 0 is set.
class PsmDimmer {
  public:
    // At most one instance: the interrupt has no argument.
    PsmDimmer(uint8_t sensePin, uint8_t controlPin, unsigned int range, int mode, uint8_t divider = 1,
              uint8_t minIntervalMs = 0);
    PsmDimmer(const PsmDimmer &) = delete;
    PsmDimmer &operator=(const PsmDimmer &) = delete;

    // Power 0..range; 0 switches the SSR off now.
    void set(unsigned int value);
    // Zero crossings counted in one second; blocks for that second.
    unsigned int cps();
    // Act on every n-th crossing, e.g. 2 for a detector that signals both half-waves.
    void setDivider(uint8_t divider);

  private:
    static void IRAM_ATTR onInterrupt();
#ifdef GM_COMPACT_STANDALONE
    static void IRAM_ATTR onCompactInterrupt(void *arg);
#endif
    void IRAM_ATTR onZeroCross();

    static PsmDimmer *instance;

    const uint8_t controlPin;
    const unsigned int range;
    const uint8_t minIntervalMs;
    portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    // Under mux:
    unsigned int value = 0;
    unsigned int accumulator = 0;
    uint8_t divider = 1;
    uint8_t dividerCounter = 1;
#ifdef GM_COMPACT_STANDALONE
    uint32_t lastEdgeUs = 0;
#else
    uint32_t lastMs = 0;
#endif
    uint32_t crossings = 0;
};

#endif // PSMDIMMER_H
