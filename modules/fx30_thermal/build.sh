#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root"
mod=modules/fx30_thermal
[[ ${PILOT_MODEL:-fx30} == fx30 ]] || { echo 'FX30 only' >&2; exit 2; }
flags=(-std=c11 -O2 -Wall -Wextra -Werror -DPILOT_MODEL_FX30 -Ipatch -Isdk -Imodules/menu_ui)
mkdir -p build
tmp=$(mktemp -d build/.fx30-thermal.XXXXXX)
trap 'rm -f -- "$tmp/test" "$tmp/module.so"; rmdir -- "$tmp"' EXIT
if [[ ${1:-} == --test ]]; then
    for test in "$mod"/tests/test_*.c; do
        "${HOST_CC:-cc}" "${flags[@]}" -rdynamic "$test" -ldl -o "$tmp/test"
        "$tmp/test"
    done
    exit 0
fi
sysroot=${PILOT_SYSROOT:-${PILOT_FX30_SYSROOT:?set PILOT_FX30_SYSROOT}}
[[ -d $sysroot/lib ]] || { echo 'Missing target lib directory' >&2; exit 2; }
"${AARCH64_CC:-aarch64-linux-gnu-gcc}" "${flags[@]}" --sysroot="$sysroot" \
    -march=armv8-a -mno-outline-atomics -fno-stack-protector -fPIC -fvisibility=hidden \
    -shared -nostdlib -Wl,--no-undefined,--build-id=none,-soname,pilot_fx30_thermal.so \
    "$mod/pilot_fx30_thermal.c" -L"$sysroot/lib" -l:libdl.so.2 -l:libc.so.6 -lgcc -o "$tmp/module.so"
python3 tools/verify_module_release.py fx30_thermal "$tmp/module.so" --inspect --model fx30
mv -fT -- "$tmp/module.so" build/pilot_fx30_thermal.so
