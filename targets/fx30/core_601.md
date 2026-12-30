# ILME-FX30 6.01 core: experimental boot hooks

Based on [Pilot](https://github.com/Himpq/Pilot) by Himpq and Pilot contributors,
upstream `a8a3a76`; see [NOTICE](../../NOTICE.md) and [LICENSE](../../LICENSE).
This is a core DSO, not an SD module. No AP/CP patch map changes.

## Offline checks and build

Use GCC 13 AArch64, GNU ld and the camera sysroot. Supply your own original ELF.

```sh
bash patch/tests/check_fx30_core.sh /path/to/stock/appFw.so
PILOT_CC=aarch64-linux-gnu-gcc PILOT_SYSROOT=/path/to/sysroot \
  PILOT_MODEL=fx30 PILOT_FX30_BOOT_HOOKS=1 bash patch/build_pilot_dso.sh
readelf -WhldVs build/pilot_fx30.so
```

Without the opt-in the FX30 build keeps upstream polling, no DOWN hook.
The opt-in enables size optimization and omits build ID and unwind metadata.
Local build: 47,064 bytes, GLIBC_2.17. Size and hash depend on toolchain.
The fuse and cache readers use the C99 scanner even with modern glibc headers.

Stock 6.01: `0x16f1cac` calls `osal_rcv_msg_tmo` via PLT `0x1593200`
(queue `0x5503e0`); `0x2e51258` calls `Fsys_Mount` via PLT `0x1593b80`.
The two slots are outside RELRO. Each install checks the code window and
only swaps the resolved original. A lazy or foreign slot skips that hook;
mount falls back to polling. Do not rely on DOWN as the only recovery route.
No unmount hook or persistent firmware edits are added by this change.

## Hardware status: not tested

Before release compare normal and held DOWN boots (32-byte event, key 0x30,
word 2 == 1), no card, late insertion, both slots, removal/reinsertion,
suspend, WBI and battery cold start. Check boot times, drive changes, fuse,
log trimming, cache hit/invalidation and a failing module followed by a good
one. A failed init is not process crash isolation. Retain an independent
known-good DSO and recovery plan. Use only a validated FX30 deployment
wrapper with WBI clearing; never override an identity mismatch.
