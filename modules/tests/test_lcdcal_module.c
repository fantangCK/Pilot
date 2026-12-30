#include <assert.h>
#include <stdio.h>
#include "../lcdcal/pilot_lcdcal.c"
static int writes, corrupt, read_error, stale, busy, draws, destroyed, available=1;
static char disk[1][160];
static int slot(const char *path) {
    if(!strcmp(path,"config.txt")) return 0;
    assert(0); return -1;
}
static PilotStatus load(const PilotFileApi *fs,const char *name,void *buf,size_t cap,size_t *n) {
    (void)fs; char *p=disk[slot(name)];
    if(read_error) return PILOT_STATUS_IO;
    if(!*p) return PILOT_STATUS_NOT_FOUND;
    *n=strlen(p); assert(*n<=cap); memcpy(buf,p,*n); return PILOT_STATUS_OK;
}
static PilotStatus save(const PilotFileApi *fs,const char *name,const void *buf,size_t n) {
    (void)fs; char *p=disk[slot(name)]; assert(n<sizeof disk[0]); ++writes;
    memcpy(p,buf,n); p[n]=0; if(corrupt) p[0]='!'; return PILOT_STATUS_OK;
}
PilotStatus pilot_ui_register_options_v1(const char *name,PilotUiOption *rows,size_t n) {
    assert(!strcmp(name,"pilot_lcdcal.so") && n==2 && rows==opts); return PILOT_STATUS_OK;
}
static PilotStatus create(uint64_t *h) { if(busy) return PILOT_STATUS_CONFLICT; *h=23; return PILOT_STATUS_OK; }
static PilotStatus destroy(uint64_t h) { assert(h==23); ++destroyed; return PILOT_STATUS_OK; }
static int split;
static FxCanvasRect submitted[CHART_MAX+EDIT_RECTS]; static size_t count;
PilotStatus pilot_fx30_canvas_rects_v1(uint64_t h,const FxCanvasRect *r,size_t n) {
    assert(h==23 && (n>0 && n<=CHART_MAX+EDIT_RECTS));
    if(stale) { stale=0; return PILOT_STATUS_NOT_FOUND; }
    ++draws; split=0; count=n; memcpy(submitted,r,n*sizeof *r);
    for(size_t i=1;i<n;i++) {
        assert(r[i].rgba[3]==255 && r[i].x+r[i].w<=640 && r[i].y+r[i].h<=480);
        if((n==49 || n==49+EDIT_RECTS) && i<=48 && i%2 && memcmp(r[i].rgba,r[i+1].rgba,4)) split++;
    }
    return PILOT_STATUS_OK;
}
const PilotSharedCanvas *pilot_shared_canvas_v1(void) {
    static const PilotSharedCanvas api={.create=create,.destroy=destroy}; return available?&api:NULL;
}
static void select_row(PilotUiOption *o,int n) { o->value=n; o->on_change(o,NULL); }
int main(void) {
    PilotFileApi file={.struct_size=sizeof file,.read_bytes=load,.write_bytes=save};
    PilotApi api={.struct_size=sizeof api,.abi_version=PILOT_ABI_VERSION,.file=&file};
    assert(!pilot_module_init(&api) && !writes && !draws);
    assert(!strcmp(opts[0].label,"Live View / Photo") && !strcmp(opts[1].label,"Color Chart"));
    select_row(commands+START,1);
    uint64_t gen=pilot_fx30_lcd_edit_id_v1(); assert(gen && count==50);
    assert(!pilot_fx30_lcd_event_v1(gen+1,LCD_EDIT_CONFIRM,0));
    for(int i=0;i<PARAMS;i++) {
        assert(pilot_fx30_lcd_event_v1(gen,LCD_EDIT_STEP,20));
        assert(tuning[i].value==14);
        assert(pilot_fx30_lcd_event_v1(gen,LCD_EDIT_NEXT,0));
    }
    assert(pilot_fx30_lcd_event_v1(gen,LCD_EDIT_COMPARE_DOWN,0));
    assert(!memcmp(submitted[1].rgba,patches[0],4));
    assert(pilot_fx30_lcd_event_v1(gen,LCD_EDIT_COMPARE_UP,0));
    assert(pilot_fx30_lcd_event_v1(gen,LCD_EDIT_BROWSE,0) && !layer && !pilot_lcdcal_editing_v1());
    assert(!pilot_fx30_lcd_event_v1(gen,LCD_EDIT_CONFIRM,0) && !writes);
    assert(pilot_fx30_lcd_event_v1(gen,LCD_EDIT_PHOTO_C2_DOWN,0) && pilot_lcdcal_editing_v1());
    assert(pilot_fx30_lcd_event_v1(gen,LCD_EDIT_PHOTO_C2_UP,0) && mode==2);
    assert(pilot_fx30_lcd_event_v1(gen,LCD_EDIT_PHOTO_C2_DOWN,0) && mode==1);
    assert(pilot_fx30_lcd_event_v1(gen,LCD_EDIT_PHOTO_C2_UP,0) && mode==2);
    assert(pilot_fx30_lcd_event_v1(gen,LCD_EDIT_ZERO,0));
    select_row(tuning+RED,13);
    assert(pilot_fx30_lcd_event_v1(gen,LCD_EDIT_CONFIRM,0));
    assert(writes==1 && strstr(disk[0],"red=6\n") && !layer);
    assert(!pilot_fx30_lcd_event_v1(gen,LCD_EDIT_ZERO,0));
    select_row(commands+START,1); select_row(tuning+RED,0); select_row(commands+UNDO,1);
    assert(tuning[RED].value==13 && !layer && writes==1);
    assert(load_draft() && draft[RED]==6);
    busy=1; select_row(commands+START,1); assert(!session.id && !layer && phase==CLOSED); busy=0;
    read_error=1; assert(!save_draft() && writes==1); read_error=0;
    disk[0][5]='1'; assert(!save_draft() && writes==1); disk[0][5]='0';
    corrupt=1; assert(!save_draft() && writes==2 && !loaded); corrupt=0;
    strcpy(disk[0],"red=8\n"); assert(!load_draft() && !save_draft() && writes==2);
    puts("OK: two entries, eight controls, compare, cancel, reset, config and conflict");
}
