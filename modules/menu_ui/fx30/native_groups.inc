/* QEMU prototype: one native row per stable Layout category. Only the
 * private descriptor table is extended; stock rows keep their IDs. */
#include "fx_layout.h"
#define FX_NATIVE_RID 0x02fffe00u
/* 0x4ae is reserved for a native EV value even with a null descriptor. */
static const uint32_t fx_ids[FX_LAYOUT_GROUPS]={0x4ad,0x4b6,0x4af,0x4b0,0x4b1,0x4b2,0x4b3,0x4b4,PILOT_GROUP_ID};
static uint8_t fx_desc[FX_LAYOUT_GROUPS][sizeof g_desc] __attribute__((aligned(16)));
static int fx_direct_ready;
static size_t fx_direct_id=SIZE_MAX;
static size_t fx_direct_index(uint32_t id)
{
    if(fx_direct_ready)
        for(size_t i=0;i<FX_LAYOUT_GROUPS;i++) if(fx_ids[i]==id) return i;
    return SIZE_MAX;
}
static int fx_is_group(uint32_t id)
{
    return id==PILOT_GROUP_ID || fx_direct_index(id)!=SIZE_MAX;
}
