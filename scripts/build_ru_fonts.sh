#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
staging="$(mktemp -d)"
trap 'rm -rf "$staging"' EXIT
cd "$staging"

revision=4662aa00aa3cbe69de11428b65ead922c2ab9683
source_dir="https://raw.githubusercontent.com/google/fonts/$revision/ofl/montserrat"
curl --fail --silent --show-error --location "$source_dir/Montserrat%5Bwght%5D.ttf" --output Montserrat.ttf
curl --fail --silent --show-error --location "$source_dir/OFL.txt" --output OFL.txt
shasum --check <<'HASHES'
0f7b311b2f3279e4eef9b2f968bcdbab6e28f4daeb1f049f4f278a902bcd82f7  Montserrat.ttf
8b7141c03fa4f8d44e6345d5d4931709290f0f67875e452e95ac1fd3a027802e  OFL.txt
HASHES

python3 -m fontTools.varLib.instancer Montserrat.ttf wght=500 --output Montserrat-Medium.ttf
mkdir fonts
for size in 14 16 18 20 24 34; do
    npm exec --yes --package lv_font_conv@1.5.3 -- lv_font_conv \
        --font Montserrat-Medium.ttf --size "$size" --bpp 4 --format lvgl --lv-include lvgl.h \
        --no-compress -r 0x0401 -r 0x0410-0x044F -r 0x0451 -r 0x2026 -r 0x2116 \
        --lv-font-name "gm_ru_font_$size" -o "fonts/gm_ru_font_$size.c"
done
output="$root/src/display/ui/default/i18n/fonts"
for font in fonts/*.c; do
    sed '${/^$/d;}' "$font" > "$output/${font##*/}"
done
sed 's/[[:blank:]]*$//' OFL.txt | awk 1 > "$output/OFL.txt"
