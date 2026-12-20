// Desktop simulator entry point. Runs the real display Controller on a single
// cooperative loop on the main thread (LVGL/SDL must stay on the main thread on
// macOS), driving the firmware's loop methods directly since the FreeRTOS tasks
// are no-ops in the simulator.
#include "DisplayQa.h"
#include "ESPAsyncWebServer.h"
#include "SdlDriver.h"
#include <Arduino.h>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <display/core/Controller.h>
#include <display/plugins/ShotHistoryPlugin.h>
#include <display/ui/default/DefaultUI.h>

// The generated UI event handlers reference this global (see main.h on device).
Controller controller;

int main(int argc, char **argv) {
    // Optional: `--screenshot <path> [delayMs]` renders for a bit, saves a BMP, exits.
    const char *shotPath = nullptr;
    unsigned long shotDelayMs = 4000;
    const char *qaDir = nullptr;
    const char *qaLocale = nullptr;
    bool verifyQaRestart = false;
    bool docsScreens = false; // `--docs-screens`: realistic screens for the documentation
    bool apMode = false; // `--ap`: no Wi-Fi credentials, so setupWifi() falls back to the access point
    bool diagDemo = false; // `--diag-demo`: repeats button presses and a controller link drop for Settings -> Diagnostics
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--qa-screens") == 0) {
            if (i + 2 >= argc || (strcmp(argv[i + 2], "ru") && strcmp(argv[i + 2], "en"))) {
                std::fprintf(stderr, "Usage: --qa-screens <directory> <en|ru>\n");
                return 2;
            }
            qaDir = argv[++i];
            qaLocale = argv[++i];
        }
        if (strcmp(argv[i], "--docs-screens") == 0) {
            if (i + 2 >= argc || (strcmp(argv[i + 2], "ru") && strcmp(argv[i + 2], "en"))) {
                std::fprintf(stderr, "Usage: --docs-screens <directory> <en|ru>\n");
                return 2;
            }
            qaDir = argv[++i];
            qaLocale = argv[++i];
            docsScreens = true;
        }
        if (strcmp(argv[i], "--verify-qa-restart") == 0)
            verifyQaRestart = true;
        if (strcmp(argv[i], "--ap") == 0)
            apMode = true;
        if (strcmp(argv[i], "--diag-demo") == 0)
            diagDemo = true;
        if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            shotPath = argv[++i];
            if (i + 1 < argc)
                shotDelayMs = strtoul(argv[i + 1], nullptr, 10);
        }
    }

    // GM_SIM_FLIP=1/0 starts the 360 panel turned 180 degrees or upright, as the "180" button leaves it.
    if (const char *flip = std::getenv("GM_SIM_FLIP"))
        controller.getSettings().setDisplayFlipped(strcmp(flip, "1") == 0);
    if (qaDir && !verifyQaRestart) {
        controller.getSettings().setSetupDone(true);
        controller.getSettings().setRussianDisplay(strcmp(qaLocale, "ru") == 0);
    }
    controller.setup(); // builds the UI, installs the SDL driver, marks screen ready

    // The sim has a real network (the WebUI is reachable), so present as Wi-Fi
    // connected: seeding credentials sends setupWifi() down the STA path, and the
    // WiFi shim's begin() reports WL_CONNECTED. This makes the standby screen show
    // the clock and Wi-Fi icon (and avoids captive-portal AP mode). Seed only once.
    Settings &settings = controller.getSettings();
    if (apMode) {
        settings.setWifiSsid(""); // also drops credentials saved by an earlier run; the next normal run re-seeds
        settings.setWifiPassword("");
    } else {
        if (settings.getWifiSsid().isEmpty())
            settings.setWifiSsid("GemilaiMate-Sim");
        if (settings.getWifiPassword().isEmpty())
            settings.setWifiPassword("simulator");
    }

    SdlDriver *drv = SdlDriver::getInstance();
    DefaultUI *ui = controller.getUI();
    const unsigned long start = millis();
    bool shotTaken = false;

    const auto pump = [&] {
        controller.loop();      // connection lifecycle, comms pump, plugins
        controller.loopLogic(); // process + control logic (normally a FreeRTOS task)

        // Shot history sampling normally runs in its own FreeRTOS task (a no-op in
        // the sim), so drive record() here at its native cadence.
        {
            static unsigned long lastShotSample = 0;
            if (millis() - lastShotSample >= SHOT_LOG_SAMPLE_INTERVAL_MS) {
                lastShotSample = millis();
                ShotHistory.record();
            }
        }

        if (ui) {
            ui->loop();
            ui->loopProfiles();
        }
        gm_web_pump(); // service the embedded WebUI HTTP/WS server

        // Delete-all runs on its own task on the device (a no-op in the sim), so run it here
        if (ShotHistory.isDeleteAllInProgress()) {
            ShotHistory.runDeleteAll();
        }

        // Settings persistence normally runs in a deferred save task (a no-op in the
        // sim), so flush dirty settings to NVS periodically. save(true) is a cheap
        // no-op when nothing changed.
        {
            static unsigned long lastSave = 0;
            if (millis() - lastSave >= 2000) {
                lastSave = millis();
                controller.getSettings().save(true);
            }
        }

        // Simulated Bluetooth scale: feed the weight chosen with keys 0/3/4/5/6 into the controller like a
        // real scale would, settling over a few readings.
        {
            static unsigned long lastScale = 0;
            static float scaleWeight = 0.0f;
            if (g_simScaleTarget >= 0.0f && millis() - lastScale >= 100) {
                lastScale = millis();
                const float net = g_simScaleTarget - g_simScaleOffset; // what the scale displays after its last tare
                scaleWeight += (net - scaleWeight) * 0.35f;
                if (fabsf(net - scaleWeight) < 0.05f)
                    scaleWeight = net;
                controller.onVolumetricMeasurement(scaleWeight, VolumetricMeasurementSource::BLUETOOTH);
            }
        }

        // Diagnostics demo, a 30 s cycle: BREW and STEAM press/release, a steam level edge (index 3, which is not a
        // button), then the controller link drops for 6 s and comes back.
        if (diagDemo) {
            static unsigned long cycleStart = millis();
            static int step = 0;
            static const struct {
                unsigned long at;
                int index; // -1: link
                bool on;
            } script[] = {{3000, 0, true},  {3400, 0, false}, {5000, 1, true},   {5700, 1, false},
                          {7000, 3, true},  {7500, 3, false}, {10000, -1, false}, {16000, -1, true}};
            auto *link = controller.getClientController();
            const unsigned long elapsed = millis() - cycleStart;
            if (step < static_cast<int>(sizeof(script) / sizeof(script[0])) && elapsed >= script[step].at) {
                if (script[step].index < 0)
                    link->setLinkAvailable(script[step].on);
                else if (link->isConnected())
                    link->simulateButton(static_cast<uint8_t>(script[step].index), script[step].on);
                ++step;
            }
            if (elapsed >= 30000) {
                cycleStart = millis();
                step = 0;
            }
        }

        drv->pumpAndRender();
        delay(5);
    };
    if (docsScreens)
        return runDocsScreens(controller, *drv, pump, qaDir);
    if (qaDir)
        return runDisplayQa(controller, *drv, pump, qaDir, strcmp(qaLocale, "ru") == 0, verifyQaRestart);

    while (!drv->shouldQuit()) {
        pump();
        if (shotPath && !shotTaken && millis() - start >= shotDelayMs) {
            drv->screenshot(shotPath);
            shotTaken = true;
            break;
        }
    }
    return 0;
}
