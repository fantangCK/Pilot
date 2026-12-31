/* USB SSD media proxy hook implementations (see usbssd_proxy.inc).
 * Ported from the A7M4 usb_cmn_rm_* hooks with v1 simplification:
 * vtable slots keep the stock default implementations (passthrough IO);
 * the AIO/zero-copy engine is a later performance milestone. */
#ifndef USBSSD_PROXY_IMPL_INC
#define USBSSD_PROXY_IMPL_INC

#ifndef USBP_O_RDWR
#define USBP_O_RDWR    0x00002
#define USBP_O_DIRECT  0x10000
#define USBP_O_CLOEXEC 0x80000
#endif

usbp_state_t g_usbp = { .dev_path = "/dev/sda" };
usbp_stock_t usbp_stock;

/* Session history, not an Fsys receipt. No logging or I/O on stock threads. */
static void usbp_reset_stats(void)
{
    g_usbp.requests=0;
    g_usbp.attempts=0;
    g_usbp.failures=0;
    g_usbp.releases=0;
    g_usbp.detaches=0;
}

static const char *usbp_label(void)
{
    if (g_usbp.active_open_count) return "Proxy: open";
    if (g_usbp.failures) return "Proxy: open failed";
    if (g_usbp.root) return g_usbp.releases ? "Proxy: released" : "Proxy: root only";
    if (g_usbp.detaches) return "Proxy: detached";
    if (g_usbp.attempts) return "Proxy: attempted";
    return g_usbp.requests ? "Proxy: requested" : "Proxy: no request";
}

/* mount-time virtual methods on the rootdevctrl: the media behind this slot
 * is a daemon-powered SSD, so the physical-slot operations become no-ops that
 * report presence/success without touching hardware. */
uint32_t usbp_unmount(void *rootdevctrl)
{
    uint8_t *root=rootdevctrl;
    __atomic_store_n(&g_usbp.um_caller,(uintptr_t)__builtin_return_address(0),__ATOMIC_RELAXED);
    if (!root || root!=g_usbp.root || g_usbp.active_open_count || g_usbp.opening)
        return USBP_ERR_IO;
    uint32_t idx=*(uint32_t *)(root+USBP_ROOT_RMIDX);
    if (idx!=g_usbp.target_rm_idx || idx>=USBP_RMIDX_COUNT ||
        *(void **)(root+USBP_ROOT_DEVPATH)!=g_usbp.dev_path ||
        *(void **)(root+USBP_ROOT_UNMOUNT)!=(void *)usbp_unmount ||
        *(void **)(root+USBP_ROOT_SETPOWER)!=(void *)usbp_setmediapower ||
        *(void **)(root+USBP_ROOT_CHECKEXIST)!=(void *)usbp_checkmediaexist)
        return USBP_ERR_IO;
    *(void **)(root+USBP_ROOT_DEVPATH)=g_usbp.saved_path;
    *(void **)(root+USBP_ROOT_SETPOWER)=g_usbp.saved_power;
    *(void **)(root+USBP_ROOT_CHECKEXIST)=g_usbp.saved_exist;
    *(void **)(root+USBP_ROOT_UNMOUNT)=g_usbp.saved_unmount;
    *(uint32_t *)(root+USBP_ROOT_RMIDX)=g_usbp.saved_idx;
    g_usbp.mounted[idx]=0;
    ++g_usbp.detaches;
    g_usbp.root=NULL;
    return USBP_OK;
}

uint32_t usbp_setmediapower(void *rootdevctrl, uint32_t on)
{
    (void)rootdevctrl; (void)on;
    return USBP_OK; /* power is owned by the power session, not the slot */
}

uint32_t usbp_checkmediaexist(void *rootdevctrl)
{
    (void)rootdevctrl;
    if (!g_usbp.enable || !g_usbp.media_online || g_usbp.hw_disconnected)
        return USBP_ERR_MEDIA_REMOVED;
    return USBP_OK;
}

static uint32_t usbp_mount_reserved(void *rootdevctrl, uint32_t flag)
{
    if (rootdevctrl) {
        uint8_t *root = (uint8_t *)rootdevctrl;
        uint8_t *rdevinfo = *(uint8_t **)(root + USBP_ROOT_DEVINFO);
        if (rdevinfo) {
            const char *dev_name = *(const char **)(rdevinfo + 0x08);
            if (dev_name) {
                uint32_t rm_idx = usbp_stock.rm_getrmindex(dev_name);
                if (rm_idx <= 2u && usbp_owns(rm_idx)) {
                    ++g_usbp.requests;
                    uint8_t *expected=NULL;
                    if (!atomic_compare_exchange_strong(&g_usbp.root,&expected,root))
                        return expected==root && g_usbp.mounted[rm_idx] ? USBP_OK : USBP_ERR_IO;
                    g_usbp.saved_idx=*(uint32_t *)(root+USBP_ROOT_RMIDX);
                    g_usbp.saved_path=*(void **)(root+USBP_ROOT_DEVPATH);
                    g_usbp.saved_unmount=*(void **)(root+USBP_ROOT_UNMOUNT);
                    g_usbp.saved_power=*(void **)(root+USBP_ROOT_SETPOWER);
                    g_usbp.saved_exist=*(void **)(root+USBP_ROOT_CHECKEXIST);
                    char *dst = (char *)g_usbp.dev_path; /* shared: single target slot */
                    *(uint32_t *)(root + USBP_ROOT_RMIDX) = rm_idx;
                    *(const char **)(root + USBP_ROOT_DEVPATH) = dst;
                    *(void **)(root + USBP_ROOT_UNMOUNT) = (void *)&usbp_unmount;
                    *(void **)(root + USBP_ROOT_SETPOWER) = (void *)&usbp_setmediapower;
                    *(void **)(root + USBP_ROOT_CHECKEXIST) = (void *)&usbp_checkmediaexist;
                    g_usbp.mounted[rm_idx] = 1u;
                    return USBP_OK;
                }
            }
        }
    }
    return usbp_stock.orig_rm_mount(rootdevctrl, flag);
}

uint32_t usbp_rm_mount_hook(void *rootdevctrl, uint32_t flag)
{
    ++g_usbp.opening;
    uint32_t rc=usbp_mount_reserved(rootdevctrl,flag);
    --g_usbp.opening;
    return rc;
}

/* FX30 6.01: generic open installs default_release (197dc); the final
 * close dispatches release(dev) at 1937c. Count block handles, not clips. */
/* Driver-private pg_ctl impl at dev+0x770. mcmn_drv_default_pg_ctl
 * (FX30 0x23dcc) translates public cmd 0..10 into private cmds and
 * blr's this slot. FX30 private cmd space (AIO impl jump table
 * @0x4d310, targets 0x2582c..0x25c24):
 *   0 AllocWriteRange (validates power-of-2 size) -> BUSY: no stream
 *     tables on FX30; fail cleanly rather than fake an LBA range.
 *   1/2 write-range update/query helpers.
 *   3/4 PG enter/exit markers (set sub-struct +56 flag).
 *   5 state query. 6 Resume/stream-table query: stock zeroes ~0x320B
 *     of arg and fills stream entries; we have none -> zeroed arg is
 *     the correct "no pending streams" answer.
 *   7..10 misc queries.
 * Returning OK everywhere else is safe: the public layer owns the
 * dev+0x5b8 PG bookkeeping; our fd takes whatever pwrite offset the
 * async write path supplies. */
static uint32_t usbp_pg_ctl_inner(void *devctrl, uint32_t cmd, void *arg)
{
    if (!devctrl || cmd > 10u) return USBP_ERR_INVALID_PARAM;
    if (cmd == 0u) return USBP_ERR_BUSY;    /* AllocWriteRange: gap */
    if (cmd == 6u && arg) { memset(arg, 0, 0x320); return USBP_OK; }
    return USBP_OK;
}

static uint32_t usbp_pg_ctl_impl(void *devctrl, uint32_t cmd, void *arg)
{
    uint32_t rc = usbp_pg_ctl_inner(devctrl, cmd, arg);
    __atomic_add_fetch(&g_usbp.pg_calls,1u,__ATOMIC_RELAXED);
    if (cmd<=10u) __atomic_or_fetch(&g_usbp.pg_cmd_mask,1u<<cmd,__ATOMIC_RELAXED);
    __atomic_store_n(&g_usbp.pg_last_rc,rc,__ATOMIC_RELAXED);
    if (rc) __atomic_add_fetch(&g_usbp.pg_errs,1u,__ATOMIC_RELAXED);
    char b[96];
    snprintf(b,sizeof b,"pgc cmd=%u rc=%u",cmd,rc);
    ses_log("proxy",b);
    return rc;
}

static uint32_t usbp_release(void *devctrl)
{
    uint8_t *dev = devctrl;
    __atomic_store_n(&g_usbp.rl_caller,(uintptr_t)__builtin_return_address(0),__ATOMIC_RELAXED);
    if (dev) {
        __atomic_store_n(&g_usbp.rl_f7f8,*(uintptr_t *)(dev+0x7f0),__ATOMIC_RELAXED);
        __atomic_store_n(&g_usbp.rl_f768,*(uintptr_t *)(dev+0x768),__ATOMIC_RELAXED);
        __atomic_store_n(&g_usbp.rl_f134,*(uint32_t *)(dev+0x134),__ATOMIC_RELAXED);
    }
    if (!dev) return USBP_ERR_IO;
    uint8_t *root = *(uint8_t **)(dev + USBP_DEV_ROOT);
    if (!root) return USBP_ERR_IO;
    uint32_t idx = *(uint32_t *)(root + USBP_ROOT_RMIDX);
    void **slot = (void **)(dev + USBP_DEV_RELEASE);
    if (idx >= USBP_RMIDX_COUNT || !g_usbp.open_cnt[idx] || *slot != (void *)usbp_release)
        return USBP_ERR_IO;
    uint32_t (*release)(void *) = usbp_stock.default_release;
    uint32_t rc = release(dev);
    if (rc || *(int32_t *)(dev + USBP_DEV_FD) != -1) return rc ? rc : USBP_ERR_IO;
    *slot = usbp_stock.default_release;
    __atomic_store_n(&g_usbp.ssd_writable,0u,__ATOMIC_RELEASE);
    --g_usbp.open_cnt[idx];
    ++g_usbp.releases;
    --g_usbp.active_open_count;
    return USBP_OK;
}

/* v8 video-crash forensics: wrap the public vtable ops the stock video
 * path issues. An entry log line means the last log.txt record before a
 * reboot names the op that was in flight. Rare ops log every call; hot
 * ops log the first few then every 1024th. */
typedef uint32_t (*usbp_vt6)(void *, uint64_t, uint64_t, uint64_t,
                             uint64_t, uint64_t);
static void usbp_vt_note(const char *name, uint32_t n, uint64_t a1, uint64_t a2)
{
    char b[128];
    snprintf(b, sizeof b, "vt %s n=%u a1=%#lx a2=%#lx", name, n,
             (unsigned long)a1, (unsigned long)a2);
    ses_log("proxy", b);
}
static uint32_t usbp_vt_call(void *dev, uint64_t a1, uint64_t a2, uint64_t a3,
                             uint64_t a4, uint64_t a5, usbp_vt6 orig,
                             const char *name, _Atomic uint32_t *cnt, int every)
{
    uint32_t n = __atomic_add_fetch(cnt, 1u, __ATOMIC_RELAXED);
    if (every || n <= 6u || !(n & 0x3ffu))
        usbp_vt_note(name, n, a1, a2);
    return orig(dev, a1, a2, a3, a4, a5);
}
#define USBP_VT_WRAP(fn, ORIG, CNT, EVERY)                              \
static uint32_t fn(void *d, uint64_t a1, uint64_t a2, uint64_t a3,      \
                   uint64_t a4, uint64_t a5)                            \
{                                                                       \
    return usbp_vt_call(d, a1, a2, a3, a4, a5,                         \
                        (usbp_vt6)g_usbp.ORIG, #fn, &g_usbp.CNT, EVERY); \
}
USBP_VT_WRAP(usbp_vt_areadv,    vt_orig_areadv,    vt_n_areadv,    0)
USBP_VT_WRAP(usbp_vt_awritev,   vt_orig_awritev,   vt_n_awritev,   0)
USBP_VT_WRAP(usbp_vt_aflush,    vt_orig_aflush,    vt_n_aflush,    1)
USBP_VT_WRAP(usbp_vt_suspend,   vt_orig_suspend,   vt_n_suspend,   1)
USBP_VT_WRAP(usbp_vt_pgctl,     vt_orig_pgctl,     vt_n_pgctl,     1)
USBP_VT_WRAP(usbp_vt_upstatus,  vt_orig_upstatus,  vt_n_upstatus,  0)

/* setpgtype needs a dedicated wrapper: the stock default impl switches
 * the device into AIO mode by rewriting dev+0x770 to the AIO pg_ctl
 * impl (0x25804), which unconditionally dereferences dev+0x800 — the
 * 296-byte driver-private struct only real rm_open installs. Ours is
 * NULL -> instant SIGSEGV on the next pg_ctl (observed: reboot right
 * after public cmd6). Re-arm our impl after every setpgtype call so
 * private cmds keep landing in usbp_pg_ctl_impl. */
static uint32_t usbp_vt_setpgtype(void *d, uint64_t a1, uint64_t a2,
                                  uint64_t a3, uint64_t a4, uint64_t a5)
{
    uint32_t n = __atomic_add_fetch(&g_usbp.vt_n_setpgtype,1u,__ATOMIC_RELAXED);
    usbp_vt_note("usbp_vt_setpgtype", n, a1, a2);
    uint32_t rc = ((usbp_vt6)g_usbp.vt_orig_setpgtype)(d,a1,a2,a3,a4,a5);
    if (d) *(void **)((uint8_t *)d + USBP_DEV_PGCTL_PRIV) = (void *)usbp_pg_ctl_impl;
    return rc;
}

/* Install wrappers once per devctrl; if the slot already holds our
 * wrapper (re-open after release) keep the saved original. */
static void usbp_vt_wrap_slot(void **slot, void *ours, void **orig_save)
{
    if (*slot == ours) return;
    *orig_save = *slot;
    *slot = ours;
}
static void usbp_vt_install(uint8_t *dev)
{
    usbp_vt_wrap_slot((void **)(dev + USBP_DEV_AREADV),    (void *)usbp_vt_areadv,    &g_usbp.vt_orig_areadv);
    usbp_vt_wrap_slot((void **)(dev + USBP_DEV_AWRITEV),   (void *)usbp_vt_awritev,   &g_usbp.vt_orig_awritev);
    usbp_vt_wrap_slot((void **)(dev + USBP_DEV_AFLUSH),    (void *)usbp_vt_aflush,    &g_usbp.vt_orig_aflush);
    usbp_vt_wrap_slot((void **)(dev + USBP_DEV_SETPGTYPE), (void *)usbp_vt_setpgtype, &g_usbp.vt_orig_setpgtype);
    usbp_vt_wrap_slot((void **)(dev + USBP_DEV_SUSPEND),   (void *)usbp_vt_suspend,   &g_usbp.vt_orig_suspend);
    usbp_vt_wrap_slot((void **)(dev + USBP_DEV_PGCTL),     (void *)usbp_vt_pgctl,     &g_usbp.vt_orig_pgctl);
    usbp_vt_wrap_slot((void **)(dev + USBP_DEV_UPSTATUS),  (void *)usbp_vt_upstatus,  &g_usbp.vt_orig_upstatus);
}

static uint32_t usbp_open_reserved(void *devctrl,int *target)
{
    if (!devctrl) return usbp_stock.orig_rm_open(devctrl);
    uint8_t *dev = (uint8_t *)devctrl;
    uint8_t *root = *(uint8_t **)(dev + USBP_DEV_ROOT);
    if (!root) return usbp_stock.orig_rm_open(devctrl);
    uint32_t rm_idx = *(uint32_t *)(root + USBP_ROOT_RMIDX);
    if (rm_idx > 2u) return usbp_stock.orig_rm_open(devctrl);

    int owned = usbp_owns(rm_idx);
    if (!owned && root==g_usbp.root) return USBP_ERR_MEDIA_REMOVED;
    if (!g_usbp.mounted[rm_idx] && !owned)
        return usbp_stock.orig_rm_open(devctrl);
    if (!owned) {
        /* slot was proxy-mounted but ownership meanwhile lost: refuse */
        g_usbp.mounted[rm_idx] = 0u;
        return USBP_ERR_MEDIA_REMOVED;
    }

    *target=1;
    ++g_usbp.attempts;
    /* Only the path published by our mount may reach a writable open. */
    const char *path = *(const char **)(root + USBP_ROOT_DEVPATH);
    if (path != g_usbp.dev_path || strcmp(path, "/dev/sda") ||
        !usbp_stock.default_release || *(void **)(dev + USBP_DEV_RELEASE) != usbp_stock.default_release)
        return USBP_ERR_IO;
    *(const char **)(dev + USBP_DEV_PATHP) = path;

    int flags=USBP_O_DIRECT | USBP_O_CLOEXEC | USBP_O_RDWR;
#if PILOT_USBSSD_EVENT_RO
    if (root!=g_usbp.root || !g_usbp.mounted[rm_idx]) return USBP_ERR_IO;
#endif
    int fd = usbp_plat->open64(path, flags, 0);
    if (fd < 0) return USBP_ERR_IO;
    *(int32_t *)(dev + USBP_DEV_FD) = fd;

    g_usbp.async_rc = usbp_stock.setup_async(devctrl);
    if (g_usbp.async_rc != 0u)
        *(void **)(dev + USBP_DEV_ASYNCTAG) = (void *)0;
    g_usbp.async_tag = (uintptr_t)*(void **)(dev + USBP_DEV_ASYNCTAG);

    uint64_t sec_sz = 0u, sec_cnt = 0u;
    uint32_t is_ro = 0u;
    uint32_t sz_rc = usbp_stock.getsizero(devctrl, &sec_sz, &sec_cnt, &is_ro);
    if (sz_rc != 0u || sec_sz != 512u || !sec_cnt || is_ro ||
        sec_cnt != g_usbp.sectors || !usbp_owns(rm_idx)) {
        if (*(void **)(dev + USBP_DEV_ASYNCTAG) != (void *)0)
            usbp_stock.cleanup_async(devctrl);
        (void)usbp_plat->close(fd);
        *(int32_t *)(dev + USBP_DEV_FD) = -1;
        return sz_rc ? sz_rc : USBP_ERR_IO;
    }

    usbp_fill_media_id(dev + USBP_DEV_INFO, rm_idx, sec_sz, sec_cnt, is_ro);
    usbp_fill_usbsd_id(dev, dev + USBP_DEV_INFO, rm_idx, sec_cnt);
    usbp_stock.updateinfo_supportasync(devctrl);
    *(uint32_t *)(dev + USBP_DEV_DIRSLOT) = 8u; /* dirEntry idle, per A7M4 */
    *(uint32_t *)(dev + USBP_DEV_PGMODE) = 0u;
    /* Post-open validation at MediaCommon 0x19e74 requires dev+0x7f0
     * (driver-private setpgtype impl, dec 2032) non-NULL; generic open
     * zeroed it and stock rm_open would have installed the slot
     * driver's impl. Use the same default impl dummy_open installs. */
    *(void **)(dev + USBP_DEV_SETPGTYPE_PRIV) = (void *)g_usbp.setpgtype_dflt;

    /* vtable: keep whatever the generic open pre-installed (stock default
     * implementations) for the IO path; passthrough in v1. Only the slots
     * whose FX30 offsets are verified and that need proxy behavior are
     * touched here in later milestones. */
    *(uint32_t *)(dev + USBP_DEV_MAXIO) = 0x1000000u; /* 16 MiB unsplit cap */
    /* Leave driver-private pg_ctl and unverified A7M4 fields untouched. */

    /* driver-private pg_ctl slot: stock default_pg_ctl dispatches into
     * dev+0x770; rm_open would have installed the card driver's impl but
     * we skip it for owned slots, so NULL would fail every PG command
     * including the GetPGState queries that gate the record UI. */
    *(void **)(dev + USBP_DEV_PGCTL_PRIV) = (void *)usbp_pg_ctl_impl;
    usbp_vt_install(dev);
    __atomic_store_n(&g_usbp.ssd_writable,1u,__ATOMIC_RELEASE);
    g_usbp.mounted[rm_idx] = 1u;
    *(void **)(dev + USBP_DEV_RELEASE) = (void *)usbp_release;
    ++g_usbp.open_cnt[rm_idx];
    ++g_usbp.active_open_count;
    return USBP_OK;
}

uint32_t usbp_rm_open_hook(void *devctrl)
{
    ++g_usbp.opening;
    int target=0;
    uint32_t rc = usbp_open_reserved(devctrl,&target);
    if (target && rc) ++g_usbp.failures;
    --g_usbp.opening;
    return rc;
}

uint32_t usbp_rm_reject_hook(const char *dev_name, uint8_t flag)
{
    /* Hot-unplug: the session worker sets hw_disconnected before posting
     * the OUT event, so a reject arriving now is the legitimate removal
     * path — swallowing it would leave the slot claimed forever. */
    if (g_usbp.hw_disconnected)
        return usbp_stock.orig_rm_reject(dev_name, flag);
    if (dev_name) {
        uint32_t rm_idx = usbp_stock.rm_getrmindex(dev_name);
        if (rm_idx <= 2u) {
            /* Only swallow reject when the SSD actually owns the slot; a
             * physical card being ejected must still reach stock handling. */
            if (g_usbp.mounted[rm_idx] ||
                g_usbp.open_cnt[rm_idx] > 0u) {
                if (!g_usbp.root) g_usbp.mounted[rm_idx] = 0u;
                return USBP_OK;
            }
        }
    }
    return usbp_stock.orig_rm_reject(dev_name, flag);
}

/* mcmn_drv_reject is the public reject entry used by
 * InfraMediaDetectThreadRM::Update — distinct from mcmn_drv_rm_reject.
 * Same ownership rule: swallow only while the SSD owns the slot. */
uint32_t usbp_drv_reject_hook(const char *dev_name, uint8_t flag)
{
    if (g_usbp.hw_disconnected)
        return usbp_stock.orig_drv_reject(dev_name, flag);
    if (dev_name) {
        uint32_t rm_idx = usbp_stock.rm_getrmindex(dev_name);
        if (rm_idx <= 2u &&
            (g_usbp.mounted[rm_idx] || g_usbp.open_cnt[rm_idx] > 0u)) {
            if (!g_usbp.root) g_usbp.mounted[rm_idx] = 0u;
            return USBP_OK;
        }
    }
    return usbp_stock.orig_drv_reject(dev_name, flag);
}

#endif /* USBSSD_PROXY_IMPL_INC */
