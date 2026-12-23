#ifndef GAGGIMATECONTROLLER_H
#define GAGGIMATECONTROLLER_H
#include "ControllerConfig.h"
#include "PowerOutputGate.h"
#include "GaggiMateServer.h"
#include <array>
#include <atomic>
#include <freertos/queue.h>
#include <memory>
#include <peripherals/DigitalInput.h>
#include <peripherals/DistanceSensor.h>
#include <peripherals/FlowSensor.h>
#include <peripherals/HardwareScale.h>
#include <peripherals/Heater.h>
#include <peripherals/HeaterCoordinator.h>
#include <peripherals/LedController.h>
#include <peripherals/Max31855Thermocouple.h>
#include <peripherals/PressureSensor.h>
#include <peripherals/Pump.h>
#include <peripherals/PwmLight.h>
#include <peripherals/SimpleRelay.h>
#include <peripherals/addons/GearpumpAddon.h>
#include <stockboard/StockBoard.h>
#include <stockboard/StockChangeover.h>
#include <stockboard/StockNtcSensor.h>
#include <vector>

#ifdef GM_COMPACT_STANDALONE
// CompactLink sends a ping about once per second while control logic makes progress.
constexpr double PING_TIMEOUT_SECONDS = 5.0;
#else
constexpr double PING_TIMEOUT_SECONDS = 20.0;
#endif
constexpr unsigned long LED_HEALTH_CHECK_INTERVAL_MS = 5000;
constexpr unsigned long TANK_LEVEL_SEND_INTERVAL_MS = 5000;
constexpr unsigned long ERROR_STATE_LOG_INTERVAL_MS = 5000;

constexpr int DETECT_EN_PIN = 40;
constexpr int DETECT_VALUE_PIN = 11;

class GaggiMateController {
  public:
    explicit GaggiMateController(String version);
    // Compact Standalone: false when the board ID stayed unknown; nothing is configured then and loop() must not run.
    bool setup(void);
    void loop(void);

    void registerBoardConfig(ControllerConfig config);

    // A display is connected and pinging, and neither the pump nor the brew valve is on. A fault does not matter here.
    bool idleWithDisplay() const;

  private:
    void clearRetainedOutputDemands();
    bool detectBoard();
    void detectStockBoard();
    void restoreRetainedFault();
    void detectStockNtcTap();
    void detectAddon();
    void loadMachineHardware();
    void storeMachineHardware(const gm::MachineHardwareSettings &settings);
    void updateDualBoilerOutputs(unsigned long now);
    void updateChangeover(unsigned long now);
    bool steamLevelRequired() const;
    void handlePingTimeout(uint32_t now);
    static constexpr uint32_t LINK_DROP_RETRY_MS = 5000;
    uint32_t linkDroppedMs = 0; // when the watchdog last dropped a timed-out link
    void stopOutputs();
    void thermalRunawayShutdown(void);
    void startPidAutotune(void);
    void stopPidAutotune(void);
    void sendSensorData(void);
    void sendTankLevel();
    void handleSerialCommand(char c);
    bool isBondingSwitchOn() const;

    ControllerConfig _config = ControllerConfig{};
    GaggiMateServer _comms;

    std::unique_ptr<TemperatureSensor> brewTemperature;
    std::unique_ptr<TemperatureSensor> steamTemperature;
    std::unique_ptr<Heater> heater;
    std::unique_ptr<Heater> heater2;
    std::unique_ptr<HeaterCoordinator> heaterCoordinator;
    std::unique_ptr<Pump> pump;
    std::unique_ptr<SimpleRelay> valve;
    std::unique_ptr<SimpleRelay> alt;
    std::unique_ptr<SimpleRelay> refill;
    std::unique_ptr<SimpleRelay> aux;
    std::unique_ptr<PwmLight> lights;
    std::unique_ptr<PwmLight> baristaLight;
    std::unique_ptr<DigitalInput> brewBtn;
    std::unique_ptr<DigitalInput> steamBtn;
    std::unique_ptr<DigitalInput> waterBtn;
    std::unique_ptr<DigitalInput> waterSense;
    std::unique_ptr<DigitalInput> tankLevel;
    std::atomic<bool> steamLevelLow{true};
    std::atomic<bool> steamLevelKnown{false};
    std::atomic<bool> tankLevelOK{false};
    std::atomic<float> steamRequestedSetpoint{0.0f};
    unsigned long lastSensorSend = 0;
    std::unique_ptr<PressureSensor> pressureSensor;
    std::unique_ptr<LedController> ledController;
    std::unique_ptr<DistanceSensor> distanceSensor;
    QueueHandle_t hardwareRequests = nullptr;
    std::atomic<bool> controllerErrorPending{false};
#ifdef GM_COMPACT_STANDALONE
    std::atomic<bool> localSessionStarted{false};
#endif
    std::atomic<bool> hardwareSessionReady{false};
    bool hardwareConfigurationError = false;
    bool hardwareConfigurationStored = false;
    bool hardwareConfigurationAccepted = false;
    gm::MachineHardwareSettings machineHardware = gaggimate_MachineHardwareSettings_init_zero;
    std::unique_ptr<ADSAdc> adc;
    std::unique_ptr<FlowSensor> flowSensor;
    std::unique_ptr<HardwareScale> hardwareScale;

    std::unique_ptr<GearpumpAddon> gearpumpAddon;
    std::unique_ptr<StockBoard> stockBoard;
    StockNtcSensor *stockTap = nullptr; // owned by brewTemperature when the NTC tap was found
    std::unique_ptr<gm_stockboard::StockChangeover> changeover; // relays on stockRelayPin, NTC tap build only
    // Display setting (RelayControl index 4) as one StockChangeover::Request, kept across link loss.
    std::atomic<gm_stockboard::StockChangeover::Request> changeoverRequest{gm_stockboard::StockChangeover::Request::Unknown};
    std::atomic<bool> outputsBlocked{false};          // pump, brew valve and heater held off while the relays move
    std::atomic<float> boilerRequestedSetpoint{0.0f}; // coffee setpoint held back while the outputs are blocked
    uint8_t changeoverWait = 0;                       // last logged StockChangeover::Wait
    uint32_t retainedAtBoot = 0;                      // changeover record the reset left (restoreRetainedFault)

    std::array<char, 128> albaSwTxBuffer{};
    std::array<char, 128> albaSwRxBuffer{};
    std::unique_ptr<SoftWire> albaComms;
    std::unique_ptr<SoftWireBus> albaBus;

    std::vector<ControllerConfig> configs;

    String _version;
    unsigned long lastLedHealthCheck = 0;
    unsigned long lastTankLevelSend = 0;
    unsigned long lastErrorStateLog = 0;
    // Error state, ping watchdog and every power output write from the different tasks (see PowerOutputGate).
    PowerOutputGate gate{static_cast<uint32_t>(PING_TIMEOUT_SECONDS * 1000.0)};

    const char *LOG_TAG = "GaggiMateController";
};

#endif // GAGGIMATECONTROLLER_H
