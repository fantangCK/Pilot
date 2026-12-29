/* SPDX-License-Identifier: GPL-3.0-only
 * FX30 6.01 thermal port, adapted from fx30-fw-search/pilot (fan and checks).
 * Pilot: https://github.com/Himpq/Pilot — see NOTICE.md and LICENSE.ntc.
 */
#define _GNU_SOURCE
#include <link.h>
#include <stdlib.h>
#include "pilot_compat.h"
#include "pilot_mod_util.h"
#include "pilot_ui.h"
#include "upm_read.h"
#include "upm_heat.h"
#include "cooling.inc"

#ifndef PILOT_MODEL_FX30
#error "Only FX30 6.01 is supported"
#endif
PILOT_DECLARE_MODULE_MODEL();
PILOT_MODULE_META("fx30_thermal", "0.1.0-test.1", "sdk=1");

/* Pilot Canvas NTC curve (Himpq, MIT; canvas_cp_sensors.c). An estimate,
 * not a factory calibration for the FX30 enclosure. */
static int ntc_estimate(unsigned ad,int *c10)
{
    if (ad<100 || ad>940) return 0;
    static const short lut[22] = {
        1312, 1136, 1008, 908, 825, 752, 688, 630,
         576,  525,  476, 429, 383, 338, 292, 245,
         197,  146,   90,  29, -43, -133
    };
    unsigned idx = (ad - 100u) / 40u, rem = (ad - 100u) % 40u;
    *c10 = idx >= 21u ? lut[21]
        : lut[idx] + (lut[idx + 1] - lut[idx]) * (int)rem / 40;
    return 1;
}
static int upm_sample(int *mc)
{
    struct heat_sample s;
    if (!heat_get(2,&s)) return -1;
    unsigned half=s.fields[1];
    if (!half || half>300) return 0;
    int ad_c10;
    if (!ntc_estimate(s.fields[0],&ad_c10)) return 0;
    if (abs(ad_c10-((int)half*5-200))>100) return 0;
    *mc=(int)half*500-20000;
    return 1;
}

static void read_cmos(PilotUiOption *option, void *user)
{
    (void)user;
    static char text[32];
    int mc;
    int rc=upm_sample(&mc);
    if (rc!=1) {
        option->action_text=rc ? "Unavailable" : "Invalid reading";
        return;
    }
    snprintf(text,sizeof text,"CMOS %s%d.%d C",mc<0 ? "-" : "",abs(mc)/1000,abs(mc)%1000/100);
    option->action_text=text;
}

static PilotUiOption options[]={
    {.label="CMOS Temperature",.kind=PILOT_UI_OPT_ACTION,.action_text="Read",.on_change=read_cmos},
    {.label="Still Fan",.kind=PILOT_UI_OPT_BOOL,.on_change=fan_select},
};

__attribute__((visibility("default"))) PilotStatus pilot_module_init(const PilotApi *api)
{
    if (!pm_api_compatible(api,sizeof *api) || !fan_upm_matches())
        return PILOT_STATUS_UNSUPPORTED;
    fan_log=api->mlog;
    /* No commands or automatic cooling changes on load. */
    size_t count=fan_bind_osal(&fan_bus) ? 2u : 1u;
    return pilot_ui_register_options("pilot_fx30_thermal.so",options,count);
}
