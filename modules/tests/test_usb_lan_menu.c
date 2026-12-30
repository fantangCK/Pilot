/* Only exercise UI state; never start a real device worker. */
#define PILOT_USBSSD_LAN_RO 1
#define USBSSD_FIXTURE 1
#define USB_LAN_FIXTURE 1
#include "../usbssd/pilot_usbssd.c"
#include <assert.h>
#include <stdlib.h>
#include "test_usb_lan_stock.inc"
#include <sys/mman.h>
#define DIR FIXTURE_DIR_LBA
#include "test_usbssd_exfat_image.inc"
#undef DIR
#include "test_usbssd_gpt_image.inc"

static PilotStatus dummy_read(uintptr_t a,void *p,size_t len)
{
    (void)a; (void)p; (void)len;
    return PILOT_STATUS_INVALID_ARGUMENT;
}

static PilotStatus capture_report(const char *msg)
{
    assert(strstr(msg,"passes=2 ms=500/1200/-1 sectors=104/104/0 poll_max_ms=600 result=Poll gap 2/3"));
    return PILOT_STATUS_OK;
}

static void owner_tests(void)
{
    const char *file=getenv("PILOT_TEST_USB_OBJ");
    if (file) {
        int fd=open(file,O_RDONLY); assert(fd>=0 && owner_code(fd,0) && !owner_code(fd,4));
        ElfW(Phdr) ph[6];
        assert(copy_self(fd,ph,64,sizeof ph)); close(fd);
        struct dl_phdr_info map={.dlpi_name="/usr/lib/libObj.so",.dlpi_addr=0x10000,.dlpi_phnum=6,.dlpi_phdr=ph};
        uintptr_t base=0;
        assert(!owner_image(&map,sizeof map,&base) && base==map.dlpi_addr);
        assert(owner_image(&map,sizeof map,&base));
        base=0; ph[1].p_memsz--; assert(owner_image(&map,sizeof map,&base));
    }
    int fd=memfd_create("hotplug",MFD_CLOEXEC); assert(fd>=0);
    const uintptr_t base=0x10000,obj=0x400000;
    uintptr_t cell[]={1,obj},tag=base+0x1f305a;
    uint16_t id=0xc8;
    unsigned char flags[0x1c8]={0};
    memcpy(flags,&id,sizeof id); memcpy(flags+8,&tag,sizeof tag);
    assert(pwrite(fd,cell,sizeof cell,base+0x2d2be8)==sizeof cell);
    HotplugView h={0},updated={0};
    LanView v=stock_ssd();
    assert(owner_state(&h,&v)==OWNER_UNKNOWN);
    for (unsigned i=0;i<=64;i++) {
        for (unsigned j=0;j<6;j++) flags[0x158+j*0x14]=(i>>j)&1;
        flags[0x154]=7; /* target registration does not activate a slot */
        if (i==64) flags[0x158]=2;
        assert(pwrite(fd,flags,sizeof flags,obj)==sizeof flags);
        if (i==64) { assert(!owner_flags(fd,base,&updated)); break; }
        assert(owner_flags(fd,base,&updated) && updated.active==i && !updated.bind);
        assert(!owner_same(h,updated)); h=updated;
        if (i&(i-1)) assert(owner_state(&h,&v)==OWNER_MIXED);
    }
    uint32_t net[5]={1,123,1,0xffff,1};
    flags[0x158]=0; memcpy(flags+0x164,net,sizeof net);
    assert(pwrite(fd,flags,sizeof flags,obj)==sizeof flags && owner_flags(fd,base,&h));
    assert(owner_registered(&h) && h.active==2 && h.net_target==123);
    close(fd);
    v.usb.vbus_pair=1; assert(owner_state(&h,&v)==OWNER_LAN);
    v.ap.value[1]=1; assert(owner_state(&h,&v)==OWNER_OTHER); v.ap.value[1]=0;
    v.ap.value[3]=2; assert(owner_state(&h,&v)==OWNER_OTHER); v.ap.value[3]=0;
    h.net_mask=0; assert(owner_state(&h,&v)==OWNER_OTHER); h.net_mask=0xffff;
    updated=h; updated.net_target++; assert(!owner_same(updated,h));
    OwnerTrace session={0};
    assert(!owner_step(&session,h,OWNER_LAN) && !owner_step(&session,updated,OWNER_LAN) && session.lan==1);
    HotplugView network=h; LanView running=v;
    h.net_target=0; assert(owner_state(&h,&v)!=OWNER_LAN);
    h.bind=1; assert(owner_state(&h,&v)==OWNER_BIND); h.bind=0;
    v.arb.host=0; assert(owner_state(&h,&v)!=OWNER_LAN);
    h.active=1; assert(owner_state(&h,&v)==OWNER_STORAGE);
    h.active=0;
    v=(LanView){.ap={{1,2,0,0,0,0}},.stby=1,.usb={.host_state=USBSSD_HOST_GADGET,
        .udc=UDC_IDLE,.bus_ok=1,.disk_state=USBSSD_DISK_NONE,
        .parent_control=USB_CTRL_AUTO,.controller_control=USB_CTRL_AUTO}};
    assert(owner_state(&h,&v)!=OWNER_IDLE);
    v.storage.state=HS_VALID; assert(owner_state(&h,&v)!=OWNER_IDLE);
    v.storage.state=HS_EMPTY; assert(owner_state(&h,&v)!=OWNER_IDLE);
    v.usb.vbus_pair=1; v.usb.parent_pm=v.usb.controller_pm=USB_PM_ACTIVE;
    assert(owner_state(&h,&v)==OWNER_IDLE);
    StartTrace start={0};
    start_observe(&start,network,&running,OWNER_LAN,1); assert(!start.edges.seen);
    start_observe(&start,h,&v,OWNER_IDLE,10);
    start_observe(&start,network,&v,OWNER_RELEASING,25);
    start_observe(&start,network,&running,OWNER_LAN,55);
    assert(edge_time(&start.edges,EDGE_NOTIFY)==25 && edge_time(&start.edges,EDGE_SLOT)==25);
    assert(edge_time(&start.edges,EDGE_P1)==55 && edge_time(&start.edges,EDGE_CTRL)==55);
    assert(edge_time(&start.edges,EDGE_DISK)==55);
    start_observe(&start,network,&running,OWNER_UNKNOWN,60);
    assert(start.armed && start.gaps==1 && !start.edges.seen);
    start_observe(&start,updated,&running,OWNER_LAN,80); assert(!start.armed);
    ReleaseEdges edges={0};
    v.port.power=2; v.usb.vbus=1; release_edges(&edges,&h,&v,120);
    assert(edge_time(&edges,EDGE_CTRL)==120 && edge_time(&edges,EDGE_CACHE)==-1);
    v.usb.vbus=0; release_edges(&edges,&h,&v,160);
    v.port.power=0; release_edges(&edges,&h,&v,200);
    assert(edge_time(&edges,EDGE_P1)==160 && edge_time(&edges,EDGE_CACHE)==200);
    v.usb.vbus_pair=0; release_edges(&edges,&h,&v,230); assert(edge_time(&edges,EDGE_P1)==-1);
    v.usb.vbus_pair=1; release_edges(&edges,&h,&v,240); assert(edge_time(&edges,EDGE_P1)==240);
    v.usb.vbus=1; assert(owner_state(&h,&v)!=OWNER_IDLE);
    OwnerTrace t={0};
    assert(!owner_step(&t,h,OWNER_LAN) && !owner_step(&t,h,OWNER_LAN));
    assert(!owner_step(&t,h,OWNER_IDLE)); h.object+=8;
    assert(!owner_step(&t,h,OWNER_IDLE) && !t.lan);
    assert(!owner_step(&t,h,OWNER_LAN) && !owner_step(&t,h,OWNER_LAN));
    assert(!owner_step(&t,h,OWNER_MIXED) && !t.lan);
    assert(!owner_step(&t,h,OWNER_LAN) && !owner_step(&t,h,OWNER_LAN));
    HotplugView lan=h; lan.active=2;
    assert(owner_gap(&t,lan,h,&v) && !owner_gap(&t,h,lan,&v));
    v.usb.changed=1; assert(owner_gap(&t,h,h,&v));
    v.storage.state=HS_OPEN; assert(!owner_gap(&t,lan,h,&v));
    v.storage.state=HS_EMPTY; lan.bind=1; assert(!owner_gap(&t,lan,h,&v));
    lan.bind=0; lan.object+=8; assert(!owner_gap(&t,lan,h,&v));
    assert(!owner_step(&t,h,OWNER_RELEASING) && t.lan==2 && !t.idle);
    assert(!owner_step(&t,h,OWNER_BUSY) && !owner_step(&t,h,OWNER_IDLE) && owner_step(&t,h,OWNER_IDLE));
    PilotUiOption *host=&usbssd_options[PHOTO_ROW-2];
    assert(!strcmp(host->label,"USB Host Status"));
    host->on_change(host,NULL); assert(!strcmp(host->action_text,"Need AP reader"));
    owner_pending="LAN to idle seen";
    assert(!strcmp(owner_click(),"LAN to idle seen") && !owner_pending);
    puts("USB owner: image guards, 64 masks, binding, release sequence and UI passed");
}

int main(void)
{
    owner_tests();
    /* 600 ms observation + 1200 ms read used to trip the single 1500 ms guard. */
    assert(lan_interval(100,700,1500) && lan_interval(700,1900,2000));
    assert(lan_interval(1900,3400,1500) && !lan_interval(1900,3401,1500));
    assert(!lan_interval(700,2701,2000) && !lan_interval(700,699,2000));
    assert(!lan_interval(-1,0,1500));
    static const PilotLogApi logger={.print=capture_report};
    lan_api.log=&logger;lan_api.feature_flags=PILOT_FEATURE_LOG;
    timing=(LanTiming){.ms={500,1200,-1},.sectors={104,104,0},.max_poll=600,.completed=2};
    lan_report("Poll gap 2/3");
    LanView v=stock_ssd();
    assert(strcmp(lan_gate(&v),"ready"));
    v.storage=(HostStorageView){.base=0x10000,.object=0x20000,.state=HS_VALID};
    assert(!strcmp(lan_gate(&v),"ready") && lan_continuous(&v,&v));
    LanView x=v; x.usb.device_ino++; assert(!lan_continuous(&v,&x));
    x=v; x.usb.vbus=0; assert(!lan_continuous(&v,&x));
    x=v; x.usb.fsys_letter=-1; assert(!strcmp(lan_reason(&x),"2P: Fsys unknown"));
    x=v; x.quiet=0; assert(!strcmp(lan_reason(&x),"2P: I/O active"));
    read_owner=fixture_owner=v.storage;
    for (int state=HS_UNKNOWN;state<=HS_OPEN_VALID;state++) {
        if (state==HS_VALID) continue;
        x=v; x.storage.state=fixture_owner.state=state;
        assert(!registered_closed() && !lan_continuous(&v,&x));
    }
    fixture_owner=v.storage; fixture_owner.object++; assert(!registered_closed());
    writer=memfd_create("menu_ro",MFD_CLOEXEC);assert(writer>=0);gpt_image();
    char path[64]; snprintf(path,sizeof path,"/proc/self/fd/%d",writer);
    reader=open(path,O_RDONLY);assert(reader>=0);
    fixture_role=USBSSD_EXTCON_BOTH;deadline=tick()+2000;
    assert(!metadata_ok(reader,DISK,LEN) && !requests && io_error==EBUSY);
    fixture_owner=v.storage;reset_lan_pass();
    assert(metadata_ok(reader,DISK,LEN) && partition_ok && !io_error && sectors_read>90);
    const uint32_t crc=read_crc;
    const unsigned count=sectors_read;
    for (unsigned pass=1;pass<=2;pass++) {
        long long due=pass*30000LL;
        assert(!lan_pass_due(pass,due-1) && lan_pass_due(pass,due)==1);
        assert(lan_pass_due(pass,due+1500)<0);
        reset_lan_pass();
        assert(!requests && !partition_ok && !io_error);
        assert(metadata_ok(reader,DISK,LEN) && sectors_read==count && read_crc==crc);
    }
    assert(lan_pass_due(3,90000)<0);
    boot[112]=42;store(DATA,boot,S);reset_lan_pass();
    assert(metadata_ok(reader,DISK,LEN) && read_crc!=crc);
    assert(!close(reader) && !close(writer));
    PilotUiOption *disk=&usbssd_options[PHOTO_ROW-1];
    assert(!strcmp(disk->label,"USB Disk Status"));
    assert(!strcmp(disk->action_text,"PS1008 60s RO"));
    assert(!strcmp(lan_click(),"Need AP reader"));
    lan_api.feature_flags=PILOT_FEATURE_APPFW_MEMORY;
    lan_api.memory_read=dummy_read;
    disk->on_change(disk,NULL);
    assert(!strcmp(disk->action_text,"3x RO? Click again"));
    lan_confirm=tick()-8100;
    assert(!strcmp(lan_click(),"3x RO? Click again"));
    photo.dir=123;
    assert(!strcmp(lan_click(),"Check SSD owner") && lan_confirm<0);
    photo.dir=-1;
    assert(!atomic_flag_test_and_set(&g_busy));
    atomic_store(&lan_progress,"Reading PS1008");
    assert(!strcmp(lan_click(),"Reading PS1008"));
    lan_pending=lan_result("exfat_ok");
    atomic_store(&lan_progress,NULL);
    assert(!strcmp(lan_click(),"Busy"));
    atomic_flag_clear(&g_busy);
    disk->on_change(disk,NULL);
    assert(!strcmp(disk->action_text,"PS1008 2P exFAT OK") && !lan_pending);
    assert(!strcmp(lan_click(),"3x RO? Click again"));
    puts("USB-LAN menu: confirm, expiry, owner veto, busy and one-shot result passed");
}
