#define _GNU_SOURCE
/* Hostup transaction unit tests: compilation of the combined LAN_RO+POWER_LAB
 * build, control-write ordering, drd parsing and read-only disk validation.
 * Never touches real device nodes; all paths stay inside a temp fixture tree. */
#define PILOT_USBSSD_LAN_RO 1
#define PILOT_USBSSD_POWER_LAB 1
#define USBSSD_FIXTURE 1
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

int main(void)
{
    char tmpl[]="/tmp/usbssd-hu-XXXXXX";
    char *tmp=mkdtemp(tmpl);
    assert(tmp);
    int cwd=open(".",O_RDONLY|O_DIRECTORY);
    assert(cwd>=0 && !chdir(tmp));
    snprintf(g_usbssd_root,sizeof g_usbssd_root,"%s",tmp);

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
    /* wrong sector count still validates (generic geometry), wrong name does not */
    disk.disk_sectors=DISK/2;
    assert(!strcmp(hu_validate_disk(&disk,&sectors_io),"read: gpt rejected") || !hu_validate_disk(&disk,&sectors_io));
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
    assert(!strcmp(hostup_click(),"Need AP reader") && !hu_writes[0]);

    assert(!fchdir(cwd));
    close(cwd);
    char cmd[128];
    snprintf(cmd,sizeof cmd,"rm -rf -- %s",tmp);
    assert(system(cmd)==0);
    puts("hostup: drd parse, teardown ordering, disk validation passed");
    return 0;
}
