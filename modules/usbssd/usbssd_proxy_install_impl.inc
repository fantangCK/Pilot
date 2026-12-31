/* Installer implementation — see usbssd_proxy_install.inc for the design. */
#ifndef USBSSD_PROXY_INSTALL_IMPL_INC
#define USBSSD_PROXY_INSTALL_IMPL_INC

usbp_install_t g_usbp_install;

static void usbp_refuse(const char *reason)
{
    size_t i = 0;
    for (; i < sizeof(g_usbp_install.refuse_reason) - 1 && reason[i]; i++)
        g_usbp_install.refuse_reason[i] = reason[i];
    g_usbp_install.refuse_reason[i] = 0;
    g_usbp_install.state = USBP_INST_REFUSED;
}

/* dlsym resolution of every stock entry the proxy needs. */
static int usbp_resolve(void)
{
    void *h = usbp_inst_plat->dlopen_noload("libInfraMediaCommon.so");
    if (!h) { usbp_refuse("libInfraMediaCommon not loaded"); return 0; }
    struct { const char *sym; void **slot; } need[] = {
        { "mcmn_drv_default_release",            &usbp_stock.default_release },
        { "mcmn_drv_default_updatestatus",       &usbp_stock.default_updatestatus },
        { "mcmn_drv_default_readv",              &usbp_stock.default_readv },
        { "mcmn_drv_default_writev",             &usbp_stock.default_writev },
        { "mcmn_drv_default_flush",              &usbp_stock.default_flush },
        { "mcmn_drv_default_suspend",            &usbp_stock.default_suspend },
        { "mcmn_drv_default_pg_ctl",             &usbp_stock.default_pg_ctl },
        { "mcmn_drv_default_discard_impl",       &usbp_stock.default_discard },
        { "mcmn_drv_default_areadv",             &usbp_stock.default_areadv },
        { "mcmn_drv_default_awritev",            &usbp_stock.default_awritev },
        { "mcmn_drv_default_aflush",             &usbp_stock.default_aflush },
        { "mcmn_drv_default_setpgtype",          &usbp_stock.default_setpgtype },
        { "mcmn_drv_rm_getrmindex",              (void **)&usbp_stock.rm_getrmindex },
        { "mcmn_drv_default_setup_async",        (void **)&usbp_stock.setup_async },
        { "mcmn_drv_default_cleanup_async",      (void **)&usbp_stock.cleanup_async },
        { "mcmn_drv_default_getsizero",          (void **)&usbp_stock.getsizero },
        { "mcmn_drv_default_updateinfo_supportasync", (void **)&usbp_stock.updateinfo_supportasync },
    };
    for (size_t i = 0; i < sizeof(need) / sizeof(need[0]); i++) {
        *need[i].slot = usbp_inst_plat->dlsym(h, need[i].sym);
        if (!*need[i].slot) { usbp_refuse("dlsym missing"); return 0; }
    }
    return 1;
}

/* Verify the three rm table entries still look exactly as the static
 * analysis established: name pointers and open pointers. */
static int usbp_verify_table(void)
{
    static const struct { uint32_t ent; uintptr_t name_va; } rm[3] = {
        { USBPVA_ENT_RM1, USBPVA_NAME_RM1 },
        { USBPVA_ENT_RM2, USBPVA_NAME_RM2 },
        { USBPVA_ENT_RM3, USBPVA_NAME_RM3 },
    };
    uintptr_t base = g_usbp_install.base;
    uintptr_t expect_open = base + USBPVA_RM_OPEN;
    for (int i = 0; i < 3; i++) {
        uintptr_t ent = base + USBPVA_TABLE + rm[i].ent * USBPVA_ENT_STRIDE;
        if (*(uintptr_t *)ent != base + rm[i].name_va) { usbp_refuse("rm name ptr mismatch"); return 0; }
        const char *nm = *(const char **)ent;
        if (!nm) { usbp_refuse("rm name null"); return 0; }
        char want[12];
        want[0]='/'; want[1]='n'; want[2]='o'; want[3]='n'; want[4]='d';
        want[5]='e'; want[6]='v'; want[7]='/'; want[8]='r'; want[9]='m';
        want[10]=(char)('1'+i); want[11]=0;
        int eq = 1;
        for (int c = 0; c < 11; c++) if (nm[c] != want[c]) eq = 0;
        if (!eq) { usbp_refuse("rm name string mismatch"); return 0; }
        if (*(uintptr_t *)(ent + USBPVA_ENT_OPEN) != expect_open) { usbp_refuse("rm open ptr mismatch"); return 0; }
    }
    return 1;
}

static int usbp_verify_prologs(void)
{
    uintptr_t base = g_usbp_install.base;
    const uint32_t *mount = (const uint32_t *)(base + USBPVA_RM_MOUNT);
    const uint32_t *reject = (const uint32_t *)(base + USBPVA_RM_REJECT);
    const uint32_t *dreject = (const uint32_t *)(base + USBPVA_DRV_REJECT);
    for (int i = 0; i < 4; i++) {
        if (mount[i] != USBP_PROLOG_MOUNT[i]) { usbp_refuse("rm_mount prolog mismatch"); return 0; }
        if (reject[i] != USBP_PROLOG_REJECT[i]) { usbp_refuse("rm_reject prolog mismatch"); return 0; }
        if (dreject[i] != USBP_PROLOG_DRV_REJECT[i]) { usbp_refuse("drv_reject prolog mismatch"); return 0; }
    }
    return 1;
}

/* 6.01: the three open slots reside in GNU_RELRO, both functions in RX.
 * Obtain all permissions before touching any original byte. */
static int usbp_pages(int writable)
{
    uintptr_t base=g_usbp_install.base;
    void *table=(void *)(base+USBPVA_TABLE+USBPVA_ENT_RM1*USBPVA_ENT_STRIDE);
    void *mount=(void *)(base+USBPVA_RM_MOUNT), *reject=(void *)(base+USBPVA_RM_REJECT);
    void *dreject=(void *)(base+USBPVA_DRV_REJECT);
    size_t span=3*USBPVA_ENT_STRIDE;
    if (writable) {
        if (usbp_inst_plat->data_rw(table,span)) return 0;
        if (!usbp_inst_plat->mprotect_rw(mount,16)) {
            if (!usbp_inst_plat->mprotect_rw(reject,16)) {
                if (!usbp_inst_plat->mprotect_rw(dreject,16)) return 1;
                usbp_inst_plat->mprotect_rx(dreject,16);
            }
            usbp_inst_plat->mprotect_rx(reject,16);
        }
        usbp_inst_plat->data_ro(table,span);
        return 0;
    }
    int rc=usbp_inst_plat->mprotect_rx(dreject,16);
    rc|=usbp_inst_plat->mprotect_rx(reject,16);
    rc|=usbp_inst_plat->mprotect_rx(mount,16);
    rc|=usbp_inst_plat->data_ro(table,span);
    return !rc;
}

static void **usbp_open_slot(unsigned i)
{
    return (void **)(g_usbp_install.base+USBPVA_TABLE+
                     (USBPVA_ENT_RM1+i)*USBPVA_ENT_STRIDE+USBPVA_ENT_OPEN);
}

static int usbp_patch_matches(void)
{
    for (unsigned i=0;i<3;i++) if (*usbp_open_slot(i)!=(void *)usbp_rm_open_hook) return 0;
    uint32_t seq[4];
    usbp_emit_jump(seq,(uintptr_t)usbp_rm_mount_hook);
    if (memcmp((void *)(g_usbp_install.base+USBPVA_RM_MOUNT),seq,16)) return 0;
    usbp_emit_jump(seq,(uintptr_t)usbp_rm_reject_hook);
    if (memcmp((void *)(g_usbp_install.base+USBPVA_RM_REJECT),seq,16)) return 0;
    usbp_emit_jump(seq,(uintptr_t)usbp_drv_reject_hook);
    return !memcmp((void *)(g_usbp_install.base+USBPVA_DRV_REJECT),seq,16);
}

/* Install. Returns count of applied patches; refuse_reason set on failure. */
static uint32_t usbp_install_run(void)
{
    if (g_usbp_install.state == USBP_INST_OK) return 0; /* idempotent */
    if (g_usbp_install.patched) return 0; /* recovery required */
    g_usbp_install.state = USBP_INST_NONE;
    g_usbp_install.refuse_reason[0] = 0;

    g_usbp_install.base = usbp_inst_plat->find_base("libInfraMediaCommon.so", &g_usbp_install.text_end);
    if (!g_usbp_install.base) { usbp_refuse("lib base not found"); return 0; }
    g_usbp.setpgtype_dflt = g_usbp_install.base + USBPVA_SETPGTYPE_DFLT;
    if (!usbp_resolve()) return 0;
    if (!usbp_verify_table()) return 0;
    if (!usbp_verify_prologs()) return 0;

    uintptr_t base = g_usbp_install.base;

    /* 1. trampolines in RX/RW scratch: mount +0, reject +32, drv_reject +64 */
    uint32_t *scratch = (uint32_t *)usbp_inst_plat->alloc_rx_rw(96);
    if (!scratch) { usbp_refuse("scratch alloc failed"); g_usbp_install.state = USBP_INST_FAILED; return 0; }
    usbp_build_trampoline(scratch,      USBP_PROLOG_MOUNT,      (uint64_t)(base + USBPVA_RM_MOUNT + 16));
    usbp_build_trampoline(scratch + 8,  USBP_PROLOG_REJECT,     (uint64_t)(base + USBPVA_RM_REJECT + 16));
    usbp_build_trampoline(scratch + 16, USBP_PROLOG_DRV_REJECT, (uint64_t)(base + USBPVA_DRV_REJECT + 16));
    usbp_inst_plat->clear_cache(scratch,scratch+24);
    if (usbp_inst_plat->mprotect_rx(scratch,96) || !usbp_pages(1)) {
        usbp_inst_plat->discard_scratch(scratch,96);
        usbp_refuse("permission preflight failed");
        g_usbp_install.state=USBP_INST_FAILED;
        return 0;
    }
    usbp_stock.orig_rm_mount  = (uint32_t (*)(void *, uint32_t))(void *)scratch;
    usbp_stock.orig_rm_reject = (uint32_t (*)(const char *, uint8_t))(void *)(scratch + 8);
    usbp_stock.orig_drv_reject = (uint32_t (*)(const char *, uint8_t))(void *)(scratch + 16);
    /* rm_open stays fully intact: direct call, no trampoline */
    usbp_stock.orig_rm_open = (uint32_t (*)(void *))(base + USBPVA_RM_OPEN);

    /* 2. table entries: save + repoint to our hook */
    uint32_t applied = 0;
    for (unsigned i=0;i<3;i++) {
        void **slot=usbp_open_slot(i);
        g_usbp_install.saved_open[i] = *slot;
        *slot = (void *)&usbp_rm_open_hook;
        applied++;
    }

    /* 3. prologue hooks on rm_mount/rm_reject/drv_reject */
    const struct { uint32_t va_off; uint32_t *saved; const void *hookfn; } hooks[3] = {
        { USBPVA_RM_MOUNT,   g_usbp_install.saved_mount,     &usbp_rm_mount_hook },
        { USBPVA_RM_REJECT,  g_usbp_install.saved_reject,    &usbp_rm_reject_hook },
        { USBPVA_DRV_REJECT, g_usbp_install.saved_drv_reject,&usbp_drv_reject_hook },
    };
    for (int h = 0; h < 3; h++) {
        uintptr_t va = base + hooks[h].va_off;
        uint32_t *target = (uint32_t *)va;
        for (int i = 0; i < 4; i++) hooks[h].saved[i] = target[i];
        uint32_t seq[4];
        usbp_emit_jump(seq, (uint64_t)(uintptr_t)hooks[h].hookfn);
        for (int i = 0; i < 4; i++) target[i] = seq[i];
        usbp_inst_plat->clear_cache((void *)va, (void *)(va + 16));
        applied++;
    }

    g_usbp_install.patched = applied;
    if (!usbp_pages(0) || !usbp_patch_matches()) {
        usbp_refuse("install audit failed; recovery required");
        g_usbp_install.state=USBP_INST_FAILED;
        return 0;
    }
    g_usbp_install.state = USBP_INST_OK;
    return applied;
}

/* Never overwrite a foreign change, nor detach live users. */
static void usbp_uninstall(void)
{
    if (!g_usbp_install.patched || g_usbp.root || g_usbp.enable || g_usbp.opening || g_usbp.active_open_count ||
        g_usbp.mounted[1] || g_usbp.mounted[2] || !usbp_patch_matches() || !usbp_pages(1)) return;
    const struct { uint32_t va_off; const uint32_t *saved; } unhooks[3] = {
        { USBPVA_RM_MOUNT,   g_usbp_install.saved_mount },
        { USBPVA_RM_REJECT,  g_usbp_install.saved_reject },
        { USBPVA_DRV_REJECT, g_usbp_install.saved_drv_reject },
    };
    for (int h=2;h>=0;--h) {
        uint32_t *dst=(uint32_t *)(g_usbp_install.base+unhooks[h].va_off);
        memcpy(dst,unhooks[h].saved,16);
        usbp_inst_plat->clear_cache(dst,dst+4);
    }
    for (unsigned i=0;i<3;i++) *usbp_open_slot(i)=g_usbp_install.saved_open[i];
    if (!usbp_pages(0) || !usbp_verify_table() || !usbp_verify_prologs()) {
        g_usbp_install.state=USBP_INST_FAILED;
        return;
    }
    g_usbp_install.state=USBP_INST_NONE;
    g_usbp_install.patched=0;
}

#endif /* USBSSD_PROXY_INSTALL_IMPL_INC */
