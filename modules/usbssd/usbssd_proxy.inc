/* USB SSD media proxy core (FX30 6.01).
 *
 * Port of the A7M4 usb-ssd-recording media_common_hook logic (see
 * reference/sony-a7m4-custom-firmware/native/usb-ssd-recording/ and
 * mediaproxy-evidence.md for the FX30 field-by-field verification).
 * All structure offsets below are the FX30-verified values, NOT the A7M4
 * ones: suspend/pg_ctl/setpgtype genuinely differ between the two firmwares.
 *
 * License/attribution: derived from Himpq/Pilot research and the A7M4
 * usb-ssd-recording reference design; see pilot/NOTICE.md.
 *
 * The core is split from the installer so host fixtures can exercise the
 * hook logic against synthetic devctrl/rootdevctrl memory images.
 */
#ifndef USBSSD_PROXY_INC
#define USBSSD_PROXY_INC

#include <stdint.h>
#include <stdatomic.h>
#include <string.h>

/* ---- FX30-verified devctrl fields (mediaproxy-evidence.md 搂2/搂8) ---- */
#define USBP_DEV_PATHP        0x70u   /* const char*: device path */
#define USBP_DEV_ROOT         0x80u   /* rootdevctrl backlink */
#define USBP_DEV_FD           0x98u   /* int32 fd */
#define USBP_DEV_INFO         0xa0u   /* media info block, 0xe8 bytes */
#define USBP_DEV_INFO_LEN     0xe8u
#define USBP_DEV_STATE312     312u    /* state word checked by pg_ctl */
#define USBP_DEV_MUTEX        0x188u  /* pthread_mutex_t */
#define USBP_DEV_MAXIO        0x6c4u  /* u32 max_io_bytes */
#define USBP_DEV_ASYNCTAG     0x6c8u  /* async context tag (non-zero = async ok) */
#define USBP_DEV_RELEASE      0x6d8u
#define USBP_DEV_UPDATESTATUS 0x6e8u
#define USBP_DEV_READV        0x6f8u
#define USBP_DEV_WRITEV       0x708u
#define USBP_DEV_FLUSH        0x718u
#define USBP_DEV_PGCTL        0x768u  /* FX30-specific (A7M4: 0x770) */
#define USBP_DEV_PGCTL_PRIV   0x770u  /* driver-private pg_ctl impl */
#define USBP_DEV_SUSPEND      0x778u  /* FX30-specific (A7M4: 0x750) */
#define USBP_DEV_DISCARD      0x798u
#define USBP_DEV_AREADV       0x7b8u
#define USBP_DEV_AWRITEV      0x7c8u
#define USBP_DEV_AFLUSH       0x7d8u
#define USBP_DEV_SETPGTYPE    0x7e8u  /* FX30-specific (A7M4: 0x7f0) */
#define USBP_DEV_UPSTATUS     0x6e8u  /* updatestatus vtable slot */
#define USBP_DEV_DIRSLOT      0x678u
#define USBP_DEV_PGMODE       0x67cu
#define USBP_DEV_SETPGTYPE_PRIV 0x7f0u /* driver-private setpgtype impl
     * (dec 2032); generic open zeroes it and post-open validation
     * (MediaCommon 0x19e74 ldr [x19,#2032]) rejects the device when it
     * stays NULL. dummy_open installs the default impl at VA 0x25d60.
     * NOTE: 0x7f8/dec2040 is a different slot already defaulted by
     * generic open — do not confuse. */

/* ---- FX30-verified rootdevctrl fields (mediaproxy-evidence.md 搂8) ---- */
#define USBP_ROOT_DEVINFO     0x68u   /* -> rdevinfo; rdevinfo+8 = dev_name */
#define USBP_ROOT_DEVPATH     0x78u   /* const char*: current backend path */
#define USBP_ROOT_RMIDX       0x244u  /* u32 rm index cached by mount */
#define USBP_ROOT_UNMOUNT     0x248u
#define USBP_ROOT_SETPOWER    0x270u
#define USBP_ROOT_CHECKEXIST  0x278u

/* Sony libInfraMediaCommon error codes */
#define USBP_OK                 0x00000000u
#define USBP_ERR_INVALID_PARAM  0x80000001u
#define USBP_ERR_IO             0x80000004u
#define USBP_ERR_UNSUPPORTED    0x80000002u
#define USBP_ERR_FLUSH          0x80000005u
#define USBP_ERR_BUSY           0x80000006u
#define USBP_ERR_MEDIA_REMOVED  0x80010002u

/* rm indices: /nondev/rm1->0 rm2->1 rm3->2, physical slot1=idx2, slot2=idx1 */
#define USBP_RMIDX_SLOT1 2u
#define USBP_RMIDX_SLOT2 1u
#define USBP_RMIDX_COUNT 3u

/* Proxy runtime state. Plain memory: same-process design needs no mailbox. */
typedef struct {
    _Atomic uint32_t enable;          /* 0=off: every hook forwards to stock */
    _Atomic uint32_t target_rm_idx;   /* USBP_RMIDX_SLOT1 or SLOT2 */
    _Atomic uint32_t media_online;    /* 1 once /dev/sda is powered+enumerated */
    _Atomic uint32_t mounted[USBP_RMIDX_COUNT];
    _Atomic uint32_t open_cnt[USBP_RMIDX_COUNT];
    _Atomic uint32_t active_open_count;
    _Atomic uint32_t requests, attempts, failures, releases, detaches;
    _Atomic uint32_t pg_calls, pg_errs, pg_cmd_mask, pg_last_rc;
    _Atomic uintptr_t um_caller, rl_caller; /* return addresses for forensics */
    uintptr_t setpgtype_dflt;  /* libMediaCommon base + 0x25d60, set by installer */
    _Atomic uintptr_t rl_f7f8, rl_f768;
    _Atomic uint32_t rl_f134; /* dev+0x134 is a 32-bit field */
    /* v8 video-crash forensics: saved vtable originals + per-op counters */
    void *vt_orig_areadv, *vt_orig_awritev, *vt_orig_aflush;
    void *vt_orig_setpgtype, *vt_orig_suspend, *vt_orig_pgctl, *vt_orig_upstatus;
    _Atomic uint32_t vt_n_areadv, vt_n_awritev, vt_n_aflush;
    _Atomic uint32_t vt_n_setpgtype, vt_n_suspend, vt_n_pgctl, vt_n_upstatus;
    uint32_t async_rc; uintptr_t async_tag;
    _Atomic(uint8_t *) root;
    uint32_t saved_idx;
    void *saved_path, *saved_unmount, *saved_power, *saved_exist;
    _Atomic uint32_t opening; /* reservations before fd acquisition */
    uint64_t block_ino, sectors; /* immutable for the session */
    char     dev_path[32];             /* "/dev/sda" */
    _Atomic uint32_t hw_disconnected; /* skip blocking ops after yank */
    _Atomic uint32_t ssd_writable;    /* fd opened O_RDWR (not EVENT_RO) */
} usbp_state_t;

extern usbp_state_t g_usbp;

static inline int usbp_owns(uint32_t rm_idx)
{
    return (rm_idx == USBP_RMIDX_SLOT1 || rm_idx == USBP_RMIDX_SLOT2) &&
           g_usbp.enable && g_usbp.media_online && !g_usbp.hw_disconnected &&
           rm_idx == g_usbp.target_rm_idx;
}

/* ---- syscall/libc indirection for fixture testing ---- */
typedef struct {
    int  (*open64)(const char *path, int flags, int mode);
    int  (*close)(int fd);
    int  (*fsync)(int fd);
    void *(*memset0)(void *p, size_t n);
} usbp_plat_t;
extern const usbp_plat_t *usbp_plat;

/* defined in usbssd_session.inc (same TU, later include) */
static void ses_log(const char *stage, const char *detail);

/* Resolved stock implementations (dlsym at install time; fixture-injected). */
typedef struct {
    /* default vtable implementations installed straight into slots */
    void *default_release;
    void *default_updatestatus;
    void *default_readv;
    void *default_writev;
    void *default_flush;
    void *default_suspend;
    void *default_pg_ctl;
    void *default_discard;
    void *default_areadv;
    void *default_awritev;
    void *default_aflush;
    void *default_setpgtype;
    /* helper implementations called by the open hook */
    uint32_t (*setup_async)(void *devctrl);
    void     (*cleanup_async)(void *devctrl);
    uint32_t (*getsizero)(void *devctrl, uint64_t *sec_sz, uint64_t *sec_cnt, uint32_t *is_ro);
    void     (*updateinfo_supportasync)(void *devctrl);
    uint32_t (*rm_getrmindex)(const char *name);
    /* original hooked entry points (trampolines) */
    uint32_t (*orig_rm_open)(void *devctrl);
    uint32_t (*orig_rm_mount)(void *rootdevctrl, uint32_t flag);
    uint32_t (*orig_rm_reject)(const char *dev_name, uint8_t flag);
    uint32_t (*orig_drv_reject)(const char *dev_name, uint8_t flag);
} usbp_stock_t;

extern usbp_stock_t usbp_stock;

/* ---- rootdevctrl virtual helpers installed by the mount hook ---- */
uint32_t usbp_unmount(void *rootdevctrl);
uint32_t usbp_setmediapower(void *rootdevctrl, uint32_t on);
uint32_t usbp_checkmediaexist(void *rootdevctrl);

/* ---- hooked entry points ---- */
uint32_t usbp_rm_open_hook(void *devctrl);
uint32_t usbp_rm_mount_hook(void *rootdevctrl, uint32_t flag);
uint32_t usbp_rm_reject_hook(const char *dev_name, uint8_t flag);
uint32_t usbp_drv_reject_hook(const char *dev_name, uint8_t flag);

/* ---- pure helpers (fixture-tested) ---- */

/* Copy the SSD device path into a per-slot buffer. */
static inline void usbp_copy_path(char *dst, const char *src)
{
    size_t i = 0;
    for (; i < 31u && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
}

/* Fill the 0xe8-byte media identity block. Layout/values follow the A7M4
 * reference; rm_idx selects CFexpress Type A (idx2) or SDXC UHS-II V90 (idx1). */
static inline void usbp_fill_media_id(uint8_t *info, uint32_t rm_idx,
                                      uint64_t sec_sz, uint64_t sec_cnt, uint32_t is_ro)
{
    memset(info, 0, USBP_DEV_INFO_LEN);
    *(uint32_t *)(info + 0x00) = 0x60u;
    *(uint32_t *)(info + 0x04) = is_ro ? 0x10001u : 1u;
    *(uint64_t *)(info + 0x10) = sec_sz;
    *(uint64_t *)(info + 0x18) = sec_cnt;
    *(uint64_t *)(info + 0x20) = 0ULL;
    *(uint64_t *)(info + 0x28) =
        ((rm_idx == USBP_RMIDX_SLOT1) ? 0x2000000ULL : 0x400000ULL) / (sec_sz ? sec_sz : 1);
    *(uint64_t *)(info + 0x30) = 1ULL;
    *(uint64_t *)(info + 0x38) = 0ULL;
    *(uint32_t *)(info + 0x40) = 0x400u;
    *(uint32_t *)(info + 0x44) = 0xffu;
    *(uint32_t *)(info + 0x48) = 0x3fu;
    if (rm_idx == USBP_RMIDX_SLOT1) {
        *(uint32_t *)(info + 0x4c) = 0x8701u;   /* CFexpress Type A + VPG */
        *(uint32_t *)(info + 0x50) = 0xf0u;
        *(uint32_t *)(info + 0x94) = 0x09u;
    } else {
        *(uint32_t *)(info + 0x4c) = 0x8202u;   /* SDXC UHS-II V90 */
        *(uint32_t *)(info + 0x50) = 0xf0u;
        *(uint32_t *)(info + 0x94) = 0x07u;
    }
    *(uint32_t *)(info + 0xd0) = 3u;
    *(uint32_t *)(info + 0xe4) = 3u;
}

/* Deterministic non-zero 64-byte Media ID, ported from A7M4
 * usb_cmn_fill_media_id: info+0x54 is copied into drive_info+0xb0 by
 * libInfraFsys.so, and dev+0x680/+0x6c0 carry the same id+len that
 * mcmn_drv_nvme_open publishes. A zeroed ID is the leading suspect for
 * the stock post-open detach observed on FX30 6.01. */
#define USBP_DEV_MEDIAID    0x680u
#define USBP_DEV_MEDIAID_LEN 0x6c0u
static inline void usbp_fill_usbsd_id(uint8_t *dev, uint8_t *info,
                                      uint32_t rm_idx, uint64_t sec_cnt)
{
    uint8_t *id = info + 0x54;
    memset(id, 0, 0x40u);
    id[0]='U'; id[1]='S'; id[2]='B'; id[3]='S';
    id[4]='S'; id[5]='D'; id[6]='0'; id[7]='1';
    id[12]=(uint8_t)(rm_idx&0xffu); id[13]=(uint8_t)((rm_idx>>8)&0xffu);
    for (uint32_t i=0;i<8u;i++) id[16u+i]=(uint8_t)((sec_cnt>>(i*8u))&0xffu);
    static const char vendor[]="Fanxiang";
    static const char model[]="PS1008";
    for (uint32_t i=0;i<sizeof vendor-1u;i++) { id[24u+i]=(uint8_t)vendor[i]; if(!vendor[i])break; }
    for (uint32_t i=0;i<sizeof model-1u;i++) { id[40u+i]=(uint8_t)model[i]; if(!model[i])break; }
    uint8_t *dev_id = dev + USBP_DEV_MEDIAID;
    for (uint32_t i=0;i<0x40u;i++) dev_id[i]=id[i];
    *(uint32_t *)(dev + USBP_DEV_MEDIAID_LEN) = 0x40u;
}

#endif /* USBSSD_PROXY_INC */
