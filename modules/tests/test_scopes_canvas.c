/* End-to-end: actual Scope, Canvas and MenuUI bridge, mocked CP + libObj. */
#define _GNU_SOURCE
#define TEST_NO_PANEL
#define TEST_REAL_SCOPES
#define main scopes_fixture_main
#include "test_scopes.c"
#undef main
#define main canvas_fixture_main
#define pilot_module_init test_canvas_init
#define pilot_module_model_fx30 test_canvas_model
#include "test_menu_opd.c"
#undef pilot_module_model_fx30
#undef pilot_module_init
#undef main

static void wait_for_refresh(uint64_t old_layer)
{
    for(unsigned n=0;n<100;n++) {
        struct timespec delay={0,10000000};
        nanosleep(&delay,NULL);
        pthread_mutex_lock(&opd_delivery);
        int ready=opd_layer && opd_layer!=old_layer && live.frames && snapshot.valid;
        pthread_mutex_unlock(&opd_delivery);
        if(ready) return;
    }
    assert(0 && "no fresh sample after rebind");
}
int main(void)
{
    static const PilotCpMemApi cp={.struct_size=sizeof cp,.read=mock_read};
    PilotApi api={.abi_version=PILOT_ABI_VERSION,.struct_size=sizeof api,
                  .feature_flags=PILOT_FEATURE_CP_MEMORY,.cp_mem=&cp};
    assert(test_canvas_init(&api)==PILOT_STATUS_OK);
    size_t nopts=0; assert(pilot_fx30_scope_options_v1(&nopts)==options && nopts==4);
    g_lv_ui_available=1;
    for(unsigned i=0;i<44*30*4;i++) {
        unsigned v=(i*11+103)%4096;
        sample[i*2]=v; sample[i*2+1]=v>>8;
    }
    int lcd,other;
    PilotMeterScope peak={.cols=44,.rows=30};
    memset(peak.profile,255,sizeof peak.profile);
    for(int c=0;c<3;c++) for(int i=0;i<32;i++) peak.hist[c][i]=41;
    for(int m=1;m<=4;m++) {
        struct fx_opd_frame full;
        scope_card(&full,&peak,m,METER_SLOG3,1);
        assert(full.count && full.count<FX_SCOPE_CAP);
        for(unsigned i=0;i<full.count;i++) {
            const FxCanvasRect *r=&full.rect[i];
            if(r->rgba[3]==255 && r->y>=302) assert(r->h==1);
        }
        assert(full.rect[full.count-1].x+full.rect[full.count-1].w==(m==OPD_PARADE?22+23+142/3-2:22+165));
    }
    /* Steep steps require subpixel coverage and a matching fill at every x. */
    for(int c=0;c<4;c++) for(int i=0;i<48;i++) {
        peak.profile[c][i]=((i+c)/3)%2?255:0;
        if(c<3 && i<32) peak.hist[c][i]=peak.profile[c][i];
    }
    for(int curve=0;curve<=1;curve++) for(int m=1;m<=4;m++) {
        struct fx_opd_frame f;
        scope_card(&f,&peak,m,curve,1);
        assert(f.count && f.count<FX_SCOPE_CAP);
        int joins=0,aa=0,edge[170]={0},fill[170]={0};
        for(unsigned i=0;i<f.count;i++) {
            const FxCanvasRect *r=&f.rect[i];
            if(r->y<302) continue;
            int x=r->x-22;
            if(r->rgba[0]==(m==OPD_LUMA?224:(m==OPD_PARADE?224:216))) {
                assert(r->w==1);
                fill[x]=r->y;
            }
            if(r->rgba[0]==255 && r->rgba[1]==(m==OPD_LUMA?255:64)) {
                aa+=r->rgba[3]<255;
                if(!edge[x] || r->y<edge[x]) edge[x]=r->y;
            }
            if(r->rgba[3]!=255) continue;
            assert(r->w==1 || r->h==1);
            joins+=r->h>1;
        }
        for(int x=0;x<170;x++) if(fill[x]) assert(edge[x] && edge[x]<=fill[x]);
        assert(aa && joins && f.rect[f.count-1].x+f.rect[f.count-1].w==(m==OPD_PARADE?90:187));
        scope_card(&f,&peak,m,curve,0);
        for(unsigned i=0;i<f.count;i++) {
            const FxCanvasRect *r=&f.rect[i];
            if(r->y>=302 && r->rgba[0]==255) assert(r->rgba[3]==255);
        }
    }
    assert(options[OPD_AA].value==1);
    set(OPD_AA,0); assert(!reads && !opd_layer && !scope_aa);
    set(OPD_AA,1); assert(!reads && !opd_layer && scope_aa);
    set(OPD_SOURCE,0);
    for(int curve=0;curve<2;curve++) {
        set(OPD_CURVE,curve);
        for(int mode=1;mode<=4;mode++) {
            set(OPD_SCOPE,mode);
            pthread_mutex_lock(&opd_delivery);
            /* Freeze recurring reads while comparing the fixed snapshot. */
            opd_live_stop();
            assert(opd_layer && !canvas->tick(opd_layer));
            PilotMeterScope scope;
            static uint16_t expected[PILOT_OPD_PIXELS],opd_pixels[PILOT_OPD_PIXELS];
            assert(pilot_meter_scope(sample,44*30*8,44,30,curve,&scope));
            opd_panel(&scope,mode,expected);
            assert(!memcmp(&delivery_scope,&scope,sizeof scope));
            assert(fx_scope_copy_snapshot_v1(opd_pixels,sizeof opd_pixels));
            assert(!memcmp(expected,opd_pixels,sizeof expected)); /* legacy copy ABI */
            memset(opd_pixels,0,sizeof opd_pixels);
            assert(pilot_canvas_attach_v2(&lcd,0)==PILOT_STATUS_OK);
            const struct fx_opd_rect *r=&slots[0].current.rect[0];
            assert(r->x==22 && r->y==284 && r->w==170 && r->h==94);
            assert(visible && shown>6 && canvas->tick(opd_layer));
            assert(r->rgba[0]==6 && r->rgba[3]==0xb8 && shown<=FX_SCOPE_CAP);
            int fills=0,strokes=0;
            for(int j=1;j<shown;j++) {
                const FxCanvasRect *q=r+j;
                assert(q->x>=22 && q->y>=284 && q->x+q->w<=192 && q->y+q->h<=378);
                fills+=q->rgba[3]==0x78 || q->rgba[3]==0x70 || q->rgba[3]==0x48;
                strokes+=q->w==1 && q->y>=302 && (q->rgba[0]==255 || q->rgba[1]==255 || q->rgba[2]==255);
            }
            assert(fills && strokes);
            pthread_mutex_unlock(&opd_delivery);
        }
    }
    assert(reads==10 && binds==1);
    set(OPD_SCOPE,OPD_LUMA);
    uint64_t old=opd_layer;
    uint64_t before=slots[0].next.seq;
    set(OPD_AA,0);
    assert(opd_layer==old && slots[0].next.seq>before && reads==10 && opd.mode==OPD_LUMA);
    set(OPD_AA,1);
    assert(opd_layer==old && reads==10 && scope_aa);
    pilot_canvas_attach_v2(&other,0);
    assert(!visible && canvas->tick(old)==FX_CANVAS_RENEW);
    wait_for_refresh(old);
    pthread_mutex_lock(&opd_delivery);
    opd_live_stop();
    assert(!canvas->tick(old) && reads==20);
    fx_canvas_frame(get_ws());
    assert(visible && binds==2);
    /* Switching in the menu must not destroy a detached lease: Canvas
     * needs it to report RENEW when the LCD presenter comes back. */
    old=opd_layer;
    slots[0].last_pass_ms=UINT64_MAX;
    fx_canvas_frame(get_ws());
    assert(!visible && !canvas->tick(old));
    pthread_mutex_unlock(&opd_delivery);
    set(OPD_SCOPE,OPD_HIST);
    assert(opd_layer==old && live.tick && reads==20);
    memset(sample,0,sizeof sample);
    pilot_canvas_attach_v2(&other,0);
    wait_for_refresh(old);
    pthread_mutex_lock(&opd_delivery);
    opd_live_stop();
    assert(reads==30 && opd.mode==OPD_HIST && !strcmp(snapshot.status,"44x30 Avg 0"));
    fx_canvas_frame(get_ws());
    assert(visible);
    old=opd_layer;
    pilot_canvas_attach_v2(&lcd,0);
    assert(canvas->tick(old)==FX_CANVAS_RENEW);
    pthread_mutex_unlock(&opd_delivery);
    set(OPD_SCOPE,OPD_WAVE);
    wait_for_refresh(old);
    pthread_mutex_lock(&opd_delivery);
    opd_live_stop();
    fx_canvas_frame(get_ws());
    assert(visible && reads==40);
    slots[0].last_pass_ms=UINT64_MAX;
    fx_canvas_frame(get_ws());
    pthread_mutex_unlock(&opd_delivery);
    set(OPD_SCOPE,OPD_HIST);
    set(OPD_SCOPE,OPD_OFF);
    pilot_canvas_attach_v2(&lcd,0);
    assert(!live.tick && reads==40);
    fx_canvas_frame(get_ws());
    assert(!visible && !opd_layer && !pilot_canvas_is_active_v1());
    puts("OK: Scope -> Canvas, 4 modes x 2 curves, LCD geometry, renewal and Off");
    return 0;
}
