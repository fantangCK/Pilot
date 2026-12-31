/* Logical card link control through InfraMediaDetect RMDATA suppression.
 * Reversed layout: modules/usbssd/detect-evidence.md (FX30 6.01).
 *
 * The detect thread rewrites RMDATA presence bytes only on card events
 * (internal msgs 0x80000005 broadcast / 0x80000006 per-RM override), so a
 * suppressed slot stays invisible until the next physical event; the
 * worker re-asserts zeros if stock rewrites them. Update() is invoked
 * directly on our thread — card events are rare and the state machine
 * converges, but a same-instant card IRQ could race (accepted for lab).
 *
 * Slot map (USBP_RMIDX_*): rm 2 = card slot 1 (Pilot SD), rm 1 = card
 * slot 2 (also the USB-SSD session target when a session is online). */
#if PILOT_USBSSD_POWER_LAB && PILOT_USBSSD_LAN_RO

#include <pthread.h>

#define DET_LIB_SONAME "libInfraMediaDetect.so"
#define DET_OFF_IMD      0x277c8u  /* .so global: InfraMediaDetect* */
#define DET_OFF_RM       0x30u     /* frontend -> InfraMediaDetectThreadRM* */
#define DET_VT_RM        0x26bf8u  /* _ZTV24InfraMediaDetectThreadRM + 16 */
#define DET_OFF_RMDATA   0x258u    /* rm thread -> RMDATAInfo[3] */
#define DET_RM_STRIDE    0x18u
#define DET_UPD_VA       0xfb48u   /* InfraMediaDetectThreadRM::Update */
#define DET_PRES         0x10u     /* presence triple +0x10/+0x11/+0x12, +0x13 nibble */

static void *det_rm;
static void (*det_update)(void *);
static int det_resolve_state;           /* 0 untried, 1 ok, -1 unavailable */
static atomic_int det_worker_state;     /* 0 dead, 1 running */
static pthread_mutex_t det_lock = PTHREAD_MUTEX_INITIALIZER;
static _Atomic uint32_t det_supp[USBP_RMIDX_COUNT];
static uint8_t det_saved[USBP_RMIDX_COUNT][4];
static long long det_confirm = -1;
static uint32_t det_confirm_rm;

static void det_log(const char *stage, const char *detail)
{
    if (!(lan_api.feature_flags & PILOT_FEATURE_LOG) || !lan_api.log || !lan_api.log->print) return;
    char text[192];
    snprintf(text, sizeof text, "USBSSD_DET %s %s", stage, detail ? detail : "");
    (void)lan_api.log->print(text);
}

static uint8_t *det_rmdata(uint32_t rm_idx)
{
    return (uint8_t *)det_rm + DET_OFF_RMDATA + rm_idx * DET_RM_STRIDE + DET_PRES;
}

static int det_resolve(void)
{
    if (det_resolve_state) return det_resolve_state > 0;
    det_resolve_state = -1;
    uintptr_t base = usbp_find_base_impl(DET_LIB_SONAME, NULL);
    void *imd = base ? *(void **)(base + DET_OFF_IMD) : NULL;
    void *rm = imd ? *(void **)((char *)imd + DET_OFF_RM) : NULL;
    if (!rm || *(uintptr_t *)rm != base + DET_VT_RM) return 0;
    det_rm = rm;
    det_update = (void (*)(void *))(base + DET_UPD_VA);
    det_resolve_state = 1;
    return 1;
}

static const char *det_rm_name(uint32_t rm_idx)
{
    return rm_idx == USBP_RMIDX_SLOT1 ? "slot1" :
           rm_idx == USBP_RMIDX_SLOT2 ? "slot2" : "rm0";
}

/* Runs while any slot is suppressed: if a card event made stock rewrite
 * the presence bytes, re-zero and re-run Update so the slot stays
 * logically absent. Idempotent; exits when nothing is suppressed. */
static void *det_worker_main(void *arg)
{
    (void)arg;
    atomic_store(&det_worker_state, 1);
    for (;;) {
        usleep(500 * 1000);
        int any = 0;
        for (uint32_t rm = 0; rm < USBP_RMIDX_COUNT; rm++) {
            if (!atomic_load(&det_supp[rm])) continue;
            any = 1;
            pthread_mutex_lock(&det_lock);
            uint8_t *p = det_rmdata(rm);
            if (p[0] || p[2]) {
                p[0] = 0;
                p[2] = 0;
                det_update(det_rm);
                det_log("reassert", det_rm_name(rm));
            }
            pthread_mutex_unlock(&det_lock);
        }
        if (!any) break;
    }
    atomic_store(&det_worker_state, 0);
    return NULL;
}

static void det_ensure_worker(void)
{
    if (atomic_load(&det_worker_state)) return;
    pthread_attr_t attr;
    pthread_t tid;
    int err = pthread_attr_init(&attr);
    if (!err) {
        err = pthread_attr_setstacksize(&attr, 64 * 1024);
        if (!err) err = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (!err) err = pthread_create(&tid, &attr, det_worker_main, NULL);
        pthread_attr_destroy(&attr);
    }
    if (err) det_log("worker", "spawn failed");
}

/* link=0 suppresses the slot (logical removal), link=1 restores it.
 * Returns NULL on success or a static error string. */
static const char *det_set_link(uint32_t rm_idx, int link)
{
    if (!rm_idx || rm_idx >= USBP_RMIDX_COUNT) return "Invalid slot";
    if (!det_resolve()) return "Detect N/A";
    char detail[48];
    pthread_mutex_lock(&det_lock);
    uint8_t *p = det_rmdata(rm_idx);
    if (!link) {
        if (!atomic_load(&det_supp[rm_idx])) {
            memcpy(det_saved[rm_idx], p, 4);
            p[0] = 0;
            p[2] = 0;
            atomic_store(&det_supp[rm_idx], 1);
            det_ensure_worker();
        }
        /* Logical removal of the session target must look like a yank so
         * the media-proxy reject hooks let stock tear the claim down. */
        if (rm_idx == USBP_RMIDX_SLOT2 && g_usbp.enable)
            g_usbp.hw_disconnected = 1;
        det_update(det_rm);
        snprintf(detail, sizeof detail, "%s rm=%u", det_rm_name(rm_idx), rm_idx);
        det_log("detach", detail);
    } else {
        if (atomic_exchange(&det_supp[rm_idx], 0)) {
            /* Restore only bytes stock has not rewritten since the save
             * (p[1]/p[3] are our untouched markers); otherwise the current
             * values already are the truth (e.g. card reinserted). */
            if (p[1] == det_saved[rm_idx][1] && p[3] == det_saved[rm_idx][3])
                memcpy(p, det_saved[rm_idx], 4);
            det_update(det_rm);
            snprintf(detail, sizeof detail, "%s rm=%u", det_rm_name(rm_idx), rm_idx);
            det_log("attach", detail);
        } else {
            det_update(det_rm);
        }
    }
    pthread_mutex_unlock(&det_lock);
    return NULL;
}

static int det_link_state(uint32_t rm_idx)
{
    /* 1 = stock sees a card, 0 = absent/suppressed, -1 = unknown */
    if (!rm_idx || rm_idx >= USBP_RMIDX_COUNT || !det_resolve()) return -1;
    if (atomic_load(&det_supp[rm_idx])) return 0;
    uint8_t *p = det_rmdata(rm_idx);
    return (p[0] && p[2]) ? 1 : 0;
}

static const char *det_status_text(uint32_t rm_idx)
{
    if (!det_resolve()) return "Detect N/A";
    if (atomic_load(&det_supp[rm_idx])) return "Detached";
    int st = det_link_state(rm_idx);
    return st > 0 ? "Linked" : st == 0 ? "No card" : "Detect N/A";
}

static const char *det_click(uint32_t rm_idx)
{
    int st = det_link_state(rm_idx);
    if (st > 0) {
        long long now = tick();
        int armed = det_confirm_rm == rm_idx && det_confirm >= 0 &&
                    now >= det_confirm && now - det_confirm <= 8000;
        det_confirm = -1;
        if (armed) {
            const char *err = det_set_link(rm_idx, 0);
            return err ? err : "Detached";
        }
        det_confirm = now;
        det_confirm_rm = rm_idx;
        return "Detach? Again";
    }
    det_confirm = -1;
    if (st == 0) {
        const char *err = det_set_link(rm_idx, 1);
        if (err) return err;
        return det_status_text(rm_idx);
    }
    return "Detect N/A";
}

#endif /* PILOT_USBSSD_POWER_LAB && PILOT_USBSSD_LAN_RO */
