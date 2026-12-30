#!/usr/bin/env bash
# FX30 6.01, already installed 16-module profile. Build only; never mount media.
set -euo pipefail
cd "$(dirname "$0")/.."
: "${PILOT_SYSROOT:?set PILOT_SYSROOT to the FX30 runtime sysroot}"
export PILOT_MODEL=fx30 PILOT_A6700_SYSROOT="$PILOT_SYSROOT" PILOT_LCDCAL_EMBED=1 PILOT_LCDCAL_LIVE_LAB=0
export AARCH64_CC=aarch64-linux-gnu-gcc
out=$(python3 -B tools/local_paths.py build current sd_update --run)
mkdir "$out/pilot" "$out/lab"
for name in menu_ui pilot_canvas grid monitor sdb sigma_ui; do
    file=pilot_${name#pilot_}.so
    dir=pilot
    if [[ $name == sigma_ui ]]; then dir=lab; fi
    so="$out/$dir/$file"
    bash "modules/$name/build.sh" "$so"
    readelf -h "$so" | grep AArch64 >/dev/null
    readelf -d "$so" | grep -F "Library soname: [$file]" >/dev/null
    if readelf -d "$so" | grep TEXTREL >/dev/null; then exit 1; fi
    for sym in pilot_module_init pilot_module_model_fx30; do
        readelf -W --dyn-syms "$so" | grep -E "GLOBAL +DEFAULT +[0-9]+ +$sym\$" >/dev/null
    done
    [[ $(readelf -V "$so" | grep -oE 'GLIBC_[0-9.]+' | sort -u) == GLIBC_2.17 ]]
done
cd "$out"
for file in pilot/pilot_{menu_ui,canvas,grid,monitor}.so; do grep -aFq 'internal=1@' "$file"; done
grep -aFq 'pilot_fx30_canvas_rects_v1' pilot/pilot_canvas.so
grep -aFq 'pilot_fx30_canvas_monitor_v1' pilot/pilot_monitor.so
grep -aFq 'pilot_grid_view_v1' pilot/pilot_grid.so
grep -aFq 'boot-modules.tsv' pilot/pilot_menu_ui.so
grep -aFq 'System Wi-Fi |' pilot/pilot_sdb.so
sha256sum pilot/*.so lab/*.so > SHA256SUMS
sha256sum -c SHA256SUMS
python3 -B -m zipfile -c fx30_sd_update.zip pilot
printf 'Output: %s\n' "$out"
