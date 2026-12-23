# Desktop simulator (`display-sim`)

Runs the **real** GaggiMate display firmware (`src/display/`) natively on your
computer, with the BLE link to the controller ESP32 (`lib/NanoPbComm`) **mocked**.
The LVGL UI renders in an SDL window, a fake controller simulates a full brew, and
the embedded WebUI is served on `localhost`. Use it for fast UI iteration,
screenshots, and validation without any hardware. (Linear: GM-107.)

## 1. Prepare your computer

macOS:

```shell
xcode-select --install     # C/C++ toolchain (clang + assembler); skip if already installed
brew install sdl2          # the windowing/graphics backend
# PlatformIO is already what you build the firmware with; the native platform
# auto-installs on the first `pio run -e display-sim`.
```

Linux (Debian/Ubuntu): `sudo apt install build-essential libsdl2-dev`.

If you want the **WebUI**, build its embedded bundle once (needs Node 22 — `nvm use`):

```shell
scripts/build_webui.sh     # generates src/display/webassets/web_ui.bin (git-ignored)
```

The sim `.incbin`s that `web_ui.bin`, so it must exist before building with WebUI.
(`build_webui.sh` is also what the device build uses.)

## 2. Build & run

```shell
pio run -e display-sim                 # build
pio run -e display-sim -t run          # build + launch (also: ./.pio/build/display-sim/program)
```

`GM_SIM_PANEL=360 ./.pio/build/display-sim/program` shows the GUITION JC3636W518C 360x360 panel instead: the 480x480
UI goes through the same 4:3 scaler and touch mapping as that firmware (`src/display/drivers/common/ScaledLvglDisplay`),
mouse coordinates are panel pixels and screenshots are 360x360. That panel also gets the round "180" button on the
standby and welcome screens; `GM_SIM_FLIP=1` (or `0`) starts it turned 180 degrees (or upright).

`-t run` is a custom PlatformIO target (see `scripts/sim_run.py`). In a PlatformIO
IDE (CLion/VSCode) it shows up under the `display-sim` environment as the
**Run Simulator** task, so you can build and launch the sim with one click.

- **Interact** with the mouse (it acts as the touchscreen). Keys `1` and `2` press
  and release the brew and steam inputs of the controller board (hold both for
  the combined third button, hold one for a long press). Key `b` drops the
  controller link and the next press restores it, like a lost BLE connection.
- **Controller board**: `GAGGIMATE_SIM_BOARD="GaggiMate Pro Rev 1.1"` makes the mock
  controller report that board instead of `GaggiMate Sim`, so machine profiles can be
  checked against it. A name containing `Max` also reports a dual boiler.
- **Gear pump add-on**: `GAGGIMATE_SIM_GEARPUMP=1` makes the mock controller report the gear pump
  add-on, so Settings → Machine shows the BLDC pump settings. The sim logs the pump settings it would send.
  `GAGGIMATE_SIM_CONTROLLER_VERSION` sets the controller version it reports (default `sim-3.0`); the minimum pump
  power is editable only for a controller newer than v1.10.0, e.g. `v1.10.0-11-g459b16fc`.
- **Diagnostics demo**: `--diag-demo` repeats a 30 s cycle for Settings → Diagnostics:
  BREW and STEAM press and release, a steam level edge, and a 6 s controller link drop.
- **WebUI**: open <http://localhost:8080/> while it runs (port 80 is remapped to
  8080 so it needs no root). Live status streams over the WebSocket just like on
  the device.
- **Screenshot mode** (renders briefly, writes a BMP, exits — handy for
  validation/CI):

  ```shell
  ./.pio/build/display-sim/program --screenshot shot.bmp 4000   # 4000 = delay ms
  # convert to PNG on macOS: sips -s format png shot.bmp --out shot.png
  ```

- **Documentation screens** (`docs/assets/screens/display-*.png`): heats the mock boiler, pulls a shot with the
  default profile and captures standby, menu, brew, profiles, running and finished shot, steam, water and grind.
  The mock boiler heats in real time, so it takes a few minutes. The shot is saved to `sim_data/` in the current
  folder, like any other sim run; start from an empty folder for a clean history.

  ```shell
  ./.pio/build/display-sim/program --docs-screens shots ru
  ```

- **SD card**: start with `GAGGIMATE_SIM_SD=1` to mount a simulated card backed by `sim_data/sdcard`
  (profile images, history on SD). Without it the sim behaves like a panel without a card.
- **Bluetooth scale**: keys `3` (empty scale), `4` (empty dosing cup, 62.4 g), `5` / `6` (cup with 18.0 g / 20.5 g),
  `t` (tare) and `0` (scale off) drive a simulated scale, so weight-based features and Smart Dose can be tried.
- **AP mode**: `--ap` clears the Wi-Fi credentials, so the display falls back to
  its access point like a fresh device (setup wizard Wi-Fi step). The next run
  without it seeds the sim network again.
- **Late network**: `GM_SIM_WIFI_AFTER=45` lets the home network appear 45 s after the start. The display falls back
  to its access point, then finds the network and closes the access point by itself.
- **State** (settings, profiles, shot history) persists under `sim_data/`
  (git-ignored). Delete it to start fresh.

## 3. How it works

Everything simulator-only lives here in `sim/`; the firmware in `src/` is built
unchanged except for a few small `#ifndef GAGGIMATE_SIM` guards.

| Folder | Role |
|---|---|
| `sim/platform/` | Host shims for the Arduino/ESP32 APIs the firmware uses — Arduino core (vendored `String`/`Print`/`Stream`), FreeRTOS, `FS`/`LittleFS`/`SPIFFS`/`SD_MMC`, `Preferences` (NVS), `WiFi`, and the `esp_*` headers. `xTaskCreate*` is a no-op so the sim drives the firmware's loop methods cooperatively on the main thread. |
| `sim/comms/` | Mock of the `GaggiMateClient` BLE facade + a `MockController` thermal/hydraulic model that reacts to the boiler/pump/relay commands the display sends and emits sensor telemetry (temperature, pressure, flow, scale weight). |
| `sim/driver/` | `SdlDriver` — an SDL2 window wired into LVGL as the display + mouse-as-touch input, plus a screenshot helper. |
| `sim/web/` | Host shim of `ESPAsyncWebServer`/`AsyncWebSocket`/`DNSServer` over a tiny non-blocking HTTP/1.1 + WebSocket server (pumped from the main loop, so handlers never race the firmware). OTA / BLE-scale endpoints are stubbed. |
| `sim/main.cpp` | Entry point: builds the `Controller`, then runs one cooperative loop (controller + UI + web server + SDL) on the main thread. |

The PlatformIO env is `[env:display-sim]` (`platform = native`) in `platformio.ini`.

## Caveats

- **Compiled out** for the desktop: MQTT/HomeAssistant, HomeKit, mDNS, the WiFi
  watchdogs, BLE scales, and firmware OTA. The core machine + brew/steam/grind +
  profiles + settings + WebUI all run.
- The mock controller is a plausible model, not a physical one — temperatures and
  pressures are illustrative, not calibrated.
- macOS only needs the main thread for SDL, which is why the whole sim is a single
  cooperative loop.
