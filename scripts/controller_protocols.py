#!/usr/bin/env python3
"""Check or extend gm_ota::verifiedControllers in lib/OTA/src/ReleaseChannel.h.

GaggiMate publishes no BLE protocol with its releases, so the display installs only controller images listed in
ReleaseChannel.h. Each entry pins a version to the protocol in the GaggiMate source of that exact build and to the
SHA-256 of its board-firmware.bin.

The version and the SHA-256 come from the same downloaded bytes: GaggiMate stores its build version in the image
("\0v1.10.0-11-g459b16fc\0"). The nightly release is replaced asset by asset, so version.txt and the image can
belong to different builds for a while; then --add nightly fails instead of pairing one build's version with the
other's hash.

    scripts/controller_protocols.py              check every entry against the source and the published image
    scripts/controller_protocols.py --add v1.10.1
    scripts/controller_protocols.py --add nightly  print the entry for a release, to paste into ReleaseChannel.h
"""

from __future__ import annotations

import argparse
import hashlib
import re
import subprocess
import sys
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "lib/OTA/src/ReleaseChannel.h"
UPSTREAM = "https://github.com/jniebuhr/gaggimate.git"
DOWNLOAD = "https://github.com/jniebuhr/gaggimate/releases/download/"
PROTOCOL_FILE = "lib/NanoPbComm/src/Protocol.h"
ENTRY = re.compile(r'\{"([^"]+)",\s*(\d+),\s*"([0-9a-f]{64})"\}')
# BUILD_GIT_VERSION as the controller firmware stores it; the ESP-IDF version ("v4.4.7-dirty") does not match.
IMAGE_VERSION = re.compile(rb"\x00v(\d+\.\d+\.\d+(?:-\d+-g[0-9a-f]{7,40})?)\x00")


class ImageMismatch(Exception):
    """The published image is not the build of the version asked for."""


def git(*args: str, check: bool = True) -> subprocess.CompletedProcess:
    return subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True, check=check)


def commit_of(version: str) -> str:
    """The upstream commit of a release version ("1.10.0") or a nightly build ("1.10.0-11-g459b16fc")."""
    match = re.fullmatch(r"\d+\.\d+\.\d+-\d+-g([0-9a-f]{7,40})", version)
    if match:
        sha = match.group(1)
        if git("cat-file", "-e", f"{sha}^{{commit}}", check=False).returncode:
            git("fetch", "--quiet", "--no-tags", UPSTREAM, "master")
        return git("rev-parse", f"{sha}^{{commit}}").stdout.strip()
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        sys.exit(f"Unexpected controller version {version!r}")
    tag = f"v{version}"
    if git("rev-parse", "--verify", "--quiet", f"refs/tags/{tag}", check=False).returncode:
        git("fetch", "--quiet", "--no-tags", UPSTREAM, f"+refs/tags/{tag}:refs/tags/{tag}")
    return git("rev-parse", f"{tag}^{{commit}}").stdout.strip()


def protocol_at(commit: str) -> int:
    source = git("show", f"{commit}:{PROTOCOL_FILE}").stdout
    match = re.search(r"PROTOCOL_VERSION\s*=\s*(\d+)", source)
    if not match:
        sys.exit(f"No PROTOCOL_VERSION in {PROTOCOL_FILE} at {commit}")
    return int(match.group(1))


def fetch(url: str) -> bytes:
    request = urllib.request.Request(url, headers={"User-Agent": "GemilaiMate"})
    with urllib.request.urlopen(request, timeout=60) as response:
        return response.read()


def image_versions(image: bytes) -> set[str]:
    """GaggiMate build versions stored in a controller image: one for a complete image."""
    return {match.decode() for match in IMAGE_VERSION.findall(image)}


def published_image(version: str) -> str:
    """SHA-256 of the published board-firmware.bin, computed over bytes that carry this version.

    Raises ImageMismatch when the image is another build: a nightly that moved on or is being replaced.
    """
    tag = "nightly" if "-g" in version else f"v{version}"
    try:
        image = fetch(f"{DOWNLOAD}{tag}/board-firmware.bin")
    except urllib.error.HTTPError as error:
        if error.code != 404:
            raise
        # GaggiMate deletes and recreates its nightly release on every build, and may leave none behind.
        raise ImageMismatch(f"{tag}/board-firmware.bin is not published") from error
    found = image_versions(image)
    if found != {version}:
        built = ", ".join(sorted(found)) or "no version"
        raise ImageMismatch(f"{tag}/board-firmware.bin is {built}, not {version}")
    return hashlib.sha256(image).hexdigest()


def check() -> int:
    entries = ENTRY.findall(HEADER.read_text())
    if not entries:
        sys.exit(f"No verifiedControllers entries in {HEADER}")
    failed = False
    for version, protocol, sha256 in entries:
        actual = protocol_at(commit_of(version))
        notes = [f"protocol {actual}"]
        if actual != int(protocol):
            failed = True
            notes.append(f"MISMATCH: listed {protocol}")
        try:
            image = published_image(version)
        except ImageMismatch as error:
            if "-g" not in version:
                failed = True
                notes.append(f"IMAGE MISMATCH: {error}")
            else:
                notes.append(f"nightly moved on, image not re-checked ({error})")
        else:
            if image != sha256:
                failed = True
                notes.append(f"IMAGE MISMATCH: published {image}")
        print(f"{version}: {', '.join(notes)}")
    return 1 if failed else 0


def add(release: str) -> int:
    """Print the entry only once version, protocol and SHA-256 are known to describe one image."""
    if release == "nightly":
        version = fetch(f"{DOWNLOAD}nightly/version.txt").decode().strip()
    else:
        version = release
    version = version.removeprefix("v")
    try:
        image = published_image(version)
    except ImageMismatch as error:
        print(f"{release}: version and image disagree, publication incomplete or replaced: {error}", file=sys.stderr)
        return 1
    protocol = protocol_at(commit_of(version))
    print(f'    {{"{version}", {protocol}, "{image}"}},')
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--add", metavar="RELEASE", help="print the entry for vX.Y.Z or nightly")
    args = parser.parse_args()
    return add(args.add) if args.add else check()


if __name__ == "__main__":
    sys.exit(main())
