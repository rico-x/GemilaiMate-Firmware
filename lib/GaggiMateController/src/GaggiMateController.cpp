#include "GaggiMateController.h"
#include "MachineHardwareSettings.h"
#include "utilities.h"
#ifdef GM_COMPACT_STANDALONE
#include "RetainedFault.h"
#include <LocalHeartbeat.h>
#include <LocalStatus.h>
#endif
#include <Arduino.h>
#include <ExtensionIOXL9555.hpp>
#include <Preferences.h>
#include <esp_attr.h>
#include <esp_system.h>
#include <peripherals/DimmedPump.h>
#include <peripherals/SimplePump.h>
#include <stockboard/ChangeoverRecord.h>

#include <memory>
#include <peripherals/NtcThermistor.h>
#include <stockboard/StockBoardTemperature.h>
#include <stockboard/StockNtcSensor.h>
#include <utility>

// Even a delayed ping or a command from a plugin must not extend a stalled control loop's deadline.
static inline uint32_t controlTime() {
#ifdef GM_COMPACT_STANDALONE
    return local_session::heartbeat.controlTime();
#else
    return millis();
#endif
}

constexpr uint32_t ADDON_GEARPUMP = 7;
constexpr uint32_t ADDON_HW_SCALE = 8;
constexpr uint32_t ADDON_STOCK_CHANGEOVER = 101; // GemilaiMate: NTC tap changeover relays, display setting index 4
static_assert(ControllerErrorState::NONE == ERROR_CODE_NONE && ControllerErrorState::RUNAWAY == ERROR_CODE_RUNAWAY &&
                  ControllerErrorState::TIMEOUT == ERROR_CODE_TIMEOUT,
              "ControllerErrorState codes must match the protocol");

namespace {
// Changeover record across a software reset (see ChangeoverRecord). The loop and a fault handler task both write it.
using gm_stockboard::ChangeoverRecord;
constexpr uint32_t RETAINED_ENGAGED = ChangeoverRecord::ENGAGED;
constexpr uint32_t RETAINED_FAULT = ChangeoverRecord::FAULT;
constexpr uint32_t RETAINED_FOUND = 1u << 31; // returned by retainedChangeoverState only: a record survived the reset
RTC_NOINIT_ATTR ChangeoverRecord retainedChangeover;
#ifdef GM_COMPACT_STANDALONE
RTC_NOINIT_ATTR RetainedFault retainedFault; // any thermal fault, also without the changeover relays
#endif
portMUX_TYPE retainedChangeoverMux = portMUX_INITIALIZER_UNLOCKED;

// The loop drives the coil and records it in one step, under the fault handler's lock: a fault recorded by another
// task since the loop last read the error state keeps the coil where it was. Returns the coil state driven. digitalWrite is
// ISR-safe (gpio_set_level), so it may run inside the critical section.
bool commitChangeoverCoil(uint8_t pin, bool coil, bool faultSeen) {
    portENTER_CRITICAL(&retainedChangeoverMux);
    coil = retainedChangeover.applyCoil(coil, faultSeen);
    digitalWrite(pin, coil ? HIGH : LOW);
    portEXIT_CRITICAL(&retainedChangeoverMux);
    return coil;
}

// From the fault handler itself, before anything else: a reset right after the fault must still find it latched, and
// the loop must not move the coil from here on (commitChangeoverCoil).
void retainChangeoverFault() {
    portENTER_CRITICAL(&retainedChangeoverMux);
    retainedChangeover.recordFault();
    portEXIT_CRITICAL(&retainedChangeoverMux);
}

// At boot, after reading what the reset left: start a fresh record.
void resetRetainedChangeover(uint32_t state) {
    portENTER_CRITICAL(&retainedChangeoverMux);
    retainedChangeover.write(state & (RETAINED_ENGAGED | RETAINED_FAULT));
    portEXIT_CRITICAL(&retainedChangeoverMux);
}

uint32_t retainedChangeoverState() {
    const esp_reset_reason_t reason = esp_reset_reason();
    const bool warm = reason == ESP_RST_SW || reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT ||
                      reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT;
    const ChangeoverRecord r = retainedChangeover;
    if (!warm || !r.valid())
        return 0;
    return r.state | RETAINED_FOUND;
}
} // namespace

GaggiMateController::GaggiMateController(String version) : _version(std::move(version)) {
#ifndef GM_COMPACT_STANDALONE
    configs.push_back(GM_STANDARD_REV_1X);
    configs.push_back(GM_STANDARD_REV_2X);
    configs.push_back(GM_STANDARD_REV_3X);
    configs.push_back(GM_PRO_REV_1x);
    configs.push_back(GM_PRO_LEGO);
    configs.push_back(GM_PRO_REV_11);
    configs.push_back(GM_MAX_REV10);
#else
    // Compact and Pro Lego: the same pins on an ESP32-S3 with PSRAM. Other divider IDs are rejected before any load is
    // configured.
    configs.push_back(GM_PRO_LEGO);
    configs.push_back(GM_PRO_REV_11);
#endif
}

bool GaggiMateController::isBondingSwitchOn() const {
    if (stockBoard) // the steam knob latches, so "held at power-on" is the knob left open
        return stockBoard->steamKnob();
    if (stockTap)
        return stockTap->steamKnob();
    uint8_t pin = _config.waterButtonPin > 0 ? _config.waterButtonPin : _config.steamButtonPin;
    pinMode(pin, INPUT_PULLUP);
    for (int i = 0; i < 5; i++) { // active low; require a steady reading so a bouncing contact never opens the window
        if (digitalRead(pin) != LOW)
            return false;
        delay(10);
    }
    return true;
}

bool GaggiMateController::setup() {
    delay(5000);
    hardwareRequests = xQueueCreate(1, sizeof(gm::MachineHardwareSettings));
    configASSERT(hardwareRequests);
    if (!detectBoard())
        return false;
    restoreRetainedFault(); // before anything that depends on the detected profile
    detectStockBoard();
    detectStockNtcTap();
    // Display UART TX lands here; keep the pin an input until the UART claims it.
    pinMode(_config.ext4Pin, INPUT);
    loadMachineHardware();
    detectAddon();

    if (!_config.capabilites.dualBoiler && !brewTemperature) { // unless detectStockNtcTap() supplied one
        brewTemperature = std::make_unique<Max31855Thermocouple>(
            _config.maxCsPin, _config.maxMisoPin, _config.maxSckPin, [this](float temperature) { /* noop */ },
            [this]() { thermalRunawayShutdown(); });
    }
    if (_config.capabilites.pressure || _config.capabilites.dualBoiler) {
        adc = std::make_unique<ADSAdc>(_config.pressureSda, _config.pressureScl, _config.adcRates,
                                       gearpumpAddon ? gearpumpAddon->sharedBusMutex() : nullptr);
        pressureSensor = std::make_unique<PressureSensor>(this->adc.get(), _config.pressureControlRate);
        if (_config.capabilites.dualBoiler && !stockBoard) {
            this->brewTemperature = std::make_unique<NtcThermistor>(
                this->adc.get(), 2, [this]() { thermalRunawayShutdown(); }, machineHardware.ntc_brew_nominal_resistance,
                machineHardware.ntc_brew_series_resistance, machineHardware.ntc_brew_supply_voltage,
                machineHardware.ntc_brew_beta, _config.ntcTiming[2]);
            this->steamTemperature = std::make_unique<NtcThermistor>(
                this->adc.get(), 3, [this]() { thermalRunawayShutdown(); }, machineHardware.ntc_steam_nominal_resistance,
                machineHardware.ntc_steam_series_resistance, machineHardware.ntc_steam_supply_voltage,
                machineHardware.ntc_steam_beta, _config.ntcTiming[3]);
        }
    }
    if (stockBoard) {
        brewTemperature = std::make_unique<StockBoardTemperature>(stockBoard.get(), StockBoard::Channel::Coffee);
        steamTemperature = std::make_unique<StockBoardTemperature>(stockBoard.get(), StockBoard::Channel::Steam);
    }
    heater = std::make_unique<Heater>(
        this->brewTemperature.get(), _config.heaterPin, [this]() { thermalRunawayShutdown(); },
        [this](float Kp, float Ki, float Kd, float Kf) { _comms.sendAutotuneResult(Kp, Ki, Kd, Kf); },
        [this]() { _comms.sendError(ERROR_CODE_AUTOTUNE_TIMEOUT); });
    if (_config.capabilites.dualBoiler) {
        heater2 = std::make_unique<Heater>(
            this->steamTemperature.get(), _config.altPin, [this]() { thermalRunawayShutdown(); },
            [this](float Kp, float Ki, float Kd, float Kf) { _comms.sendAutotuneResult(Kp, Ki, Kd, Kf); },
            [this]() { _comms.sendError(ERROR_CODE_AUTOTUNE_TIMEOUT); });
        if (stockBoard) {
            StockBoard *board = stockBoard.get();
            heater->setOutput([board](bool on) { board->setHeater(StockBoard::Channel::Coffee, on); });
            heater2->setOutput([board](bool on) { board->setHeater(StockBoard::Channel::Steam, on); });
        }
        heaterCoordinator = std::make_unique<HeaterCoordinator>(heater.get(), heater2.get());
        if (stockBoard) {
            StockBoard *board = stockBoard.get();
            refill = std::make_unique<SimpleRelay>([](bool) {}); // the thermoblock has no level to refill
            aux = std::make_unique<SimpleRelay>([board](bool open) { board->setHotWater(open); });
        } else {
            refill = std::make_unique<SimpleRelay>(_config.refillPin, _config.valveOn);
            aux = std::make_unique<SimpleRelay>(_config.auxPin, _config.valveOn);
        }
        if (machineHardware.steam_level_enabled && _config.waterSensePin != 0)
            waterSense = std::make_unique<DigitalInput>(
                _config.waterSensePin,
                [this](const bool state) {
                    steamLevelLow = state;
                    steamLevelKnown = true;
                    if (_config.capabilites.dualBoiler && machineHardware.steam_level_enabled && state && heater2)
                        heater2->setSetpoint(0);
                    _comms.sendButtonState(3, state);
                },
                machineHardware.steam_level_debounce_checks, 1);
        if (_config.capabilites.dualBoiler) {
            if (machineHardware.tank_level_enabled && _config.tankLevelPin != 0)
                tankLevel = std::make_unique<DigitalInput>(_config.tankLevelPin, [this](bool full) { tankLevelOK = full; });
        }
        if (_config.ledPin != 0)
            lights = std::make_unique<PwmLight>(_config.ledPin, 0);
        if (_config.baristaLedPin != 0)
            baristaLight = std::make_unique<PwmLight>(_config.baristaLedPin, 1);
    } else {
        alt = std::make_unique<SimpleRelay>(_config.altPin, _config.altOn);
    }
    if (stockBoard) {
        StockBoard *board = stockBoard.get();
        valve = std::make_unique<SimpleRelay>([board](bool open) { board->setBrewValve(open); });
        pump = std::make_unique<DimmedPump>([board](int power) { board->setPump(power); }, pressureSensor.get(),
                                            _config.pressureControlRate);
    } else if (_config.capabilites.dimming) {
        valve = std::make_unique<SimpleRelay>(_config.valvePin, _config.valveOn);
        pump = std::make_unique<DimmedPump>(_config.pumpPin, _config.pumpSensePin, pressureSensor.get(),
                                            _config.pressureControlRate);
    } else {
        valve = std::make_unique<SimpleRelay>(_config.valvePin, _config.valveOn);
        pump = std::make_unique<SimplePump>(_config.pumpPin, _config.pumpOn, _config.capabilites.ssrPump ? 1000.0f : 5000.0f);
    }
    // With the stock board or the NTC tap the panel buttons arrive over I2C (see StockBoard::start and the tap below).
    if (!stockBoard && !stockTap) {
        brewBtn = std::make_unique<DigitalInput>(_config.brewButtonPin,
                                                 [this](const bool state) { _comms.sendButtonState(0, state); });
        steamBtn = std::make_unique<DigitalInput>(_config.steamButtonPin,
                                                  [this](const bool state) { _comms.sendButtonState(1, state); });
    }
    if (!stockBoard && !stockTap && _config.waterButtonPin != 0) {
        waterBtn = std::make_unique<DigitalInput>(_config.waterButtonPin,
                                                  [this](const bool state) { _comms.sendButtonState(2, state); });
    }
    this->hardwareScale = std::make_unique<HardwareScale>(
        _config.scaleDat0Pin, _config.scaleDat1Pin, _config.scaleClkPin,
        [this](float weight, float cell1Weight, float cell2Weight, bool cell1Valid, bool cell2Valid) {
            if (_comms.isConnected()) {
                _comms.sendScaleMeasurement(weight, cell1Weight, cell2Weight, cell1Valid, cell2Valid);
            }
        },
        [](float, float) { /* scale config changes are not forwarded */ });

    // 4-Pin peripheral port
    if (_config.sunriseSdaPin != 0 && _config.sunriseSclPin != 0) {
        albaComms = std::make_unique<SoftWire>(_config.sunriseSdaPin, _config.sunriseSclPin);
        albaComms->setTxBuffer(albaSwTxBuffer.data(), albaSwTxBuffer.size());
        albaComms->setRxBuffer(albaSwRxBuffer.data(), albaSwRxBuffer.size());
        albaComms->setTimeout_ms(200);
        albaComms->setDelay_us(20);
        albaComms->begin();
        albaBus = std::make_unique<SoftWireBus>(albaComms.get());
        this->ledController = std::make_unique<LedController>(albaBus.get());
        if (this->ledController->isAvailable()) {
            _config.capabilites.ledControls = true;
            // A configured Max tank switch owns tank reporting. Alba lighting
            // still works, but never starts a competing distance stream.
            if (tankLevel == nullptr) {
                distanceSensor = std::make_unique<DistanceSensor>(albaBus.get(),
                                                                  [this](int distance) { _comms.sendTofMeasurement(distance); });
                _config.capabilites.tof = true;
            }
        }
    }
    if (!_config.capabilites.dualBoiler && !_config.capabilites.tof && _config.tankLevelPin > 0) {
        tankLevel = std::make_unique<DigitalInput>(
            _config.tankLevelPin,
            [this](const bool full) {
                tankLevelOK = full;
                sendTankLevel();
            },
            5);
    }
    gm::DeviceCapabilities capabilities = gaggimate_Capabilities_init_zero;
    capabilities.dimming = _config.capabilites.dimming;
    capabilities.pressure = _config.capabilites.pressure;
    capabilities.tof = _config.capabilites.tof || tankLevel != nullptr;
    capabilities.led_control = _config.capabilites.ledControls;
    capabilities.dual_boiler = _config.capabilites.dualBoiler;

    this->hardwareScale->setup();

    auto addAddon = [&capabilities](uint32_t type) {
        const auto maxAddons = sizeof(capabilities.addons) / sizeof(capabilities.addons[0]);
        if (capabilities.addons_count >= maxAddons) {
            return;
        }
        capabilities.addons[capabilities.addons_count] = gaggimate_Addon_init_zero;
        capabilities.addons[capabilities.addons_count].type = type;
        capabilities.addons_count++;
    };
    addAddon(gm_proto::ADDON_GEMILAIMATE_BUILD); // with the three below this fills the list (max_count 4)
    if (this->gearpumpAddon != nullptr) {
        addAddon(ADDON_GEARPUMP);
    }
    if (this->hardwareScale->isAvailable()) {
        addAddon(ADDON_HW_SCALE);
    }
    if (changeover) {
        addAddon(ADDON_STOCK_CHANGEOVER);
    }

#ifndef GM_COMPACT_STANDALONE
    // A display plugged onto the board talks over the ext header: ext4 = our RX, ext5 = our TX.
    _comms.enableUart(_config.ext4Pin, _config.ext5Pin);
#endif
    // Flash writes stall the control loops, so an update that keeps the session starts from all outputs off.
    _comms.onUpdateStart([this]() { gate.exclusive([this] { stopOutputs(); }); });
#ifndef GM_COMPACT_STANDALONE
    // Steam switch held at power-on opens the BLE pairing window; read it here since steamBtn->setup() runs later.
    _comms.init("GPBLS", _config.name.c_str(), _version, capabilities, isBondingSwitchOn());
#else
    _comms.init("Compact", _config.name.c_str(), _version, capabilities);
#endif
    if (_config.capabilites.ledControls) {
        ledController->setup();
    }
    if (_config.capabilites.tof) {
        distanceSensor->setup();
    }

    if (this->gearpumpAddon != nullptr) {
        this->gearpumpAddon->setup(this->pump->getPumpPowerPtr());
        auto dimmedPump = static_cast<DimmedPump *>(pump.get());
        dimmedPump->setBinaryMode(true);
    }
    if (_config.capabilites.pressure || _config.capabilites.dualBoiler) {
        pressureSensor->setup();
        this->adc->setup();
        _comms.onPressureScale([this](float scale) { this->pressureSensor->setScale(scale); });
    }
    _comms.onLedControl(
        [this](uint8_t channel, uint8_t brightness, LedEffect effect, uint8_t minBrightness, uint16_t cycleTimeMs) {
            if (channel == SYSTEM_LED_CHANNEL && lights)
                lights->set(effect, brightness, minBrightness, cycleTimeMs);
            else if (channel == BARISTA_LED_CHANNEL && baristaLight)
                baristaLight->set(effect, brightness, minBrightness, cycleTimeMs);
            else if (channel < SYSTEM_LED_CHANNEL && ledController)
                ledController->setChannel(channel, brightness);
        });
    if (stockTap)
        stockTap->setButtonCallback([this](uint8_t index, bool pressed) { _comms.sendButtonState(index, pressed); });
    brewTemperature->setup();
    heater->setup();
    valve->setup();
    pump->setup();
    if (brewBtn)
        brewBtn->setup();
    if (steamBtn)
        steamBtn->setup();
    if (stockBoard) {
        stockBoard->start([this](uint8_t index, bool pressed) { _comms.sendButtonState(index, pressed); },
                          [this](const char *reason) { thermalRunawayShutdown(); });
    }
    if (waterBtn != nullptr) {
        waterBtn->setup();
    }
    if (_config.capabilites.dualBoiler) {
        steamTemperature->setup();
        heater2->setup();
        refill->setup();
        aux->setup();
        if (waterSense)
            waterSense->setup();
        if (lights)
            lights->setup();
        if (baristaLight)
            baristaLight->setup();
    } else {
        alt->setup();
    }
    if (tankLevel != nullptr) {
        tankLevel->setup();
    }
    // Set up thermal feedforward for main heater if pressure/dimming capability exists
    if (heater && _config.capabilites.dimming && _config.capabilites.pressure) {
        auto dimmedPump = static_cast<DimmedPump *>(pump.get());
        float *pumpFlowPtr = dimmedPump->getPumpFlowPtr();
        int *valveStatusPtr = dimmedPump->getValveStatusPtr();

        heater->setThermalFeedforward(pumpFlowPtr, 23.0f, valveStatusPtr);
        heater->setFeedforwardScale(0.0f);
    }
    gate.linkUp(millis(), _comms.connection()); // a full ping window from here

    // Output control is split into per-component, device-numbered messages. Each
    // arrives independently (or batched together in one frame for an atomic
    // update). Control messages feed the connection watchdog; power output commands are checked and applied under the
    // output gate, so a fault or a ping timeout in another task cannot interleave with them (PowerOutputGate).
    _comms.onBoilerControl([this](uint8_t index, BoilerControlMode mode, float setpoint) {
        if (!_config.capabilites.dualBoiler && index > 0) {
            return;
        }
        if (_config.capabilites.dualBoiler && !hardwareSessionReady)
            return;
        Heater *target = index == 0 ? this->heater.get() : this->heater2.get();
        gate.command(controlTime(), _comms.messageConnection(), [&] {
            if (_comms.isUartUpdating())
                return;
            if (mode != BoilerControlMode::Temperature)
                return; // pressure-regulated boiler not supported by this hardware yet
            if (changeover && index == 0) {
                boilerRequestedSetpoint = setpoint; // applied when the relays have settled (updateChangeover)
                if (outputsBlocked)
                    return;
            }
            if (_config.capabilites.dualBoiler && index == 1) {
                steamRequestedSetpoint = setpoint;
                target->setSetpoint(steamLevelRequired() && (!steamLevelKnown || steamLevelLow) ? 0.0f : setpoint);
            } else {
                target->setSetpoint(setpoint);
            }
        });
    });
    _comms.onPumpControl([this](uint8_t index, PumpControlMode mode, float power, float pressure, float flow) {
        if (index != 0) { // single pump today; reject unknown devices
            ESP_LOGW(LOG_TAG, "Ignoring pump control for unsupported index %u", index);
            return;
        }
        gate.command(controlTime(), _comms.messageConnection(), [&] {
            if (_comms.isUartUpdating() || outputsBlocked)
                return;
            if (mode == PumpControlMode::Power) {
                this->pump->setPower(power); // the gear pump task applies a new power, including 0, within 30 ms
                return;
            }
            if (!_config.capabilites.dimming)
                return;
            auto dimmedPump = static_cast<DimmedPump *>(pump.get());
            if (mode == PumpControlMode::Pressure) {
                dimmedPump->setPressureTarget(pressure, flow);
            } else { // PumpControlMode::Flow
                dimmedPump->setFlowTarget(flow, pressure);
            }
        });
    });
    // Binary outputs: index 0 = brew valve, index 1 = alt relay,
    // index 2 = steam refill, index 3 = steam-pressure hot-water valve,
    // index 4 = GemilaiMate NTC tap: the user setting for the changeover relays.
    _comms.onRelayControl([this](uint8_t index, bool open) {
        if (index == 4) {
            // Stored even while faulted: the changeover itself keeps the owner of a latched fault.
            if (gate.ping(controlTime(), _comms.messageConnection()) && changeover)
                changeoverRequest = open ? gm_stockboard::StockChangeover::Request::On
                                         : gm_stockboard::StockChangeover::Request::Off;
            return;
        }
        gate.command(controlTime(), _comms.messageConnection(), [&] {
            if (_comms.isUartUpdating())
                return;
            if (_config.capabilites.dualBoiler) {
                switch (index) {
                case 2:
                    this->refill->set(open && hardwareSessionReady);
                    return;
                case 3:
                    this->aux->set(open);
                    return;
                default:
                    // noop
                    break;
                }
            } else if (index == 1) {
                this->alt->set(open); // alt relay: an independent function, gated like the other outputs
                return;
            }
            if (index != 0) {
                ESP_LOGW(LOG_TAG, "Ignoring relay control for unsupported index %u", index);
                return;
            }
            if (outputsBlocked)
                return;
            this->valve->set(open);
            if (_config.capabilites.dimming)
                static_cast<DimmedPump *>(pump.get())->setValveState(open);
        });
    });
    _comms.onMachineHardware(
        [this](const gm::MachineHardwareSettings &settings) { xQueueOverwrite(hardwareRequests, &settings); });
    // Heaters stay off until the display delivers these; coordination is applied before the gains enable heating.
    _comms.onHeaterSettings([this](const gm::HeaterSettings &settings) {
        if (heaterCoordinator != nullptr) {
            heaterCoordinator->configure(settings.heater_coordination_enabled, settings.handover_ms);
        }
        heater->setFeedforwardScale(settings.kf);
        heater->setTunings(settings.kp, settings.ki, settings.kd);
        if (heater2 != nullptr) {
            heater2->setTunings(settings.steam_kp, settings.steam_ki, settings.steam_kd);
        }
    });
    _comms.onPumpSettings([this](gm::PumpSettings settings) {
        if (_config.capabilites.dimming) {
            auto dimmedPump = static_cast<DimmedPump *>(pump.get());
            // Check if this is a flow measurement call (a and b are flow measurements, c and d are nan)
            if (isnan(settings.c) && isnan(settings.d)) {
                dimmedPump->setPumpFlowCoeff(settings.a, settings.b); // a = oneBarFlow, b = nineBarFlow
            } else {
                dimmedPump->setPumpFlowPolyCoeffs(settings.a, settings.b, settings.c,
                                                  settings.d); // a, b, c, d are polynomial coefficients
            }
            if (this->gearpumpAddon != nullptr) {
                dimmedPump->setGains(settings.commutationGain, settings.convergenceGain, settings.integralGain);
                // Slip model is only meaningful for the positive-displacement gear/rotary-vane pump.
                dimmedPump->setPumpSlipPolyCoeffs(settings.slipA, settings.slipB, settings.slipC, settings.slipD);
                dimmedPump->setMinPower(settings.minBLDCPower * 100.0f);
            }
        }
        if (this->gearpumpAddon != nullptr) {
            gearpumpAddon->setMaxPower(settings.maxBLDCPower);
        }
    });
    _comms.onPing([this]() {
#ifdef GM_COMPACT_STANDALONE
        local_session::heartbeat.received(millis());
#endif
        gate.ping(controlTime(), _comms.messageConnection());
    });
    // A new link gets a full ping window, or a stale ping time would trip the watchdog while the display is still
    // discovering services. It is also a new session: the timeout clears on its first message, never on a late one of
    // the session that timed out.
    _comms.onConnectionChange([this](bool connected) {
        if (connected) {
            gate.linkUp(millis(), _comms.messageConnection()); // a BLE subscribe reports the same connection again
#ifdef GM_COMPACT_STANDALONE
            // Start the watchdog only after linkUp has stamped the first local session.
            localSessionStarted = true;
#endif
            controllerErrorPending = true;
        }
    });
    _comms.onAutotune([this](uint32_t testTimeSec, uint32_t windowSize, uint32_t heaterWattage) {
        if (_config.capabilites.dualBoiler && !hardwareSessionReady)
            return;
        gate.command(controlTime(), _comms.messageConnection(), [&] {
            if (_comms.isUartUpdating() || outputsBlocked) // nor while the relays move
                return;
            this->heater->autotune(static_cast<int>(testTimeSec), static_cast<int>(windowSize),
                                   static_cast<int>(heaterWattage));
        });
    });
    _comms.onHardwareScaleTare([this]() {
        if (hardwareScale != nullptr && hardwareScale->isAvailable()) {
            hardwareScale->tare();
        }
    });
    _comms.onTare([this]() {
        if (!_config.capabilites.dimming) {
            return;
        }
        auto dimmedPump = static_cast<DimmedPump *>(pump.get());
        dimmedPump->tare();
    });
    _comms.onScaleFactors(
        [this](float scaleFactor1, float scaleFactor2, uint16_t sampleRateSps, float idleFilterAlpha, float activeFilterAlpha) {
            if (hardwareScale == nullptr || !hardwareScale->isAvailable()) {
                return;
            }
            hardwareScale->setConfiguration(scaleFactor1, scaleFactor2, sampleRateSps, idleFilterAlpha, activeFilterAlpha);
        });
    if (gate.state().latched())
        gate.exclusive([this] { stopOutputs(); }); // a fault restored at boot: every power output starts and stays off
    // A hung loop leaves the pump, the valves, the heaters and the changeover relays where they were, and the display
    // link check runs in this loop too. The task watchdog (5 s, panic on in the Arduino SDK) then resets the chip: the
    // reset drops every output, the relays come back with all outputs off (restoreEngaged).
    if (esp_reset_reason() == ESP_RST_TASK_WDT)
        ESP_LOGE(LOG_TAG, "Restarted by the task watchdog: the main loop or another watched task hung");
    enableLoopWDT();
    ESP_LOGI(LOG_TAG, "Initialization done");
    return true;
}

bool GaggiMateController::idleWithDisplay() const {
    return _comms.isConnected() && !gate.pingOverdue(millis()) && pump && *pump->getPumpPowerPtr() < 0.01f && valve &&
           !valve->getState();
}

void GaggiMateController::loop() {
    gm::MachineHardwareSettings requested;
    bool hardwareStatusPending = xQueueReceive(hardwareRequests, &requested, 0) == pdTRUE;
    if (hardwareStatusPending)
        storeMachineHardware(requested);
    if (hardwareConfigurationAccepted && !hardwareConfigurationError && !hardwareSessionReady &&
        !brewTemperature->isErrorState() && !steamTemperature->isErrorState()) {
        hardwareSessionReady = true;
        hardwareStatusPending = true;
    }
    if (hardwareStatusPending)
        _comms.sendMachineHardwareStatus(machineHardwareHash(machineHardware), hardwareSessionReady, hardwareConfigurationError);
    // Report a pre-existing fault after the encrypted comms session is established.
    // NONE also clears the display's old fault after a successful controller restart.
    if (_comms.isConnected() && controllerErrorPending.exchange(false))
        _comms.sendError(gate.state().get());
    unsigned long now = millis();

    // Keep zero tracking and idle display quantization out of the measurement
    // path whenever the brew valve or pump can be adding liquid to the cup.
    if (hardwareScale != nullptr) {
        const float pumpPower = pump != nullptr && pump->getPumpPowerPtr() != nullptr ? *pump->getPumpPowerPtr() : 0.0f;
        const bool scaleActivity = (valve != nullptr && valve->getState()) || pumpPower > 0.01f ||
                                   (_config.capabilites.dualBoiler && aux != nullptr && aux->getState());
        hardwareScale->setBrewingActive(scaleActivity);
    }

#ifdef GM_COMPACT_STANDALONE
    // Wi-Fi provisioning may outlast the first ping window. Outputs are idle until the local session starts.
    if (localSessionStarted && gate.pingOverdue(static_cast<uint32_t>(now)))
#else
    if (gate.pingOverdue(static_cast<uint32_t>(now)))
#endif
        handlePingTimeout(static_cast<uint32_t>(now));
    if (changeover)
        updateChangeover(now);
    if (_config.capabilites.dualBoiler)
        updateDualBoilerOutputs(now);
    if (!_config.capabilites.dualBoiler || lastSensorSend == 0 || now - lastSensorSend >= 250) {
        sendSensorData();
        lastSensorSend = now;
    }
    if (_config.capabilites.ledControls && now - lastLedHealthCheck >= LED_HEALTH_CHECK_INTERVAL_MS) {
        lastLedHealthCheck = now;
        ledController->healthCheck();
    }
    if (tankLevel != nullptr && now - lastTankLevelSend >= TANK_LEVEL_SEND_INTERVAL_MS) {
        sendTankLevel();
    }
#ifdef GM_COMPACT_STANDALONE
    // Not on every 100 ms pass: a log line holds this loop for the 5 ms UART0 needs to send it.
    const bool logErrorState = lastErrorStateLog == 0 || now - lastErrorStateLog >= ERROR_STATE_LOG_INTERVAL_MS;
#else
    constexpr bool logErrorState = true;
#endif
    if (gate.state().latched() && logErrorState) {
        lastErrorStateLog = now;
        ESP_LOGW("GaggiMateController", "Error state: %d", gate.state().get());
    }
#ifdef GM_COMPACT_STANDALONE
    delay(100); // a sample per logic pass (PROGRESS_INTERVAL): the local link has no radio time to save
#else
    delay(_config.capabilites.dualBoiler ? 50 : 250);
#endif
    if (Serial.available()) {
        while (Serial.available()) {
            char c = Serial.read();
            handleSerialCommand(c);
        }
    }
}

// Reed switch closed (state true) means water present, so report a full-tank distance.
void GaggiMateController::sendTankLevel() {
    lastTankLevelSend = millis();
    _comms.sendTofMeasurement(tankLevel->getState() ? 10 : 1000);
}

void GaggiMateController::registerBoardConfig(ControllerConfig config) { configs.push_back(config); }

// GemilaiMate: the Gemilai stock board stays in the machine as the power stage; the controller then runs both heaters,
// the pump and the valves through it and reports a dual-boiler machine (coffee boiler + steam thermoblock).
void GaggiMateController::detectStockBoard() {
    if (_config.stockSdaPin == 0 || _config.stockSclPin == 0 || !_config.capabilites.dimming || !_config.capabilites.pressure)
        return;
    auto board = std::make_unique<StockBoard>(_config.stockSdaPin, _config.stockSclPin);
    for (int attempt = 0; attempt < 3; attempt++) {
        if (board->probe()) {
            // probe() has already written the safe state, which a v1 board keeps.
            if (!gm_stockboard::supportsLoadControl(board->protocol())) {
                ESP_LOGE(LOG_TAG, "Stock board firmware v%u keeps its last command when I2C stops; load control needs v%u",
                         board->protocol(), gm_stockboard::protocolV2);
                return;
            }
            stockBoard = std::move(board);
            _config.name = "GemilaiMate Stock Board";
            _config.capabilites.dualBoiler = true;
            _config.capabilites.stockBoard = true;
            ESP_LOGI(LOG_TAG, "Using Board: %s on GPIO%u/%u", _config.name.c_str(), _config.stockSdaPin, _config.stockSclPin);
            return;
        }
        delay(200);
    }
    ESP_LOGI(LOG_TAG, "No stock board on GPIO%u/%u", _config.stockSdaPin, _config.stockSclPin);
}

// A fault latched before a software reset holds whatever the board detection says now: a Compact has come up with
// the LEGO build's ID, a profile that never reads the changeover record. Read right after detectBoard().
void GaggiMateController::restoreRetainedFault() {
    retainedAtBoot = retainedChangeoverState();
    bool faulted = (retainedAtBoot & RETAINED_FAULT) != 0;
#ifdef GM_COMPACT_STANDALONE
    faulted = retainedFault.restore(esp_reset_reason() == ESP_RST_POWERON) || faulted;
#endif
    if (faulted) {
        gate.fault([] {}); // reported once the display connects; the power outputs refuse commands
        ESP_LOGE(LOG_TAG, "Fault latched before the reset is kept until a power cycle");
    }
}

// GemilaiMate with the stock firmware kept: the coffee temperature comes from the stock board's own NTC through an
// isolated ADS1115 on the same pins instead of a thermocouple; the stock board keeps the steam side.
void GaggiMateController::detectStockNtcTap() {
    const uint32_t retained = retainedAtBoot;
    const bool tapProfile = !stockBoard && !_config.capabilites.dualBoiler && _config.stockSdaPin != 0 && _config.stockSclPin != 0;
    if ((retained & RETAINED_FOUND) && !(tapProfile && _config.stockRelayPin != 0)) {
        // The relays were in use before the reset, but this boot cannot drive them: the board was detected wrong (a
        // Compact read as the LEGO build) or a stock board now answers. Block the power outputs until a power cycle.
        gate.fault([] {});
        resetRetainedChangeover(RETAINED_FAULT); // the coil is not driven in this boot
        ESP_LOGE(LOG_TAG, "Changeover record from before the reset, but %s cannot drive the relays: outputs blocked "
                          "until a power cycle", _config.name.c_str());
    }
    if (!tapProfile)
        return;
    auto tap = std::make_unique<StockNtcSensor>(_config.stockSdaPin, _config.stockSclPin, [this]() { thermalRunawayShutdown(); });
    bool found = false;
    for (int attempt = 0; attempt < 3 && !found; attempt++) {
        found = tap->probe();
        if (!found)
            delay(100);
    }
    if (found) {
        stockTap = tap.get();
        brewTemperature = std::move(tap);
        ESP_LOGI(LOG_TAG, "Coffee temperature from the stock NTC tap on GPIO%u/%u", _config.stockSdaPin, _config.stockSclPin);
    } else {
        ESP_LOGI(LOG_TAG, "No stock NTC tap on GPIO%u/%u, using MAX31855", _config.stockSdaPin, _config.stockSclPin);
    }
    // A cold start without the ADC is a build without the tap: GPIO5 stays untouched, its gate pull-down holds the relays
    // off. After a reset that left a record the relays were in use: handle them even if the ADC is gone.
    if (_config.stockRelayPin == 0 || (!found && !(retained & RETAINED_FOUND)))
        return;
    digitalWrite(_config.stockRelayPin, LOW);
    pinMode(_config.stockRelayPin, OUTPUT);
    changeover = std::make_unique<gm_stockboard::StockChangeover>();
    if (!found) {
        // No coffee temperature and no SW check: the sensor fault of a lost ADC, latched like any other. The relays keep
        // the owner they had before the reset; the controller's outputs, if in the circuit, stay off.
        gate.fault([] {});
        ESP_LOGE(LOG_TAG, "Stock NTC tap lost across a reset: fault latched until a power cycle");
    }
    if (retained & RETAINED_ENGAGED) {
        changeover->restoreEngaged();
        digitalWrite(_config.stockRelayPin, HIGH);
        ESP_LOGW(LOG_TAG, "Stock changeover relays on GPIO%u re-engaged after a reset, outputs off", _config.stockRelayPin);
    } else {
        ESP_LOGI(LOG_TAG, "Stock changeover relays on GPIO%u, stock board holds the outputs", _config.stockRelayPin);
    }
    resetRetainedChangeover((retained & RETAINED_ENGAGED) | (gate.state().latched() ? RETAINED_FAULT : 0u));
}

bool GaggiMateController::detectBoard() {
#ifdef GM_COMPACT_STANDALONE
    constexpr int MAX_DETECT_RETRIES = 10; // no restart below: outlast a slow supply here
#else
    constexpr int MAX_DETECT_RETRIES = 3;
#endif
    int boardId = 0;
    uint16_t millivolts = 0;
    pinMode(DETECT_EN_PIN, OUTPUT);
    pinMode(DETECT_VALUE_PIN, INPUT_PULLDOWN);

    for (int attempt = 0; attempt < MAX_DETECT_RETRIES; attempt++) {
        digitalWrite(DETECT_EN_PIN, HIGH);
        delay(10); // Allow voltage to stabilize before ADC read
        millivolts = analogReadMilliVolts(DETECT_VALUE_PIN);
        digitalWrite(DETECT_EN_PIN, LOW);
        boardId = round(((float)millivolts) / 100.0f - 0.5f);
        ESP_LOGI(LOG_TAG, "Board detect attempt %d/%d: ID=%d (raw: %d mV)", attempt + 1, MAX_DETECT_RETRIES, boardId, millivolts);
        for (ControllerConfig config : configs) {
            if (config.autodetectValue == boardId) {
                _config = config;
                ESP_LOGI(LOG_TAG, "Using Board: %s", _config.name.c_str());
                return true;
            }
        }
        ESP_LOGW(LOG_TAG, "No match on attempt %d, retrying...", attempt + 1);
        delay(500);
    }
#ifdef GM_COMPACT_STANDALONE
    // A restart loop would keep Wi-Fi down and hide the reason. The WebUI starts without the hardware half instead.
    ESP_LOGE(LOG_TAG, "No compatible board detected after %d attempts: outputs stay unconfigured", MAX_DETECT_RETRIES);
    local_session::status.rejectBoard(boardId, millivolts);
#else
    ESP_LOGE(LOG_TAG, "No compatible board detected after %d attempts. Restarting...", MAX_DETECT_RETRIES);
    delay(5000);
    ESP.restart();
#endif
    return false;
}

// The Gemilai thermoblock has no level probe; the stored Max default (level sensor on) must not hold its heater off.
bool GaggiMateController::steamLevelRequired() const { return machineHardware.steam_level_enabled && !stockBoard; }

void GaggiMateController::updateDualBoilerOutputs(unsigned long now) {
    bool safe = false;
    gate.exclusive([&] { // decided and written in one step against a fault or timeout in another task
        safe = gate.state().ok() && hardwareSessionReady;
        const float target = safe && (!steamLevelRequired() || (steamLevelKnown && !steamLevelLow))
                                 ? steamRequestedSetpoint.load()
                                 : 0.0f;
        if (heater2->getSetpoint() != target)
            heater2->setSetpoint(target);
        if (stockBoard)
            stockBoard->setSteamTarget(target);
    });

    const bool fault = !safe || (machineHardware.tank_level_enabled && !tankLevelOK);
    if (lights)
        lights->update(now, fault, safe);
    if (baristaLight)
        baristaLight->update(now, false, safe);
}

// NTC tap build: the changeover relays move only on the user's setting, each time with the controller's pump, brew
// valve and heater stopped and blocked first. See StockChangeover.
void GaggiMateController::updateChangeover(unsigned long now) {
    using gm_stockboard::StockChangeover;
    StockChangeover::Inputs in;
    in.request = changeoverRequest.load(); // one read: the setting and whether it was received come together
    in.linkHealthy = _comms.isConnected() && gate.state().ok();
    in.latchedFault = gate.state().latched();
    // Without the ADC (lost across a reset, see detectStockNtcTap) a fault is latched and nothing here is used.
    in.knobClosedConfirmed = stockTap && stockTap->knobClosedConfirmed();
    in.knobConfirmedMs = stockTap ? stockTap->knobConfirmedMs() : 0;
    in.knobOpen = stockTap && stockTap->knobOpenFresh();
    in.panelQuiet = stockTap && stockTap->panelQuietFor(StockChangeover::STOCK_QUIET_MS);
    in.outputsIdle = *pump->getPumpPowerPtr() < 0.01f && !valve->getState() && heater->getSetpoint() <= 0.0f &&
                     !heater->isAutotuning() && !heater->isOutputOn();
    const bool was = changeover->engaged();
    const bool wasBlocked = outputsBlocked.load();
    const auto out = changeover->update(static_cast<uint32_t>(now), in);
    if (out.blockOutputs) {
        gate.exclusive([&] {
            outputsBlocked = true; // commands check it under the gate: none lands after this
            if (!in.outputsIdle) {
                pump->setPower(0);
                valve->set(false);
                if (_config.capabilites.dimming)
                    static_cast<DimmedPump *>(pump.get())->setValveState(false);
                heater->stop(); // J10 off too: the SSR conducts nothing while K2 moves
            }
        });
    } else if (wasBlocked) {
        gate.exclusive([&] {
            outputsBlocked = false;
            // The display sends a setpoint only when it changes: give back the one held during the move.
            if (gate.state().ok() && !_comms.isUartUpdating())
                heater->setSetpoint(boilerRequestedSetpoint.load());
        });
    }
    // A fault latched by another task after the error state was read above keeps the coil where it was
    // (commitChangeoverCoil).
    const bool coil = commitChangeoverCoil(_config.stockRelayPin, out.coil, in.latchedFault);
    if (coil != out.coil) {
        changeover->keepCoil(coil);
        ESP_LOGW(LOG_TAG, "Stock changeover: fault latched during the move, coil kept %s", coil ? "on" : "off");
    }

    const auto wait = changeover->wait();
    if (static_cast<uint8_t>(wait) != changeoverWait && wait != StockChangeover::Wait::None)
        ESP_LOGI(LOG_TAG, "Stock changeover: %s, waiting (%s)", changeover->engaged() ? "release pending" : "takeover requested",
                 StockChangeover::waitText(wait));
    changeoverWait = static_cast<uint8_t>(wait);
    if (coil == was)
        return;
    if (coil)
        ESP_LOGI(LOG_TAG, "Stock changeover: coil on, controller drives pump, brew valve and heater");
    else
        ESP_LOGI(LOG_TAG, "Stock changeover: coil off, stock board drives pump, brew valve and heater (%s)",
                 changeover->wait() == StockChangeover::Wait::SteamReturn ? "steam knob opened" : "setting off");
}

void GaggiMateController::detectAddon() {
    const bool sharedAdcBus = (_config.capabilites.pressure || _config.capabilites.dualBoiler) &&
                              _config.ext3Pin == _config.pressureSda && _config.ext2Pin == _config.pressureScl;
    TwoWire &bus = sharedAdcBus ? Wire1 : Wire;
    if (!bus.begin(_config.ext3Pin, _config.ext2Pin, ADC_I2C_CLOCK_HZ)) {
        ESP_LOGE(LOG_TAG, "Could not initialize addon bus");
        return;
    }
    for (uint8_t addr = XL9555_SLAVE_ADDRESS0; addr <= XL9555_SLAVE_ADDRESS7; ++addr) {
        bus.beginTransmission(addr);
        if (bus.endTransmission() == 0) {
            ESP_LOGI(LOG_TAG, "Found an extension at address 0x%X", addr);
            if (addr == 0x26) {
                ESP_LOGI(LOG_TAG, "Identified addon as Gearpump Addon");
                gearpumpAddon =
                    std::make_unique<GearpumpAddon>(addr, _config.ext3Pin, _config.ext2Pin, _config.ext1Pin, bus, sharedAdcBus);
            }
        }
    }
}

void GaggiMateController::clearRetainedOutputDemands() { steamRequestedSetpoint = 0.0f; }

// Each output's stop waits for a write its background task has in progress, and its task writes only the stopped state
// afterwards (Heater, DimmedPump, SimplePump, GearpumpAddon). The stock board, which every output on a Gemilai writes
// through, is stopped last: once its safe state is sent, no output is left to set anything on again.
void GaggiMateController::stopOutputs() {
    clearRetainedOutputDemands();
    this->heater->stop();
    this->pump->setPower(0);
    if (gearpumpAddon)
        gearpumpAddon->stop();
    this->valve->set(false);
    if (_config.capabilites.dualBoiler) {
        this->heater2->stop();
        this->refill->set(false);
        this->aux->set(false);
        if (baristaLight)
            baristaLight->stop();
    } else {
        this->alt->set(false);
    }
    if (stockBoard)
        stockBoard->stop();
}

void GaggiMateController::handlePingTimeout(uint32_t now) {
    // Under the output gate: re-check that no message arrived since the loop's check, enter the timeout and stop the
    // outputs in one step. A command waiting for the gate is then refused, and messages of the ended connection no
    // longer count as pings, not even after a BLE subscribe on it (PowerOutputGate). The timeout is that of the
    // connection the last ping time belongs to: a link that came up just now, whose id Endpoint already reports while
    // its linkUp() is still queued, is not given the old link's timeout. A thermal fault latched meanwhile is never
    // replaced by the timeout. Outputs are stopped on every overdue pass.
    const bool dropLink = !_comms.isUpdating(); // an update keeps the link: its next ping clears the timeout
    const auto timeout = gate.timeout(now, dropLink, [this] { stopOutputs(); });
    if (timeout.entered)
        ESP_LOGE(LOG_TAG, "Ping timeout detected. Turning off heater and pump for safety.");
#ifdef GM_COMPACT_STANDALONE
    if (timeout.dropLink)
        local_session::status.outputsTimedOut(timeout.silentMs); // the session is over: tell the WebUI why
#endif
    // Drop the ended link. An in-band error notify can be silently swallowed on a wedged GATT (the failure mode this is
    // here to recover from), but LL_TERMINATE_IND propagates reliably at the link layer. The display's existing
    // disconnect path then rebuilds the link and re-sends control state. While the ended link stays up, its messages are
    // refused, so it is dropped again every few seconds rather than holding the controller off for good. Only that ended
    // connection is dropped, checked at the moment of the drop: a link that came up during the stop (UART taking the
    // session over) or a reconnect stays up.
    const bool retry = dropLink && !timeout.dropLink && gate.ended(timeout.connection) &&
                       now - linkDroppedMs >= LINK_DROP_RETRY_MS;
    if (timeout.dropLink || retry) {
        linkDroppedMs = now;
        if (_comms.disconnect(timeout.connection) && retry)
            ESP_LOGW(LOG_TAG, "Timed-out link still up, dropping it again");
    }
}

void GaggiMateController::thermalRunawayShutdown() {
#ifdef GM_COMPACT_STANDALONE
    retainedFault.latch(); // the WebUI and the network watchdog restart this chip too
#endif
    if (changeover)
        retainChangeoverFault(); // first: a reset in the next moment must still find the fault latched
    // Latch and stop under the output gate: a command applies wholly before (and is stopped here) or is refused after.
    if (!gate.fault([this] { stopOutputs(); }))
        return; // already latched: the outputs are off and stay off
    ESP_LOGE(LOG_TAG, "Thermal runaway detected! Turning off heater and pump!\n");
    _comms.sendError(ERROR_CODE_RUNAWAY);
}

void GaggiMateController::sendSensorData() {
    const float pumpPower = *pump->getPumpPowerPtr();
    const float heaterPower = heater ? heater->getDutyCycle() : 0.0f;
    float puckFlow = 0.0f;
    float pumpFlow = 0.0f;
    float puckResistance = 0.0f;
    float pressure = 0.0f;
    float waterPumped = 0.0f;
    gm::Payload batch[2];
    size_t n = 0;
    if (_config.capabilites.pressure) {
        pressure = pressureSensor->getPressure();
        if (_config.capabilites.dimming) {
            auto dimmedPump = static_cast<DimmedPump *>(pump.get());
            puckFlow = dimmedPump->getPuckFlow();
            pumpFlow = dimmedPump->getPumpFlow();
            puckResistance = dimmedPump->getPuckResistance();
            waterPumped = dimmedPump->getPumpedWater();
            if (this->valve->getState()) {
                batch[n++] = _comms.buildVolumetricMeasurement(dimmedPump->getCoffeeVolume());
            }
        }
    }
    gm::Payload p = gaggimate_Payload_init_zero;
    p.which_content = gaggimate_Payload_sensor_tag;
    p.content.sensor.has_tank_level = tankLevel != nullptr;
    p.content.sensor.has_steam_boiler_low = waterSense != nullptr && steamLevelKnown.load();
    p.content.sensor.steam_boiler_low = steamLevelLow.load();
    p.content.sensor.has_stock_changeover = changeover != nullptr;
    if (changeover) {
        p.content.sensor.stock_changeover.coil = changeover->engaged();
        p.content.sensor.stock_changeover.request = static_cast<uint32_t>(changeoverRequest.load());
        p.content.sensor.stock_changeover.wait = static_cast<uint32_t>(changeover->wait());
    }
    p.content.sensor.tank_level_ok = tankLevelOK;
    // Boiler 1 is the steam boiler; with the NTC tap it is the stock steam block, reported for display only.
    p.content.sensor.boilers_count = _config.capabilites.dualBoiler || stockTap ? 2 : 1; // schema allows more
    p.content.sensor.boilers[0].index = 0;
    p.content.sensor.boilers[0].temperature = this->brewTemperature->read();
    p.content.sensor.boilers[0].pressure = pressure;
    p.content.sensor.boilers[0].power = heaterPower;
    if (_config.capabilites.dualBoiler || stockTap) {
        p.content.sensor.boilers[1].index = 1;
        p.content.sensor.boilers[1].temperature = stockTap ? stockTap->steamTemperature() : this->steamTemperature->read();
        p.content.sensor.boilers[1].pressure = 0.0f;
    }
    p.content.sensor.puck_flow = puckFlow;
    p.content.sensor.pump_flow = pumpFlow;
    p.content.sensor.puck_resistance = puckResistance;
    p.content.sensor.pump_power = pumpPower;
    p.content.sensor.water_pumped = waterPumped;
    batch[n++] = p;
    _comms.sendUnreliableBatch(batch, n);
}

void GaggiMateController::loadMachineHardware() {
    machineHardware = defaultMachineHardware();
    Preferences prefs;
    if (prefs.begin("machine-hw", true)) {
        uint8_t bytes[sizeof(gm::MachineHardwareSettings) + 2 * sizeof(uint32_t)]{};
        const size_t size = prefs.getBytesLength("config");
        gm::MachineHardwareSettings stored = gaggimate_MachineHardwareSettings_init_zero;
        if (size <= sizeof(bytes) && prefs.getBytes("config", bytes, size) == size &&
            decodeStoredMachineHardware(bytes, size, stored)) {
            machineHardware = stored;
            hardwareConfigurationStored = size == sizeof(stored);
        }
        prefs.end();
    }
}

void GaggiMateController::storeMachineHardware(const gm::MachineHardwareSettings &settings) {
    if (!_config.capabilites.dualBoiler)
        return;
    if (!validMachineHardware(settings)) {
        hardwareConfigurationError = true;
        return;
    }
    const bool changed = machineHardwareHash(settings) != machineHardwareHash(machineHardware);
    if (changed) {
        hardwareConfigurationAccepted = false;
        hardwareSessionReady = false;
        heater->setSetpoint(0);
        heater->stop();
        heater2->setSetpoint(0);
        heater2->stop();
        pump->setPower(0);
        refill->set(false);
    }
    if (changed || !hardwareConfigurationStored) {
        auto stored = settings;
        stored.restart_if_required = false;
        Preferences prefs;
        if (!prefs.begin("machine-hw", false)) {
            hardwareConfigurationError = true;
            return;
        }
        const bool saved = prefs.putBytes("config", &stored, sizeof(stored)) == sizeof(stored);
        prefs.end();
        if (!saved) {
            hardwareConfigurationError = true;
            return;
        }
        hardwareConfigurationStored = true;
        ESP_LOGI("MachineHardware", "Saved configuration hash=%lu, structural=%d", (unsigned long)machineHardwareHash(settings),
                 changed);
    }
    hardwareConfigurationError = false;
    if (changed) {
        if (settings.restart_if_required) {
            delay(300);
            ESP.restart();
        }
        return;
    }
    machineHardware = settings;
    hardwareConfigurationAccepted = true;
    // Configuration remains writable while faulted; applying corrected NTC parameters
    // restarts the controller. Sensor readiness does not suppress fault reporting.
    hardwareSessionReady = hardwareSessionReady || (!brewTemperature->isErrorState() && !steamTemperature->isErrorState());
}

void GaggiMateController::handleSerialCommand(char c) {
    if (c == 'W') { // bench check of the loop watchdog: the loop hangs, the chip resets within 5 s, the outputs drop
        ESP_LOGW(LOG_TAG, "Hanging the main loop on request: the task watchdog should reset the chip within 5 s");
        for (volatile bool hang = true; hang;) { // volatile: the compiler may not drop the loop
        }
    }
    if (c == 'S') {
        ESP_LOGI("Controller", "");
        ESP_LOGI("Controller", "╔════════════════╗");
        ESP_LOGI("Controller", "║ Status Summary ║");
        ESP_LOGI("Controller", "╠════════════════╝");
        ESP_LOGI("Controller", "║");
        ESP_LOGI("Controller", "╠═ Error codes");
        ESP_LOGI("Controller", "║  ├─ Controller Error: %d", gate.state().get());
        ESP_LOGI("Controller", "║  └─ Thermocouple Error: %d", brewTemperature->isErrorState());
        ESP_LOGI("Controller", "║");
        ESP_LOGI("Controller", "╠═ Readings");
        if (_config.capabilites.pressure) {
            auto dimmedPump = static_cast<DimmedPump *>(pump.get());
            ESP_LOGI("Controller", "║  ├─ Pressure: %.2f", pressureSensor->getPressure());
            ESP_LOGI("Controller", "║  ├─ Flow: %.2f", dimmedPump->getPumpFlow());
            ESP_LOGI("Controller", "║  ├─ Pump Power: %.2f", dimmedPump->getPowerTarget());
        }
        if (_config.capabilites.dualBoiler) {
            ESP_LOGI("Controller", "║  ├─ Steam Boiler Low: %.2f", waterSense ? waterSense->getState() : false);
            ESP_LOGI("Controller", "║  ├─ Temperature2: %.2f", steamTemperature->read());
        }
        ESP_LOGI("Controller", "║  └─ Temperature: %.2f", brewTemperature->read());
        ESP_LOGI("Controller", "║");
        ESP_LOGI("Controller", "╠═ Control");
        if (_config.capabilites.dualBoiler) {
            ESP_LOGI("Controller", "║  ├─ Refill: %d", refill->getState());
            ESP_LOGI("Controller", "║  ├─ Aux: %d", aux->getState());
            ESP_LOGI("Controller", "║  ├─ Steam Temperature: %d", heater2->getSetpoint());
        }
        if (_config.capabilites.pressure) {
            auto dimmedPump = static_cast<DimmedPump *>(pump.get());
            ESP_LOGI("Controller", "║  ├─ Pressure: %.2f", dimmedPump->getPressureTarget());
            ESP_LOGI("Controller", "║  ├─ Flow: %.2f", dimmedPump->getFlowTarget());
            ESP_LOGI("Controller", "║  ├─ Pump Power: %.2f", dimmedPump->getPowerTarget());
            ESP_LOGI("Controller", "║  ├─ Pump Power: %.2f", dimmedPump->getPowerTarget());
        }
        ESP_LOGI("Controller", "║  └─ Temperature: %.2f", heater->getSetpoint());
        ESP_LOGI("Controller", "║");

        size_t free = heap_caps_get_free_size(MALLOC_CAP_DEFAULT | MALLOC_CAP_INTERNAL);
        size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT | MALLOC_CAP_INTERNAL);
        size_t total = heap_caps_get_total_size(MALLOC_CAP_DEFAULT | MALLOC_CAP_INTERNAL);
        float fragmentation = 100 - (largest * 100) / free;
        ESP_LOGI("Controller", "╠═ Memory");
        ESP_LOGI("Controller", "║  ├─ Heap: %d / %d (%.2f%%)", (total - free), total, (100.0f * (total - free)) / total);
        ESP_LOGI("Controller", "║  └─ Fragmentation: %.2f%%", fragmentation);
        ESP_LOGI("Controller", "");
    } else {
        ESP_LOGI("Controller", "Unrecognized Input! Available commands: S (Status)");
    }
}
