#include "GaggiMateClient.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

GaggiMateClient::GaggiMateClient() {
    // Forward the mock's telemetry to whatever the firmware registered.
    _mock.onSensor = [this](float t, float t2, float p, float pf, float mf, float pr, float pp, float hp, float wp) {
        if (_sensorCb)
            _sensorCb(t, t2, p, pf, mf, pr, pp, hp, wp);
    };
    _mock.onVolumetric = [this](float v) {
        if (_volumetricCb)
            _volumetricCb(v);
    };
    _mock.onTof = [this](uint32_t d) {
        if (_tofCb)
            _tofCb(d);
    };
}

void GaggiMateClient::init(const String &) { _initialized = true; }

void GaggiMateClient::setLinkAvailable(bool available) {
    _linkAvailable = available;
    if (!available && _connected) {
        _pendingConnect = false;
        disconnect();
        _session++;
        if (_connCb)
            _connCb(false);
    }
}

void GaggiMateClient::clearBonds(bool) {
    setLinkAvailable(false);
    _newControllerAtMs = millis() + 5000;
}

void GaggiMateClient::flapLink() {
    if (!_connected)
        return;
    _session += 2; // down and up again; the queued disconnect event is lost
    _pendingConnect = true;
}

uint32_t GaggiMateClient::getSession() const {
    const uint32_t session = _session;
    if (_flapOnSessionRead) {
        _flapOnSessionRead = false;
        const_cast<GaggiMateClient *>(this)->flapLink(); // the client itself is never const, only this accessor
    }
    return session;
}

bool GaggiMateClient::connectToServer() {
    if (!_linkAvailable)
        return false;
    if (_connected)
        return true;
    _connected = true;
    _session++;
    _pendingConnect = true; // emit connection + system info from loop()
    return true;
}

void GaggiMateClient::loop() {
    if (_newControllerAtMs != 0 && millis() >= _newControllerAtMs) {
        _newControllerAtMs = 0;
        _linkAvailable = true;
    }
    if (_pendingConnect) {
        _pendingConnect = false;
        if (_connCb)
            _connCb(true);
        // GAGGIMATE_SIM_BOARD reports another controller board, e.g. "GaggiMate Pro Rev 1.1", to check machine
        // profiles against it. A "Max" board also reports a dual boiler, although the mock has no steam boiler.
        const char *board = std::getenv("GAGGIMATE_SIM_BOARD");
        if (!board || !*board)
            board = "GaggiMate Sim";
        const bool dualBoiler = std::strstr(board, "Max") != nullptr;
        // GAGGIMATE_SIM_GEARPUMP=1 reports the gear pump add-on (7), so the BLDC pump settings show up.
        const char *gearpump = std::getenv("GAGGIMATE_SIM_GEARPUMP");
        std::vector<uint32_t> addons;
        if (gearpump && std::strcmp(gearpump, "1") == 0)
            addons.push_back(7);
        // GAGGIMATE_SIM_CONTROLLER_VERSION reports a controller firmware version, e.g. "v1.10.0" or "v1.10.0-11-g459b16fc".
        const char *version = std::getenv("GAGGIMATE_SIM_CONTROLLER_VERSION");
        if (!version || !*version)
            version = "sim-3.0";
        if (_systemInfoCb)
            _systemInfoCb(board, version, gm_proto::PROTOCOL_VERSION, true, true, true, true, dualBoiler, addons);
        _mock.begin();
    }
    if (_autotunePending && (int32_t)(millis() - _autotuneDueMs) >= 0) {
        _autotunePending = false;
        if (_autotuneResultCb)
            _autotuneResultCb(58.397f, 1.027f, 249.055f, 0.0f); // plausible Gaggia PID
    }
    if (_connected)
        _mock.update();
}

gm::Payload GaggiMateClient::buildPing() { return {gm::Payload::Ping}; }
gm::Payload GaggiMateClient::buildBoilerControl(uint8_t index, BoilerControlMode mode, float setpoint) {
    gm::Payload p{gm::Payload::Boiler};
    p.boiler = {index, mode, setpoint};
    return p;
}
gm::Payload GaggiMateClient::buildPumpControl(uint8_t index, PumpControlMode mode, float power, float pressure, float flow) {
    if (_flapOnPumpBuild) {
        _flapOnPumpBuild = false;
        flapLink();
    }
    gm::Payload p{gm::Payload::Pump};
    p.pump = {index, mode, power, pressure, flow};
    return p;
}
gm::Payload GaggiMateClient::buildRelayControl(uint8_t index, bool open) {
    gm::Payload p{gm::Payload::Relay};
    p.relay = {index, open};
    return p;
}
gm::Payload GaggiMateClient::buildHeaterSettings(float, float, float, float, bool, uint32_t, float, float, float) {
    return {gm::Payload::Heater};
}
gm::Payload GaggiMateClient::buildPumpSettings(float, float, float, float, float, float, float, float) {
    return {gm::Payload::PumpSettings};
}
gm::Payload GaggiMateClient::buildAutotune(uint32_t, uint32_t, uint32_t) { return {gm::Payload::Autotune}; }
gm::Payload GaggiMateClient::buildPressureScale(float) { return {gm::Payload::PressureScale}; }
gm::Payload GaggiMateClient::buildTare() { return {gm::Payload::Tare}; }
gm::Payload GaggiMateClient::buildHardwareScaleTare() { return {gm::Payload::HardwareScaleTare}; }
gm::Payload GaggiMateClient::buildLedControl(const LedChannelCommand *, size_t) { return {gm::Payload::Led}; }

void GaggiMateClient::send(const gm::Payload &payload) {
    // The device clears its outbound queue on every link change, so nothing sent while down ever arrives.
    if (!_connected)
        return;
    switch (payload.type) {
    case gm::Payload::Boiler:
        _mock.setBoiler(payload.boiler);
        break;
    case gm::Payload::Pump:
        _controlLog.push_back({millis(), _session, payload});
        _mock.setPump(payload.pump);
        break;
    case gm::Payload::Relay:
        _controlLog.push_back({millis(), _session, payload});
        _mock.setRelay(payload.relay);
        break;
    case gm::Payload::Tare:
        _mock.tareScale();
        break;
    default:
        break; // ping/heater/settings/led have no effect on the model
    }
}

void GaggiMateClient::sendBatch(const gm::Payload *payloads, size_t count) {
    for (size_t i = 0; i < count; i++)
        send(payloads[i]);
}

bool GaggiMateClient::sendBatch(const gm::Payload *payloads, size_t count, uint32_t session) {
    if (session != _session)
        return false;
    sendBatch(payloads, count);
    return true;
}

void GaggiMateClient::sendPing() {}
void GaggiMateClient::sendBoilerControl(uint8_t index, BoilerControlMode mode, float setpoint) {
    send(buildBoilerControl(index, mode, setpoint));
}
void GaggiMateClient::sendPumpControl(uint8_t index, PumpControlMode mode, float power, float pressure, float flow) {
    send(buildPumpControl(index, mode, power, pressure, flow));
}
void GaggiMateClient::sendRelayControl(uint8_t index, bool open) { send(buildRelayControl(index, open)); }
void GaggiMateClient::sendHeaterSettings(float, float, float, float, bool, uint32_t, float, float, float) {}
void GaggiMateClient::sendPumpSettings(float, float, float, float, float, float, float, float maxPower, float, float, float,
                                       float, float minPower) {
    std::fprintf(stderr, "[sim] pump settings: max power %.2f, min power %.2f\n", maxPower, minPower);
}
void GaggiMateClient::sendAutotune(uint32_t, uint32_t, uint32_t) {
    _autotunePending = true;
    _autotuneDueMs = millis() + 1500;
}
void GaggiMateClient::sendPressureScale(float) {}
void GaggiMateClient::tare() { _mock.tareScale(); }
void GaggiMateClient::tareHardwareScale() {} // The simulator has no hardware-scale model.
void GaggiMateClient::sendLedControl(const LedChannelCommand *, size_t) {}
