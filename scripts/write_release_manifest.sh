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
# A marked image under another board's name (or the reverse) would be refused on the device after the download
# (lib/OTA/src/DisplayImageTarget.h); stop it here instead. The target descriptor, 32 bytes, sits at 0x120 of the image.
for image in "${images[@]}"; do
  case "$(basename "$image")" in
    gemilaimate-guition-jc3636w518c-firmware.bin) expected="GM-TARGET:guition-jc3636w518c:1" ;;
    gemilaimate-compact-standalone-firmware.bin) expected="GM-TARGET:compact-standalone:1" ;;
    *) expected="" ;;
  esac
  marker="$(dd if="$image" bs=1 skip=$((0x120)) count=32 2> /dev/null | LC_ALL=C tr -d '\000' | LC_ALL=C grep -a '^GM-TARGET:' || true)"
  [[ "$marker" == "$expected" ]] || {
    echo "$image: target descriptor '${marker:-none}', expected '${expected:-none}'" >&2
    exit 1
  }
done
{
  echo "version $version"
  for image in "${images[@]}"; do
    echo "file $(basename "$image") $(wc -c < "$image" | tr -d ' ') $(sha "$image" | cut -d' ' -f1)"
  done
} > "$dir/manifest.txt"
echo "$version" > "$dir/version.txt"
cat "$dir/manifest.txt"
