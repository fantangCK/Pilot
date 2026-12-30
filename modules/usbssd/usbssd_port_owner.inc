/* FX30 6.01, based on Pilot by Himpq and contributors (https://github.com/Himpq/Pilot).
 * Passive Hotplug arbitration. No constructor calls, commands or role writes.
 * See hotplug-evidence.md. Zero slots are NOT a lease or an UNBIND receipt. */
typedef struct {
    uintptr_t base,object;
    unsigned active,bind;
    uint32_t net_index,net_target,net_mask,net_mode;
} HotplugView;

static int owner_image(struct dl_phdr_info *info,size_t size,void *ctx)
{
    (void)size;
    uintptr_t *base=ctx;
    if (!info->dlpi_name || !strstr(info->dlpi_name,"libObj.so")) return 0;
    const ElfW(Phdr) *p=info->dlpi_phdr;
    if (*base || strcmp(info->dlpi_name,"/usr/lib/libObj.so") ||
        !pointer_ok(info->dlpi_addr) || !p || info->dlpi_phnum!=6 ||
        p[0].p_type!=PT_LOAD || p[0].p_flags!=(PF_R|PF_X) || p[0].p_vaddr || p[0].p_offset ||
        p[0].p_filesz!=0x2405bd || p[0].p_memsz!=0x2405bd ||
        p[1].p_type!=PT_LOAD || p[1].p_flags!=(PF_R|PF_W) || p[1].p_vaddr!=0x250aa8 ||
        p[1].p_offset!=0x240aa8 || p[1].p_filesz!=0x7d220 || p[1].p_memsz!=0x82188) return 1;
    *base=info->dlpi_addr;
    return 0;
}

static int owner_code(int fd,uintptr_t base)
{
    static const Guard words[]={
        {0x1b774c,0xf00008d3},{0x1b7750,0x912fa260},{0x1b7758,0x08dffc01},
        {0x1b775c,0xf00008d4},{0x1b776c,0xd2807200},{0x1b7778,0x97ffff52},
        {0x1b7780,0xf905fa95},{0x1b7788,0xf945fa80},{0x1b74d0,0x52801914},
        {0x1b74f4,0x79000014},{0x1b74f8,0x900001e0},{0x1b74fc,0x91016800},
        {0x1b7504,0xf9000660},{0x1b6ed4,0x91054260},{0x1b6ed8,0xd2800f02},
        {0x1b6ee8,0x97fa7c06},{0x1b7e38,0x52800280},{0x1b7e40,0x9ba056c0},
        {0x1b7e44,0x39002001},{0x1b85fc,0xd2800282},{0x1b8600,0x9b024c00},
        {0x1b8604,0x3905601f},{0x1b7c80,0x3904f041},{0x1b84fc,0x3904f05f},
        {0x1b86dc,0x52800280},{0x1b86e0,0x91054261},{0x1b86ec,0xb8206837},
        {0x1b86f8,0xb9000680},{0x1b8704,0xb9000e80},{0x1b8710,0xb9001280}
    };
    char name[sizeof "htplg.stop"];
    return CHECK_CODE(fd,base,words)==1 && copy_self(fd,name,base+0x1f305a,sizeof name) &&
        !memcmp(name,"htplg.stop",sizeof name);
}

static int owner_flags(int fd,uintptr_t base,HotplugView *out)
{
    uintptr_t cell[2],name;
    uint16_t id;
    unsigned char data[0x1c8-0x13c];
    if (!copy_self(fd,cell,base+0x2d2be8,sizeof cell) || cell[0]!=1 || !pointer_ok(cell[1]) ||
        !copy_self(fd,&id,cell[1],sizeof id) || id!=0xc8 ||
        !copy_self(fd,&name,cell[1]+8,sizeof name) || name!=base+0x1f305a ||
        !copy_self(fd,data,cell[1]+0x13c,sizeof data) || data[0]>1) return 0;
    unsigned mask=0;
    for (unsigned i=0;i<6;i++) {
        unsigned active=data[0x158-0x13c+i*0x14];
        if (active>1) return 0;
        mask|=active<<i;
    }
    uint32_t net[5];
    memcpy(net,data+(0x164-0x13c),sizeof net);
    *out=(HotplugView){base,cell[1],mask,data[0],net[0],net[1],net[3],net[4]};
    return 1;
}

static int owner_same(HotplugView a,HotplugView b)
{
    return a.base && a.object && a.base==b.base && a.object==b.object &&
           a.active==b.active && a.bind==b.bind && a.net_index==b.net_index &&
           a.net_target==b.net_target && a.net_mask==b.net_mask && a.net_mode==b.net_mode;
}

static HotplugView owner_view(void)
{
    uintptr_t base=0,end=0;
    HotplugView a={0},b={0};
    if (dl_iterate_phdr(owner_image,&base) || !base) return a;
    int fd=open("/proc/self/mem",O_RDONLY|O_CLOEXEC);
    if (fd<0) return a;
    int ok=owner_code(fd,base) && owner_flags(fd,base,&a) && owner_flags(fd,base,&b);
    close(fd);
    if (!ok || !owner_same(a,b) || dl_iterate_phdr(owner_image,&end) || base!=end) return (HotplugView){0};
    return a;
}

/* Ether and Tethering share (1,ffff,1). Registration is corroboration,
 * not a selector. Target is opaque, never logged or used for dispatch. */
static int owner_registered(const HotplugView *h)
{
    return h->net_target && h->net_index==1 && h->net_mask==0xffff && h->net_mode==1;
}
static int owner_foreign_ap(const LanView *v)
{
    const uint32_t *a=v->ap.value;
    return a[0]>1 || a[1]>2 || a[1]==1 || a[2]>3 || a[3] || a[4]>1 || a[5];
}

enum OwnerState { OWNER_UNKNOWN, OWNER_IDLE, OWNER_LAN, OWNER_STORAGE, OWNER_BIND, OWNER_OTHER, OWNER_MIXED, OWNER_BUSY, OWNER_RELEASING };
static enum OwnerState owner_state(const HotplugView *h,const LanView *v)
{
    if (!h->base || !h->object || h->active>63 || h->bind>1) return OWNER_UNKNOWN;
    if (h->active & (h->active-1)) return OWNER_MIXED;
    if (h->bind) return OWNER_BIND;
    if (h->active==1 || v->storage.state==HS_OPEN || v->storage.state==HS_OPEN_VALID) return OWNER_STORAGE;
    if ((v->arb.host & ~2u) || v->arb.count[0] || v->arb.count[1] ||
        usbssd_sink_cache(&v->port) || owner_foreign_ap(v)) return OWNER_OTHER;
    if (h->net_target && !owner_registered(h)) return OWNER_OTHER;
    if (h->active==2 && owner_registered(h) && !v->ap.value[0] && !v->ap.value[1] &&
        !v->ap.value[4] && v->arb.host==2 && v->arb.used==1 && v->arb.count[2]==1 &&
        !usbssd_arb_busy(&v->port,&v->arb) && v->usb.host_state==USBSSD_HOST_OBSERVED &&
        v->usb.vbus_pair && v->usb.vbus==1 && v->usb.bus_ok && v->usb.roots && !v->usb.changed) return OWNER_LAN;
    if (h->active==2) return OWNER_RELEASING;
    if (h->active) return OWNER_OTHER;
    if (!h->net_target && (v->storage.state==HS_EMPTY || v->storage.state==HS_ABSENT) && !idle_check(v) &&
        v->usb.vbus_pair && v->usb.parent_pm!=USB_PM_UNKNOWN && v->usb.controller_pm!=USB_PM_UNKNOWN)
        return OWNER_IDLE;
    return OWNER_BUSY;
}

static const char *const owner_labels[]={"Hotplug unknown","Idle; no lease","Native LAN","Storage active",
    "Bind requested","Native slot busy","Mixed owners","Port not clear","LAN transition"};

/* Relative sample times, not hardware edge timestamps. Only track releases
 * after a confirmed stock session. Reassertion invalidates that edge. */
enum { EDGE_SLOT, EDGE_CTRL, EDGE_MANAGER, EDGE_CACHE, EDGE_P1, EDGE_PM, EDGE_STORAGE, EDGE_NOTIFY, EDGE_DISK, EDGE_COUNT };
typedef struct { unsigned seen; long long ms[EDGE_COUNT]; } ReleaseEdges;
static void release_edges(ReleaseEdges *e,const HotplugView *h,const LanView *v,long long ms)
{
    const int clear[EDGE_COUNT]={
        !h->active && !h->bind, !v->arb.host, !v->arb.used && !v->arb.count[2],
        usbssd_power_cache_clear(&v->port), v->usb.vbus_pair && v->usb.vbus==0,
        v->usb.parent_control==USB_CTRL_AUTO && v->usb.controller_control==USB_CTRL_AUTO,
        v->storage.state==HS_EMPTY || v->storage.state==HS_ABSENT, !h->net_target,
        v->usb.disk_state==USBSSD_DISK_NONE && v->usb.bus_ok && !v->usb.devices
    };
    for (unsigned i=0;i<EDGE_COUNT;i++) {
        if (!clear[i]) e->seen&=~(1u<<i);
        else if (!(e->seen&(1u<<i))) { e->seen|=1u<<i; e->ms[i]=ms; }
    }
}
static long long edge_time(const ReleaseEdges *e,unsigned i)
{
    return e->seen&(1u<<i) ? e->ms[i] : -1;
}

/* Two stable LAN observations followed by two clear ones. A changed object,
 * unreadable sample or competing owner invalidates this observation sequence. */
typedef struct { uintptr_t base,object; unsigned lan,idle; uint32_t target; } OwnerTrace;
static int owner_step(OwnerTrace *t,HotplugView h,enum OwnerState state)
{
    if (state==OWNER_UNKNOWN || state==OWNER_OTHER || state==OWNER_MIXED ||
        state==OWNER_STORAGE || state==OWNER_BIND || (t->target && h.net_target && t->target!=h.net_target) ||
        t->base!=h.base || t->object!=h.object)
        *t=(OwnerTrace){.base=h.base,.object=h.object};
    if (state==OWNER_LAN) { t->target=h.net_target; if (t->lan<2) t->lan++; }
    else if (t->lan<2) t->lan=0;
    if (state==OWNER_IDLE && t->lan==2) t->idle++; else t->idle=0;
    return t->idle>=2;
}

/* A mixed USB snapshot can coincide with the native Host stop. Do not
 * stitch across object replacement, a new requester, or unreadable memory.
 * A qualified gap preserves only the historical LAN observations. */
static int owner_gap(const OwnerTrace *t,HotplugView a,HotplugView b,const LanView *v)
{
    if (t->lan!=2 || !a.object || !a.base || t->base!=a.base || t->object!=a.object ||
        a.base!=b.base || a.object!=b.object || a.bind || b.bind ||
        (a.net_target && a.net_target!=t->target) || (b.net_target && b.net_target!=t->target) ||
        (a.active & ~2u) || (b.active & ~2u) || (v->arb.host & ~2u) ||
        v->arb.count[0] || v->arb.count[1] || usbssd_sink_cache(&v->port) ||
        v->storage.state==HS_OPEN || v->storage.state==HS_OPEN_VALID ||
        owner_foreign_ap(v)) return 0;
    return (a.net_target && !b.net_target && a.active==b.active) ||
           (a.active==2 && !b.active) || (a.active==b.active && v->usb.changed);
}

/* First observations since the last verified idle baseline. A missing
 * baseline never creates a synthetic startup from an already lit drive. */
typedef struct { ReleaseEdges edges; uintptr_t base,object; uint32_t target; int armed; unsigned gaps; } StartTrace;
static void start_observe(StartTrace *t,HotplugView h,const LanView *v,enum OwnerState state,long long ms)
{
    if (state==OWNER_IDLE) {
        *t=(StartTrace){.base=h.base,.object=h.object,.armed=1};
        return;
    }
    if (!t->armed) return;
    if (state==OWNER_UNKNOWN && h.base==t->base && h.object==t->object && !h.bind &&
        !(h.active & ~2u) && !owner_foreign_ap(v) && (!h.net_target || !t->target || h.net_target==t->target) &&
        !usbssd_sink_cache(&v->port) && t->gaps<2) {
        t->edges=(ReleaseEdges){0}; t->gaps++; return;
    }
    if (state==OWNER_UNKNOWN || state==OWNER_MIXED || state==OWNER_OTHER || state==OWNER_STORAGE ||
        state==OWNER_BIND || h.base!=t->base || h.object!=t->object ||
        (t->target && h.net_target && t->target!=h.net_target)) { *t=(StartTrace){0}; return; }
    if (h.net_target) t->target=h.net_target;
    const int set[EDGE_COUNT]={h.active==2,v->arb.host==2,v->arb.used==1 && v->arb.count[2]==1,
        usbssd_ps1008_power(&v->port),v->usb.vbus_pair && v->usb.vbus==1,
        v->usb.parent_control==USB_CTRL_AUTO && v->usb.controller_control==USB_CTRL_ON,
        v->storage.state==HS_VALID,owner_registered(&h),v->geometry && ps1008_disk(&v->usb)};
    for (unsigned i=0;i<EDGE_COUNT;i++) if (set[i] && !(t->edges.seen&(1u<<i))) {
        t->edges.seen|=1u<<i; t->edges.ms[i]=ms;
    }
}

static void owner_report_edges(const char *kind,const ReleaseEdges *edges,unsigned gaps)
{
    if (!(lan_api.feature_flags&PILOT_FEATURE_LOG) || !lan_api.log || !lan_api.log->print) return;
    char text[224];
    snprintf(text,sizeof text,"USBSSD_OWNER v072 %s_ms slot=%lld ctrl=%lld mgr=%lld cache=%lld P1=%lld pm=%lld hs=%lld notify=%lld disk=%lld gaps=%u",kind,
        edge_time(edges,EDGE_SLOT),edge_time(edges,EDGE_CTRL),edge_time(edges,EDGE_MANAGER),
        edge_time(edges,EDGE_CACHE),edge_time(edges,EDGE_P1),edge_time(edges,EDGE_PM),
        edge_time(edges,EDGE_STORAGE),edge_time(edges,EDGE_NOTIFY),edge_time(edges,EDGE_DISK),gaps);
    (void)lan_api.log->print(text);
}

static const char *owner_watch(void)
{
    long long start=tick(),last=start;
    OwnerTrace trace={0};
    StartTrace startup={0};
    ReleaseEdges edges={0};
    unsigned gaps=0;
    char previous[320]={0};
    const char *label="No sample";
    for (unsigned i=0;i<100;i++) {
        long long now=tick();
        if (start<0 || now<last || now-last>2000) return "Trace clock gap";
        if (now-start>=45000) break;
        last=now;
        LanView v={0};
        HotplugView h=owner_view();
        int ok=sample(&lan_api,&v);
        storage_view(&v.storage);
        HotplugView end=owner_view();
        int stable=owner_same(h,end);
        enum OwnerState state=ok && stable ? owner_state(&h,&v) : OWNER_UNKNOWN;
        if (state==OWNER_UNKNOWN && gaps<2 && owner_gap(&trace,h,end,&v)) {
            state=OWNER_RELEASING; gaps++; edges=(ReleaseEdges){0};
        }
        label=state==OWNER_UNKNOWN && !ok && stable ? "USB sample unknown" : owner_labels[state];
        atomic_store(&owner_progress,label);
        long long finish=tick();
        if (finish<now || finish-now>1500 || finish-start>=45000) return "Trace time limit";
        char line[320];
        snprintf(line,sizeof line,"ok=%d hp=%d slots=%x bind=%u reg=%d hs=%d host=%x mgr=%u/%u P1=%d pair=%d roots=%u pm=%c/%c cache=%u/%u/%u idle=%d ap=%u/%u/%u/%u/%u/%u %s",
            ok,stable,h.active,h.bind,owner_registered(&h),v.storage.state,v.arb.host,v.arb.used,v.arb.count[2],v.usb.vbus,v.usb.vbus_pair,(unsigned)v.usb.roots,
            usbssd_pm_letter(v.usb.parent_pm),usbssd_pm_letter(v.usb.controller_pm),
            v.port.type,v.port.data,v.port.power,ok ? idle_check(&v) : -99,v.ap.value[0],v.ap.value[1],
            v.ap.value[2],v.ap.value[3],v.ap.value[4],v.ap.value[5],label);
        if (strcmp(previous,line) && (lan_api.feature_flags&PILOT_FEATURE_LOG) && lan_api.log && lan_api.log->print) {
            char text[368];
            snprintf(text,sizeof text,"USBSSD_OWNER v072 +%lldms %s",finish-start,line);
            (void)lan_api.log->print(text);
            strcpy(previous,line);
        }
        unsigned prior=trace.lan;
        if (prior<2) {
            if (!stable && (end.base!=h.base || end.object!=h.object || end.bind || (end.active & ~2u) ||
                (end.net_target && h.net_target && end.net_target!=h.net_target))) startup=(StartTrace){0};
            start_observe(&startup,h,&v,state,finish-start);
        }
        int done=owner_step(&trace,h,state);
        if (prior==2 && trace.lan!=2) { startup=(StartTrace){0}; edges=(ReleaseEdges){0}; gaps=0; }
        if (prior==2 && state!=OWNER_LAN) startup=(StartTrace){0};
        if (prior==2 && state==OWNER_LAN && startup.armed) {
            unsigned before=startup.edges.seen;
            start_observe(&startup,h,&v,state,finish-start);
            if (startup.edges.seen!=before) owner_report_edges("start",&startup.edges,startup.gaps);
        }
        if (prior<2 && trace.lan==2) owner_report_edges(startup.armed ? "start" : "no_baseline",&startup.edges,startup.gaps);
        if (trace.lan<2) { edges=(ReleaseEdges){0}; gaps=0; }
        else if (ok && stable) release_edges(&edges,&h,&v,finish-start);
        if (done) {
            owner_report_edges("clear",&edges,gaps);
            return gaps ? "Idle after gap" : "LAN to idle seen";
        }
        int transition=trace.lan==2 ? state!=OWNER_LAN : startup.armed && state!=OWNER_IDLE;
        usleep(transition ? 100000 : 500000);
    }
    if (trace.lan==2) owner_report_edges("clear",&edges,gaps);
    return trace.lan==2 ? "Idle not confirmed" : label;
}
