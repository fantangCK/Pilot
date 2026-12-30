/* FX30 6.01: independent USB power-on and host bring-up transaction.
 * Based on Pilot by Himpq and contributors (https://github.com/Pilot).
 * Hardware sequence refers to the A7M4 usb_ssd_daemon (see NOTICE); every
 * step here is gated, read back and rolled back in reverse order on failure.
 * This is a bounded foreground experiment, not a recording lease: the disk
 * is only ever opened O_RDONLY|O_EXCL for GPT/exFAT validation, and the
 * port is always torn down before the worker finishes. */
#pragma once
#if PILOT_USBSSD_POWER_LAB && PILOT_USBSSD_LAN_RO
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>

#define HU_IOCTL_SET_PORT_ROLE 0xf20dUL
#define HU_ROLE_SINK 1UL
#define HU_ROLE_HOST 2UL

/* ---- control-write primitives (fixture-overridable) ---- */

#ifndef USBSSD_HU_ROLE
static int hu_role_write(unsigned long role)
{
#ifdef USBSSD_FIXTURE
    char path[512], text[24];
    snprintf(path,sizeof path,"%s/dev/usb/buspwr",g_usbssd_root);
    snprintf(text,sizeof text,"%lu\n",role);
    int fd=open(path,O_WRONLY|O_CLOEXEC);
    if (fd<0) return -EIO;
    size_t n=strlen(text);
    int ok=write(fd,text,n)==(ssize_t)n;
    close(fd);
    return ok?0:-EIO;
#else
    int fd=open("/dev/usb/buspwr",O_RDWR|O_CLOEXEC);
    if (fd<0) return -errno;
    int rc=ioctl(fd,HU_IOCTL_SET_PORT_ROLE,role);
    int err=rc<0?-errno:0;
    close(fd);
    return err;
#endif
}
#define USBSSD_HU_ROLE hu_role_write
#endif

#ifndef USBSSD_HU_FLIP
static int hu_fusb_write(const char *command)
{
    char path[512];
    snprintf(path,sizeof path,"%s/proc/udm/fusb",g_usbssd_root);
    int fd=open(path,O_WRONLY|O_CLOEXEC);
    if (fd<0) return -EIO;
    size_t n=strlen(command);
    int ok=write(fd,command,n)==(ssize_t)n;
    close(fd);
    return ok?0:-EIO;
}
#define USBSSD_HU_FLIP hu_fusb_write
#endif

/* drd state from the readouts section of /proc/udm/fusb: 1=host, 0=device, -1 unknown */
static int hu_drd_state(void)
{
    char path[448],line[512];
    snprintf(path,sizeof path,"%s/proc/udm/fusb",g_usbssd_root);
    FILE *f=fopen(path,"re");
    if (!f) return -1;
    int section=0,drd=-1,lines=0;
    while (fgets(line,sizeof line,f)) {
        if (++lines>128 || !strchr(line,'\n')) { drd=-1; break; }
        char *p=line+strspn(line," \t");
        if (!strcmp(p,"readouts:\n")) { section=1; continue; }
        if (section && !strncmp(p,"extcon drd=",11)) {
            drd=p[11]=='1' ? 1 : p[11]=='0' ? 0 : -1;
            break;
        }
    }
    fclose(f);
    return drd;
}

/* xhci platform device presence (host controller registered) */
static int hu_xhci_present(void)
{
    char base[448];
    snprintf(base,sizeof base,"%s/sys/bus/platform/devices",g_usbssd_root);
    DIR *dir=opendir(base);
    if (!dir) return 0;
    int found=0;
    struct dirent *de;
    while ((de=readdir(dir))) {
        if (!strncmp(de->d_name,"xhci-hcd",8)) { found=1; break; }
    }
    closedir(dir);
    return found;
}

/* ---- transaction state ---- */

typedef struct {
    UsbPmTxn pm;
    int pm_done,role_done,flip_done;
    long long ms_pm,ms_role,ms_vbus,ms_flip,ms_disk,ms_read,ms_down;
} HuTxn;

static void hu_log(const char *stage,const char *detail)
{
    if (!(lan_api.feature_flags&PILOT_FEATURE_LOG) || !lan_api.log || !lan_api.log->print) return;
    char text[192];
    snprintf(text,sizeof text,"USBSSD_PWR v090 %s %s",stage,detail?detail:"");
    (void)lan_api.log->print(text);
}

/* Best-effort reverse teardown. Every step is independent; earlier failure
 * never skips a later restore. Order: drd back -> xhci drain -> settle ->
 * role sink -> PM restore. */
static void hu_teardown(HuTxn *t)
{
    long long begin=tick();
    if (t->flip_done) {
        if (hu_drd_state()==1) (void)USBSSD_HU_FLIP("drd_flip\n");
        long long deadline=tick()+3000;
        while (hu_xhci_present() && tick()<deadline) usleep(50000);
        usleep(150000); /* host_exit -> device_init settle, mirrors A7M4 */
    }
    if (t->role_done) (void)USBSSD_HU_ROLE(HU_ROLE_SINK);
    if (t->pm_done) (void)pm_txn_restore(&t->pm);
    long long end=tick();
    t->ms_down=(begin>=0 && end>=begin) ? end-begin : -1;
}

/* Post-teardown restoration check. Reports what did NOT come back; NULL means
 * the port looks like it did before the transaction. */
static const char *hu_verify_restore(const UsbSsdStatus *before)
{
    UsbSsdStatus now,first;
    usbssd_pass(&first);
    usbssd_pass(&now);
    usbssd_reconcile(&first,&now);
    if (now.changed) return "restore: rescan";
    if (now.host_state!=before->host_state) return "restore: role differs";
    if (now.parent_control!=before->parent_control ||
        now.controller_control!=before->controller_control) return "restore: PM differs";
    return NULL;
}

/* ---- stages ---- */

static const char *hu_fail(HuTxn *t,const char *stage,const char *label)
{
    hu_log(stage,label);
    hu_teardown(t);
    hu_log("down",label);
    return label;
}

/* Wait for PORT1=1 with a consistent latch/readout pair, bounded. */
static int hu_wait_vbus(long long limit_ms)
{
    long long start=tick();
    if (start<0) return -1;
    for (;;) {
        int pair=0;
        int v=usbssd_vbus_sample(NULL,&pair);
        if (v==1 && pair) return (int)(tick()-start);
        long long now=tick();
        if (now<0 || now-start>limit_ms) return -1;
        usleep(50000);
    }
}

/* Wait for the disk to enumerate as a verified single-storage-USB device. */
static int hu_wait_disk(UsbSsdStatus *out,long long limit_ms)
{
    long long start=tick();
    if (start<0) return -1;
    for (;;) {
        UsbSsdStatus s,first;
        usbssd_pass(&first);
        usbssd_pass(&s);
        usbssd_reconcile(&first,&s);
        /* Measured on-device: /dev/sda attached ~4 s after the flip, well
         * inside the window, but the strict native-window conditions never
         * all hold on a manual flip (extcon bookkeeping differs from the
         * stock Hotplug path). What matters here is kernel-proven storage:
         * exactly one usb-storage interface backing a present sda. */
        if (!s.changed && s.bus_ok &&
            s.disk_state==USBSSD_DISK_PRESENT && !strcmp(s.disk_name,"sda") &&
            s.disk_sectors && s.block_ino && s.device_ino && s.interface_ino &&
            s.storage_if==1 && s.disk_trans[0]) {
            *out=s;
            return (int)(tick()-start);
        }
        long long now=tick();
        if (now<0 || now-start>limit_ms) {
            char diag[160];
            snprintf(diag,sizeof diag,"timeout chg=%d bus=%d ds=%d name=%.5s sec=%llu ino=%lu/%lu/%lu sif=%d tr=%.4s hs=%d vb=%d dev=%d roots=%d",
                     s.changed,s.bus_ok,s.disk_state,s.disk_name,(unsigned long long)s.disk_sectors,
                     (unsigned long)s.block_ino,(unsigned long)s.device_ino,(unsigned long)s.interface_ino,
                     s.storage_if,s.disk_trans,s.host_state,s.vbus,s.devices,s.roots);
            hu_log("diskwait",diag);
            return -1;
        }
        usleep(100000);
    }
}

/* Read-only whole-disk validation: pinned O_RDONLY|O_EXCL open, then a
 * self-contained GPT + exFAT boot check using plain pread. The shared
 * usbssd_exfat_checked is compiled against the LAN window's limited_read
 * (deadline/host/session guards) and must not be reused here; only the pure
 * byte helpers are shared. Never writes, never mounts. */
static int hu_pread(int fd,void *buf,uint64_t lba)
{
    ssize_t n;
    off_t off=(off_t)(lba*512u);
    do { n=pread(fd,buf,512,off); } while (n<0 && errno==EINTR);
    return n==512;
}

/* exFAT partition type GUID a2a0d0eb-e5b9-3344-87c0-68b6b72699c7, wire order */
static int hu_exfat_part(const unsigned char *e)
{
    static const unsigned char guid[16]={0xa2,0xa0,0xd0,0xeb,0xe5,0xb9,0x33,0x44,
                                         0x87,0xc0,0x68,0xb6,0xb7,0x26,0x99,0xc7};
    return !memcmp(e,guid,16) && usbex_u64(e+32)>=34 && usbex_u64(e+40)>usbex_u64(e+32);
}

static const char *hu_validate_disk(const UsbSsdStatus *s,unsigned *sectors_io)
{
    *sectors_io=0;
    if (strcmp(s->disk_name,"sda")) return "read: not sda";
#ifdef USBSSD_FIXTURE
    char node[512];
    snprintf(node,sizeof node,"%s/dev/sda",g_usbssd_root);
#else
    const char *node="/dev/sda";
#endif
    int pin=open(node,O_PATH|O_NOFOLLOW|O_CLOEXEC);
    if (pin<0) return "read: no node";
    struct stat a,b;
    int pin_ok=!syscall(SYS_fstat,pin,&a);
#ifdef USBSSD_FIXTURE
    pin_ok=pin_ok && S_ISREG(a.st_mode);
    char path[64]; snprintf(path,sizeof path,"/proc/self/fd/%d",pin);
    int fd=open(path,O_RDONLY|O_CLOEXEC);
#else
    pin_ok=pin_ok && S_ISBLK(a.st_mode) && a.st_rdev==0x800;
    char path[64]; snprintf(path,sizeof path,"/proc/self/fd/%d",pin);
    int fd=open(path,O_RDONLY|O_EXCL|O_NONBLOCK|O_CLOEXEC);
#endif
    int match=pin_ok && fd>=0 && !syscall(SYS_fstat,fd,&b) &&
              a.st_dev==b.st_dev && a.st_ino==b.st_ino;
    close(pin);
    if (fd<0) return "read: open denied";
    if (!match) { close(fd); return "read: node changed"; }

    const uint64_t total=s->disk_sectors;
    unsigned char mbr[512],head[512];
    const char *bad="read: gpt rejected";
    int exfat=0,gpt=0;
    if (total>=2048 && hu_pread(fd,mbr,0) && mbr[450]==0xee &&
        hu_pread(fd,head,1) && usbex_header(head,total,0)) {
        uint64_t entries_lba=usbex_u64(head+72);
        uint32_t count=usbex_u32(head+80),esz=usbex_u32(head+84);
        unsigned char backup[512];
        if (hu_pread(fd,backup,total-1) && usbex_header(backup,total,1) &&
            entries_lba>=2 && entries_lba<total && esz==128 && count && count<=1024) {
            gpt=1;
            /* scan entries in 4-sector chunks for the first exFAT partition */
            unsigned char buf[2048];
            uint64_t first=0,last=0;
            for (uint32_t i=0;i<count && !first;i++) {
                if (i%4==0 && !hu_pread(fd,buf,entries_lba+i/4)) break;
                const unsigned char *e=buf+(i%4)*128;
                if (hu_exfat_part(e)) { first=usbex_u64(e+32); last=usbex_u64(e+40); }
            }
            if (first && last<total) {
                unsigned char bootsec[512];
                if (hu_pread(fd,bootsec,first) &&
                    !memcmp(bootsec,"\xeb\x76\x90" "EXFAT   ",11) &&
                    usbex_u64(bootsec+64)==first &&
                    usbex_u64(bootsec+72)==last-first+1 &&
                    bootsec[510]==0x55 && bootsec[511]==0xaa) exfat=1;
            }
        }
    }
    *sectors_io=(unsigned)(gpt?4:2)+(unsigned)(exfat?2:0);
    int rc=close(fd);
    if (rc) return "read: close failed";
    if (exfat) return NULL;
    return gpt ? "read: exfat rejected" : bad;
}

static const char *hu_run(void)
{
    /* GATE: the same idle definition as the LAN window, plus a consistent
     * low PORT1. Nothing has been written at this point. */
    LanView v;
    if (!sample(&lan_api,&v)) return "PWR: precheck failed";
    int idle=idle_check(&v);
    if (idle) {
        static const char *const blocked[]={"Need movie standby","Exit USB-LAN","Host busy",
            "Unplug charger","Check USB power","P1 high: unplug","Need idle USB",
            "Unplug USB disk","Need auto PM"};
        return idle<=-10 && idle>=-18 ? blocked[-10-idle] : "PWR: USB not idle";
    }
    UsbSsdStatus before;
    usbssd_pass(&before);
    if (before.vbus!=0 || !before.vbus_pair) return "PWR: PORT1 not clear";
    hu_log("gate","ok");

    HuTxn t={0};
    long long t0=tick();

    /* S1: runtime-PM wake, parent then child, with live readback. */
    int rc=pm_txn_begin(&t.pm);
    if (rc) return hu_fail(&t,"pm","PWR: PM wake failed");
    t.pm_done=1;
    t.ms_pm=tick()-t0;
    hu_log("pm","on");

    /* S2: Type-C port role -> DRP/host. rc==0 only means the ioctl was
     * accepted; the VBUS wait below is the actual verification. */
    rc=USBSSD_HU_ROLE(HU_ROLE_HOST);
    if (rc) return hu_fail(&t,"role","PWR: role write failed");
    t.role_done=1;
    t.ms_role=tick()-t0;
    hu_log("role","host");

    /* S3: wait for VBUS. Requires the SSD to be plugged in already. */
    int ms=hu_wait_vbus(3500);
    if (ms<0) return hu_fail(&t,"vbus","PWR: no VBUS");
    t.ms_vbus=tick()-t0;
    hu_log("vbus","up");

    /* S4: DWC3 device -> host. Skip the write if somehow already host. */
    int drd=hu_drd_state();
    if (drd<0) return hu_fail(&t,"drd","PWR: drd unknown");
    if (!drd && USBSSD_HU_FLIP("drd_flip\n")) return hu_fail(&t,"drd","PWR: flip write failed");
    t.flip_done=1;
    t.ms_flip=tick()-t0;
    hu_log("drd","flipped");

    /* S5: enumeration. Identity is logged, not whitelisted: any single
     * usb-storage disk is accepted for read-only validation. */
    UsbSsdStatus disk;
    /* FX30 cold enumeration measured on-device: host init at +0.4s,
     * SuperSpeedPlus link at +1.0s, usb-storage at +1.1s, then the async
     * SCSI probe chain needs several more seconds before /dev/sda exists.
     * 5 s missed it by a margin; 10 s covers the worst first-enumeration. */
    ms=hu_wait_disk(&disk,10000);
    if (ms<0) return hu_fail(&t,"disk","PWR: no disk");
    t.ms_disk=tick()-t0;
    char detail[128];
    snprintf(detail,sizeof detail,"%.12s %.20s %llu sectors %.8sMb/s",
             disk.disk_vendor,disk.disk_model,(unsigned long long)disk.disk_sectors,disk.disk_speed);
    hu_log("disk",detail);

    /* S6: read-only GPT/exFAT validation. */
    unsigned sectors_io=0;
    const char *bad=hu_validate_disk(&disk,&sectors_io);
    t.ms_read=tick()-t0;
    if (bad) return hu_fail(&t,"read",bad);
    hu_log("read","gpt+exfat ok");

    /* S7: teardown and restoration check. */
    hu_teardown(&t);
    hu_log("down","done");
    const char *restored=hu_verify_restore(&before);
    char summary[160];
    snprintf(summary,sizeof summary,"pm=%lld role=%lld vbus=%lld flip=%lld disk=%lld read=%lld down=%lld sectors=%u",
             t.ms_pm,t.ms_role,t.ms_vbus,t.ms_flip,t.ms_disk,t.ms_read,t.ms_down,sectors_io);
    hu_log("timing",summary);
    if (restored) return "PWR+RD ok; restore?";
    return "PWR+Host+exFAT OK";
}

/* ---- menu worker (double-click confirm, detached thread, one-shot result) ---- */

static _Atomic(const char *) hu_progress;
static const char *hu_pending;
static long long hu_confirm=-1;

static void *hu_worker(void *unused)
{
    (void)unused;
    hu_pending=hu_run();
    atomic_store(&hu_progress,NULL);
    atomic_flag_clear(&g_busy);
    return NULL;
}

static const char *hostup_click(void)
{
    const char *label=atomic_load(&hu_progress);
    if (label) return label;
    if (atomic_flag_test_and_set(&g_busy)) return "Busy";
    long long now=tick();
    if (hu_pending) {
        label=hu_pending; hu_pending=NULL;
    } else if (now<0 || !lan_api.memory_read || !(lan_api.feature_flags&PILOT_FEATURE_APPFW_MEMORY)) {
        hu_confirm=-1; label="Need AP reader";
    } else if (hu_confirm<0 || now<hu_confirm || now-hu_confirm>8000) {
        hu_confirm=now; label="PWR test? Again";
    } else {
        hu_confirm=-1;
        SsdReply reply={0};
        if (photo_attached() || usbssd_query(&reply)!=-ENOENT) label="Check SSD owner";
        else {
            atomic_store(&hu_progress,"PWR: running");
            int err=usb_start_worker(hu_worker);
            if (!err) return "PWR: running";
            atomic_store(&hu_progress,NULL);
            label="PWR unavailable";
        }
    }
    atomic_flag_clear(&g_busy);
    return label;
}
#endif /* PILOT_USBSSD_POWER_LAB && PILOT_USBSSD_LAN_RO */
