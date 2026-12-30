/* SPDX-FileCopyrightText: 2026 Himpq and Pilot contributors
 * SPDX-License-Identifier: GPL-3.0-only
 * Based on Pilot https://github.com/Himpq/Pilot. FX30 6.01 lab only.
 * See media-mount-evidence.md. A queue return is not a mount receipt. */
#pragma once
#include "../precapture/movie_input.h"

typedef int (*SesSend)(const uint32_t *,size_t,uint32_t,uint32_t);
static _Atomic int ses_announced;
static _Atomic int ses_native_letter;

/* Fingerprint the complete callback, message builder, send/alloc wrappers
 * and key registration site against the captured Pilot appFw image. */
static int ses_event_image(UsbApReader read_ap,uintptr_t base)
{
    static const struct { uint32_t off,n,hash; } blocks[]={
        {0x2e4f0a8,228,0x56ee9b5b},{0x2e4f7c0,144,0x7256b2cb},
        {0x2eafd6c,360,0x0202da7b},{0x2e4fac4,132,0x1d026e7a}
    };
    uint8_t bytes[360];
    if (!read_ap || !base) return 0;
    for (unsigned i=0;i<sizeof blocks/sizeof blocks[0];i++) {
        uint32_t h=2166136261u;
        if (read_ap(base+blocks[i].off,bytes,blocks[i].n)) return 0;
        for (unsigned j=0;j<blocks[i].n;j++) h=(h^bytes[j])*16777619u;
        if (h!=blocks[i].hash) return 0;
    }
    return 1;
}

static int ses_event_routes(UsbApReader read_ap,uintptr_t base)
{
    static const uint32_t expected[][3]={
        {0x1000,0,0},{0x1010,1,1},{0x1007,2,3},{0x2000,3,3},
        {0x3001,4,4},{0x4000,5,2},{0x4100,6,3},{0x4400,7,3}
    };
    for (unsigned p=0;p<2;p++) {
        uint32_t n,key,row[3];
        if (read_ap(base+0x968f298,&n,4) || n!=8 ||
            read_ap(base+0x398cb5c,&key,4) || key!=0x0c000004) return 0;
        for (unsigned i=0;i<8;i++) {
            unsigned j=p ? 7-i : i;
            if (read_ap(base+0x968f018+40*j,row,sizeof row) ||
                memcmp(row,expected[j],sizeof row)) return 0;
        }
    }
    return 1;
}

static int ses_rm2_letter(void)
{
    UsbSsdFsysView v={.id=1,.letter=-1};
    dl_iterate_phdr(usbssd_fsys_cb,&v);
    return v.letter;
}

static uintptr_t ses_event_base(void)
{
    uintptr_t base=0;
    dl_iterate_phdr(usb_ap_image,&base);
    return base;
}

/* Worker only. Count zero denotes the experimental virtual medium, not a
 * physical removal counter. Never write the real detector or AP cache. */
static int ses_event_post(SesSend send,int inserted)
{
    if (!send || (inserted!=0 && inserted!=1) || ses_announced==inserted) return 0;
    const uint32_t msg[5]={0x0c000004,0,(uint32_t)inserted,0,0};
    if (send(msg,sizeof msg,0x807a0020u,0)) return 0;
    ses_announced=inserted;
    return 1;
}

static const char *ses_event_gate(uintptr_t base,int insert)
{
    if (!ses_event_image(lan_api.memory_read,base) || !ses_event_routes(lan_api.memory_read,base))
        return "Event route unknown";
    if (g_ses.target_rm_idx!=USBP_RMIDX_SLOT2 || ses_block_veto()) return "Check physical cards";
    if (insert && ses_rm2_letter()!=0) return "RM2 not free";
    if (fx_movie_input_read(&lan_api,base,NULL)!=FX_MOVIE_STANDBY) return "Need movie STBY";
    return NULL;
}

static int ses_event_drained(unsigned detached,int busy,int root,int letter,int slot_veto)
{
    return detached && !busy && !root && letter==0 && !slot_veto;
}

static int ses_event_remove(void)
{
    uintptr_t base=ses_event_base();
    if (ses_event_gate(base,0) || g_usbp.opening) return 0;
    uint32_t before=g_usbp.detaches;
    if (!ses_event_post((SesSend)(base+0x2eafe34),0)) return 0;
    ses_log("event","OUT queued");
    /* Do not cut power on a timeout, even if the queue accepted both edges. */
    for (unsigned i=0;i<150;i++) {
        usleep(100000);
        if (ses_event_drained(g_usbp.detaches!=before,ses_media_busy(),g_usbp.root!=NULL,
                ses_rm2_letter(),ses_slot_veto(lan_api.memory_read,USBP_RMIDX_SLOT2)!=NULL)) {
            ses_native_letter=0;
            return 1;
        }
    }
    return 0;
}
