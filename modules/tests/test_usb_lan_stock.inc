/* Stock Ethernet owner, but no network link with the PS1008 attached. */
static LanView stock_ssd(void)
{
    LanView v={.ap={{0,0,0,0,0,0}},.port={.valid={1,0},.bus={1,0},.type=7,.data=2,.power=2,.mv=5000,.ma=900},
        .arb={.host=2,.used=1,.count={0,0,1}},.stby=1,.geometry=1,.quiet=1,.storage={.state=HS_ABSENT},
        .usb={.host_state=USBSSD_HOST_OBSERVED,.disk_state=USBSSD_DISK_PRESENT,.vbus=1,.bus_ok=1,
              .roots=2,.devices=1,.storage_if=1,.path_ok=1,.block_ino=123,.device_ino=34,.interface_ino=78,
              .disk_name="sda",.disk_vendor="Fanxiang",.disk_model="PS1008",.disk_trans="usb-storage",
              .disk_sectors=2000409264,.interface="2-1:1.0"}};
    return v;
}
