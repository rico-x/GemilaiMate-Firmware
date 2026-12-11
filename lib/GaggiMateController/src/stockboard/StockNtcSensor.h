#ifndef STOCKNTCSENSOR_H
#define STOCKNTCSENSOR_H

// Coffee boiler temperature from the stock board's NTC (stock firmware untouched): an ADS1115 powered from the stock
// board's 5 V and isolated from the controller (ISO1540 class) sits on the J18 I2C pins. See NtcTap.h and
// docs/stock-ntc-tap.md.

#include "NtcTap.h"
#include <Arduino.h>
#include <SoftWire.h>
#include <array>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <functional>
#include <peripherals/NtcTiming.h>
#include <peripherals/TemperatureSensor.h>

class StockNtcSensor : public TemperatureSensor {
  public:
    using error_callback_t = std::function<void()>;

    StockNtcSensor(uint8_t sdaPin, uint8_t sclPin, error_callback_t error_callback,
                   gm_stockboard::NtcDivider divider = {}, NtcTiming timing = {100, 1120.355f});
    ~StockNtcSensor() override;
    StockNtcSensor(const StockNtcSensor &) = delete;
    StockNtcSensor &operator=(const StockNtcSensor &) = delete;

    // Before setup(): true when an ADS1115 answers and reads a plausible 5 V rail on AIN1.
    bool probe();

    float read() override;
    bool isErrorState() override;
    void setup() override;

  private:
    bool readVolts(uint8_t channel, float &volts);
    void loop();
    void fail(const char *reason);
    [[noreturn]] static void monitorTask(void *arg);

    SoftWire wire;
    std::array<char, 8> txBuffer{};
    std::array<char, 8> rxBuffer{};
    error_callback_t errorCallback;
    gm_stockboard::NtcDivider divider;
    NtcTiming timing;
    NtcFaultWindow faultWindow;
    xTaskHandle taskHandle = nullptr;

    volatile float temperature = 0.0f;
    volatile bool fault = false;
    bool filterInitialized = false;
    volatile uint32_t lastFreshMs = 0;
    uint32_t lastSampleMs = 0;
    uint32_t staleTimeoutMs = 1000;

    const char *LOG_TAG = "StockNtc";
};

#endif // STOCKNTCSENSOR_H
