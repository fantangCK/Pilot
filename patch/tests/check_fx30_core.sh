#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Optional argument: unmodified ILME-FX30 6.01 appFw.so, never a live process.
set -euo pipefail
if [[ $# != 0 ]]; then stock=$(realpath "$1"); fi
cd "$(dirname "$0")/.."
for model in FX30 A7C2 A6700; do
    for opt in 0 1; do
        expected=0
        if [[ $model == A6700 || ($model == FX30 && $opt == 1) ]]; then expected=1; fi
        cc -x c -fsyntax-only -DPILOT_MODEL_$model -DPILOT_FX30_BOOT_HOOKS=$opt - <<EOF
#include "targets/pilot_target.h"
_Static_assert(PILOT_HAS_SAFE_MODE_KEY == $expected, "safe mode gate");
_Static_assert(PILOT_HAS_FSYS_MOUNT_HOOK == $expected, "mount gate");
EOF
    done
done
if [[ $# == 0 ]]; then echo 'Model gates OK; stock ELF not supplied'; exit 0; fi
[[ $(sha256sum "$stock" | cut -d' ' -f1) == 72d9136ff0ace1a10220f3da354fb61b1b8aa61236b62f5a42d5cbe4afb24883 ]]
relocs=$(readelf -Wr "$stock")
for pair in '047d0a80 osal_rcv_msg_tmo' '047d0f40 Fsys_Mount'; do
    read -r addr symbol <<< "$pair"
    grep -Eq "^0*$addr +.*R_AARCH64_JUMP_SLOT +0+ +$symbol " <<< "$relocs"
done
# Both code windows are in the first PT_LOAD (VA == file offset).
cc -x c -o /dev/null -fsyntax-only -DPILOT_MODEL_FX30 -DPILOT_FX30_BOOT_HOOKS=1 - <<EOF
#include "targets/pilot_target.h"
_Static_assert(PILOT_SM_RECEIVE_GOT_OFF == 0x47d0a80 && PILOT_FSYS_MOUNT_GOT_OFF == 0x47d0f40, "slots");
_Static_assert(PILOT_SM_RECEIVE_CALL_OFF == 0x16f1c9c && PILOT_FSYS_MOUNT_CALL_OFF == 0x2e51258, "sites");
EOF
check=$(mktemp)
trap 'rm -f -- "$check"' EXIT
cc -x c -Wall -Werror -o "$check" - <<'EOF'
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "targets/pilot_fx30_fw601.h"
int main(void) {
    const uint32_t input[] = PILOT_SM_RECEIVE_SIGNATURE;
    uint32_t got[5], mount;
    return sizeof(input) != sizeof(got) || fseek(stdin, PILOT_SM_RECEIVE_CALL_OFF, SEEK_SET) ||
        fread(got, sizeof got, 1, stdin) != 1 || memcmp(input, got, sizeof got) ||
        fseek(stdin, PILOT_FSYS_MOUNT_CALL_OFF, SEEK_SET) || fread(&mount, sizeof mount, 1, stdin) != 1 ||
        mount != PILOT_FSYS_MOUNT_CALL_INSN;
}
EOF
"$check" < "$stock"
echo 'Model gates, stock identity, JUMP_SLOTs and instruction windows OK'
