#!/usr/bin/env bash
# Writes manifest.txt and version.txt next to the display images in DIR (default: release).
# manifest.txt names the build and the size and SHA-256 of each image; a display installs an image only when the
# downloaded bytes match it (manifestEntry in lib/OTA/src/ReleaseChannel.h). version.txt serves older displays.
set -euo pipefail
dir="${1:-release}"
# The version the firmware reports (scripts/auto_firmware_version.py); devices compare it with theirs.
version="$(sed -n 's/^#define BUILD_GIT_VERSION "\(.*\)"$/\1/p' src/version.h)"
[[ "$version" =~ ^v[0-9]+\.[0-9]+\.[0-9]+[0-9A-Za-z.+-]*$ ]] || {
  echo "Unexpected version '$version': fetch the gemilaimate-v*/v* tags" >&2
  exit 1
}
if command -v sha256sum > /dev/null; then sha() { sha256sum "$1"; }; else sha() { shasum -a 256 "$1"; }; fi
images=("$dir"/*.bin)
[[ -e "${images[0]}" ]] || { echo "No images in $dir" >&2; exit 1; }
{
  echo "version $version"
  for image in "${images[@]}"; do
    echo "file $(basename "$image") $(wc -c < "$image" | tr -d ' ') $(sha "$image" | cut -d' ' -f1)"
  done
} > "$dir/manifest.txt"
echo "$version" > "$dir/version.txt"
cat "$dir/manifest.txt"
