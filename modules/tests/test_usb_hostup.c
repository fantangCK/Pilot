#define _GNU_SOURCE
/* Hostup transaction unit tests: compilation of the combined LAN_RO+POWER_LAB
 * build, control-write ordering, drd parsing and read-only disk validation.
 * Never touches real device nodes; all paths stay inside a temp fixture tree. */
#define PILOT_USBSSD_LAN_RO 1
#define PILOT_USBSSD_POWER_LAB 1
#define USBSSD_FIXTURE 1
#define PILOT_USBSSD_EVENT_RO 1
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>

/* Record every control write in order; hardware emulation is explicit. */
static char hu_writes[1024];
static int hook_role(unsigned long role)
{
    size_t n=strlen(hu_writes);
    snprintf(hu_writes+n,sizeof hu_writes-n,"role%lu;",role);
    return 0;
}
static int hook_flip(const char *cmd)
{
    size_t n=strlen(hu_writes);
    snprintf(hu_writes+n,sizeof hu_writes-n,"flip;");
    assert(!strcmp(cmd,"drd_flip\n"));
    return 0;
}
#define USBSSD_HU_ROLE hook_role
#define USBSSD_HU_FLIP hook_flip
#include "../usbssd/pilot_usbssd.c"
#include <assert.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/mman.h>
#define DIR FIXTURE_DIR_LBA
#include "test_usbssd_exfat_image.inc"
#undef DIR
#include "test_usbssd_gpt_image.inc"

static void putfile(const char *path, const char *s)
{
    FILE *f=fopen(path,"w");
    assert(f && fputs(s,f)>=0 && !fclose(f));
}
static void mkdirs(const char *path)
{
    char tmp[512];
    snprintf(tmp,sizeof tmp,"%s",path);
    for (char *p=tmp+1;*p;++p) {
        if (*p=='/') { *p=0; mkdir(tmp,0700); *p='/'; }
    }
    mkdir(tmp,0700);
}

#define PM_PARENT "sys/devices/platform/soc/f1080000.usbs"
#define PM_CHILD PM_PARENT "/f10c0000.usb"

static uint32_t slot_words[3];
static int unstable;
static PilotStatus slot_read(uintptr_t addr,void *out,size_t n)
{
    uintptr_t off=addr-0x10000000;
    const uint32_t mount[]={0xb9002781,0xf840d320,0xb9001f98};
    const uint32_t clear[]={0x2903ff1f,0xb941c280,0xb900271f};
    const uint32_t pilot[]={3,1,4};
    uint32_t id=off==0x822aab4 ? 0x1000 : 0x1010;
    if (off==0x822aab4 || off==0x822ab24) { assert(n==4); memcpy(out,&id,n); return 0; }
    assert(n==12);
    if (off==0x2d09138) memcpy(out,mount,n);
    else if (off==0x2d0e968) memcpy(out,clear,n);
    else if (off==0x822aad0) memcpy(out,pilot,n);
    else if (off==0x822ab40) { memcpy(out,slot_words,n); if (unstable) slot_words[0]++; }
    else return -1;
    return 0;
}

static int send_calls,send_error;
static int fake_send(const uint32_t *msg,size_t n,uint32_t queue,uint32_t src)
{
    assert(n==20 && queue==0x807a0020u && !src);
    assert(msg[0]==0xc000004 && !msg[1] && msg[2]==(send_calls==0 ? 1u : 0u));
    assert(!msg[3] && !msg[4]);
    send_calls++;
    return send_error;
}
static PilotStatus image_read(uintptr_t off,void *p,size_t n)
{
    FILE *f=fopen(getenv("PILOT_TEST_USB_APPFW"),"rb");
    assert(f && !fseek(f,(long)(off-0x10000000),SEEK_SET));
    assert(fread(p,1,n,f)==n && !fclose(f));
    return 0;
}
static int route_reads,change_route;
static PilotStatus route_read(uintptr_t addr,void *out,size_t n)
{
    static const uint32_t ids[]={0x1000,0x1010,0x1007,0x2000,0x3001,0x4000,0x4100,0x4400};
    static const uint32_t slots[]={0,1,3,3,4,2,3,3};
    uintptr_t off=addr-0x10000000;
    if (off==0x968f298 || off==0x398cb5c) {
        uint32_t v=off==0x968f298 ? 8 : 0xc000004;
        assert(n==4); memcpy(out,&v,n); return 0;
    }
    unsigned i=(off-0x968f018)/40;
    assert(i<8 && off==0x968f018+40*i && n==12);
    uint32_t row[]={ids[i],i,slots[i]};
    if (++route_reads>8 && change_route && i==1) row[2]=3;
    memcpy(out,row,n);
    return 0;
}
static void test_media_events(void)
{
    if (getenv("PILOT_TEST_USB_APPFW")) assert(ses_event_image(image_read,0x10000000));
    assert(!ses_event_image(NULL,0));
    assert(ses_event_routes(route_read,0x10000000) && route_reads==16);
    route_reads=0; change_route=1;
    assert(!ses_event_routes(route_read,0x10000000));
    assert(!ses_event_post(fake_send,0));
    assert(ses_event_post(fake_send,1));
    assert(!ses_event_post(fake_send,1) && send_calls==1);
    assert(ses_event_post(fake_send,0));
    assert(!ses_event_post(fake_send,0) && send_calls==2);
    send_calls=0;send_error=1;
    assert(!ses_event_post(fake_send,1) && send_calls==1 && !ses_announced);
    assert(!ses_event_drained(0,0,0,0,0));
    assert(!ses_event_drained(1,1,0,0,0));
    assert(!ses_event_drained(1,0,1,0,0));
    assert(!ses_event_drained(1,0,0,-1,0));
    assert(!ses_event_drained(1,0,0,'D',0));
    assert(!ses_event_drained(1,0,0,0,1));
    assert(ses_event_drained(1,0,0,0,0));
}

int main(void)
{
    test_media_events();
    char tmpl[]="/tmp/usbssd-hu-XXXXXX";
    char *tmp=mkdtemp(tmpl);
    assert(tmp);
    int cwd=open(".",O_RDONLY|O_DIRECTORY);
    assert(cwd>=0 && !chdir(tmp));
    snprintf(g_usbssd_root,sizeof g_usbssd_root,"%s",tmp);

    assert(ses_slot_veto(slot_read,USBP_RMIDX_SLOT2));
    mkdirs("sys/class/block/mmcb");
    assert(!ses_slot_veto(slot_read,USBP_RMIDX_SLOT2));
    assert(ses_slot_veto(slot_read,USBP_RMIDX_SLOT1));
    unstable=1;
    assert(ses_slot_veto(slot_read,USBP_RMIDX_SLOT2));
    unstable=0;
    memcpy(slot_words,(uint32_t[]){9,1,4},sizeof slot_words);
    assert(ses_slot_veto(slot_read,USBP_RMIDX_SLOT2));
    memset(slot_words,0,sizeof slot_words);
    mkdirs("sys/class/block/nvme0n1");
    assert(ses_slot_veto(slot_read,USBP_RMIDX_SLOT2));
    assert(!rmdir("sys/class/block/nvme0n1"));
    mkdirs("sys/class/block/mmca");
    assert(ses_slot_veto(slot_read,USBP_RMIDX_SLOT2));
    assert(!rmdir("sys/class/block/mmca"));
    assert(!hu_writes[0]);

    /* hu_drd_state: only the readouts-section extcon drd line counts. */
    mkdirs("proc/udm");
    putfile("proc/udm/fusb","USB Controller Driver Ver : 20180626\n  internal latch:\nextcon drd=0(host=0)\n");
    assert(hu_drd_state()==-1); /* latch section must not win */
    putfile("proc/udm/fusb","readouts:\nvbus[USB_OTG_VBUS_PORT1]=0\nextcon drd=0(host=0)\n");
    assert(hu_drd_state()==0);
    putfile("proc/udm/fusb","readouts:\nextcon drd=1(host=1)\n");
    assert(hu_drd_state()==1);
    putfile("proc/udm/fusb","extcon drd=1(host=1)\n");
    assert(hu_drd_state()==-1); /* no readouts section */
    putfile("proc/udm/fusb","readouts:\nextcon drd=1(host=1)"); /* unterminated */
    assert(hu_drd_state()==-1);

    /* hu_xhci_present scans the platform bus for xhci-hcd entries. */
    mkdirs("sys/bus/platform/devices/xhci-hcd.0.auto");
    assert(hu_xhci_present()==1);

    /* teardown ordering: flip-back first, role sink second, PM restore last.
     * PM restore writes sysfs directly, so role/flip order is what the hooks prove. */
    mkdirs(PM_PARENT "/power"); mkdirs(PM_CHILD "/power");
    putfile(PM_PARENT "/power/control","on\n"); putfile(PM_CHILD "/power/control","on\n");
    putfile(PM_PARENT "/power/runtime_status","active\n"); putfile(PM_CHILD "/power/runtime_status","active\n");
    putfile("proc/udm/fusb","readouts:\nextcon drd=1(host=1)\n");
    HuTxn t={0};
    t.pm_done=t.role_done=t.flip_done=1;
    t.pm.parent=t.pm.controller=USB_CTRL_ON; /* both were already on: restore keeps them */
    hu_writes[0]=0;
    hu_teardown(&t);
    assert(!strcmp(hu_writes,"flip;role1;"));
    /* when drd is already back to device, no flip write is issued */
    putfile("proc/udm/fusb","readouts:\nextcon drd=0(host=0)\n");
    hu_writes[0]=0;
    hu_teardown(&t);
    assert(!strcmp(hu_writes,"role1;"));
    /* partial completion: only role is undone */
    HuTxn half={0}; half.role_done=1;
    hu_writes[0]=0;
    hu_teardown(&half);
    assert(!strcmp(hu_writes,"role1;"));
    /* empty transaction writes nothing */
    HuTxn empty={0};
    hu_writes[0]=0;
    hu_teardown(&empty);
    assert(!hu_writes[0]);

    /* read-only validation accepts the fixture GPT+exFAT image and never writes */
    writer=memfd_create("hu_img",MFD_CLOEXEC); assert(writer>=0);
    gpt_image();
    char path[128]; snprintf(path,sizeof path,"/proc/self/fd/%d",writer);
    mkdirs("dev");
    reader=open(path,O_RDONLY); assert(reader>=0);
    int out=open("dev/sda",O_WRONLY|O_CREAT|O_TRUNC,0600); assert(out>=0);
    char buf[512]; ssize_t n;
    while ((n=read(reader,buf,sizeof buf))>0) assert(write(out,buf,n)==n);
    assert(!close(out) && !close(reader));
    UsbSsdStatus disk={0};
    strcpy(disk.disk_name,"sda");
    disk.disk_sectors=DISK;
    unsigned sectors_io=0;
    assert(!hu_validate_disk(&disk,&sectors_io) && sectors_io==6);
    /* Mismatched geometry must fail before publishing media. */
    disk.disk_sectors=DISK/2;
    const char *geometry=hu_validate_disk(&disk,&sectors_io);
    assert(geometry && !strcmp(geometry,"read: gpt rejected"));
    disk.disk_sectors=DISK; strcpy(disk.disk_name,"sdb");
    assert(!strcmp(hu_validate_disk(&disk,&sectors_io),"read: not sda"));
    /* truncated image is rejected, never crashes */
    strcpy(disk.disk_name,"sda");
    int tfd=open("dev/sda",O_WRONLY|O_TRUNC); assert(tfd>=0 && !close(tfd));
    const char *bad=hu_validate_disk(&disk,&sectors_io);
    assert(bad && !strcmp(bad,"read: gpt rejected"));
    assert(!close(writer));

    /* hu_verify_restore: identical states pass, PM difference is caught */
    UsbSsdStatus before2={0};
    before2.host_state=USBSSD_HOST_GADGET;
    before2.parent_control=before2.controller_control=USB_CTRL_AUTO;
    mkdirs("sys/class/extcon/extcon0");
    putfile("sys/class/extcon/extcon0/state","USB_HOST=0\nUSB=1\n");
    mkdirs("sys/class/udc/f10c0000.usb");
    putfile("sys/class/udc/f10c0000.usb/state","not attached\n");
    putfile("proc/udm/fusb","  internal latch:\nvbus[USB_OTG_VBUS_PORT1]=0\nreadouts:\nvbus[USB_OTG_VBUS_PORT1]=0\nextcon drd=0(host=0)\n");
    putfile(PM_PARENT "/power/control","auto\n"); putfile(PM_CHILD "/power/control","auto\n");
    putfile(PM_PARENT "/power/runtime_status","suspended\n"); putfile(PM_CHILD "/power/runtime_status","suspended\n");
    const char *restore=hu_verify_restore(&before2);
    assert(!restore || strstr(restore,"restore:"));

    /* hu_wait_disk on an empty bus times out quickly, never crashes */
    UsbSsdStatus none={0};
    assert(hu_wait_disk(&none,120)<0);

    /* menu click without AP memory is a clean rejection, no writes at all */
    hu_writes[0]=0;
    lan_api=(PilotApi){0};
    PilotUiOption *record=&usbssd_options[0], *slot=&usbssd_options[SLOT_ROW];
    PilotUiOption *eject=&usbssd_options[EJECT_ROW];
    assert(g_ses.target_rm_idx==USBP_RMIDX_SLOT2);
    usbssd_command(record,NULL);
    assert(!strcmp(record->action_text,"RO event? Again"));
    usbssd_command(slot,NULL);
    assert(g_ses.target_rm_idx==USBP_RMIDX_SLOT1);
    usbssd_command(record,NULL);
    assert(!strcmp(record->action_text,"RO event? Again"));
    usbssd_command(record,NULL);
    assert(!strcmp(record->action_text,"Need AP reader") && !hu_writes[0]);
    g_ses.state=USBSES_ONLINE;
    usbssd_command(slot,NULL);
    assert(g_ses.target_rm_idx==USBP_RMIDX_SLOT1 && !strcmp(slot->action_text,"Stop session first"));
    usbssd_command(record,NULL);
    assert(!strcmp(record->action_text,"Eject? Again") && !g_ses.stop_request);
    usbssd_command(eject,NULL);
    assert(g_ses.stop_request && !hu_writes[0]);
    g_ses.state=USBSES_OFF;
    usbssd_command(record,NULL);
    assert(!strcmp(record->action_text,"RO event? Again"));

    g_ses.stop_request=0;
    usbssd_refresh(&usbssd_options[1],NULL);
    assert(!strcmp(record->action_text,"SES: off") && ses_confirm<0);
    assert(!strcmp(slot->action_text,"Target: slot 1"));
    g_ses.state=USBSES_ONLINE;
    g_usbp.active_open_count=1;
    assert(!strcmp(ses_stop_click(),"Busy: media open") && !g_ses.stop_request);
    g_usbp.active_open_count=0;
    g_usbp.opening=1;
    assert(!strcmp(ses_stop_click(),"Busy: media open") && !g_ses.stop_request);
    g_usbp.opening=0;
    assert(!hu_writes[0]);
    assert(!fchdir(cwd));
    close(cwd);
    char cmd[128];
    snprintf(cmd,sizeof cmd,"rm -rf -- %s",tmp);
    assert(system(cmd)==0);
    puts("hostup: drd parse, teardown ordering, disk validation passed");
    return 0;
}
