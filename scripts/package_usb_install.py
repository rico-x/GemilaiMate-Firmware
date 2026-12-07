#!/usr/bin/env python3
"""Packs a USB install bundle per display build: package_usb_install.py <out dir> <env>=<name> ...

Each <out dir>/<name>-usb.zip holds the bootloader, partition table, boot_app0 and application of `pio run -e <env>`
at the offsets PlatformIO flashes them to, plus flash_args for `esptool.py --chip esp32s3 write_flash @flash_args`.
The parts are written one by one, so NVS (settings) and the file system between them stay as they are; a single
merged image would overwrite NVS at 0x9000.
"""
import json
import os
import subprocess
import sys
import zipfile
from pathlib import Path

PIO = os.environ.get("PIO", "pio")
README = """GemilaiMate {name}: first install over USB

1. Connect the display by USB. If it is not detected, hold BOOT, press RESET, release BOOT.
2. In this folder run:
   python3 -m esptool --chip esp32s3 write_flash @flash_args
   (or esptool.py ...). The web flasher https://espressif.github.io/esptool-js/ also works: add each file of
   flash_args at its offset.
3. Settings, profiles and history stay. Later updates install from the WebUI: Settings, System & Updates.
"""


def flash_parts(env):
    raw = subprocess.run([PIO, "project", "metadata", "-e", env, "--json-output"], check=True, capture_output=True,
                         text=True).stdout
    meta = next(iter(json.loads(raw).values()))
    extra = meta["extra"]
    build_dir = Path(meta["prog_path"]).parent
    parts = [(int(image["offset"], 16), Path(image["path"])) for image in extra["flash_images"]]
    parts.append((int(extra["application_offset"], 16), build_dir / "firmware.bin"))
    return sorted(parts)


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    for spec in sys.argv[2:]:
        env, name = spec.split("=", 1)
        parts = flash_parts(env)
        names = [path.name for _, path in parts]
        if len(set(names)) != len(names) or not all(path.is_file() for _, path in parts):
            sys.exit(f"{env}: missing or clashing flash images {parts}")
        bundle = out / f"{name}-usb.zip"
        with zipfile.ZipFile(bundle, "w", zipfile.ZIP_DEFLATED) as archive:
            for _, path in parts:
                archive.write(path, f"{name}/{path.name}")
            texts = {
                "flash_args": "".join(f"{offset:#x} {path.name}\n" for offset, path in parts),
                "README.txt": README.format(name=name),
            }
            for file_name, text in texts.items():
                info = zipfile.ZipInfo(f"{name}/{file_name}", date_time=(2026, 1, 1, 0, 0, 0))
                info.external_attr = 0o100644 << 16  # regular file, rw-r--r--
                info.compress_type = zipfile.ZIP_DEFLATED
                archive.writestr(info, text)
        print(bundle, " ".join(f"{offset:#x}:{path.name}" for offset, path in parts))


if __name__ == "__main__":
    main()
