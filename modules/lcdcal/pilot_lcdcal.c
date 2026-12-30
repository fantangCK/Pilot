// SPDX-FileCopyrightText: 2026 Himpq and Pilot contributors (https://github.com/Himpq/Pilot)
// SPDX-License-Identifier: GPL-3.0-only
/* FX30: use the upstream transform, not ILCE-6700 CP addresses or key codes. */
#include "pilot_ui.h"
#include "../pilot_canvas/shared.h"
#include "../pilot_canvas/rects.h"
#include "preview.h"
#include "src/localization.h"
#include "reference.h"
#include "edit_input.h"
#include <stdio.h>
#include "draft.inc"
#ifdef PILOT_LCDCAL_EMBED
#define LCD_OWNER "pilot_canvas.so"
#else
#define LCD_OWNER "pilot_lcdcal.so"
PILOT_DECLARE_MODULE_MODEL();
#endif

static const PilotSharedCanvas *canvas;
static PilotCanvasLayer layer;
static const char *const modes[]={"Original","Adjusted","Split A/B"};
static const char *const types[]={"24 Patches","Grayscale","RGB Bars","Solid"};
static const char *const solids[]={"White","Black","Gray","Red","Green","Blue"};
static const char *const steps[]={"-7","-6","-5","-4","-3","-2","-1","0","+1","+2","+3","+4","+5","+6","+7"};
static void change(PilotUiOption *,void *);
#define PICK(s,a) {.label=s,.kind=PILOT_UI_OPT_ENUM,.choices=a,.choice_count=sizeof(a)/sizeof *(a),.on_change=change}
#define ACTION(s,t) {.label=s,.kind=PILOT_UI_OPT_ACTION,.action_text=t,.on_change=change}
#define PAGE(s,a,n) {.label=s,.kind=PILOT_UI_OPT_SUBMENU,.sub_options=a,.sub_count=n}
static PilotUiOption tuning[PARAMS]={
    PICK("Temperature",steps),PICK("Tint",steps),PICK("Saturation",steps),PICK("Contrast",steps),
    PICK("Gamma",steps),PICK("Red",steps),PICK("Green",steps),PICK("Blue",steps)
};
enum { SHOW, TYPE, VIEW, GRAY_TEST, RGB_TEST, SOLID, FULL };
static PilotUiOption chart[]={
    {.label="Show Chart",.kind=PILOT_UI_OPT_BOOL,.on_change=change},
    PICK("Chart Type",types),PICK("Display Mode",modes),ACTION("Grayscale Test","Show"),
    ACTION("RGB Test","Show"),PICK("Solid Test",solids),
    {.label="Full Screen Chart",.kind=PILOT_UI_OPT_BOOL,.on_change=change}
};
enum { START, UNDO, ZERO, SAVE, STATUS };
/* Use contiguous options: the FX30 registry resolves these by address. */
static PilotUiOption controls[]={
    PAGE("Adjust Colors",tuning,PARAMS),ACTION("Try Changes","Chart only"),
    ACTION("Discard Changes","Last saved"),ACTION("Reset Tuning","Zero"),
    ACTION("Save Profile","Save"),ACTION("Calibration Status","Chart only")
};
#define commands (controls+1)
static PilotUiOption opts[]={
    PAGE("Live View / Photo",controls,sizeof controls/sizeof *controls),
    PAGE("Color Chart",chart,sizeof chart/sizeof *chart)
};
static const PilotUiMenuSpec menu={.struct_size=sizeof menu,.options=opts,.option_count=2,
    .langs=lcd_menu_langs,.lang_count=sizeof lcd_menu_langs/sizeof *lcd_menu_langs};
#undef PICK
#undef PAGE
#undef ACTION
static int mode;
/* Only status crosses threads. All session and Canvas events run on the UI owner. */
enum { CLOSED, ARMED, EDITING, CONFIRM, CANCEL, BROWSE };
static _Atomic int phase;
__attribute__((visibility("default")))
int pilot_lcdcal_editing_v1(void) { return phase==EDITING; }
static struct {
    uint64_t id;
    int mode,view,type,solid,full,field,opening_c2,before[PARAMS];
} session;
/* One layer for the reference and the eight adjustment indicators. The
 * neutral notch is fixed. Preserve all 24 sRGB patches during comparison. */
enum { CHART_MAX=49, EDIT_RECTS=1+PARAMS*3 };
static size_t edit_strip(FxCanvasRect *out,const int *p)
{
    size_t n=0;
    out[n++]=(FxCanvasRect){140,360,360,34,{17,17,17,255}};
    for(int i=0;i<PARAMS;i++) {
        int x=145+44*i;
        uint8_t level=session.field==i?235:87;
        out[n++]=(FxCanvasRect){x,375,36,2,{level,level,level,255}};
        out[n++]=(FxCanvasRect){x+17,372,2,8,{150,150,150,255}};
        FxCanvasRect knob={x+16+2*p[i],369,4,14,{255,255,255,255}};
        if(i>=RED) for(int c=0;c<3;c++) knob.rgba[c]=i-RED==c?255:104;
        if(mode==1) knob.rgba[0]=knob.rgba[1]=knob.rgba[2]=100;
        out[n++]=knob;
    }
    return n;
}
/* One background plus at most 48 split patches, in 640x480 LCD space. */
static size_t chart_rects(FxCanvasRect out[49],const LcdTransform *t,int mode)
{
    size_t n=0;
    int full=chart[FULL].value;
    int x=full?0:140, y=full?0:120, w=full?640:360, h=full?480:240;
    out[n++]=(FxCanvasRect){x,y,w,h,{17,17,17,255}};
    static const uint8_t colors[][4]={
        {255,255,255,255},{0,0,0,255},{128,128,128,255},
        {255,0,0,255},{0,255,0,255},{0,0,255,255}
    };
    static const int counts[]={24,16,3,1};
    int type=chart[TYPE].value;
    for(int i=0;i<counts[type];i++) {
        FxCanvasRect r={142+i%6*60,122+i/6*60,56,56,{0}};
        if(!type) {
            if(full) r=(FxCanvasRect){10+i%6*104,8+i/6*116,100,112,{0}};
            memcpy(r.rgba,patches[i],4);
        } else if(type==1) {
            uint8_t y=17*i;
            r=full?(FxCanvasRect){40*i,0,40,480,{y,y,y,255}}:
                   (FxCanvasRect){144+22*i,124,22,232,{y,y,y,255}};
        } else {
            /* Even boundaries preserve equal halves and cover every pixel. */
            int left=2*(w*i/(2*counts[type])),right=2*(w*(i+1)/(2*counts[type]));
            r=(FxCanvasRect){x+left,y,right-left,h,{0}};
            memcpy(r.rgba,colors[type==2?i+3:chart[SOLID].value],4);
        }
        if(mode==3) r.w/=2;
        if(mode!=2) out[n++]=r;
        if(mode==1) continue;
        if(mode==3) r.x+=r.w;
        FxCanvasRect original=r;
        for(int c=0;c<3;c++) r.rgba[c]=lcd_channel(t,original.rgba,c);
        out[n++]=r;
    }
    return n;
}
static void stop_chart(const char *msg)
{
    if(layer) canvas->destroy(layer);
    layer=0; mode=0; commands[STATUS].action_text=msg;
}
static void refresh(void)
{
    if(!mode) { stop_chart(loaded?"Chart only":"Invalid profile"); return; }
    LcdTransform t;
    if(!make_transform(draft,&t)) { stop_chart("Invalid tuning"); return; }
    if(!canvas) canvas=pilot_shared_canvas();
    FxCanvasRects submit=dlsym(RTLD_DEFAULT,FX_CANVAS_RECTS_SYMBOL);
    if(!canvas || !canvas->create || !canvas->destroy || !submit) { stop_chart("No Canvas"); return; }
    FxCanvasRect rects[CHART_MAX+EDIT_RECTS];
    size_t count=chart_rects(rects,&t,mode);
    if(session.id && !chart[FULL].value) count+=edit_strip(rects+count,draft);
    for(int retry=0;retry<2;retry++) {
        if(!layer && (canvas->create(&layer) || !layer)) { stop_chart("Canvas busy"); return; }
        int (*retain)(uint64_t,int)=dlsym(RTLD_DEFAULT,"pilot_fx30_canvas_static_v1");
        if(retain) retain(layer,1);
        PilotStatus rc=submit(layer,rects,count);
        if(rc==PILOT_STATUS_NOT_FOUND) { layer=0; continue; }
        if(rc) { stop_chart("Chart failed"); return; }
        commands[STATUS].action_text="Chart queued";
        return;
    }
    stop_chart("No Canvas");
}
static void edit_finish(int cancel)
{
    if(cancel) memcpy(draft,session.before,sizeof draft);
    mode=session.mode;
    chart[VIEW].value=session.view; chart[TYPE].value=session.type;
    chart[SOLID].value=session.solid; chart[FULL].value=session.full;
    session.id=0; session.opening_c2=0; phase=CLOSED;
}
static int redraw(void)
{
    int requested=mode;
    refresh();
    int failed=requested && !layer;
    if(failed && session.id) { edit_finish(1); mode=0; }
    chart[SHOW].value=!!mode;
    if(mode) chart[VIEW].value=mode-1;
    opts[1].action_text=commands[STATUS].action_text;
    for(int i=0;i<PARAMS;i++) tuning[i].value=draft[i]+7;
    commands[SAVE].action_text=!loaded?"Invalid profile":memcmp(saved,draft,sizeof draft)?"Edited":"Save";
    commands[START].action_text=failed?commands[STATUS].action_text:session.id?"Editing":"Chart only";
    return !failed;
}
static void edit_start(void)
{
    static uint64_t next_id;
    if(session.id || !loaded) return;
    if(!++next_id) ++next_id;
    phase=ARMED; session.id=next_id; session.mode=mode; session.field=0;
    session.view=chart[VIEW].value; session.type=chart[TYPE].value; session.solid=chart[SOLID].value;
    session.full=chart[FULL].value; chart[FULL].value=0;
    memcpy(session.before,draft,sizeof draft);
    mode=2; if(redraw()) phase=EDITING;
}
__attribute__((visibility("default")))
uint64_t pilot_fx30_lcd_edit_id_v1(void) { return session.id; }
__attribute__((visibility("default")))
int pilot_fx30_lcd_event_v1(uint64_t id,int action,int delta)
{
    if(!id || session.id!=id) return 0;
    if(phase==BROWSE) {
        if(action==LCD_EDIT_CANCEL) { edit_finish(1); return redraw(); }
        if(action!=LCD_EDIT_PHOTO_C2_DOWN) return 0;
        session.opening_c2=1; phase=EDITING; mode=2; return redraw();
    }
    if(phase!=EDITING) return 0;
    if(action==LCD_EDIT_PHOTO_C2_DOWN || action==LCD_EDIT_PHOTO_C2_UP) {
        if(session.opening_c2) {
            if(action==LCD_EDIT_PHOTO_C2_UP) session.opening_c2=0;
            return 1;
        }
        action=action==LCD_EDIT_PHOTO_C2_UP?LCD_EDIT_COMPARE_UP:LCD_EDIT_COMPARE_DOWN;
    }
    switch(action) {
    case LCD_EDIT_PREV: case LCD_EDIT_NEXT:
        session.field=(session.field+(action==LCD_EDIT_NEXT?1:PARAMS-1))%PARAMS;
        break;
    case LCD_EDIT_STEP: {
        int *v=&draft[session.field];
        int64_t next=(int64_t)*v+delta;
        *v=next>7?7:next< -7?-7:(int)next;
        break;
    }
    case LCD_EDIT_COMPARE_DOWN: case LCD_EDIT_COMPARE_UP:
        mode=action==LCD_EDIT_COMPARE_DOWN?1:2;
        break;
    case LCD_EDIT_ZERO: memset(draft,0,sizeof draft); break;
    case LCD_EDIT_BROWSE:
        phase=BROWSE; mode=0; session.opening_c2=0; return redraw();
    case LCD_EDIT_CANCEL: phase=CANCEL; edit_finish(1); break;
    case LCD_EDIT_CONFIRM:
        phase=CONFIRM;
        if(!save_draft()) { phase=EDITING; commands[SAVE].action_text="Save failed"; return 0; }
        edit_finish(0); break;
    default: return 0;
    }
    if(!redraw()) return 0;
    if(action==LCD_EDIT_CONFIRM) commands[SAVE].action_text="SD only";
    return 1;
}
static void change(PilotUiOption *o,void *unused)
{
    (void)unused;
    if(o->kind==PILOT_UI_OPT_ACTION) o->value=0;
    if(phase==BROWSE) edit_finish(1);
    if(o==commands+STATUS) {
        if(layer) {
            int (*drawn)(uint64_t)=dlsym(RTLD_DEFAULT,"pilot_fx30_canvas_drawn_v1");
            o->action_text=drawn && drawn(layer)?"Sprite drawn":"Chart queued";
            opts[1].action_text=o->action_text;
        }
        return;
    }
    if(o==chart+GRAY_TEST || o==chart+RGB_TEST || o==chart+SOLID) {
        chart[TYPE].value=o==chart+GRAY_TEST?1:o==chart+RGB_TEST?2:3;
        chart[SHOW].value=1;
    }
    if(chart[FULL].value!=1) chart[FULL].value=0;
    if((unsigned)chart[TYPE].value>=4) chart[TYPE].value=0;
    if((unsigned)chart[SOLID].value>=6) chart[SOLID].value=0;
    if((unsigned)chart[VIEW].value>=3) chart[VIEW].value=1;
    mode=chart[SHOW].value?chart[VIEW].value+1:0;
    if(o==commands+START) { edit_start(); return; }
    if(o==commands+SAVE) {
        if(session.id) pilot_fx30_lcd_event_v1(session.id,LCD_EDIT_CONFIRM,0);
        else commands[SAVE].action_text=save_draft()?"SD only":"Save failed";
        return;
    }
    if(o==commands+UNDO) {
        if(session.id) { pilot_fx30_lcd_event_v1(session.id,LCD_EDIT_CANCEL,0); return; }
        memcpy(draft,saved,sizeof draft);
    }
    if(o==commands+ZERO) memset(draft,0,sizeof draft);
    for(int i=0;i<PARAMS;i++) if(o==tuning+i && (unsigned)o->value<15) {
        session.field=i; draft[i]=o->value-7;
    }
    redraw();
}
#ifdef PILOT_LCDCAL_EMBED
PilotStatus fx_lcdcal_init(const PilotApi *api)
#else
__attribute__((visibility("default")))
PilotStatus pilot_module_init(const PilotApi *api)
#endif
{
    if(!api || api->abi_version<PILOT_ABI_VERSION || api->struct_size<sizeof *api) return PILOT_STATUS_INVALID_ARGUMENT;
    files=api->file;
    load_draft();
    chart[VIEW].value=1;
    opts[0].action_text="Chart only";
    redraw();
    return pilot_ui_register_menu(LCD_OWNER,&menu);
}
