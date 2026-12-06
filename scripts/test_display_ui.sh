#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
screenshots="${1:-$root/.pio/display-screenshots}"
mkdir -p "$screenshots"
screenshots="$(cd "$screenshots" && pwd)"
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT

for locale in en ru; do
    mkdir -p "$scratch/$locale" "$screenshots/$locale"
    (
        cd "$scratch/$locale"
        "$root/.pio/build/display-sim/program" --qa-screens "$screenshots/$locale" "$locale"
        "$root/.pio/build/display-sim/program" --qa-screens "$screenshots/$locale" "$locale" --verify-qa-restart
    )
done
