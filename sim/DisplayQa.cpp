#include "DisplayQa.h"
#include "SdlDriver.h"
#include "TouchAudit.h"
#include <ArduinoJson.h>
#include <SDL.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <display/core/Controller.h>
#include <display/core/process/PumpProcess.h>
#include <display/ui/default/DefaultUI.h>
#include <display/ui/default/i18n/DisplayLocale.h>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

lv_obj_t *findLabel(lv_obj_t *object, const char *text, bool substring = false) {
    if (!object || !lv_obj_is_visible(object))
        return nullptr;
    if (lv_obj_check_type(object, &lv_label_class)) {
        const auto *label = lv_label_get_text(object);
        if (substring ? std::strstr(label, text) != nullptr : std::strcmp(label, text) == 0)
            return object;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(object); ++i) {
        if (auto *match = findLabel(lv_obj_get_child(object, i), text, substring))
            return match;
    }
    return nullptr;
}

void checkCyrillicGlyphs(lv_obj_t *object) {
    if (!lv_obj_is_visible(object))
        return;
    if (lv_obj_check_type(object, &lv_label_class)) {
        const auto *text = lv_label_get_text(object);
        const auto *font = lv_obj_get_style_text_font(object, LV_PART_MAIN);
        for (uint32_t cursor = 0; text[cursor];) {
            const uint32_t cp = _lv_txt_encoded_next(text, &cursor);
            if (cp >= 0x400 && cp <= 0x52f) {
                lv_font_glyph_dsc_t glyph{};
                require(lv_font_get_glyph_dsc(font, &glyph, cp, 0) && !glyph.is_placeholder, "Missing Cyrillic glyph");
            }
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(object); ++i)
        checkCyrillicGlyphs(lv_obj_get_child(object, i));
}

// UI pixels to the simulated panel's: identity at 480, 3/4 on the GUITION 360 panel (GM_SIM_PANEL=360), mirrored
// through the centre while that panel shows the UI turned 180 degrees.
int qaPanelSize = 480;
SdlDriver *qaDriver = nullptr;
const Settings *qaSettings = nullptr;

void mouseEdge(uint32_t type, lv_coord_t x, lv_coord_t y) {
    SDL_Event event{};
    event.type = type;
    event.button.button = SDL_BUTTON_LEFT;
    int px = x * qaPanelSize / 480, py = y * qaPanelSize / 480;
    if (qaDriver != nullptr && qaDriver->supportsFlip() && qaSettings->isDisplayFlipped()) {
        px = qaPanelSize - 1 - px;
        py = qaPanelSize - 1 - py;
    }
    event.button.x = px;
    event.button.y = py;
    require(SDL_PushEvent(&event) == 1, "Cannot inject the simulated touch");
}

using Wait = std::function<void(unsigned long)>;
using Await = std::function<void(const std::function<bool()> &, const char *)>;

// The controller seeds a fresh session with a full state at once and again once the link settles (5 s later).
constexpr unsigned long BLE_SETTLE_OBSERVE_MS = 6500;

const gm::Payload *lastControl(GaggiMateClient &link, gm::Payload::Type type) {
    const auto &log = link.getControlLog();
    for (auto it = log.rbegin(); it != log.rend(); ++it) {
        if (it->payload.type == type && (type == gm::Payload::Pump || it->payload.relay.index == 0))
            return &it->payload;
    }
    return nullptr;
}

// The last pump and brew-valve commands keep water flowing.
bool drivesShot(GaggiMateClient &link) {
    const auto *pump = lastControl(link, gm::Payload::Pump);
    const auto *valve = lastControl(link, gm::Payload::Relay);
    return pump && valve && valve->relay.open && (pump->pump.mode != PumpControlMode::Power || pump->pump.power > 0.0f);
}

// The last pump command drives the pump, as steam does with the brew valve closed.
bool drivesPump(GaggiMateClient &link) {
    const auto *pump = lastControl(link, gm::Payload::Pump);
    return pump && (pump->pump.mode != PumpControlMode::Power || pump->pump.power > 0.0f);
}

// The first pump or valve command from `from` on that turns an output on: pump 0 not off in power mode, brew or alt
// valve open. Counts the commands that keep them off.
std::string firstOutputOn(GaggiMateClient &link, unsigned long since, unsigned long from, size_t &pumps, size_t &valves) {
    char message[160];
    for (const auto &frame : link.getControlLog()) {
        if (frame.at < from)
            continue;
        const auto at = static_cast<long>(frame.at - since);
        if (frame.payload.type == gm::Payload::Pump) {
            const auto &pump = frame.payload.pump;
            if (pump.index != 0 || pump.mode != PumpControlMode::Power || pump.power != 0.0f) {
                static const char *const modes[] = {"power", "pressure", "flow"};
                const auto mode = static_cast<unsigned>(pump.mode);
                std::snprintf(message, sizeof(message),
                              "pump command +%ld ms after reconnect: index %u, mode %s, power %.0f, %.1f bar, %.1f ml/s", at,
                              static_cast<unsigned>(pump.index), mode < 3 ? modes[mode] : "?", pump.power, pump.pressure,
                              pump.flow);
                return message;
            }
            pumps++;
        } else {
            const auto &relay = frame.payload.relay;
            if (relay.index <= 1 && relay.open) {
                std::snprintf(message, sizeof(message), "valve %u opened +%ld ms after reconnect",
                              static_cast<unsigned>(relay.index), at);
                return message;
            }
            valves += relay.index == 0;
        }
    }
    return {};
}

// Every pump and valve command since the log was cleared must be off. Both the first full state and the settle
// re-send must be among them. Returns the first violation.
std::string outputsOnAfterReconnect(GaggiMateClient &link, unsigned long since) {
    size_t pumps = 0;
    size_t valves = 0;
    auto violation = firstOutputOn(link, since, 0, pumps, valves);
    if (!violation.empty())
        return violation;
    if (pumps < 2 || valves < 2) {
        char message[160];
        std::snprintf(message, sizeof(message), "%zu pump and %zu valve commands after reconnect, expected the first and the "
                      "settle re-send", pumps, valves);
        return message;
    }
    return {};
}

enum class LinkReset {
    Disconnect,       // the controller resets: the link drops and comes back
    LostDisconnect,   // a fast flap whose disconnect event is lost on the way to the app
    WhileBuildingPump // a flap while the logic task is building a control batch for the old link
};

const char *linkResetName(LinkReset reset) {
    switch (reset) {
    case LinkReset::Disconnect:
        return "disconnect";
    case LinkReset::LostDisconnect:
        return "lost disconnect event";
    case LinkReset::WhileBuildingPump:
        return "flap while building a command";
    }
    return "?";
}

// Drops the link during a running shot and waits until the display is connected again.
unsigned long resetLink(Controller &controller, GaggiMateClient &link, LinkReset reset, const Wait &wait,
                        const Await &await) {
    switch (reset) {
    case LinkReset::Disconnect:
        link.setLinkAvailable(false);
        await([&] { return controller.getSystemState() == SYSTEM_WAITING_CONTROLLER; }, "BLE loss not reflected");
        wait(300);
        link.clearControlLog();
        link.setLinkAvailable(true);
        break;
    case LinkReset::LostDisconnect:
        link.clearControlLog();
        link.flapLink();
        break;
    case LinkReset::WhileBuildingPump:
        link.clearControlLog();
        link.flapLinkWhileBuildingPump();
        link.simulateSendFailed(); // the full re-send it asks for is the batch the flap interrupts
        break;
    }
    const auto since = millis();
    await([&] { return controller.getSystemState() == SYSTEM_READY && link.isConnected(); }, "BLE did not reconnect");
    return since;
}

// Compact bench (J8 pump, J9 brew valve): a controller reset during a 35 s shot must end the shot. From the reconnect
// until a new user start no pump or valve command may turn the outputs on again, whatever the profile drives.
// Every scenario runs even after a failure, so a report shows the whole matrix.
void runBleShotReset(Controller &controller, const Wait &wait, const Await &await) {
    auto &link = *controller.getClientController();
    auto &profiles = *controller.getProfileManager();
    const String previous = profiles.getSelectedProfile().id;
    std::vector<std::string> failures;
    char scenario[96];
    const auto check = [&](bool ok, const std::string &what) {
        if (ok)
            return;
        failures.push_back(std::string(scenario) + ": " + what);
        std::fprintf(stderr, "BLE shot reset FAIL %s\n", failures.back().c_str());
    };
    // A failure leaves a process running: stop it, so the rest of the matrix still starts from a clean state.
    const auto stopLeftover = [&] {
        if (!controller.isActive())
            return;
        controller.deactivate();
        controller.clear();
        await([&] { return !controller.isActive() && !drivesPump(link); }, "Cannot stop the process a failure left");
    };
    const auto observe = [&](unsigned long since) {
        wait(BLE_SETTLE_OBSERVE_MS);
        const auto violation = outputsOnAfterReconnect(link, since);
        check(violation.empty(), violation);
        check(!controller.isActive(), "process active after the reset");
        // The screen and the web UI's status stream both show the running process from getProcess().
        check(controller.getProcess() == nullptr, "screen and web UI still show a process after the reset");
        std::printf("BLE shot reset %s: %s\n", scenario, violation.empty() ? "outputs stayed off" : violation.c_str());
        stopLeftover();
    };
    // Releasing a button pressed before the reset is no new action either.
    const auto releaseAndCheck = [&](uint8_t button, unsigned long since) {
        const auto from = millis();
        link.simulateButton(button, false);
        wait(300);
        size_t pumps = 0;
        size_t valves = 0;
        const auto violation = firstOutputOn(link, since, from, pumps, valves);
        check(violation.empty(), "after the button release: " + violation);
        check(!controller.isActive(), "the button release started a process");
        stopLeftover();
    };

    struct PumpCase {
        const char *name;
        const char *pump;
        PumpControlMode mode;
    };
    const PumpCase cases[] = {
        {"power", "100", PumpControlMode::Power},
        {"pressure", R"({"target":"pressure","pressure":9,"flow":0})", PumpControlMode::Pressure},
        {"flow", R"({"target":"flow","pressure":0,"flow":2})", PumpControlMode::Flow},
    };
    for (const auto &pumpCase : cases) {
        const std::string json = std::string(R"({"label":"BLE reset )") + pumpCase.name +
                                 R"(","type":"pro","temperature":93,"phases":[{"name":"Hold","phase":"brew","valve":1,)" +
                                 R"("duration":35,"pump":)" + pumpCase.pump + "}]}";
        JsonDocument doc;
        require(!deserializeJson(doc, json), "Cannot parse the BLE reset profile");
        Profile shot;
        require(parseProfile(doc.as<JsonObject>(), shot), "BLE reset profile rejected");
        require(profiles.saveProfile(shot) && profiles.selectProfile(shot.id), "Cannot select the BLE reset profile");
        for (const auto reset : {LinkReset::Disconnect, LinkReset::LostDisconnect, LinkReset::WhileBuildingPump}) {
            std::snprintf(scenario, sizeof(scenario), "%s profile, %s", pumpCase.name, linkResetName(reset));
            controller.setMode(MODE_BREW);
            wait(200);
            link.clearControlLog();
            controller.activate(true);
            await([&] { return controller.isActive() && drivesShot(link); }, "Profile did not drive the pump and valve");
            require(lastControl(link, gm::Payload::Pump)->pump.mode == pumpCase.mode, "Profile drove the pump in the wrong mode");
            wait(1000);
            // A frame lost on a live link is still re-sent in full, the running shot included.
            link.clearControlLog();
            link.simulateSendFailed();
            wait(300);
            check(drivesShot(link) && link.getControlLog().front().session == link.getSession(),
                  "a lost frame on a live link was not re-sent with the running shot");
            const auto since = resetLink(controller, link, reset, wait, await);
            observe(since);
            if (reset == LinkReset::Disconnect)
                check(controller.getMode() == MODE_STANDBY, "display left standby");

            controller.setMode(MODE_BREW);
            wait(200);
            controller.activate(true);
            await([&] { return controller.isActive() && drivesShot(link); },
                  "New start after the BLE reset did not drive the pump");
            controller.deactivate();
            controller.clear();
            await([&] { return !controller.isActive() && !drivesShot(link); }, "Stop after the BLE reset left the pump on");
        }
    }

    // A latching BREW switch left on through the reset: the controller's report of its state is no new action.
    // Off and on again is; from standby that first wakes the machine, as on vanilla GaggiMate.
    for (const auto reset : {LinkReset::Disconnect, LinkReset::LostDisconnect}) {
        const bool lostDisconnect = reset == LinkReset::LostDisconnect;
        std::snprintf(scenario, sizeof(scenario), "BREW switch left on, %s", linkResetName(reset));
        controller.setMode(MODE_BREW);
        wait(200);
        link.clearControlLog();
        link.simulateButton(0, true);
        await([&] { return controller.isActive() && drivesShot(link); }, "BREW switch did not start the shot");
        wait(1000);
        const auto since = resetLink(controller, link, reset, wait, await);
        link.simulateButton(0, true);
        observe(since);
        if (!lostDisconnect) {
            check(controller.getMode() == MODE_STANDBY, "switch report woke the machine");
            link.simulateButton(0, false);
            link.simulateButton(0, true);
            wait(300);
            check(controller.getMode() == MODE_BREW && !controller.isActive(), "switch off and on did not just wake the machine");
        }
        link.simulateButton(0, false);
        wait(300);
        link.simulateButton(0, true);
        await([&] { return controller.isActive() && drivesShot(link); }, "BREW switch off and on did not start a new shot");
        link.simulateButton(0, false);
        await([&] { return !controller.isActive() && !drivesShot(link); }, "BREW switch off did not stop the shot");
        controller.clear();
    }

    // Push buttons ("momentary buttons"). A held button is re-reported after the reset, and a press made before the
    // reset has deferred actions (hold-to-flush, long press, click on release): none of them may run after it.
    // Released and pressed again, the button works as before.
    auto &settings = controller.getSettings();
    const bool momentaryBefore = settings.isMomentaryButtons();
    const auto behaviorsBefore = settings.getButtonBehaviorList();
    const int flushBefore = settings.getFlushDuration();
    settings.setMomentaryButtons(true);
    settings.setButtonBehavior(0, "flush");
    settings.setFlushDuration(0); // hold to flush
    // A flush that starts announces itself once; one that is refused not at all.
    const auto brewStarts = std::make_shared<int>(0);
    controller.getPluginManager()->on("controller:brew:start", [brewStarts](Event &) { (*brewStarts)++; });
    const auto noStartAnnounced = [&] {
        check(*brewStarts == 0, "the old press announced " + std::to_string(*brewStarts) + " flush start(s)");
    };
    const auto flushAgain = [&] {
        *brewStarts = 0;
        link.simulateButton(0, true);
        await([&] { return controller.isActive() && drivesShot(link); }, "FLUSH button pressed again did not flush");
        check(*brewStarts == 1, "a new flush announced " + std::to_string(*brewStarts) + " starts, expected one");
        link.simulateButton(0, false);
        await([&] { return !controller.isActive() && !drivesShot(link); }, "FLUSH button release did not end the flush");
    };
    for (const auto reset : {LinkReset::Disconnect, LinkReset::LostDisconnect}) {
        std::snprintf(scenario, sizeof(scenario), "FLUSH button held, %s", linkResetName(reset));
        controller.setMode(MODE_BREW);
        wait(200);
        link.clearControlLog();
        link.simulateButton(0, true);
        await([&] { return controller.isActive() && drivesShot(link); }, "FLUSH button did not start the flush");
        wait(1000);
        const auto since = resetLink(controller, link, reset, wait, await);
        *brewStarts = 0;
        link.simulateButton(0, true);
        observe(since);
        releaseAndCheck(0, since);
        noStartAnnounced();
        flushAgain();
    }

    // The link changes while a FLUSH press is on its way. Without a combo action the click is decided on the edge
    // itself, not after the combo window. Either way the press belongs to the old link and starts nothing on the new one:
    // - after the button handler has taken the session, before the display acts on the click;
    // - after the report was received, before the display handles it.
    settings.setButtonBehavior(ButtonHandler::COMBO_BUTTON, "none");
    for (const bool received : {false, true}) {
        std::snprintf(scenario, sizeof(scenario), "%s",
                      received ? "FLUSH report received before the link changes" : "FLUSH click while the link changes");
        controller.setMode(MODE_BREW);
        wait(200);
        link.clearControlLog();
        *brewStarts = 0;
        if (received)
            link.flapLinkBeforeNextButtonDispatch();
        else
            link.flapLinkAfterNextSessionRead();
        const auto since = millis(); // the link changes inside the report
        link.simulateButton(0, true);
        await([&] { return controller.getSystemState() == SYSTEM_READY && link.isConnected(); }, "BLE did not reconnect");
        observe(since);
        releaseAndCheck(0, since);
        noStartAnnounced();
        flushAgain();
    }

    // A push BREW button flushes on a long press and starts the shot on release; held through a fast flap, neither.
    std::snprintf(scenario, sizeof(scenario), "BREW button held, %s", linkResetName(LinkReset::LostDisconnect));
    settings.setButtonBehavior(0, "brew");
    settings.setFlushDuration(DEFAULT_FLUSH_DURATION_S);
    controller.setMode(MODE_BREW);
    wait(200);
    link.simulateButton(0, true);
    {
        const auto since = resetLink(controller, link, LinkReset::LostDisconnect, wait, await);
        link.simulateButton(0, true);
        observe(since);
        releaseAndCheck(0, since);
        link.simulateButton(0, true);
        link.simulateButton(0, false);
        await([&] { return controller.isActive() && drivesShot(link); }, "BREW button pressed again did not start the shot");
        link.simulateButton(0, true);
        link.simulateButton(0, false);
        await([&] { return !controller.isActive() && !drivesShot(link); }, "Second BREW click did not stop the shot");
        controller.clear();
    }
    settings.setMomentaryButtons(momentaryBefore);
    settings.setButtonBehaviorList(behaviorsBefore);
    settings.setFlushDuration(flushBefore);

    // Steam heating up through the reset: once hot it starts the pump by itself, but only after a new user action.
    const float steamHot = static_cast<float>(settings.getTargetSteamTemp() + settings.getTemperatureOffset());
    for (const auto reset : {LinkReset::Disconnect, LinkReset::LostDisconnect}) {
        std::snprintf(scenario, sizeof(scenario), "steam heating up, %s", linkResetName(reset));
        link.simulateTemperature(100.0f);
        await([&] { return controller.getCurrentTemp() < 110.0f; }, "Simulated boiler did not cool down");
        controller.setMode(MODE_STEAM);
        wait(500);
        require(!controller.isActive(), "Steam started before it was hot");
        const auto since = resetLink(controller, link, reset, wait, await);
        link.simulateTemperature(steamHot); // hot only after the reconnect
        observe(since);
        controller.setMode(MODE_STEAM);
        await([&] { return controller.isActive() && drivesPump(link); }, "Steam did not start after a new user action");
        controller.deactivate();
        await([&] { return !controller.isActive() && !drivesPump(link); }, "Steam stop left the pump on");
        controller.setMode(MODE_STANDBY); // via standby: leaving steam for brew mode would run the steam boiler fill
        controller.setMode(MODE_BREW);
        link.simulateTemperature(NAN);
    }
    require(profiles.selectProfile(previous), "Cannot restore the selected profile");
    if (!failures.empty())
        throw std::runtime_error(std::to_string(failures.size()) + " BLE shot reset failures, first: " + failures.front());
}

// GM-5: water, steam and timed grinds run out on the clock, and the logic tick releases them up to PROGRESS_INTERVAL
// later. A start, flush or clear in that window must end the expired process as the tick would: its end event, then
// the new process. The sim runs the logic tick on this thread, so sleeping without pump() holds the window open.
void runProcessHandover(Controller &controller, const Await &await) {
    constexpr int WATER_MS = 300;
    auto &plugins = *controller.getPluginManager();
    const auto ends = std::make_shared<int>(0);
    const auto starts = std::make_shared<int>(0);
    plugins.on("controller:process:end", [ends](Event &) { (*ends)++; });
    plugins.on("controller:process:start", [starts](Event &) { (*starts)++; });
    const auto expiredWater = [&](const char *what) {
        controller.startProcess(new PumpProcess(WATER_MS));
        require(controller.isActive(), what);
        std::this_thread::sleep_for(std::chrono::milliseconds(WATER_MS + 100));
        require(controller.getProcess() != nullptr && !controller.isActive(), "Water did not wait for its logic tick");
        return controller.getProcess();
    };
    const auto stop = [&] {
        controller.deactivate();
        controller.clear();
        await([&] { return controller.getProcess() == nullptr && controller.getLastProcess() == nullptr; },
              "Cannot stop the handover process");
    };
    stop();

    // Water started again right after it ran out: the old water ends first and stays the last process.
    *ends = 0;
    *starts = 0;
    auto *expired = expiredWater("Water did not start");
    controller.startProcess(new PumpProcess(WATER_MS));
    require(*ends == 1, "A start replaced expired water without its end event");
    require(controller.getLastProcess() == expired, "A start dropped expired water instead of keeping it as the last process");
    require(controller.isActive() && *starts == 2, "Water did not start again after the expired one");
    stop();

    // A brew start clears the finished process first: clear() ends expired water before it drops it.
    *ends = 0;
    expiredWater("Water did not start before the clear");
    controller.clear();
    require(*ends == 1, "A clear dropped expired water without its end event");
    require(controller.getProcess() == nullptr && controller.getLastProcess() == nullptr, "A clear left expired water");

    // A flush right after water ran out ends the water and starts the flush.
    *ends = 0;
    expiredWater("Water did not start before the flush");
    controller.onFlush();
    require(*ends == 1, "A flush replaced expired water without its end event");
    require(controller.isActive() && controller.getProcess()->getType() == MODE_BREW, "Flush did not start after expired water");
    stop();
    std::printf("Process handover: expired water ends before a start, clear or flush\n");
}
} // namespace

int runDisplayQa(Controller &controller, SdlDriver &driver, const std::function<void()> &pump, const char *output,
                 bool russian, bool verifyRestart) {
    qaPanelSize = driver.panelSize();
    qaDriver = &driver;
    qaSettings = &controller.getSettings();
    const auto wait = [&](unsigned long duration) {
        const auto start = millis();
        do {
            pump();
        } while (millis() - start < duration && !driver.shouldQuit());
    };
    const auto await = [&](const std::function<bool()> &predicate, const char *message) {
        const auto start = millis();
        while (!predicate() && millis() - start < 8000 && !driver.shouldQuit())
            pump();
        require(predicate(), message);
    };
    const auto capture = [&](const char *name) {
        checkCyrillicGlyphs(lv_scr_act());
        const auto file = std::filesystem::path(output) / (std::string(name) + ".bmp");
        driver.screenshot(file.string().c_str());
        // RGB565 BMP: 2 bytes per panel pixel plus the header.
        require(std::filesystem::file_size(file) > static_cast<uintmax_t>(qaPanelSize) * qaPanelSize * 2,
                "Screenshot is incomplete");
        std::printf("Captured %s\n", file.filename().string().c_str());
    };

    // Where a press lands (see TouchAudit.h): every widget with a handler gets the whole of what it draws and most of
    // its extended click area. GM_SIM_TOUCH_AUDIT=<dir> also prints each zone and writes the maps to <dir>.
    const char *touchAuditDir = std::getenv("GM_SIM_TOUCH_AUDIT");
    const auto auditTouch = [&](const char *name) {
        lv_refr_now(lv_disp_get_default());
        if (touchAuditDir != nullptr)
            driver.screenshot((std::filesystem::path(touchAuditDir) / (std::string(name) + ".bmp")).string().c_str());
        const auto targets = auditTouchTargets(name, touchAuditDir);
        if (touchAuditDir != nullptr) {
            printTouchTargets(name, targets, qaPanelSize);
            std::fflush(stdout);
        }
        for (const auto &target : targets) {
            const std::string where = std::string(name) + " " + target.name;
            require(target.boxGot == target.boxPoints, ("A press on " + where + " lands elsewhere").c_str());
            require(target.wantGot * 5 >= target.wantPoints * 4, ("Most of the click area of " + where + " is lost").c_str());
        }
    };

    try {
        std::filesystem::create_directories(output);
        await([&] { return controller.getSystemState() == SYSTEM_READY; }, "Controller did not connect");
        auto &ui = *controller.getUI();
        await([] { return lv_disp_get_default()->scr_to_load == nullptr; }, "Startup fade did not finish");
        const auto show = [&](ScreensEnum id) {
            ui.changeScreen(id);
            await([&] { return lv_scr_act() == ((lv_obj_t **)&objects)[id - 1]; }, "Requested LVGL screen did not open");
            wait(350);
        };
        if (verifyRestart) {
            require(controller.getSettings().isRussianDisplay() == russian, "Language was not restored from storage");
            show(SCREEN_ID_INFO_SCREEN);
            require(findLabel(lv_scr_act(), russian ? "Сеть" : "Network"), "Restarted UI has the wrong language");
            capture("after-restart");
            return 0;
        }

        auto &profiles = *controller.getProfileManager();
        Profile profile = profiles.getSelectedProfile();
        profile.label = russian ? "Длинное название профиля для светлой обжарки, 18 граммов, утренний рецепт"
                                : "A very long light-roast espresso profile with a single shot and a 1:2 ratio";
        require(profiles.saveProfile(profile), "Cannot seed the long profile");
        require(profiles.selectProfile(profile.id), "Cannot select the long profile");
        wait(150);

        const char *units = russian ? "1.5 г / 2 с / 3 бар / 4 мл/с" : "1.5g / 2s / 3 bar / 4 ml/s";
        char buffer[96];
        require(!std::strcmp(gm_display_tr_units("1.5g / 2s / 3 bar / 4 ml/s", buffer, sizeof(buffer)), units),
                "Incorrect localized units");
        struct Count {
            const char *input;
            const char *english;
            const char *russian;
        };
        const Count counts[] = {{"1 phases", "1 phase", "1 фаза"}, {"2 phases", "2 phases", "2 фазы"},
                                {"11 phases", "11 phases", "11 фаз"}, {"21 steps", "21 steps", "21 шаг"},
                                {"24 steps", "24 steps", "24 шага"}, {"25 steps", "25 steps", "25 шагов"}};
        for (const auto &count : counts)
            require(!std::strcmp(gm_display_tr_count(count.input, buffer, sizeof(buffer)),
                                 russian ? count.russian : count.english), "Incorrect localized count");

        struct Screen {
            ScreensEnum id;
            const char *file;
            const char *marker;
        };
        const Screen screens[] = {
            {SCREEN_ID_STANDBY_SCREEN, "standby", "fork of GaggiMate"},
            {SCREEN_ID_MENU_SCREEN_NEW, "menu", nullptr},
            {SCREEN_ID_BREW_SCREEN, "brew", "Selected profile"},
            {SCREEN_ID_STATUS_SCREEN, "brew-status", nullptr},
            {SCREEN_ID_STEAM_SCREEN, "steam", "Steam"},
            {SCREEN_ID_WATER_SCREEN, "water", "Water"},
            {SCREEN_ID_GRIND_SCREEN, "grind", "Grind"},
            {SCREEN_ID_NEW_PROFILE_SCREEN, "profiles", nullptr},
            {SCREEN_ID_INFO_SCREEN, "information", "Network"},
            {SCREEN_ID_WELCOME_SCREEN, "welcome", "Welcome to"},
        };
        for (const auto &screen : screens) {
            show(screen.id);
            if (screen.marker)
                require(findLabel(lv_scr_act(), gm_display_tr(screen.marker)), screen.marker);
            if (screen.id == SCREEN_ID_WELCOME_SCREEN) // the welcome logo is an unnamed EEZ widget, see DefaultUI::setupPanel
                require(findLabel(lv_scr_act(), gm_display_tr("fork of GaggiMate")), "Welcome screen lost the fork note");
            if (screen.id == SCREEN_ID_BREW_SCREEN) {
                auto *name = findLabel(lv_scr_act(), profile.label.c_str());
                require(name, "Selected profile name lost text");
                require(lv_obj_get_width(name) < 480 && lv_label_get_long_mode(name) == LV_LABEL_LONG_SCROLL_CIRCULAR,
                        "Long profile name does not scroll within its label");
                require(findLabel(lv_scr_act(), russian ? " бар" : " bar", true), "Brew dials are missing pressure units");
            }
            capture(screen.file);
            auditTouch(screen.file);
            if (screen.id == SCREEN_ID_BREW_SCREEN) {
                ui.changeBrewScreenMode(BrewScreenState::Settings);
                wait(350);
                auditTouch("brew-settings");
                ui.changeBrewScreenMode(BrewScreenState::Brew);
                wait(350);
            }
            if (screen.id == SCREEN_ID_NEW_PROFILE_SCREEN) {
                ui.onProfileDetailToggle();
                wait(350);
                auditTouch("profiles-details");
                ui.onProfileDetailToggle();
                wait(350);
            }
        }

        show(SCREEN_ID_INFO_SCREEN);
        auto *language = findLabel(lv_scr_act(), russian ? "English" : "Русский");
        require(language, "Cannot find language toggle");
        lv_area_t coords;
        lv_obj_get_coords(language, &coords);
        for (int click = 0; click < 2; ++click) {
            mouseEdge(SDL_MOUSEBUTTONDOWN, (coords.x1 + coords.x2) / 2, (coords.y1 + coords.y2) / 2);
            wait(100);
            mouseEdge(SDL_MOUSEBUTTONUP, (coords.x1 + coords.x2) / 2, (coords.y1 + coords.y2) / 2);
            // Relabelling every screen can outlast a fixed delay on a busy runner: wait for the setting instead.
            const bool expected = click == 0 ? !russian : russian;
            await([&] { return controller.getSettings().isRussianDisplay() == expected; },
                  "Language touch did not update settings");
            wait(150);
        }

        if (driver.supportsFlip()) {
            // The "180" button turns the panel and back; touches follow the turn (see mouseEdge).
            show(SCREEN_ID_STANDBY_SCREEN);
            auto *flipLabel = findLabel(lv_scr_act(), "180");
            require(flipLabel, "Cannot find the 180 degree flip button");
            const bool startFlipped = controller.getSettings().isDisplayFlipped();
            for (int click = 0; click < 2; ++click) {
                lv_area_t flipCoords;
                lv_obj_get_coords(flipLabel, &flipCoords);
                const lv_coord_t cx = (flipCoords.x1 + flipCoords.x2) / 2, cy = (flipCoords.y1 + flipCoords.y2) / 2;
                mouseEdge(SDL_MOUSEBUTTONDOWN, cx, cy);
                wait(100);
                mouseEdge(SDL_MOUSEBUTTONUP, cx, cy);
                const bool expected = click == 0 ? !startFlipped : startFlipped;
                await([&] { return controller.getSettings().isDisplayFlipped() == expected; },
                      "Flip button touch did not update settings");
                wait(150);
                if (click == 0)
                    capture(expected ? "standby-flipped" : "standby-upright");
            }
        }

        show(SCREEN_ID_BREW_SCREEN);
        ui.setBrewConfirmVisible(true);
        wait(500);
        auto warnings = WarningsValue(eez::flow::getGlobalVariable(FLOW_GLOBAL_VARIABLE_WARNINGS));
        const char *const warningLabels[] = {"Water tank low", "Scale not connected", "Temperature not stable"};
        std::string warningText;
        for (const auto *warning : warningLabels) {
            if (!warningText.empty())
                warningText += '\n';
            warningText += gm_display_tr(warning);
        }
        warnings.labels(warningText.c_str());
        tick_screen_brew_screen();
        // Flush the injected warning text before the next controller tick replaces the fixture.
        lv_refr_now(lv_disp_get_default());
        auto *warningLabel = objects.obj12;
        for (const auto *warning : warningLabels)
            require(findLabel(lv_scr_act(), gm_display_tr(warning), true), "Simultaneous warning is missing");
        lv_area_t warningArea;
        lv_obj_get_content_coords(warningLabel, &warningArea);
        const auto *font = lv_obj_get_style_text_font(warningLabel, LV_PART_MAIN);
        lv_point_t textSize;
        lv_txt_get_size(&textSize, lv_label_get_text(warningLabel), font, 0, 0, lv_area_get_width(&warningArea), LV_TEXT_FLAG_NONE);
        require(textSize.y <= lv_area_get_height(&warningArea), "Simultaneous warnings are clipped");
        capture("brew-warnings");
        ui.setBrewConfirmVisible(false);

        auto *link = controller.getClientController();
        link->setLinkAvailable(false);
        await([&] { return controller.getSystemState() == SYSTEM_WAITING_CONTROLLER; }, "BLE disconnect not reflected");
        ui.changeScreen(SCREEN_ID_STANDBY_SCREEN);
        wait(500);
        require(findLabel(lv_scr_act(), gm_display_tr("Waiting for controller...")), "Missing BLE wait message");
        capture("ble-disconnected");
        link->setLinkAvailable(true);
        await([&] { return controller.getSystemState() == SYSTEM_READY; }, "BLE did not reconnect");
        wait(500);
        require(!findLabel(lv_scr_act(), gm_display_tr("Waiting for controller...")), "BLE wait message did not clear");
        capture("ble-reconnected");

        // The waiting screen's button: shown only without a controller, drops the pairing and takes the next one found.
        show(SCREEN_ID_STANDBY_SCREEN);
        auto *pairButton = objects.forget_controller_button;
        require(lv_obj_has_flag(pairButton, LV_OBJ_FLAG_HIDDEN), "Pair button shown with a controller linked");
        controller.pairNextController(); // a request that comes too late must not drop the live link
        wait(300);
        require(controller.getSystemState() == SYSTEM_READY, "Pair request dropped a linked controller");
        // A controller switched off after a fault: its last error must not keep the waiting screen and the button away.
        link->reportError(ERROR_CODE_RUNAWAY);
        wait(300);
        require(controller.getSystemState() == SYSTEM_ERROR && lv_obj_has_flag(pairButton, LV_OBJ_FLAG_HIDDEN),
                "A linked controller's fault is not shown");
        link->setLinkAvailable(false);
        await([&] { return !lv_obj_has_flag(pairButton, LV_OBJ_FLAG_HIDDEN); }, "Pair button missing while waiting");
        wait(150);
        require(findLabel(lv_scr_act(), gm_display_tr("Waiting for controller...")), "A stale fault hides the wait message");
        auto *pairLabel = findLabel(pairButton, gm_display_tr("Pair new controller"));
        require(pairLabel && (std::strcmp(lv_label_get_text(pairLabel), "Pair new controller") != 0) == russian,
                "Pair button is not translated");
        require(lv_obj_get_width(pairLabel) + 24 <= lv_obj_get_width(pairButton), "Pair button text does not fit");
        lv_area_t statusCoords, buttonCoords;
        lv_obj_get_coords(objects.status, &statusCoords);
        lv_obj_get_coords(pairButton, &buttonCoords);
        require(statusCoords.y2 + 12 < buttonCoords.y1, "The wait message runs into the pair button");
        capture("pair-controller");
        auditTouch("pair-controller");
        const lv_coord_t px = (buttonCoords.x1 + buttonCoords.x2) / 2, py = (buttonCoords.y1 + buttonCoords.y2) / 2;
        mouseEdge(SDL_MOUSEBUTTONDOWN, px, py);
        wait(100);
        mouseEdge(SDL_MOUSEBUTTONUP, px, py);
        wait(500); // well before the idle refresh (2.5 s)
        require(lv_obj_has_flag(pairButton, LV_OBJ_FLAG_HIDDEN), "The screen does not answer the tap");
        require(findLabel(lv_scr_act(), gm_display_tr("Looking for a controller...")), "Missing search message after the tap");
        capture("pair-searching");
        // The fault stays until the next controller reports its own state.
        await([&] { return controller.getSystemState() == SYSTEM_ERROR; }, "Pair button did not pair the next controller");
        link->reportError(ERROR_CODE_NONE);
        await([&] { return controller.getSystemState() == SYSTEM_READY; }, "The next controller's state did not clear the fault");
        require(lv_scr_act() == objects.standby_screen && controller.getMode() == MODE_STANDBY, "Pair button left standby");
        await([&] { return lv_obj_has_flag(pairButton, LV_OBJ_FLAG_HIDDEN); }, "Pair button stayed after pairing");
        // The reset scenario does not depend on the language: the English pass runs it.
        if (!russian) {
            runBleShotReset(controller, wait, await);
            runProcessHandover(controller, await);
        }
        return 0;
    } catch (const std::exception &error) {
        driver.screenshot((std::filesystem::path(output) / "failure.bmp").string().c_str());
        std::fprintf(stderr, "Display QA: %s\n", error.what());
        return 1;
    }
}

int runDocsScreens(Controller &controller, SdlDriver &driver, const std::function<void()> &pump, const char *output) {
    const auto wait = [&](unsigned long duration) {
        const auto start = millis();
        do {
            pump();
        } while (millis() - start < duration && !driver.shouldQuit());
    };
    const auto await = [&](const std::function<bool()> &predicate, const char *message, unsigned long timeout = 8000) {
        const auto start = millis();
        while (!predicate() && millis() - start < timeout && !driver.shouldQuit())
            pump();
        require(predicate(), message);
    };
    const auto onScreen = [](ScreensEnum id) { return lv_scr_act() == ((lv_obj_t **)&objects)[id - 1]; };
    const auto capture = [&](const char *name) {
        const auto file = std::filesystem::path(output) / (std::string(name) + ".bmp");
        driver.screenshot(file.string().c_str());
        std::printf("Captured %s\n", file.filename().string().c_str());
    };

    try {
        std::filesystem::create_directories(output);
        await([&] { return controller.getSystemState() == SYSTEM_READY; }, "Controller did not connect");
        auto &ui = *controller.getUI();
        await([] { return lv_disp_get_default()->scr_to_load == nullptr; }, "Startup fade did not finish");
        const auto show = [&](ScreensEnum id) {
            ui.changeScreen(id);
            await([&] { return onScreen(id); }, "Requested LVGL screen did not open");
            wait(350);
        };
        // The mock boiler settles with a 12 s time constant, so a mode change takes up to a minute.
        const auto heat = [&](int mode) {
            controller.setMode(mode);
            await([&] { return std::fabs(controller.getCurrentTemp() - controller.getTargetTemp()) < 0.5f; },
                  "Boiler did not reach its target", 180000);
        };

        controller.activateStandby();
        wait(1500);
        capture("standby");
        controller.deactivateStandby();
        show(SCREEN_ID_MENU_SCREEN_NEW);
        capture("menu");
        heat(MODE_BREW);
        show(SCREEN_ID_BREW_SCREEN);
        capture("brew");
        show(SCREEN_ID_NEW_PROFILE_SCREEN);
        capture("profiles");
        show(SCREEN_ID_BREW_SCREEN);

        controller.activate(true);
        await([&] { return onScreen(SCREEN_ID_STATUS_SCREEN); }, "Shot did not open the status screen");
        wait(15000);
        capture("brew-running");
        await([&] { return !controller.isActive(); }, "Shot did not finish", 180000);
        wait(1500);
        capture("brew-done");
        controller.clear();

        heat(MODE_STEAM);
        show(SCREEN_ID_STEAM_SCREEN);
        capture("steam");
        heat(MODE_WATER);
        show(SCREEN_ID_WATER_SCREEN);
        capture("water");
        controller.setMode(MODE_GRIND);
        show(SCREEN_ID_GRIND_SCREEN);
        capture("grind");
        return 0;
    } catch (const std::exception &error) {
        driver.screenshot((std::filesystem::path(output) / "failure.bmp").string().c_str());
        std::fprintf(stderr, "Docs screens: %s\n", error.what());
        return 1;
    }
}
