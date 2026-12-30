#include <pthread.h>
#include "usbssd_lan_window.inc"

/* The worker publishes literals only. UI consumes one final result before
 * another pair of clicks can arm. g_busy is handed off at pthread_create. */
static _Atomic(const char *) lan_progress;
static const char *lan_pending;
static long long lan_confirm=-1;

/* Only the same stock LAN session and disk may reach the next check.
 * Close the disk after every pass; never retry a failed check. */
static int lan_continuous(const LanView *first,const LanView *v)
{
    return !strcmp(lan_gate(v),"ready") && v->usb.block_ino==first->usb.block_ino &&
        v->usb.device_ino==first->usb.device_ino && v->usb.interface_ino==first->usb.interface_ino &&
        v->storage.base==first->storage.base && v->storage.object==first->storage.object;
}

static int lan_pass_due(unsigned completed,long long elapsed)
{
    if (completed!=1 && completed!=2) return -1;
    long long due=30000LL*completed;
    if (elapsed<0 || elapsed>=due+1500) return -1;
    return elapsed>=due;
}

/* Worker-only. Emit one summary after all disk handles have been closed,
 * never charge framework logging time to a read or observation. */
typedef struct {
    long long ms[3],max_poll;
    unsigned sectors[3],completed;
} LanTiming;
static LanTiming timing;

static int lan_interval(long long from,long long to,long long limit)
{
    return from>=0 && to>=from && to-from<=limit;
}

static const char *lan_timed_read(unsigned i,const LanView *v,long long end)
{
    long long begin=tick();
    if (begin<0 || begin>=end) return "expired";
    reset_lan_pass();
    const char *result=read_once(&lan_api,v,end);
    long long finish=tick();
    timing.ms[i]=finish-begin;
    timing.sectors[i]=sectors_read;
    if (strcmp(result,"exfat_ok")) return result;
    if (!lan_interval(begin,finish,2000) || finish>=end) return "expired";
    timing.completed=i+1;
    return result;
}

static void lan_report(const char *result)
{
    if (!(lan_api.feature_flags&PILOT_FEATURE_LOG) || !lan_api.log || !lan_api.log->print) return;
    char text[224];
    snprintf(text,sizeof text,"USBSSD_RO v064 passes=%u ms=%lld/%lld/%lld sectors=%u/%u/%u poll_max_ms=%lld result=%s",
             timing.completed,timing.ms[0],timing.ms[1],timing.ms[2],timing.sectors[0],
             timing.sectors[1],timing.sectors[2],timing.max_poll,result);
    (void)lan_api.log->print(text);
}

static const char *lan_hold(const LanView *first)
{
    long long start=tick(),last=start;
    if (start<0) return "Read OK; no timer";
    const uint32_t crc=read_crc;
    const unsigned count=sectors_read;
    unsigned completed=1;
    atomic_store(&lan_progress,"Read 1/3; wait 30s");
    for (;;) {
        usleep(500000);
        LanView v;
        if (!host_present()) return "Read OK; Host ended";
        if (!sample(&lan_api,&v) || !lan_continuous(first,&v)) return "Read OK; state lost";
        long long now=tick();
        if (now-last>timing.max_poll) timing.max_poll=now-last;
        if (!lan_interval(last,now,1500)) return completed==1 ? "Poll gap 1/3" : "Poll gap 2/3";
        int due=lan_pass_due(completed,now-start);
        if (due<0) return "Read OK; late check";
        if (due) {
            atomic_store(&lan_progress,completed==1 ? "Reading 2/3" : "Reading 3/3");
            const char *result=lan_timed_read(completed,&v,now+2000);
            if (strcmp(result,"exfat_ok")) return lan_result(result);
            if (read_crc!=crc || sectors_read!=count) return "Metadata changed";
            /* Anchor the next poll to completion, not the previous poll. */
            long long finish=tick();
            if (!lan_interval(now,finish,2000)) return "Read time gap";
            now=finish;
            if (++completed==3) return "60s 3x exFAT OK";
            atomic_store(&lan_progress,"Read 2/3; wait 60s");
        }
        last=now;
    }
}

static const char *lan_run(void)
{
    static const char *const blocked[]={"Need movie standby","Exit USB-LAN","Host busy",
        "Unplug charger","Check USB power","P1 high: unplug","Need idle USB",
        "Unplug USB disk","Need auto PM"};
    LanView v;
    if (!sample(&lan_api,&v)) return "Precheck failed";
    int rc=idle_check(&v);
    if (rc) return rc<=-10 && rc>=-18 ? blocked[-10-rc] : "USB not idle";
    long long start=tick();
    if (start<0) return "No clock";
    LanWindow w={.start=start,.last=start,.entered=-1};
    atomic_store(&lan_progress,"Start LAN; hold 85s");
    for (;;) {
        int role=usbctl_extcon_state(NULL,0);
        int valid=role==USBSSD_EXTCON_BOTH && sample(&lan_api,&v);
        const char *decision=lan_step(&w,tick(),role,valid?&v:NULL);
        if (decision) {
            if (strcmp(decision,"read")) return decision;
            atomic_store(&lan_progress,"Reading PS1008");
            const char *result=lan_timed_read(0,&v,w.entered+15000);
            return !strcmp(result,"exfat_ok") ? lan_hold(&v) : lan_result(result);
        }
        if (w.entered>=0) atomic_store(&lan_progress,"Host: Checking");
        usleep(200000);
    }
}

static void *lan_worker(void *unused)
{
    (void)unused;
    timing=(LanTiming){.ms={-1,-1,-1}};
    lan_pending=lan_run();
    lan_report(lan_pending);
    atomic_store(&lan_progress,NULL);
    atomic_flag_clear(&g_busy);
    return NULL;
}

static int usb_start_worker(void *(*fn)(void *))
{
    pthread_attr_t attr;
    pthread_t tid;
    int err=pthread_attr_init(&attr);
    if (!err) {
        err=pthread_attr_setstacksize(&attr,128*1024);
        if (!err) err=pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);
        if (!err) err=pthread_create(&tid,&attr,fn,NULL);
        pthread_attr_destroy(&attr);
    }
    return err;
}

static _Atomic(const char *) owner_progress;
static const char *owner_pending;
#include "usbssd_port_owner.inc"

static void *owner_worker(void *unused)
{
    (void)unused;
    owner_pending=owner_watch();
    if ((lan_api.feature_flags&PILOT_FEATURE_LOG) && lan_api.log && lan_api.log->print) {
        char text[96];
        snprintf(text,sizeof text,"USBSSD_OWNER v072 result=%s",owner_pending);
        (void)lan_api.log->print(text);
    }
    atomic_store(&owner_progress,NULL);
    atomic_flag_clear(&g_busy);
    return NULL;
}

static const char *owner_click(void)
{
    const char *label=atomic_load(&owner_progress);
    if (label) return label;
    if (atomic_flag_test_and_set(&g_busy)) return "Busy";
    lan_confirm=-1;
    SsdReply reply={0};
    if (owner_pending) { label=owner_pending; owner_pending=NULL; }
    else if (!lan_api.memory_read || !(lan_api.feature_flags&PILOT_FEATURE_APPFW_MEMORY)) label="Need AP reader";
    else if (photo_attached() || usbssd_query(&reply)!=-ENOENT) label="Check SSD owner";
    else {
        atomic_store(&owner_progress,"Watch: start LAN");
        if (!usb_start_worker(owner_worker)) return "Watch: start LAN";
        atomic_store(&owner_progress,NULL);
        label="Trace unavailable";
    }
    atomic_flag_clear(&g_busy);
    return label;
}

static const char *lan_click(void)
{
    const char *label=atomic_load(&lan_progress);
    if (label) return label;
    if (atomic_flag_test_and_set(&g_busy)) return "Busy";
    long long now=tick();
    if (lan_pending) {
        label=lan_pending; lan_pending=NULL;
    } else if (now<0 || !lan_api.memory_read || !(lan_api.feature_flags&PILOT_FEATURE_APPFW_MEMORY)) {
        lan_confirm=-1; label="Need AP reader";
    } else if (lan_confirm<0 || now<lan_confirm || now-lan_confirm>8000) {
        lan_confirm=now; label="3x RO? Click again";
    } else {
        lan_confirm=-1;
        SsdReply reply={0};
        if (photo_attached() || usbssd_query(&reply)!=-ENOENT) label="Check SSD owner";
        else {
            atomic_store(&lan_progress,"Checking USB");
            int err=usb_start_worker(lan_worker);
            if (!err) return "Checking USB";
            atomic_store(&lan_progress,NULL);
            label="Test unavailable";
        }
    }
    atomic_flag_clear(&g_busy);
    return label;
}
