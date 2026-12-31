/* USB SSD persistent recording session (FX30).
 *
 * Extends the v0.9.0 bounded power-up transaction into a persistent session:
 * the same gated/verified power-up sequence, but instead of rolling back
 * after validation the session stays online, drives the media-proxy state,
 * and monitors the disk until stop/eject/error — then tears everything down
 * in the proven reverse order.
 *
 * Include order: requires usbssd_hostup.inc statics (same TU).
 *
 * Hardware fact (user-confirmed on bench): the SSD/enclosure does NOT lose
 * VBUS when the host session ends — teardown still runs the full reverse
 * sequence for safety, but a missing VBUS droop must not be treated as a
 * fault.
 */
#ifndef USBSSD_SESSION_INC
#define USBSSD_SESSION_INC

#if PILOT_USBSSD_POWER_LAB && PILOT_USBSSD_LAN_RO


static void ses_log(const char *stage, const char *detail)
{
    if (!(lan_api.feature_flags&PILOT_FEATURE_LOG) || !lan_api.log || !lan_api.log->print) return;
    char text[192];
    snprintf(text,sizeof text,"USBSSD_SES v100 %s %s",stage,detail?detail:"");
    (void)lan_api.log->print(text);
}

/* Lab layout only: Slot 1 holds the Pilot SD. Never assume that a zero
 * writeback alone excludes a physical card (e.g. during enumeration). */
static const char *ses_block_veto(void)
{
    char path[512];
    snprintf(path,sizeof path,"%s/sys/class/block",g_usbssd_root);
    DIR *dir=opendir(path);
    if (!dir) return "Block list unknown";
    int pilot=0;
    const char *err=NULL;
    for (;;) {
        errno=0;
        struct dirent *entry=readdir(dir);
        if (!entry) { if (errno) err="Block list unknown"; break; }
        const char *name=entry->d_name;
        if (!strcmp(name,"mmcb")) pilot=1;
        else if (!strncmp(name,"nvme",4) || (!strncmp(name,"mmc",3) && strcmp(name,"mmcb1"))) {
            err="Check physical cards";
            break;
        }
    }
    if (closedir(dir)) return "Block list unknown";
    return err ? err : pilot ? NULL : "Need Slot 1 SD";
}

static const char *ses_slot_veto(UsbApReader read_ap,uint32_t target)
{
    if (target!=USBP_RMIDX_SLOT2) return "Slot 1 reserved";
    if (!read_ap) return "Need AP reader";
#ifdef USBSSD_FIXTURE
    uintptr_t base=0x10000000;
#else
    uintptr_t base=0;
    dl_iterate_phdr(usb_ap_image,&base);
    if (!base) return "Slot AP unknown";
#endif
    const uint32_t mount[]={0xb9002781,0xf840d320,0xb9001f98};
    const uint32_t clear[]={0x2903ff1f,0xb941c280,0xb900271f};
    const uint32_t pilot[]={3,1,4};
    uint32_t words[3],id;
    if (read_ap(base+0x2d09138,words,sizeof words) || memcmp(words,mount,sizeof words) ||
        read_ap(base+0x2d0e968,words,sizeof words) || memcmp(words,clear,sizeof words))
        return "Slot AP unknown";
    for (unsigned pass=0;pass<2;pass++) {
        if (read_ap(base+0x822aab4,&id,sizeof id) || id!=0x1000 ||
            read_ap(base+0x822aad0,words,sizeof words) || memcmp(words,pilot,sizeof words) ||
            read_ap(base+0x822ab24,&id,sizeof id) || id!=0x1010 ||
            read_ap(base+0x822ab40,words,sizeof words)) return "Slot AP unknown";
        if (words[0] || words[1] || words[2]) return "Slot 2 occupied";
        if (!pass) {
            const char *err=ses_block_veto();
            if (err) return err;
        }
    }
    return NULL;
}

static void ses_proxy_log(void)
{
    char text[224];
    uintptr_t mcb=usbp_find_base_impl("libInfraMediaCommon.so",NULL);
    uintptr_t um=atomic_load(&g_usbp.um_caller),rl=atomic_load(&g_usbp.rl_caller);
    if (mcb && um>=mcb && um<mcb+0x100000) um-=mcb; else um=0;
    if (mcb && rl>=mcb && rl<mcb+0x100000) rl-=mcb; else rl=0;
    snprintf(text,sizeof text,"%s req=%u try=%u fail=%u release=%u detach=%u pg=%u/%03x/%u um=%#lx rl=%#lx a=%u/%#lx vt=%u,%u,%u,%u,%u,%u,%u",
             usbp_label(),g_usbp.requests,g_usbp.attempts,g_usbp.failures,
             g_usbp.releases,g_usbp.detaches,g_usbp.pg_calls,g_usbp.pg_cmd_mask,
             g_usbp.pg_last_rc,um,rl,g_usbp.async_rc,(unsigned long)g_usbp.async_tag,
             g_usbp.vt_n_areadv,g_usbp.vt_n_awritev,g_usbp.vt_n_aflush,
             g_usbp.vt_n_setpgtype,g_usbp.vt_n_suspend,g_usbp.vt_n_pgctl,
             g_usbp.vt_n_upstatus);
    ses_log("proxy",text);
}

static int ses_media_busy(void)
{
    return g_usbp.opening || g_usbp.active_open_count;
}

#if PILOT_USBSSD_EVENT_RO
#include "usbssd_event.inc"
#endif

static int ses_same_disk(const UsbSsdStatus *disk)
{
    return disk->block_ino && access("/dev/sda",F_OK)==0 &&
           sysfs_inode("/sys/class/block/sda")==disk->block_ino;
}

static void *ses_worker(void *unused)
{
    (void)unused;
    HuTxn t={0};
    UsbSsdStatus disk={0},pre={0};
    usbssd_pass(&pre);
    const char *err=NULL;
    unsigned sectors_io=0;
    if (g_ses.stop_request) goto finish;
    err=hu_power_up(&t,&disk);
    if (err) goto finish; /* partial power-up already reversed */
    if (g_ses.stop_request) goto down;
    err=hu_validate_disk(&disk,&sectors_io);
    if (err || g_ses.stop_request) goto down;
    if (!ses_same_disk(&disk) || disk.read_only || !disk.path_ok) {
        err="Disk changed or RO";
        goto down;
    }
    ses_log("read","gpt+exfat ok");
    g_usbp.target_rm_idx=g_ses.target_rm_idx;
    g_usbp.block_ino=disk.block_ino;
    g_usbp.sectors=disk.disk_sectors;
    g_usbp.hw_disconnected=0;
    g_ses.online_since=tick();
    if (g_ses.stop_request) goto down;
    err=ses_slot_veto(lan_api.memory_read,g_ses.target_rm_idx);
    if (err || g_ses.stop_request) goto down;
#if PILOT_USBSSD_EVENT_RO
    uintptr_t event_base=ses_event_base();
    err=ses_event_gate(event_base,1);
    if (err || g_ses.stop_request) goto down;
    ses_native_letter=0;
#endif
    usbp_reset_stats();
    g_usbp.media_online=1;
    g_usbp.enable=1;
#if PILOT_USBSSD_EVENT_RO
    if (g_ses.stop_request || !ses_same_disk(&disk) || ses_media_busy() || g_usbp.root ||
        !ses_event_post((SesSend)(event_base+0x2eafe34),1)) {
        err="Slot 2 IN refused";
        goto drain;
    }
    ses_log("event","IN queued RO");
#endif
    g_ses.state=USBSES_ONLINE;
    ses_log("online",g_ses.target_rm_idx==USBP_RMIDX_SLOT1?"slot1":"slot2");
    uint32_t last_requests=0,last_attempts=0,last_failures=0,last_releases=0,last_detaches=0,last_pg=0;
    while (!g_ses.stop_request) {
        usleep(200000);
        if (last_requests!=g_usbp.requests || last_attempts!=g_usbp.attempts ||
            last_failures!=g_usbp.failures || last_releases!=g_usbp.releases ||
            last_detaches!=g_usbp.detaches || last_pg!=g_usbp.pg_calls) {
            last_requests=g_usbp.requests;
            last_attempts=g_usbp.attempts;
            last_failures=g_usbp.failures;
            last_releases=g_usbp.releases;
            last_detaches=g_usbp.detaches;
            last_pg=g_usbp.pg_calls;
            ses_proxy_log();
        }
#if PILOT_USBSSD_EVENT_RO
        int letter=ses_rm2_letter();
        if (letter!=ses_native_letter) {
            ses_native_letter=letter;
            char msg[]="RM2 Fsys ?:";
            if (letter>0) msg[9]=(char)letter;
            ses_log("event",letter ? msg : "RM2 unlinked");
        }
#endif
        err=ses_block_veto();
        if (err) break;
        if (!ses_same_disk(&disk)) {
            g_usbp.hw_disconnected=1;
            err="SSD disconnected";
            break;
        }
    }
#if PILOT_USBSSD_EVENT_RO
drain:
#endif
    /* Time alone is not a close receipt. Hold power while references drain. */
    g_ses.state=USBSES_STOPPING;
#if PILOT_USBSSD_EVENT_RO
    if (ses_announced && g_usbp.hw_disconnected) {
        /* Yanked disk: stock still owns slot 2 and only accepts the
         * removal event once the movie pipeline is back at STBY. The
         * recorder/playback aborts on its own when IO hits the dead
         * fd; retry OUT and wait for release so eject completes by
         * itself. Bounded wait, then USB power is restored anyway —
         * the dead card claim stays stock's to resolve. */
        g_ses.state=USBSES_RECOVERY;
        ses_log("recovery","disk lost; awaiting movie idle");
        int released=0;
        for (unsigned i=0;i<1500;i++) {          /* ~5 min bound */
            usleep(200000);
            if (!g_usbp.root && !ses_media_busy()) { released=1; break; }
            if (ses_announced && ses_event_remove()) { released=1; break; }
        }
        if (ses_announced) {
            /* Stock released on its own before our OUT: queue the
             * removal edge anyway so detector state and the announced
             * flag match for the next session. */
            uintptr_t base=ses_event_base();
            if (base) (void)ses_event_post((SesSend)(base+0x2eafe34),0);
        }
        if (!released) {
            ses_log("recovery","release timeout; restoring USB anyway");
            g_usbp.media_online=0;
            g_usbp.enable=0;
            ses_proxy_log();
            goto down;
        }
    } else if (ses_announced &&
               (!ses_event_remove() || (err && !g_usbp.hw_disconnected))) {
        g_usbp.media_online=0;
        ses_proxy_log();
        ses_log("recovery",err ? err : "OUT unconfirmed; holding power");
        g_ses.state=USBSES_RECOVERY;
        return NULL;
    }
#endif
    g_usbp.media_online=0;
    while (ses_media_busy() || g_usbp.root) usleep(100000);
    g_usbp.enable=0;
    ses_proxy_log();
down:
    hu_teardown(&t);
finish:
    if (t.pm_done || t.role_done || t.flip_done || t.pm.changed_parent || t.pm.changed_controller) {
        const char *restore=hu_verify_restore(&pre);
        if (t.restore_failed) restore="USB restore failed";
        if (restore) {
            ses_log("recovery",restore);
            g_ses.state=USBSES_RECOVERY;
            return NULL; /* retain port lease until recovery */
        }
    }
    g_ses.last_error=err;
    ses_log(err?"error":"down",err?err:"done");
    g_ses.stop_request=0;
    g_ses.state=err?USBSES_ERROR:USBSES_OFF;
    atomic_flag_clear(&g_busy);
    return NULL;
}

/* ---- menu-facing control ---- */

static const char *ses_state_label(void)
{
    switch (g_ses.state) {
    case USBSES_STARTING: return "SES: powering up";
#if PILOT_USBSSD_EVENT_RO
    case USBSES_ONLINE:   return ses_native_letter>0 && g_usbp.root && g_usbp.active_open_count ?
                                  "RO: RM2 linked" : "RO: IN queued";
#else
    case USBSES_ONLINE:   return "SES: online";
#endif
    case USBSES_STOPPING: return "SES: stopping";
    case USBSES_RECOVERY: return "USB recovery required";
    case USBSES_ERROR:    return atomic_load(&g_ses.last_error);
    default:              return "SES: off";
    }
}

/* Start click: only valid while OFF/ERROR. Uses the shared module busy
 * lock like the other workers; the worker itself clears it at the end. */
static const char *ses_start_click(void)
{
    if (g_ses.state==USBSES_RECOVERY) return ses_state_label();
    if (g_ses.target_rm_idx!=USBP_RMIDX_SLOT1 && g_ses.target_rm_idx!=USBP_RMIDX_SLOT2)
        return "Invalid slot";
    if (g_ses.state==USBSES_ONLINE) return "SES: online";
    if (g_ses.state==USBSES_STARTING || g_ses.state==USBSES_STOPPING) return ses_state_label();
    if (atomic_flag_test_and_set(&g_busy)) return "Busy";
    if (!lan_api.memory_read || !(lan_api.feature_flags&PILOT_FEATURE_APPFW_MEMORY)) {
        atomic_flag_clear(&g_busy);
        return "Need AP reader";
    }
    const char *veto=ses_slot_veto(lan_api.memory_read,g_ses.target_rm_idx);
#if PILOT_USBSSD_EVENT_RO
    if (!veto) veto=ses_event_gate(ses_event_base(),1);
#endif
    if (veto) {
        atomic_flag_clear(&g_busy);
        return veto;
    }
    /* proxy must be installed before media can be claimed */
    if (!g_ses.proxy_installed) {
        uint32_t applied=usbp_install_run();
        if (g_usbp_install.state!=USBP_INST_OK) {
            atomic_flag_clear(&g_busy);
            static char refuse[112];
            snprintf(refuse,sizeof refuse,"PX: %.80s",g_usbp_install.refuse_reason);
            return refuse;
        }
        g_ses.proxy_installed=1;
        ses_log("proxy","installed");
        (void)applied;
    }
    g_ses.stop_request=0;
    g_ses.state=USBSES_STARTING;
    int err=usb_start_worker(ses_worker);
    if (err) {
        g_ses.state=USBSES_OFF;
        atomic_flag_clear(&g_busy);
        return "SES unavailable";
    }
    return "SES: powering up";
}

/* Stop click: request shutdown; the worker performs the real teardown. */
static const char *ses_stop_click(void)
{
    if (g_ses.state==USBSES_RECOVERY) return ses_state_label();
#if PILOT_USBSSD_EVENT_RO
    if (g_ses.state==USBSES_ONLINE && ses_announced) {
        if (g_usbp.opening) return "Busy: opening";
        const char *veto=ses_event_gate(ses_event_base(),0);
        if (veto) return veto;
    } else
#endif
    if (g_ses.state==USBSES_ONLINE && ses_media_busy()) return "Busy: media open";
    if (g_ses.state==USBSES_ONLINE || g_ses.state==USBSES_STARTING) {
        g_ses.stop_request=1;
        return "SES: ejecting";
    }
    if (g_ses.state==USBSES_STOPPING) return "SES: stopping";
    return "SES: off";
}

/* Slot select: only meaningful while off; toggles target rm index. */
static const char *ses_slot_click(void)
{
    if (g_ses.state!=USBSES_OFF && g_ses.state!=USBSES_ERROR) return "Stop session first";
    g_ses.target_rm_idx = (g_ses.target_rm_idx==USBP_RMIDX_SLOT1) ? USBP_RMIDX_SLOT2 : USBP_RMIDX_SLOT1;
    return g_ses.target_rm_idx==USBP_RMIDX_SLOT1 ? "Target: slot 1" : "Target: slot 2";
}

#endif /* PILOT_USBSSD_POWER_LAB && PILOT_USBSSD_LAN_RO */
#endif /* USBSSD_SESSION_INC */
