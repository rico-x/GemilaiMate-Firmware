#ifndef STOCKBOARD_H
#define STOCKBOARD_H

// Gemilai 3007 stock control board (CRM3007L.FW I2C slave) as the controller's power stage and sensor front end:
// the board keeps its triacs, NTCs, zero-cross detector and panel; the controller runs the PID loops, the pressure
// control and the brew logic and writes the outputs every 20 ms. Contract: docs/stock-board.md.

#include "SteamFeed.h"
#include "StockBoardProtocol.h"
#include "peripherals/TemperatureSensor.h"
#include <Arduino.h>
#include <SoftWire.h>
#include <array>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <functional>

class StockBoard {
  public:
    enum class Channel : uint8_t { Coffee = 0, Steam = 1 };
    // Panel buttons as controller button indices: 0 = S1, 1 = S2, 2 = power.
    using button_callback_t = std::function<void(uint8_t index, bool pressed)>;
    // Link lost, over-temperature, a sensor fault or a fault the board reports; the controller latches a shutdown.
    using fault_callback_t = std::function<void(const char *reason)>;

    static constexpr uint32_t pollIntervalMs = 20;
    // stop() waits this long for a transfer in progress: three operations at the 20 ms clock-stretch timeout and more.
    static constexpr uint32_t stopBusWaitMs = 250;

    StockBoard(uint8_t sdaPin, uint8_t sclPin);
    ~StockBoard();
    StockBoard(const StockBoard &) = delete;
    StockBoard &operator=(const StockBoard &) = delete;

    // Before start(): true when a board answers at 0x10 with a plausible status.
    bool probe();
    void start(button_callback_t buttons, fault_callback_t fault);

    void setHeater(Channel channel, bool on);
    void setPump(int percent);
    void setBrewValve(bool open);
    void setHotWater(bool open);
    // Steam heater setpoint after the controller's gating, 0 when off or unsafe; enables the thermoblock water feed.
    void setSteamTarget(float setpoint);
    // Everything off, written to the board at once. Serialised with the poll task, which builds its command with the bus
    // held: a command built before the stop reaches the board before the safe state, the next one is built from it.
    void stop();

    float temperature(Channel channel) const; // NaN without a fresh, valid reading
    bool healthy() const;
    bool steamKnob() const { return knob.load(); }
    uint8_t protocol() const { return version.load(); }
    bool steamFeedActive() const { return feeding.load(); }

    gm_stockboard::ValveMap valveMap;
    gm_stockboard::SteamFeedConfig feedConfig;
    // The display opens only the hot-water valve (a Max boiler pushes the water out); the thermoblock needs the pump.
    float hotWaterPumpPercent = 40.0f;
    float maxTemperature[2] = {static_cast<float>(MAX_SAFE_TEMP), static_cast<float>(MAX_SAFE_TEMP)};

  private:
    bool transfer(gm_stockboard::Status &status);
    gm_stockboard::Command buildCommand();
    void poll();
    void publish(const gm_stockboard::Status &status);
    void raise(const char *reason);
    static void loopTask(void *arg);

    SoftWire wire;
    std::array<char, 16> txBuffer{};
    std::array<char, 16> rxBuffer{};
    SemaphoreHandle_t busMutex;
    xTaskHandle taskHandle = nullptr;

    button_callback_t buttonCallback;
    fault_callback_t faultCallback;

    std::atomic<bool> heater[2]{};
    std::atomic<int> pump{0};
    std::atomic<bool> brewValve{false};
    std::atomic<bool> hotWater{false};
    std::atomic<float> steamTarget{0.0f};

    std::atomic<float> temp[2]{};
    std::atomic<bool> knob{false};
    std::atomic<uint8_t> version{gm_stockboard::protocolV1};
    std::atomic<bool> feeding{false};
    std::atomic<bool> linkHealthy{false};
    std::atomic<bool> faulted{false};

    gm_stockboard::LinkMonitor link;
    gm_stockboard::SteamFeed steamFeed;
    bool buttonState[3] = {false, false, false};
    bool wasHealthy = false;

    const char *LOG_TAG = "StockBoard";
};

#endif // STOCKBOARD_H
