#include "usbssd.h"
#define FX_OPT(en,zh,m,k) {en,zh,"pilot_" #m ".so",k}
#define FX_WAIT(en,zh) {en,zh,NULL,NULL}
static const FxGroup fx_groups[FX_GROUPS]={
    {"Video Settings","视频设置",{
        FX_OPT("Video Mode","视频模式",videomodel,"Video Mode"),
        FX_OPT("Remember Video Mode","记住视频模式",videomodel,"Remember Video Mode"),
        FX_OPT("Auto Restore","自动恢复",videomodel,"Auto Restore"),
        FX_OPT("Reset Video Mode","重置视频模式",videomodel,"Video Mode"),
        FX_OPT("USB SSD Record",FX_USB_RECORD,usbssd,"USB SSD Record"),
        FX_OPT("USB SSD Slot",FX_USB_SLOT,usbssd,"USB SSD Slot"),
        FX_OPT("USB SSD Eject",FX_USB_EJECT,usbssd,"USB SSD Eject")}},
    {"Creative Looks","创意外观",{
        FX_OPT("Creative Look","创意外观",looks,"Creative Look"),
        FX_OPT("Check Look State","检查外观状态",looks,"Check Look State"),
        FX_OPT("Restore Original","恢复原厂",looks,"Restore Original Look")}},
    {"Monitoring","监看工具",{
        FX_OPT("OPD Scope","测光示波器",canvas,"OPD Scope"),
        FX_OPT("OPD Curve","测光曲线",canvas,"OPD Curve"),
        FX_OPT("OPD Source","OPD 数据源",canvas,"OPD Source"),
        FX_OPT("Temperature Display","温度显示",checks,"Temperature Display"),
        FX_OPT("Composition","构图辅助",grid,NULL),
        FX_OPT("Scope Anti-Aliasing","示波抗锯齿",canvas,"OPD Anti-Aliasing")}},
    {"Photography","照片设置",{
        FX_OPT("Pre-Capture","预拍摄",precapture,"Pre-Capture"), FX_OPT("Pre-Capture Duration","预拍摄时长",precapture,"Pre-Capture Duration"),
        FX_OPT("Pre-Capture Status","预拍摄状态",precapture,"Pre-Capture Status")}},
    {"Playback and Display","回放设置",{
        FX_OPT("3:2 Playback","3:2 回放",playback,"3:2 Playback"),
        FX_OPT("Playback Status","回放状态",playback,"Playback Status"),
        FX_WAIT("Display Recovery","显示恢复"),
        FX_OPT("LCD Calibration","LCD 校色",lcdcal,NULL)}},
    {"Cooling","风扇控制",{
        FX_OPT("Fan Policy","风扇策略",fan,"Still Fan"),
        FX_OPT("Sensor Temperature","传感器温度",checks,"Sensor Temperature"), FX_OPT("Body Temperature","机身温度",checks,"UPM Box Temperature"),
        FX_OPT("Battery Temperature","电池温度",checks,"Battery Temperature"), FX_OPT("Peak Temperature","峰值温度",checks,"Sampled Peak")}},
    {"Wireless Debug","无线调试",{
        FX_OPT("Remote Shell","远程 Shell",sdb,"Remote Shell"),
        FX_OPT("Debug Exec","调试执行",sdb,"Debug Exec"),
        FX_OPT("Remote Reboot","远程重启",sdb,"Remote Reboot"),
        FX_OPT("Wi-Fi Configuration","Wi-Fi 配置",sdb,"WiFi Configuration"),
        FX_OPT("Restart Camera","重启相机",sdb,"Restart Camera")}},
    {"System Diagnostics","系统诊断",{
        FX_OPT("Video Pipeline","视频管线",videomodel,"Video Pipeline"),
        FX_OPT("Encoder Status","编码器状态",videomodel,"Encoder Status"),
        FX_OPT("CMOS Temp Check","传感器温度检测",checks,"Sensor Status"),
        FX_OPT("ADC14 Status","ADC14 状态",checks,"ADC14 Selector Status"),
        /* Preserve v2 layout IDs; retired engineering rows stay empty. */
        [5]=FX_OPT("CP Communication","CP 通信",checks,"CP UIPC Bridge"),
        [13]=FX_OPT("Export Logs","导出日志",menu_ui,"Export Logs"),
        [15]=FX_OPT("USB Disk Status",FX_USB_DISK_STATUS,usbssd,"USB Disk Status")}},
    {"Pilot Settings","Pilot 设置",{
        FX_OPT("Language","语言",menu_ui,"Language"), FX_OPT("Startup Notification","启动通知",menu_ui,"Startup Notification"),
        FX_OPT("OSD Notification","屏幕通知",menu_ui,"OSD Notification"), FX_WAIT("Module Management","模块管理"),
        FX_OPT("Reset Settings","重置设置",menu_ui,"Reset Settings"),
        FX_WAIT("About Pilot","关于 Pilot"),
        FX_OPT("Reload Layout","重载菜单布局",menu_layout,"Reload Layout"),
        FX_OPT("Default Layout","临时恢复默认布局",menu_layout,"Default Layout")}},
};
#undef FX_OPT
#undef FX_WAIT
#define FX_PREV(zh) ((zh)?"上一页":"Previous Page")
#define FX_NEXT(zh) ((zh)?"下一页":"Next Page")
#define FX_EMBEDDED(zh) ((zh)?"取景画布 / LCD 校色":"Canvas / LCD Calibration")
#define FX_LCD(zh) ((zh)?"LCD 校色":"LCD Calibration")
#define FX_MANAGE(zh) ((zh)?"模块管理":"Module Management")
#define FX_NA(zh) ((zh)?"不可用":"N/A")
#define FX_STANDARD(zh) ((zh)?"标准模式":"Standard")
#define FX_CHOOSE(zh) ((zh)?"选择目标":"Choose...")
#define FX_CONFIRM(zh) ((zh)?"确认…":"Confirm...")
