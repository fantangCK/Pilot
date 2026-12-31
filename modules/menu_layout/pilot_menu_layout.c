/* FX30 menu display policy only. No file writes, loader changes or option setters. */
#include "pilot_ui.h"
#include "fx_layout.h"
#include <pthread.h>
#include <dlfcn.h>
#include <stdlib.h>
PILOT_DECLARE_MODULE_MODEL();

static const char *const group_names[FX_LAYOUT_GROUPS]={
    "video","looks","monitoring","photo","playback","cooling","wireless","diagnostics","settings"
};
/* v1 block ordering. v2 additionally gives every custom row its own ID. */
static const char *const members[FX_LAYOUT_GROUPS][5]={
    {"videomodel","usbssd"},{"looks"},{"canvas","checks","grid"},
    {"precapture","usbssd","checks"} /* checks: legacy v1 layouts, no photo row */,{"playback"},{"fan","checks"},{"sdb"},
    {"videomodel","checks","menu_ui","usbssd"},{NULL}
};
static const PilotFileApi *files;
static const PilotLogApi *layout_log;
static FxLayout current;
static FxNativeEntryPolicy native_current;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;

/* Restricted JSON: only known ASCII identifiers, arrays, version and compact.
 * No recursion, allocations, escapes, comments, duplicate fields or trailing data. */
static int take(const char **p,char c) {
    *p+=strspn(*p," \t\r\n");
    if(**p!=c) return 0;
    ++*p;
    return 1;
}
static int identifier(const char **p,char id[32]) {
    if(!take(p,'"')) return 0;
    size_t n=strspn(*p,"abcdefghijklmnopqrstuvwxyz_0123456789");
    if(!n || n>=32 || (*p)[n]!='"') return 0;
    memcpy(id,*p,n); id[n]=0; *p+=n+1;
    return 1;
}
static int group_id(const char *s) {
    for(int i=0;i<FX_LAYOUT_GROUPS;i++) if(!strcmp(s,group_names[i])) return i;
    return -1;
}
static int module_id(const char *s,int group) {
    if(group>=0) {
        const char *const *m=members[group];
        while(*m && strcmp(s,*m)) ++m;
        if(!*m) return -1;
    }
    size_t n=strlen(s);
    for(int i=0;i<FX_LAYOUT_MODULES;i++) {
        if(!*fx_layout_modules[i]) continue;
        const char *stem=fx_layout_modules[i]+6;
        if(strlen(stem)==n+3 && !memcmp(s,stem,n)) return i;
    }
    return -1;
}
/* Indexed by the source order of fx_groups and the four FX30 Grid pages. */
static const struct { const char *key,*ids[FX_LAYOUT_ITEMS]; } pages[FX_LAYOUT_PAGES]={
    {"video_items",{"mode","remember","auto_restore","reset","ssd_status"}},
    {"looks_items",{"look","check","restore"}},
    {"monitoring_items",{"scope","curve","source","temperature","composition","antialias"}},
    {"photo_items",{"precapture","duration","status","save_ssd"}},
    {"playback_items",{"aspect","status","recovery","lcdcal"}},
    {"cooling_items",{"fan","sensor","body","battery","peak"}},
    {"wireless_items",{"shell","debug_exec","remote_reboot","wifi","restart"}},
    {"diagnostics_items",{"pipeline","encoder","sensor","adc14","raw_slot","cp_link","cp_probe","adc_echo","lcd","sdb","hottest","next_zone","peak","export","usb_host","usb_disk"}},
    {"settings_items",{"language","startup","osd","manage","reset","about","reload","defaults"}},
    {"grid_items",{"area","guides","framing","style","presets","status"}},
    {"framing_items",{"main","second","matte","rotate"}},
    {"style_items",{"color","opacity","dashed"}},
    {"presets_items",{"profile","edit","status","parameter","value","adjust"}},
};
enum { VERSION=FX_LAYOUT_GROUPS, COMPACT, GROUPS, MODULES, ITEMS };
enum { LCD_VISIBLE=ITEMS+FX_LAYOUT_PAGES };
_Static_assert(LCD_VISIBLE<31,"layout field mask");
static int field_id(const char *s) {
    if(!strcmp(s,"version")) return VERSION;
    if(!strcmp(s,"compact")) return COMPACT;
    if(!strcmp(s,"lcdcal_visible")) return LCD_VISIBLE;
    if(!strcmp(s,"groups")) return GROUPS;
    if(!strcmp(s,"modules")) return MODULES;
    for(int i=0;i<FX_LAYOUT_PAGES;i++) if(!strcmp(s,pages[i].key)) return ITEMS+i;
    return group_id(s);
}
static int item_id(int page,const char *s) {
    for(int i=0;i<FX_LAYOUT_ITEMS && pages[page].ids[i];i++)
        if(!strcmp(s,pages[page].ids[i])) return i;
    return -1;
}
static int priorities(const char **p,int field,FxLayout *out) {
    if(!take(p,'[')) return 0;
    if(take(p,']')) return 1;
    uint8_t *rank=field==GROUPS?out->groups:field==MODULES?out->modules:
                  field>=ITEMS?out->items[field-ITEMS]:out->rows[field];
    unsigned pos=0;
    do {
        char id[32];
        if(!identifier(p,id)) return 0;
        int index=field>=ITEMS?item_id(field-ITEMS,id):
                  field==GROUPS?group_id(id):module_id(id,field==MODULES?-1:field);
        if(index<0 || rank[index]) return 0;
        rank[index]=++pos;
    } while(take(p,','));
    return take(p,']');
}
static int json_bool(const char **p,uint8_t *out) {
    *p += strspn(*p," \t\r\n");
    if(!strncmp(*p,"true",4)) { *out=1; *p+=4; return 1; }
    if(!strncmp(*p,"false",5)) { *out=0; *p+=5; return 1; }
    return 0;
}
static int parse_native_entry(const char **pp,FxNativeEntryPolicy *out) {
    const char *p=*pp;
    char id[32];
    unsigned seen=0;
    uint8_t enabled=0;
    if(!take(&p,'{')) return 0;
    if(take(&p,'}')) { *pp=p; return 1; }
    do {
        if(!identifier(&p,id) || !take(&p,':')) return 0;
        if(!strcmp(id,"enabled")) {
            if(seen&1u || !json_bool(&p,&enabled)) return 0;
            seen|=1u;
        } else if(!strcmp(id,"menu")) {
            char menu[32];
            if(seen&2u || !identifier(&p,menu) || strcmp(menu,"settings")) return 0;
            seen|=2u;
        } else if(!strcmp(id,"after")) {
            char anchor[32];
            if(seen&4u || !identifier(&p,anchor) || strcmp(anchor,"setup_options")) return 0;
            seen|=4u;
        } else return 0;
    } while(take(&p,','));
    if(!take(&p,'}') || (seen&2u)==0 || (enabled && (seen&4u)==0)) return 0;
    out->version=1u; out->enabled=enabled; out->menu_kind=1u;
    out->after_setup_options=enabled;
    *pp=p; return 1;
}
static int parse_layout(const char *p,FxLayout *out,FxNativeEntryPolicy *native) {
    unsigned seen=0,version=0;
    uint8_t lcd_visible=1;
    *native=(FxNativeEntryPolicy){.version=1u,.enabled=0,.menu_kind=1u};
    if(!take(&p,'{')) return 0;
    do {
        char id[32];
        if(!identifier(&p,id) || !take(&p,':')) return 0;
        if(!strcmp(id,"native_entry")) {
            if(seen & (1u<<31)) return 0;
            seen |= (1u<<31);
            if(!parse_native_entry(&p,native)) return 0;
            goto next_field;
        }
        int field=field_id(id);
        if(field<0 || field==FX_LAYOUT_GROUPS-1 || (seen & (1u<<field))) return 0;
        seen|=1u<<field;
        if(field==VERSION) {
            if(take(&p,'1')) version=1;
            else if(take(&p,'2')) version=2;
            else return 0;
        } else if(field==COMPACT || field==LCD_VISIBLE) {
            uint8_t *value=field==COMPACT?&out->compact:&lcd_visible;
            p+=strspn(p," \t\r\n");
            if(!strncmp(p,"true",4)) { *value=1; p+=4; }
            else if(!strncmp(p,"false",5)) { *value=0; p+=5; }
            else return 0;
        } else if(!priorities(&p,field,out)) return 0;
next_field:
        ;
    } while(take(&p,','));
    if(!version || (version==1 && (seen>>ITEMS)) || !take(&p,'}') || p[strspn(p," \t\r\n")]) return 0;
    if(!lcd_visible) out->items[4][3]=FX_LAYOUT_HIDDEN; /* playback_items.lcdcal */
    return (int)version;
}
__attribute__((visibility("default")))
int pilot_menu_layout_v1(FxLayout *out,size_t bytes) {
    if(!out || (bytes!=sizeof current && bytes!=offsetof(FxLayout,items))) return 0;
    pthread_mutex_lock(&lock);
    memcpy(out,&current,bytes);
    pthread_mutex_unlock(&lock);
    return 1;
}
/* Older FX30 MenuUI hosts still import the body-specific name. */
#ifdef PILOT_MODEL_FX30
__attribute__((visibility("default")))
int pilot_fx30_menu_layout_v1(FxLayout *out,size_t bytes) {
    return pilot_menu_layout_v1(out,bytes);
}
#endif
__attribute__((visibility("default")))
int pilot_fx30_native_entry_v1(FxNativeEntryPolicy *out,size_t bytes) {
    if(!out || bytes!=sizeof native_current) return 0;
    pthread_mutex_lock(&lock);
    *out=native_current;
    pthread_mutex_unlock(&lock);
    return 1;
}
static void change(PilotUiOption *,void *);
static PilotUiOption actions_layout[]={
    {.label="Reload Layout",.kind=PILOT_UI_OPT_ACTION,.on_change=change},
    {.label="Default Layout",.kind=PILOT_UI_OPT_ACTION,.action_text="This session",.on_change=change}
};
static void change(PilotUiOption *o,void *user) {
    (void)user;
    o->value=0;
    FxLayout next={0};
    FxNativeEntryPolicy native_next={0};
    int version=0;
    if(o==actions_layout) {
        char buf[2049];
        size_t n=0;
        if(!files || files->struct_size<offsetof(PilotFileApi,write_bytes) || !files->read_bytes ||
           files->read_bytes(files,"layout.json",buf,sizeof buf,&n)!=PILOT_STATUS_OK) {
            o->action_text="Read failed"; return;
        }
        if(!n || n>=sizeof buf || memchr(buf,0,n)) { o->action_text="Invalid layout"; return; }
        buf[n]=0;
        version=parse_layout(buf,&next,&native_next);
        if(!version) { o->action_text="Invalid layout"; return; }
    }
    pthread_mutex_lock(&lock);
    current=next;
    native_current=native_next;
    pthread_mutex_unlock(&lock);
    actions_layout[0].action_text=o==actions_layout?"JSON loaded":"Default";
    if(layout_log && layout_log->print) layout_log->print(version==2 ? "PILOT_LAYOUT loaded v2" :
        version==1 ? "PILOT_LAYOUT loaded v1" : "PILOT_LAYOUT session default");
}
__attribute__((visibility("default")))
PilotStatus pilot_module_init(const PilotApi *api) {
    if(!api || api->abi_version<PILOT_ABI_VERSION || api->struct_size<sizeof *api) return PILOT_STATUS_INVALID_ARGUMENT;
    files=api->file; layout_log=api->log;
    change(actions_layout,NULL);
    PilotStatus st=pilot_ui_register_options("pilot_menu_layout.so",actions_layout,2);
    /* Publish only at startup: never mutate the native list under an open menu. */
    FxNativeEntryPolicy policy;
    if(st==PILOT_STATUS_OK && pilot_fx30_native_entry_v1(&policy,sizeof policy) && policy.enabled) {
        typedef int (*Bind)(const FxNativeEntryPolicy *,size_t);
        Bind bind=(Bind)dlsym(RTLD_DEFAULT,"pilot_fx30_bind_entry_v1");
        if((!bind || !bind(&policy,sizeof policy)) && layout_log && layout_log->print)
            layout_log->print("PILOT_LAYOUT native entry unavailable");
    }
    return st;
}
