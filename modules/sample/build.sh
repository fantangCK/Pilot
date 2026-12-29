#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
MOD="$ROOT/modules/sample"
BUILD_DIR="$ROOT/build"
SYSROOT="${PILOT_SYSROOT:-${PILOT_A6700_SYSROOT:-/home/cameraemu/.cache/a6700-kernel-20230712/a6700-original-boot/pilot-merged-root-test}}"
CC="${AARCH64_CC:-aarch64-linux-gnu-gcc-11}"
PYTHON="${PILOT_PYTHON:-python3}"
MODEL="${PILOT_MODEL:-a6700}"

build_one() (
    local model="$1"
    local out_override="${2:-}"
    local model_macro default_out

    case "$model" in
        a6700)
            model_macro="PILOT_MODEL_A6700"
            default_out="$BUILD_DIR/pilot_sample.so"
            ;;
        fx30)
            model_macro="PILOT_MODEL_FX30"
            default_out="$BUILD_DIR/pilot_sample_fx30.so"
            ;;
        a7c2)
            model_macro="PILOT_MODEL_A7C2"
            default_out="$BUILD_DIR/pilot_sample_a7c2.so"
            ;;
        *)
            echo "unsupported PILOT_MODEL: $model (expected a6700, fx30, a7c2, or all)" >&2
            exit 1
            ;;
    esac

    local out="${out_override:-$default_out}"
    local tmp
    mkdir -p "$(dirname "$out")"
    # Stage on the destination filesystem so only a verified build replaces it.
    tmp="$(mktemp -d "$(dirname "$out")/.pilot-sample.XXXXXX")"
    trap 'rm -f -- "$tmp/pilot_sample.o" "$tmp/module.so"; rmdir -- "$tmp"' EXIT

    "$CC" --sysroot="$SYSROOT" -std=c11 -O2 -march=armv8-a -mno-outline-atomics \
        -fno-stack-protector -fPIC -fvisibility=hidden -Wall -Wextra -Werror \
        -D"$model_macro" \
        -I "$ROOT/patch" -I "$ROOT/sdk" -I "$ROOT/modules/menu_ui" \
        -c "$MOD/pilot_sample.c" -o "$tmp/pilot_sample.o"

    "$CC" --sysroot="$SYSROOT" -shared -nostdlib -Wl,-soname,"$(basename "$out")" \
        -Wl,--no-undefined -Wl,--no-as-needed -Wl,--build-id=none \
        -L"$SYSROOT/lib" -o "$tmp/module.so" "$tmp/pilot_sample.o" \
        -l:libpthread.so.0 -l:libdl.so.2 -l:libc.so.6 -lgcc

    "$PYTHON" "$ROOT/tools/verify_module_release.py" sample "$tmp/module.so" --inspect --model "$model"
    mv -fT -- "$tmp/module.so" "$out"
)

if [ "$MODEL" = "all" ]; then
    build_one a6700
    build_one fx30
    build_one a7c2
else
    build_one "$MODEL" "${1:-}"
fi
