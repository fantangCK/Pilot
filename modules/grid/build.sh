#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Himpq and Pilot contributors
# SPDX-License-Identifier: GPL-3.0-only
# Pilot: https://github.com/Himpq/Pilot
#
# Build a single model-tagged Grid. A6700 and A7C2 use the upstream menu
# by default; FX30 keeps its G1 profiles and viewport-aware menu.
#
# The module has three translation units:
#   pilot_grid_geom.c  — guide geometry and the RGBA4444 rasteriser (no SDK)
#   pilot_grid.c       — pilot_canvas shared-layer plumbing
#   pilot_grid_main.c  — module entry, MenuUI registration, config
#
# pilot_canvas is never linked: every symbol it provides is resolved with
# dlsym at call time, so the module loads and stays inert even when
# pilot_canvas.so is absent. Only its public header is needed to compile.
#
# Set PILOT_SYSROOT or a model-specific sysroot and AARCH64_CC.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
MOD="$ROOT/modules/grid"
model=${PILOT_MODEL:-a6700}
profiles=${PILOT_GRID_PROFILES:-0}
case $model in
    a6700) sys=${PILOT_A6700_SYSROOT:-/home/cameraemu/.cache/a6700-kernel-20230712/a6700-original-boot/pilot-merged-root-test}; suffix= ;;
    a7c2) sys=${PILOT_A7C2_SYSROOT:-/opt/a7c2-sysroot}; suffix=_a7c2 ;;
    fx30) sys=${PILOT_FX30_SYSROOT:-${PILOT_A6700_SYSROOT:-/opt/fx30-sysroot}}; suffix=_fx30; profiles=1 ;;
    *) echo "Unsupported Grid target: $model" >&2; exit 2 ;;
esac
case $profiles in
    0) entry=pilot_grid_main ;;
    1) entry=pilot_grid_profiles ;;
    *) echo 'PILOT_GRID_PROFILES must be 0 or 1' >&2; exit 2 ;;
esac
SYSROOT=${PILOT_SYSROOT:-$sys}
[[ -f $SYSROOT/lib/libc.so.6 ]] || { echo 'Set PILOT_SYSROOT to the camera runtime root' >&2; exit 2; }
CC=${AARCH64_CC:-aarch64-linux-gnu-gcc}
OUT=${1:-$ROOT/build/pilot_grid$suffix.so}
mkdir -p "$(dirname "$OUT")"
TMP=$(mktemp -d "$(dirname "$OUT")/.pilot-grid.XXXXXX")
trap 'rm -rf "$TMP"' EXIT

COMMON=(-DPILOT_MODEL_${model^^} --sysroot="$SYSROOT" -std=c11 -O2 -march=armv8-a -mno-outline-atomics -fno-stack-protector -fPIC -fvisibility=hidden -Wall -Wextra -Werror)
LINK=(--sysroot="$SYSROOT" -shared -nostdlib -Wl,--no-undefined -Wl,--no-as-needed -Wl,--build-id=none -L"$SYSROOT/lib")
LIBS=(-l:libpthread.so.0 -l:libdl.so.2 -l:libc.so.6 -lgcc)

INCS=(-I "$ROOT/patch" -I "$ROOT/sdk" -I "$ROOT/modules/menu_ui" -I "$ROOT/modules/pilot_canvas" -I "$MOD")

for src in pilot_grid_geom.c pilot_grid.c "$entry.c"; do
    "$CC" "${COMMON[@]}" "${INCS[@]}" -c "$MOD/$src" -o "$TMP/${src%.c}.o"
done

if [[ $model == fx30 ]]; then LINK+=(-Wl,-z,max-page-size=0x1000); fi
"$CC" "${LINK[@]}" -Wl,-soname,pilot_grid.so \
    -o "$TMP/pilot_grid.so" \
    "$TMP/pilot_grid_geom.o" \
    "$TMP/pilot_grid.o" \
    "$TMP/$entry.o" \
    "${LIBS[@]}"

dest=$OUT
OUT=$TMP/pilot_grid.so
ELF_HEADER="$(readelf -h "$OUT")"
ELF_DYNAMIC="$(readelf -d "$OUT")"
ELF_SYMBOLS="$(readelf -sW "$OUT")"
grep -q AArch64 <<<"$ELF_HEADER"
if grep -q '(TEXTREL)' <<<"$ELF_DYNAMIC"; then exit 1; fi
grep -q 'pilot_module_init' <<<"$ELF_SYMBOLS"
verify=(python3 "$ROOT/tools/verify_module_release.py" grid "$OUT" --model "$model")
if [[ -v PILOT_RELEASE_TAG ]]; then
    "${verify[@]}" --release-tag "$PILOT_RELEASE_TAG"
else
    "${verify[@]}" --inspect
fi
mv -fT -- "$OUT" "$dest"
OUT=$dest
sha256sum "$OUT"
stat -c 'size_bytes=%s' "$OUT"
