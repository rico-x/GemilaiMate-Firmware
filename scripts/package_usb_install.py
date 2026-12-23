#!/usr/bin/env python3
"""Packs a USB install bundle per display build: package_usb_install.py <out dir> <env>=<name> ...

Each <out dir>/<name>-usb.zip holds the bootloader, partition table, boot_app0 and application of `pio run -e <env>`
at the offsets PlatformIO flashes them to, plus flash_args for `esptool.py --chip esp32s3 write_flash @flash_args`.
The parts are written one by one, so NVS (settings) and the file system between them stay as they are; a single
merged image would overwrite NVS at 0x9000.
"""
import os
import sys
import zipfile
from pathlib import Path

README = """GemilaiMate {name}: first install over USB

1. Connect the display by USB. If it is not detected, hold BOOT, press RESET, release BOOT.
2. In this folder run:
   python3 -m esptool --chip esp32s3 write_flash @flash_args
   (or esptool.py ...). The web flasher https://espressif.github.io/esptool-js/ also works: add each file of
   flash_args at its offset.
3. Settings, profiles and history stay. Later updates install from the WebUI: Settings, System & Updates.
"""


STANDALONE_README = """GemilaiMate Compact Standalone (experimental, bench only)
{board} No display or power loads.
For the first USB installation, save the full {flash} MiB flash first. The partition layout differs
from controller and the old filesystem is not migrated. Keep the four images together.
Later updates install from the WebUI in standby: Settings, System & Updates. Controller and display
images are refused there; never write them over USB either. See docs/compact-standalone.md.
"""
STANDALONE_BOARDS = {
    "compact-standalone": ("Compact 0.3.1, ESP32-S3-WROOM-1-N16R8 (16 MB of flash), ID 4.", 16),
    "compact-standalone-8m": ("Pro Lego (Shield, Carrier) with an ESP32-S3 N8R8 module (8 MB of flash), ID 3.\n"
                              "Remove jumper JP1 before connecting USB.", 8),
}


def readme(env, name):
    if env not in STANDALONE_BOARDS:
        return README.format(name=name)
    board, flash = STANDALONE_BOARDS[env]
    return STANDALONE_README.format(board=board, flash=flash)


def flash_parts(env):
    # The layout the Arduino framework flashes (tools/platformio-build.py): bootloader at 0x0 on ESP32-S3, partition
    # table at 0x8000, boot_app0 at 0xe000, the application at the first app partition. `pio project metadata` is
    # not used: on a fresh checkout it empties the build directory it reports.
    build_dir = Path(".pio/build") / env
    table = (build_dir / "partitions.bin").read_bytes()
    app = None
    for i in range(0, len(table), 32):
        entry = table[i:i + 32]
        if entry[:2] != b"\xaa\x50":
            break
        if entry[2] == 0 and app is None:
            app = int.from_bytes(entry[4:8], "little")
    core = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))
    boot_app0 = core / "packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"
    return [(0x0, build_dir / "bootloader.bin"), (0x8000, build_dir / "partitions.bin"), (0xE000, boot_app0),
            (app, build_dir / "firmware.bin")]


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    for spec in sys.argv[2:]:
        env, name = spec.split("=", 1)
        parts = flash_parts(env)
        names = [path.name for _, path in parts]
        if parts[-1][0] is None or len(set(names)) != len(names) or not all(path.is_file() for _, path in parts):
            sys.exit(f"{env}: missing or clashing flash images {parts}")
        bundle = out / f"{name}-usb.zip"
        with zipfile.ZipFile(bundle, "w", zipfile.ZIP_DEFLATED) as archive:
            for _, path in parts:
                archive.write(path, f"{name}/{path.name}")
            texts = {
                "flash_args": "".join(f"{offset:#x} {path.name}\n" for offset, path in parts),
                "README.txt": readme(env, name),
            }
            for file_name, text in texts.items():
                info = zipfile.ZipInfo(f"{name}/{file_name}", date_time=(2026, 1, 1, 0, 0, 0))
                info.external_attr = 0o100644 << 16  # regular file, rw-r--r--
                info.compress_type = zipfile.ZIP_DEFLATED
                archive.writestr(info, text)
        print(bundle, " ".join(f"{offset:#x}:{path.name}" for offset, path in parts))


if __name__ == "__main__":
    main()
