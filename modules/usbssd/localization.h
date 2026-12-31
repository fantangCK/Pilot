#ifndef PILOT_USBSSD_LOCALIZATION_H
#define PILOT_USBSSD_LOCALIZATION_H

#include "pilot_ui.h"

/* Label table for pilot_menu_ui's per-module localization pass
 * (fx30/pilot_ui_option_language.inc). EN strings must byte-match the
 * registered option labels in usbssd_menu.inc; ZH is selected when the
 * Pilot menu language is Chinese. Dynamic action_text stays English —
 * it is diagnostic status, not a button label. */
typedef struct PilotUsbSsdStrings {
    const char *opt_record;
    const char *opt_status;
    const char *opt_disk;
    const char *opt_transport;
    const char *opt_vbus;
    const char *opt_bus;
    const char *opt_preflight;
    const char *opt_host_status;
    const char *opt_disk_status;
    const char *opt_photo;
    const char *opt_slot;
    const char *opt_eject;
    const char *opt_card1;
    const char *opt_card2;
} PilotUsbSsdStrings;

static const PilotUsbSsdStrings k_usbssd_strings[2] = {
    [PILOT_UI_LANG_EN] = {
        .opt_record       = "USB SSD Record",
        .opt_status       = "USB SSD Status",
        .opt_disk         = "USB SSD Disk",
        .opt_transport    = "USB SSD Transport",
        .opt_vbus         = "USB SSD VBUS",
        .opt_bus          = "USB SSD Bus",
        .opt_preflight    = "USB SSD Preflight",
        .opt_host_status  = "USB Host Status",
        .opt_disk_status  = "USB Disk Status",
        .opt_photo        = "USB SSD Photo",
        .opt_slot         = "USB SSD Slot",
        .opt_eject        = "USB SSD Eject",
        .opt_card1        = "Card Slot 1",
        .opt_card2        = "Card Slot 2",
    },
    [PILOT_UI_LANG_ZH] = {
        .opt_record       = "SSD 外录开关",
        .opt_status       = "SSD 状态",
        .opt_disk         = "SSD 磁盘",
        .opt_transport    = "SSD 传输",
        .opt_vbus         = "SSD VBUS",
        .opt_bus          = "USB 总线枚举",
        .opt_preflight    = "SSD 预检",
        .opt_host_status  = "USB 主机状态",
        .opt_disk_status  = "USB 磁盘状态",
        .opt_photo        = "SSD 照片",
        .opt_slot         = "SSD 槽位",
        .opt_eject        = "弹出 SSD",
        .opt_card1        = "卡槽 1 连接",
        .opt_card2        = "卡槽 2 连接",
    },
};

#endif /* PILOT_USBSSD_LOCALIZATION_H */
