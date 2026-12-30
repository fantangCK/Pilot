/* Only exercise UI state; never start a real device worker. */
#define PILOT_USBSSD_LAN_RO 1
#define USBSSD_FIXTURE 1
#define USB_LAN_FIXTURE 1
#include "../usbssd/pilot_usbssd.c"
#include <assert.h>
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

int main(void)
{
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
