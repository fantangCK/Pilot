/* SPDX-FileCopyrightText: 2026 Himpq and Pilot contributors
 * SPDX-License-Identifier: MIT
 * Adapted from Pilot Canvas and the fx30-fw-search/pilot monitor port.
 * https://github.com/Himpq/Pilot — see ../../LICENSE.
 */
#include <assert.h>
#include <stdio.h>
#include "opd_panel.h"

static void put(uint8_t *p,unsigned value)
{
    p[0]=(uint8_t)value;
    p[1]=(uint8_t)(value>>8);
}

static void test_panel(unsigned w,unsigned h)
{
    static uint16_t pixels[PILOT_OPD_PIXELS];
    PilotMeterScope s={.cols=w,.rows=h};
    memset(s.profile[0],255,w);
    memset(s.profile[1],128,w);
    memset(s.profile[3],64,w);
    s.hist[0][0]=s.hist[1][31]=s.hist[2][0]=w*h;
    PilotMeterScope saved=s;
#define AT(x,y) pixels[(y)*PILOT_OPD_WIDTH+(x)]
    opd_panel(&s,OPD_LUMA,pixels);
    assert(AT(100,132)==0xffff && AT(100,131)!=0xffff);
    opd_panel(&s,OPD_PARADE,pixels);
    assert((AT(50,6)&0xf00f)==0xf00f && (AT(50,6)&0x0f00)!=0x0f00);
    assert((AT(150,90)&0x0f0f)==0x0f0f && (AT(250,173)&0x00ff)==0x00ff);
    opd_panel(&s,OPD_WAVE,pixels);
    assert((AT(200,6)&0xf00f)==0xf00f && (AT(200,90)&0x0f0f)==0x0f0f);
    assert((AT(200,173)&0x00ff)==0x00ff);
    opd_panel(&s,OPD_HIST,pixels);
    /* Shared post-smoothing peak, coincident red/blue, both endpoints. */
    assert((AT(6,6)&0xf0ff)==0xf0ff && (AT(329,6)&0x0f0f)==0x0f0f);
    assert(AT(160,6)==0x334c && AT(160,173)==0xffff);
    assert(!memcmp(&saved,&s,sizeof s));
    unsigned impulse[]={0,0,16,0,0};
    opd_smooth(impulse,5);
    assert(!memcmp(impulse,(unsigned[]){1,4,6,4,1},sizeof impulse));
#undef AT
}

static void test_fx30(void)
{
    enum { COLS=44, ROWS=30, BYTES=COLS*ROWS*8 };
    uint8_t grid[BYTES+128]={0};
    static uint16_t dark[PILOT_OPD_PIXELS],bright[PILOT_OPD_PIXELS];
    PilotMeterScope a,b;
    test_panel(COLS,ROWS);
    for(unsigned curve=METER_709;curve<=METER_SLOG3;curve++) {
        memset(grid,0,sizeof grid);
        put(grid,0xffff); /* signed pedestal, not a white sample */
        assert(pilot_meter_scope(grid,BYTES,COLS,ROWS,curve,&a));
        assert(a.hist[0][curve==METER_709 ? 0 : 1]==COLS*ROWS);
        for(size_t i=0;i<BYTES;i+=2) put(grid+i,2048);
        assert(pilot_meter_scope(grid,BYTES,COLS,ROWS,curve,&b));
        assert(b.profile[3][COLS-1]>a.profile[3][COLS-1]);
        for(unsigned mode=OPD_LUMA;mode<=OPD_HIST;mode++) {
            opd_panel(&a,mode,dark);
            opd_panel(&b,mode,bright);
            assert(memcmp(dark,bright,sizeof dark)!=0);
        }
        /* The extra producer trailer must not be interpreted as grid rows. */
        PilotMeterScope saved=b;
        assert(!pilot_meter_scope(grid,BYTES-1,COLS,ROWS,curve,&b));
        assert(!pilot_meter_scope(grid,sizeof grid,COLS,ROWS,curve,&b));
        assert(!memcmp(&saved,&b,sizeof b));
    }
}

int main(void)
{
    test_fx30();
    uint8_t data[44*32*8+1]={0};
    uint8_t *raw=data+1; /* unaligned, little endian */
    PilotMeterScope s;
    for(unsigned w=44;w<=48;w+=4) {
        unsigned h=w==44 ? 32 : 26;
        test_panel(w,h);
        size_t bytes=w*h*8;
        memset(raw,0,bytes);
        assert(pilot_meter_scope(raw,bytes,w,h,METER_709,&s));
        assert(s.cols==w && s.rows==h && s.hist[0][0]==w*h && !s.profile[3][0]);
        assert(pilot_meter_scope(raw,bytes,w,h,METER_SLOG3,&s));
        assert(s.profile[3][0]==9 && s.hist[1][1]==w*h);
        /* Four brightest per column, not a single maximum or whole-column mean. */
        for(unsigned y=0;y<5;y++) put(raw+y*8*w,y==4 ? 4095 : 0);
        put(raw+4*w+2,4095);
        put(raw+4,4095); put(raw+6,4095); put(raw+4*w+4,4095);
        assert(pilot_meter_scope(raw,bytes,w,h,METER_709,&s));
        assert(s.profile[0][0]==64 && s.profile[2][0]==64 && s.profile[1][0]==0);
        assert(s.profile[1][1]==64 && s.profile[0][1]==64 && s.profile[2][1]==0);
        assert(s.hist[0][31]==2 && s.hist[1][31]==1 && s.hist[2][31]==1);
        for(size_t i=0;i<bytes;i+=2) put(raw+i,4095);
        assert(pilot_meter_scope(raw,bytes,w,h,METER_SLOG3,&s));
        assert(s.profile[3][w-1]==159 && s.hist[2][19]==w*h);
        PilotMeterScope saved=s;
        assert(!pilot_meter_scope(raw,bytes-1,w,h,METER_709,&s));
        assert(!pilot_meter_scope(raw,bytes,w,h,99,&s));
        assert(!pilot_meter_scope(raw,bytes,47,h,METER_709,&s));
        put(raw+bytes-2,4096);
        assert(!pilot_meter_scope(raw,bytes,w,h,METER_709,&s));
        assert(!memcmp(&saved,&s,sizeof s));
    }
    puts("OK: OPD replay, RGBY profiles, RGB histograms, four RGBA4444 panels, bounds and rejected frames");
}
