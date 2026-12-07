#!/usr/bin/env python3
"""Check or extend gm_ota::verifiedControllers in lib/OTA/src/ReleaseChannel.h.

GaggiMate publishes no BLE protocol with its releases, so the display installs only controller images listed in
ReleaseChannel.h. Each entry pins a version to the protocol in the GaggiMate source of that exact build and to the
SHA-256 of its board-firmware.bin.

    scripts/controller_protocols.py              check every entry against the source and the published image
    scripts/controller_protocols.py --add v1.10.1
    scripts/controller_protocols.py --add nightly  print the entry for a release, to paste into ReleaseChannel.h

Set GH_TOKEN (or GITHUB_TOKEN) to avoid the anonymous GitHub API rate limit.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "lib/OTA/src/ReleaseChannel.h"
UPSTREAM = "https://github.com/jniebuhr/gaggimate.git"
API = "https://api.github.com/repos/jniebuhr/gaggimate/releases/tags/"
DOWNLOAD = "https://github.com/jniebuhr/gaggimate/releases/download/"
PROTOCOL_FILE = "lib/NanoPbComm/src/Protocol.h"
ENTRY = re.compile(r'\{"([^"]+)",\s*(\d+),\s*"([0-9a-f]{64})"\}')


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


def fetch(url: str, api: bool = False) -> bytes:
    headers = {"User-Agent": "GemilaiMate"}
    token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    if api:
        headers["Accept"] = "application/vnd.github+json"
        if token:
            headers["Authorization"] = f"Bearer {token}"
    with urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=60) as response:
        return response.read()


def published_image(version: str) -> str | None:
    """SHA-256 of the published board-firmware.bin of this version; None once a nightly moved on."""
    nightly = "-g" in version
    tag = "nightly" if nightly else f"v{version}"
    if nightly and fetch(f"{DOWNLOAD}nightly/version.txt").decode().strip() != f"v{version}":
        return None
    release = json.loads(fetch(API + tag, api=True))
    for asset in release["assets"]:
        if asset["name"] == "board-firmware.bin" and str(asset.get("digest", "")).startswith("sha256:"):
            return asset["digest"].removeprefix("sha256:")
    sys.exit(f"No board-firmware.bin digest in release {tag}")


def check() -> int:
    entries = ENTRY.findall(HEADER.read_text())
    if not entries:
        sys.exit(f"No verifiedControllers entries in {HEADER}")
    failed = False
    for version, protocol, sha256 in entries:
        actual = protocol_at(commit_of(version))
        image = published_image(version)
        notes = [f"protocol {actual}"]
        if actual != int(protocol):
            failed = True
            notes.append(f"MISMATCH: listed {protocol}")
        if image is None:
            notes.append("nightly moved on, image not re-checked")
        elif image != sha256:
            failed = True
            notes.append(f"IMAGE MISMATCH: published {image}")
        print(f"{version}: {', '.join(notes)}")
    return 1 if failed else 0


def add(release: str) -> int:
    if release == "nightly":
        version = fetch(f"{DOWNLOAD}nightly/version.txt").decode().strip()
    else:
        version = release
    version = version.removeprefix("v")
    protocol = protocol_at(commit_of(version))
    image = published_image(version)
    print(f'    {{"{version}", {protocol}, "{image}"}},')
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--add", metavar="RELEASE", help="print the entry for vX.Y.Z or nightly")
    args = parser.parse_args()
    return add(args.add) if args.add else check()


if __name__ == "__main__":
    sys.exit(main())
