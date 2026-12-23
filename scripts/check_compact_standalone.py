"""Check the actual standalone images on the build host. No serial port needed."""

import os
from pathlib import Path
import shutil
import struct
import subprocess


ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / ".pio/build/compact-standalone"
BUILD_8M = ROOT / ".pio/build/compact-standalone-8m"
# Bootloader header flash size (high nibble of byte 3), then the partition layout: type, subtype, offset, size.
# LittleFS uses the existing partition label.
LAYOUTS = {
    BUILD: (16, 4, {"app0": (0, 0x10, 0x10000, 0x640000), "app1": (0, 0x11, 0x650000, 0x640000), "spiffs": (1, 0x82, 0xC90000, 0x360000)}),
    BUILD_8M: (8, 3, {"app0": (0, 0x10, 0x10000, 0x360000), "app1": (0, 0x11, 0x370000, 0x360000), "spiffs": (1, 0x82, 0x6D0000, 0x120000)}),
}
SLOT_8M = LAYOUTS[BUILD_8M][2]["app0"][3]


def require(condition, reason):
    if not condition:
        raise SystemExit(f"Compact Standalone: {reason}")


def check_images(build):
    mebibytes, header, expected = LAYOUTS[build]
    boot = (build / "bootloader.bin").read_bytes()
    require(boot[0] == 0xE9 and boot[3] >> 4 == header, f"expected {mebibytes} MiB bootloader header")
    table = (build / "partitions.bin").read_bytes()
    entries = {}
    for pos in range(0, len(table), 32):
        magic, kind, subtype, offset, size, name = struct.unpack_from("<HBBII16s", table, pos)
        if magic != 0x50AA:
            break
        entries[name.rstrip(b"\0").decode()] = kind, subtype, offset, size
    for name, layout in expected.items():
        require(entries.get(name) == layout, f"unexpected {mebibytes} MiB partition layout for {name}")
    image = (build / "firmware.bin").read_bytes()
    # The network update of both boards is the 16 MiB build's image.
    require(len(image) <= SLOT_8M, f"firmware of {len(image)} bytes does not fit the 8 MiB board's slot of {SLOT_8M}")
    # lib/OTA/src/DisplayImageTarget.h: an image without it would never be installed over the network.
    marker = b"GM-TARGET:compact-standalone:1"
    require(image[0x120:0x140] == marker.ljust(32, b"\0"), "target descriptor missing at 0x120")
    web = (ROOT / "src/display/webassets/web_ui.bin").read_bytes()
    require(len(web) >= 1024 and web in image, "embedded WebUI missing or stale")
    print(f"{mebibytes} MiB layout OK, app {len(image)} bytes including WebUI {len(web)} bytes, "
          f"{(SLOT_8M - len(image)) // 1024} KiB left in the 8 MiB board's slot")


def check_symbols():
    name = "xtensa-esp32s3-elf-objdump"
    core = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))
    tool = core / "packages/toolchain-xtensa-esp32s3/bin" / name
    output = subprocess.check_output(
        [tool if tool.is_file() else shutil.which(name) or name, "-C", "-t", BUILD / "firmware.elf"], text=True
    )
    functions = {}
    weak = set()
    for line in output.splitlines():
        fields = line.split(maxsplit=5)
        if len(fields) == 6 and fields[2] == "F":
            functions[fields[5]] = fields[3]
            if fields[1] == "w":
                weak.add(fields[5])
    for symbol in ("GaggiMateController::setup()", "Controller::setup()", "local_session::start(GaggiMateClient&)",
                   "GaggiMateClient::sendPing()", "GitHubOTA::flashDisplayFirmware(String const&, String const&)",
                   "local_session::beginUpdate()", "verifyRollbackLater", "__wrap_esp_ipc_call_blocking",
                   "WebUIPlugin::setup(Controller*, PluginManager*)"):
        require(symbol in functions, f"missing {symbol}")
    require("verifyRollbackLater" not in weak, "updates would be confirmed before they have run")
    excluded = ("BleClientTransport::", "BleServerTransport::", "UartTransport::", "HeadlessDriver::")
    for symbol in functions:
        require(not symbol.startswith(excluded), f"unexpected component {symbol}")
    # Revisit this list and inspect the disassembly when changing the SDK or the ISR.
    for symbol in ("PsmDimmer::onCompactInterrupt(void*)", "PsmDimmer::onZeroCross()", "gpio_isr_loop",
                   "gpio_intr_service", "esp_timer_get_time", "xPortEnterCriticalTimeout", "vPortExitCritical"):
        require(functions.get(symbol) == ".iram0.text", f"{symbol} missing or outside IRAM")
    print("Controller, headless WebUI, local link, update and zero-cross IRAM symbols OK")


if __name__ == "__main__":
    for build in LAYOUTS:
        check_images(build)
    check_symbols()
