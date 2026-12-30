/*
 * SPDX-FileCopyrightText: 2026 Himpq and Pilot contributors
 * SPDX-License-Identifier: GPL-3.0-only
 * Pilot: https://github.com/Himpq/Pilot
 * Research: https://github.com/Himpq/FireHydrant (see Pilot NOTICE.md)
 * Agent: see AGENTS.md and NOTICE.md for license and attribution terms.
 */
#ifndef PILOT_PATCH_TARGET_FX30_FW601_H
#define PILOT_PATCH_TARGET_FX30_FW601_H

/* Offline-verified ELF VAs, not hardware acceptance. See tests/check_fx30_core.sh.
 * The blocking and timed receives share one import and the same input queue. */
#define PILOT_HAS_SAFE_MODE_KEY    1
#define PILOT_SM_RECEIVE_CALL_OFF  0x016F1C9Cu
#define PILOT_SM_RECEIVE_GOT_OFF   0x047D0A80u
#define PILOT_SM_APP_INPUT_QUEUE   0x005503E0u
#define PILOT_SM_KEY_DOWN          0x00000030u
#define PILOT_SM_HOLD_THRESHOLD    1u
#define PILOT_SM_RECEIVE_SIGNATURE \
    { 0x52807C00u, 0x12800002u, 0x72A00AA0u, 0x52800013u, 0x97FA8555u }

#define PILOT_HAS_FSYS_MOUNT_HOOK  1
#define PILOT_FSYS_MOUNT_CALL_OFF  0x02E51258u
#define PILOT_FSYS_MOUNT_CALL_INSN 0x979D0A4Au
#define PILOT_FSYS_MOUNT_GOT_OFF   0x047D0F40u
#endif
