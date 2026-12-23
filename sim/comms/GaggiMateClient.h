// Mock of the display-side NanoPbComm facade. Same public surface the firmware
// uses, but instead of NimBLE it drives a local MockController and fires the
// response callbacks directly. Shadows lib/NanoPbComm/src/GaggiMateClient.h in
// the simulator build.
#pragma once

#include "GaggiMateComm.h"
#include "MachineHardwareSettings.h"
#include "MockController.h"
#include <Arduino.h>
#include <cstdint>
#include <functional>
#include <vector>

// The firmware references unqualified `vector` in some signatures (it gets it
// transitively on-device); make it available wherever the comms header lands.
using std::vector;

// Protocol version the firmware checks against; report the same so there's no
// "protocol mismatch" path in the simulator.
namespace gm_proto {
static constexpr uint32_t PROTOCOL_VERSION = 9;
static constexpr uint32_t ADDON_GEMILAIMATE_BUILD = 102;
}

// Stand-in for the nanopb gm::Payload: a tagged command the build*() helpers
// produce and send()/sendBatch() apply to the MockController.
namespace gm {
struct Payload {
    enum Type {
        None,
        Ping,
        Boiler,
        Pump,
        Relay,
        Heater,
        PumpSettings,
        Autotune,
        PressureScale,
        ScaleFactors,
        Tare,
        HardwareScaleTare,
        Led
    } type = None;
    BoilerCommand boiler;
    PumpCommand pump;
    RelayCommand relay;
};
} // namespace gm

class OtaSender;

class GaggiMateClient {
  public:
    using ConnectionCallback = std::function<void(bool connected)>;
    using IncompatibleCallback = std::function<void(const String &info)>;
    using SystemInfoCallback =
        std::function<void(const char *hardware, const char *version, uint32_t protocolVersion, bool dimming, bool pressure,
                           bool ledControl, bool tof, bool dualBoiler, std::vector<uint32_t> addons)>;
    using SensorCallback =
        std::function<void(float temperature, float temperature2, float pressure, float puckFlow, float pumpFlow,
                           float puckResistance, float pumpPower, float heaterPower, float waterPumped)>;
    // `session`: the link session the report was received on (see getSession()).
    using ButtonCallback = std::function<void(uint8_t index, bool pressed, uint32_t session)>;
    using AutotuneResultCallback = std::function<void(float kp, float ki, float kd, float kf)>;
    using VolumetricCallback = std::function<void(float volume)>;
    using ScaleCallback =
        std::function<void(float weight, float cell1Weight, float cell2Weight, bool cell1Valid, bool cell2Valid)>;
    using SteamLevelCallback = std::function<void(bool low)>;
    using StockChangeoverCallback = std::function<void(bool coil, uint8_t request, uint8_t wait)>;
    using TankLevelCallback = std::function<void(bool present, bool full)>;
    using MachineHardwareCallback = std::function<void(uint32_t hash, bool ready, bool error)>;
    using TofCallback = std::function<void(uint32_t distance)>;
    using ErrorCallback = std::function<void(int code)>;

    GaggiMateClient();

    void enableUart(uint8_t, uint8_t) {} // the mocked link has no wire
    void init(const String &deviceName);
    void loop();

    bool isReadyForConnection() const { return _initialized; }
    bool connectToServer();
    void setLinkAvailable(bool available);
    // Sim only: the link drops and "another controller" answers a few seconds later.
    void clearBonds(bool skip = true);
    bool isLinkAvailable() const { return _linkAvailable; }
    bool isConnected() const { return _connected; }
    void disconnect() { _connected = false; }
    // Sim only: drop and restore the link at once, losing the disconnect event the way a fast BLE flap can on the
    // device (Endpoint::handleConnection resets the dispatch queue). The app sees only the new connection.
    void flapLink();
    // Sim only: flap the link while the display builds its next pump command, after it has read the link session:
    // on the device the logic task can be there when the BLE host task reconnects.
    void flapLinkWhileBuildingPump() { _flapOnPumpBuild = true; }
    // Sim only: flap the link right after the next session read, as the BLE host task can on the device between a
    // task taking the session and acting on it.
    void flapLinkAfterNextSessionRead() { _flapOnSessionRead = true; }
    // Like Endpoint::session(): changes on every link up or down.
    uint32_t getSession() const;

    uint32_t getLatencyMs() const { return 18; }
    uint32_t getLastLatencyMs() const { return 18; }
    bool hasLatency() const { return _connected; }
    uint32_t getRetransmits() const { return 0; }
    bool isIdle() const { return true; }
    void setLowLatency(bool) {}
    LinkType getLinkType() const { return _connected ? LinkType::Ble : LinkType::None; }
    int getRssi() const { return _connected ? -50 : 0; }
    OtaSender *getOtaSender() { return nullptr; }

    // build*: compose a command without sending.
    gm::Payload buildPing();
    gm::Payload buildBoilerControl(uint8_t index, BoilerControlMode mode, float setpoint);
    gm::Payload buildPumpControl(uint8_t index, PumpControlMode mode, float power, float pressure, float flow);
    gm::Payload buildRelayControl(uint8_t index, bool open);
    gm::Payload buildHeaterSettings(float kp, float ki, float kd, float kf, bool heaterCoordinationEnabled, uint32_t handoverMs,
                                    float steamKp, float steamKi, float steamKd);
    gm::Payload buildPumpSettings(float a, float b, float c, float d, float commutationGain, float convergenceGain,
                                  float integralGain, float maxPower);
    gm::Payload buildAutotune(uint32_t testTime, uint32_t samples, uint32_t heaterWattage);
    gm::Payload buildPressureScale(float scale);
    gm::Payload buildTare();
    gm::Payload buildHardwareScaleTare();
    gm::Payload buildScaleFactors(float, float, uint16_t = 10, float = 0.80f, float = 0.80f) {
        return {gm::Payload::ScaleFactors};
    }
    gm::Payload buildLedControl(const LedChannelCommand *channels, size_t count);

    void sendPing();
    void sendBoilerControl(uint8_t index, BoilerControlMode mode, float setpoint);
    void sendPumpControl(uint8_t index, PumpControlMode mode, float power, float pressure, float flow);
    void sendRelayControl(uint8_t index, bool open);
    void sendHeaterSettings(float kp, float ki, float kd, float kf, bool heaterCoordinationEnabled, uint32_t handoverMs,
                            float steamKp, float steamKi, float steamKd);
    // The mock accepts any hardware configuration at once, like a controller that needs no restart.
    void sendMachineHardware(const gm::MachineHardwareSettings &settings) {
        if (_machineHardwareCb)
            _machineHardwareCb(machineHardwareHash(settings), true, false);
    }
    void sendPumpSettings(float a, float b, float c, float d, float commutationGain, float convergenceGain, float integralGain,
                          float maxPower, float slipA, float slipB, float slipC, float slipD, float minPower = 0.0f);
    void sendAutotune(uint32_t testTime, uint32_t samples, uint32_t heaterWattage);
    void sendPressureScale(float scale);
    void sendScaleFactors(float, float, uint16_t = 10, float = 0.80f, float = 0.80f) {} // no hardware scale in the mock
    void tare();
    void tareHardwareScale();
    void sendLedControl(const LedChannelCommand *channels, size_t count);

    void send(const gm::Payload &payload);
    void sendBatch(const gm::Payload *payloads, size_t count);
    // Queues the batch only while the link session is still `session` (see Endpoint::sendBatch).
    bool sendBatch(const gm::Payload *payloads, size_t count, uint32_t session);

    // Sim only: pump and relay commands the mock controller received, in delivery order.
    struct ControlFrame {
        unsigned long at;
        uint32_t session;
        gm::Payload payload;
    };
    const std::vector<ControlFrame> &getControlLog() const { return _controlLog; }
    void clearControlLog() { _controlLog.clear(); }

    void onIncompatibleController(IncompatibleCallback cb) { _incompatibleCb = std::move(cb); }
    // Sim only: the controller reports its error state, as it does on a fault and after every connection.
    void reportError(int code) {
        if (_errorCb)
            _errorCb(code);
    }
    void onConnectionChanged(ConnectionCallback cb) { _connCb = std::move(cb); }
    void onSendFailed(std::function<void()> cb) { _sendFailedCb = std::move(cb); }
    // Sim only: a reliable frame ran out of retries on a live link.
    void simulateSendFailed() {
        if (_sendFailedCb)
            _sendFailedCb();
    }
    void onSystemInfo(SystemInfoCallback cb) { _systemInfoCb = std::move(cb); }
    void onSensorData(SensorCallback cb) { _sensorCb = std::move(cb); }
    void onButtonState(ButtonCallback cb) { _buttonCb = std::move(cb); }
    // Sim only: inject a physical button edge as if the controller board reported it on the current link.
    void simulateButton(uint8_t index, bool pressed) {
        const uint32_t session = _session; // taken on receipt, like Endpoint::payloadSession()
        if (_flapBeforeButtonDispatch) {
            _flapBeforeButtonDispatch = false;
            flapLink();
        }
        if (_buttonCb)
            _buttonCb(index, pressed, session);
    }
    // Sim only: flap the link after the next button report was received and before the display handles it, as the
    // BLE host task can on the device while the dispatch task holds the report.
    void flapLinkBeforeNextButtonDispatch() { _flapBeforeButtonDispatch = true; }
    // Sim only: hold the boiler temperature the controller reports; NAN lets it follow the thermal model again.
    void simulateTemperature(float celsius) { _mock.pinTemperature(celsius); }
    void onAutotuneResult(AutotuneResultCallback cb) { _autotuneResultCb = std::move(cb); }
    void onVolumetricMeasurement(VolumetricCallback cb) { _volumetricCb = std::move(cb); }
    void onScaleMeasurement(ScaleCallback cb) { _scaleCb = std::move(cb); }
    void onTofMeasurement(TofCallback cb) { _tofCb = std::move(cb); }
    void onSteamLevel(SteamLevelCallback cb) { _steamLevelCb = std::move(cb); } // the single-boiler mock has no level sensors
    void onTankLevel(TankLevelCallback cb) { _tankLevelCb = std::move(cb); }
    void onStockChangeover(StockChangeoverCallback cb) { _stockChangeoverCb = std::move(cb); } // the mock has no relays
    void onMachineHardware(MachineHardwareCallback cb) { _machineHardwareCb = std::move(cb); }
    void onError(ErrorCallback cb) { _errorCb = std::move(cb); }

  private:
    MockController _mock;

    bool _initialized = false;
    bool _connected = false;
    bool _linkAvailable = true;
    bool _pendingConnect = false;
    uint32_t _newControllerAtMs = 0; // 0 = nothing forgotten
    uint32_t _session = 0;
    bool _flapOnPumpBuild = false;
    mutable bool _flapOnSessionRead = false;
    bool _flapBeforeButtonDispatch = false;
    std::function<void()> _sendFailedCb;
    std::vector<ControlFrame> _controlLog;
    bool _autotunePending = false;
    uint32_t _autotuneDueMs = 0;

    ConnectionCallback _connCb;
    IncompatibleCallback _incompatibleCb;
    SystemInfoCallback _systemInfoCb;
    SensorCallback _sensorCb;
    ButtonCallback _buttonCb;
    AutotuneResultCallback _autotuneResultCb;
    VolumetricCallback _volumetricCb;
    ScaleCallback _scaleCb;
    TofCallback _tofCb;
    SteamLevelCallback _steamLevelCb;
    TankLevelCallback _tankLevelCb;
    StockChangeoverCallback _stockChangeoverCb;
    MachineHardwareCallback _machineHardwareCb;
    ErrorCallback _errorCb;
};
