#!/usr/bin/env bash
# Shared FX30 single-source modules. Keep the per-module build.sh entry points.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
name=${1:-}
flags=(-O2)
libs=()
extra=()
model=PILOT_MODEL_FX30
runtime=${PILOT_A6700_SYSROOT:-}
case "$name" in
  looks)
    case "${PILOT_LOOK_TONE:-0}" in
      0) ;;
      1)
        data=${PILOT_TONE_DIR:-$root/../local/modules/looks/dependencies/tone}
        echo "85765b32d3933b38348a49edc5b495d9d2bb7db23b97637267c62846b87697fb  $data/look-engine-data.h" | sha256sum -c -
        flags+=(-DPILOT_LOOK_TONE -DPILOT_TONE_HEADER="\"$(realpath "$data/look-engine-data.h")\"") ;;
      *) echo 'PILOT_LOOK_TONE must be 0 or 1' >&2; exit 2 ;;
    esac ;;
  rawvideo) ;;
  fan) libs=(-l:libpthread.so.0); flags+=(-Wl,-z,nodelete) ;;
  grid) export PILOT_MODEL=${PILOT_MODEL:-fx30}; exec bash "$root/grid/build.sh" "${@:2}" ;;
  usbssd)
    libs=(-l:libpthread.so.0); flags+=(-Wl,-z,nodelete)
    case ${PILOT_USBSSD_LAN_RO:-0} in
      0) ;;
      1) flags+=(-DPILOT_USBSSD_LAN_RO=1) ;;
      *) echo 'PILOT_USBSSD_LAN_RO must be 0 or 1' >&2; exit 2 ;;
    esac
    case ${PILOT_USBSSD_POWER_LAB:-0} in
      0) flags+=(-DPILOT_USBSSD_POWER_LAB=0) ;;
      1) flags+=(-DPILOT_USBSSD_POWER_LAB=1) ;;
      *) echo 'PILOT_USBSSD_POWER_LAB must be 0 or 1' >&2; exit 2 ;;
    esac
    case ${PILOT_USBSSD_EVENT_RO:-0} in
      0) ;;
      1) [[ ${PILOT_USBSSD_POWER_LAB:-0}:${PILOT_USBSSD_LAN_RO:-0} == 1:1 ]] || {
           echo 'EVENT_RO requires POWER_LAB and LAN_RO' >&2; exit 2; }
         flags+=(-DPILOT_USBSSD_EVENT_RO=1) ;;
      *) echo 'PILOT_USBSSD_EVENT_RO must be 0 or 1' >&2; exit 2 ;;
    esac ;;
  lcdcal) libs=(-l:libm.so.6) ;;
  pilot_canvas)
    extra+=("$root/pilot_canvas/fx30_scopes.c")
    libs=(-l:libpthread.so.0)
    case ${PILOT_LCDCAL_EMBED:-0} in
      0) ;;
      1) flags+=(-DPILOT_LCDCAL_EMBED=1); extra+=("$root/lcdcal/pilot_lcdcal.c"); libs+=(-l:libm.so.6) ;;
      *) echo 'PILOT_LCDCAL_EMBED must be 0 or 1' >&2; exit 2 ;;
    esac ;;
  precapture)
    extra+=("$root/precapture/still_shift.c")
    libs=(-l:libpthread.so.0)
    case ${PILOT_PHOTO_TRACE:-0} in
      0) ;;
      1) flags+=(-DPILOT_PHOTO_TRACE=1 -Wl,-z,nodelete) ;;
      *) echo 'PILOT_PHOTO_TRACE must be 0 or 1' >&2; exit 2 ;;
    esac
    case ${PILOT_PHOTO_EXPOSURE:-0} in
      0) ;;
      1) flags+=(-DPILOT_PHOTO_EXPOSURE=1 -Wl,-z,nodelete) ;;
      *) echo 'PILOT_PHOTO_EXPOSURE must be 0 or 1' >&2; exit 2 ;;
    esac ;;
  menu_layout)
    target=${PILOT_MODEL:-fx30}
    case $target in
      fx30) sys=${PILOT_FX30_SYSROOT:-${PILOT_A6700_SYSROOT:-}} ;;
      a6700) sys=${PILOT_A6700_SYSROOT:-} ;;
      a7c2) sys=${PILOT_A7C2_SYSROOT:-} ;;
      *) echo "Unsupported layout target: $target" >&2; exit 2 ;;
    esac
    model=PILOT_MODEL_${target^^}
    runtime=${PILOT_SYSROOT:-$sys}
    [[ -f $runtime/lib/libc.so.6 && -n $runtime ]] || { echo 'Missing camera sysroot' >&2; exit 2; }
    libs=(-l:libpthread.so.0) ;;
  checks|playback|sigma_ui) libs=(-l:libpthread.so.0) ;;
  burst|cardspeed)
    model=${PILOT_MODEL_MACRO:-PILOT_MODEL_FX30}
    libs=(-l:libpthread.so.0)
    if [[ $name == burst ]]; then
      flags=(-O3 -ffunction-sections -fdata-sections -Wl,--gc-sections)
    fi ;;
  *) echo "Unsupported module: $name" >&2; exit 2 ;;
esac
if [[ $name == lcdcal || ( $name == pilot_canvas && ${PILOT_LCDCAL_EMBED:-0} == 1 ) ]]; then
  [[ ${PILOT_LCDCAL_LIVE_LAB:-0} == 0 ]] || { echo 'FX30 red trial retired' >&2; exit 2; }
fi
base=pilot_${name#pilot_}
default=$root/$name/build/$base.so
if [[ $name == menu_layout && $model != PILOT_MODEL_FX30 ]]; then default=$root/$name/build/${base}_$target.so; fi
out=${2:-$default}
mkdir -p "$(dirname "$out")"
dest=$out
stage=$(mktemp -d "$(dirname "$out")/.pilot-build.XXXXXX")
out="$stage/$base.so"
trap 'rm -f -- "$out"; rmdir -- "$stage"' EXIT
sdk="$root/.."
source="$root/$name/$base.c"
case $name in sigma_ui|pilot_canvas) source="$root/$name/${base}_fx30.c" ;; esac
"${AARCH64_CC:-aarch64-linux-gnu-gcc}" -std=c11 "${flags[@]}" -march=armv8-a -mno-outline-atomics \
  -fno-stack-protector -fPIC -fvisibility=hidden -Wall -Wextra -Werror -D"$model" \
  -I"$sdk/patch" -I"$sdk/sdk" -I"$sdk/modules/menu_ui" -shared -nostdlib \
  -Wl,-soname,$base.so,--no-undefined,--no-as-needed,--build-id=none,-z,max-page-size=0x1000 \
  "$source" "${extra[@]}" -L"${runtime:?}/lib" \
  "${libs[@]}" -l:libdl.so.2 -l:libc.so.6 -lgcc -o "$out"
if [[ $name == burst ]]; then
  "${AARCH64_STRIP:-aarch64-linux-gnu-strip}" --strip-unneeded "$out"
fi
readelf -h "$out" | grep AArch64 >/dev/null
readelf --dyn-syms -W "$out" | grep ' pilot_module_init$' >/dev/null
if [[ $name == precapture ]]; then
  readelf -W --dyn-syms "$out" | grep ' pilot_precapture_shift_attach_v1$' >/dev/null
fi
if readelf -d "$out" | grep '(TEXTREL)' >/dev/null; then
  echo "Text relocation in $out" >&2; exit 1
fi
# Missing camera libraries can silently select the toolchain's newer libc.
# Do not publish an incompatible module, including on single-module builds.
versions=$(readelf -W --version-info "$out" | awk '/Name: GLIBC_/ {print $3}' | sort -u)
if [[ -n $versions && $versions != GLIBC_2.17 ]]; then
  echo "Unsupported GLIBC requirements in $out: $versions (FX30 requires GLIBC_2.17)" >&2
  exit 1
fi
mv -f -- "$out" "$dest"
rmdir -- "$stage"
trap - EXIT
out=$dest
sha256sum "$out"
stat -c '%n %s bytes' "$out"
