"""Check the actual standalone images on the build host. No serial port needed."""

import os
from pathlib import Path
import shutil
import struct
import subprocess


ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / ".pio/build/compact-standalone"


def require(condition, reason):
    if not condition:
        raise SystemExit(f"Compact Standalone: {reason}")


def check_images():
    boot = (BUILD / "bootloader.bin").read_bytes()
    require(boot[0] == 0xE9 and boot[3] >> 4 == 4, "expected 16 MiB bootloader header")
    table = (BUILD / "partitions.bin").read_bytes()
    entries = {}
    for pos in range(0, len(table), 32):
        magic, kind, subtype, offset, size, name = struct.unpack_from("<HBBII16s", table, pos)
        if magic != 0x50AA:
            break
        entries[name.rstrip(b"\0").decode()] = kind, subtype, offset, size
    expected = {
        "app0": (0, 0x10, 0x10000, 0x640000),
        "app1": (0, 0x11, 0x650000, 0x640000),
        "spiffs": (1, 0x82, 0xC90000, 0x360000),  # LittleFS uses the existing partition label
    }
    for name, layout in expected.items():
        require(entries.get(name) == layout, f"unexpected partition layout for {name}")
    image = (BUILD / "firmware.bin").read_bytes()
    require(len(image) <= entries["app0"][3], "firmware exceeds the application slot")
    web = (ROOT / "src/display/webassets/web_ui.bin").read_bytes()
    require(len(web) >= 1024 and web in image, "embedded WebUI missing or stale")
    print(f"16 MiB layout OK, app {len(image)} bytes including WebUI {len(web)} bytes")


def check_symbols():
    name = "xtensa-esp32s3-elf-objdump"
    core = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))
    tool = core / "packages/toolchain-xtensa-esp32s3/bin" / name
    output = subprocess.check_output(
        [tool if tool.is_file() else shutil.which(name) or name, "-C", "-t", BUILD / "firmware.elf"], text=True
    )
    functions = {}
    for line in output.splitlines():
        fields = line.split(maxsplit=5)
        if len(fields) == 6 and fields[2] == "F":
            functions[fields[5]] = fields[3]
    for symbol in ("GaggiMateController::setup()", "Controller::setup()", "local_session::start(GaggiMateClient&)",
                   "GaggiMateClient::sendPing()",
                   "WebUIPlugin::setup(Controller*, PluginManager*)"):
        require(symbol in functions, f"missing {symbol}")
    excluded = ("BleClientTransport::", "BleServerTransport::", "UartTransport::",
                "HeadlessDriver::", "GitHubOTA::update(")
    for symbol in functions:
        require(not symbol.startswith(excluded), f"unexpected component {symbol}")
    # Revisit this list and inspect the disassembly when changing the SDK or the ISR.
    for symbol in ("PsmDimmer::onCompactInterrupt(void*)", "PsmDimmer::onZeroCross()", "gpio_isr_loop",
                   "gpio_intr_service", "esp_timer_get_time", "xPortEnterCriticalTimeout", "vPortExitCritical"):
        require(functions.get(symbol) == ".iram0.text", f"{symbol} missing or outside IRAM")
    print("Controller, headless WebUI, local link and zero-cross IRAM symbols OK")


if __name__ == "__main__":
    check_images()
    check_symbols()
