#include <assert.h>
#include "../grid/pilot_grid_geom.c"
#include <stdio.h>
#include "../grid/geometry.h"
int main(void) {
    Rect view={0,60,640,360},r;
    assert(fit_rect(view,1,1,&r) && r.x==140 && r.y==60 && r.w==360 && r.h==360);
    assert(fit_rect(view,9,16,&r) && r.x==219 && r.w==202);
    assert(fit_rect((Rect){12,8,600,400},3,2,&r) && r.x==12 && r.y==8 && r.w==600 && r.h==400);
    assert(!fit_rect(view,1,0,&r) && !fit_rect(view,1,UINT32_MAX,&r));
    Grid g=grid_default(); g.primary=7; g.rotate=1; g.dx=100;
    assert(grid_box(view,&g,g.primary,&r) && r.w==202 && r.x==438);
    static uint16_t pixels[640*360+2];
    Surface s={pixels+1,640,360}; pixels[0]=pixels[640*360+1]=0xabcd;
    g=grid_default();
    for(int i=1;i<=12;i++) {
        memset(s.data,0,640*360*2); g.guide=i;
        assert(fx_grid_paint(s,&g));
        int count=0;
        for(int j=0;j<640*360;j++) count+=!!s.data[j];
        assert(count>10 && count<640*360 && pixels[0]==0xabcd && pixels[640*360+1]==0xabcd);
    }
    /* Default G1 guides must match the unmodified upstream rasterizer. */
    static uint16_t ref[640*360];
    for(int k=1;k<=6;k++) {
        if(k==4 || k==5) continue;
#ifdef PILOT_MODEL_FX30
        if(k==3) continue; /* bounded Sprite diagonals */
#endif
        GridLayout layout;
        assert(grid_layout_build(k==6?GRID_MODE_CENTER_CROSS:(GridMode)k,640,360,&layout));
        memset(ref,0,sizeof ref); memset(s.data,0,sizeof ref);
        grid_paint(ref,640,360,&layout); g.guide=k;
        assert(fx_grid_paint(s,&g) && !memcmp(s.data,ref,sizeof ref));
    }
    g.guide=0; g.primary=3; g.secondary=8; g.safe=2; g.center=1; g.mask=2;
    memset(s.data,0,640*360*2);
    assert(fx_grid_paint(s,&g) && s.data[0]==8 && s.data[180*640+320]);
    g.a=0; assert(!fx_grid_paint(s,&g));
    puts("OK: Grid, ratios, offset, rotation, spiral, dual frame and matte");
}
