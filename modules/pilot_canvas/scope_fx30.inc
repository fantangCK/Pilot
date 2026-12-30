/* SPDX-FileCopyrightText: 2026 Himpq and Pilot contributors
 * SPDX-License-Identifier: MIT
 * https://github.com/Himpq/Pilot a8a3a76 canvas_scope_widget.c, adapted for
 * the bounded FX30 LCD rectangle presenter. No ILCE-6700 camera addresses. */
#include "font.h"
#include "opd_panel.h"
static void scope_rect(struct fx_opd_frame *f,int x,int y,int w,int h,uint32_t argb)
{
    if(w<=0 || h<=0 || f->count>=FX_SCOPE_CAP) return;
    f->rect[f->count++]=(FxCanvasRect){22+x,284+y,w,h,
        {(argb>>16)&255,(argb>>8)&255,argb&255,argb>>24}};
}
static void scope_text(struct fx_opd_frame *f,int x,int y,const char *s,uint32_t color)
{
    for(;*s;s++,x+=6) {
        const uint8_t *g=glyph(*s);
        for(int j=0;j<7;j++) for(int i=0;i<5;) {
            if(!(g[j]&(16>>i))) { i++; continue; }
            int start=i++;
            while(i<5 && (g[j]&(16>>i))) i++;
            scope_rect(f,x+start,y+j,i-start,1,color);
        }
    }
}
static void scope_card(struct fx_opd_frame *f,const PilotMeterScope *s,int mode,int curve,int aa)
{
    static const char *const titles[]={"","LUMA","PARADE","RGBW","HIST"};
    static const uint32_t line[]={0xffff4050,0xff38ff68,0xff38a0ff,0xffffffff};
    static const uint32_t top[]={0x44d82838,0x4428c858,0x482078f0,0x78e0e8f0};
    static const uint32_t bot[]={0x18701018,0x18106828,0x18103888,0x28788088};
    static const uint32_t pt[]={0x70e02838,0x7028d858,0x702078f0};
    static const uint32_t pb[]={0x24781018,0x24107028,0x24103888};
    int parade=mode==OPD_PARADE,hist=mode==OPD_HIST,luma=mode==OPD_LUMA;
    int left=hist?5:23,width=165-left,height=hist?61:70;
    f->count=0;
    scope_rect(f,0,0,170,94,0xb806080a);
    scope_text(f,6,4,titles[mode],0xffffffff);
    scope_text(f,132,4,curve?"SLOG3":"709",0xd8c0d0e0);
    scope_rect(f,6,14,158,1,0x78606870);
    for(int i=0;i<=4;i++) scope_rect(f,left,18+height*i/4,width,1,i==2?0x90808890:0x58485058);
    int div=parade?3:6;
    for(int i=0;i<=div;i++) scope_rect(f,left+(width-1)*i/div,18,1,height+1,i&&i<div?0x40485058:0x78606870);
    scope_text(f,hist?5:15,83,"0",0xd8c0c8d0);
    scope_text(f,hist?79:9,hist?83:50,"50",0xd8c0c8d0);
    scope_text(f,hist?148:3,hist?83:16,"100",0xd8c0c8d0);
    unsigned values[4][48],peak=hist?1:255;
    int n=hist?32:(int)s->cols,first=luma?3:0,last=luma?3:2;
    for(int c=first;c<=last;c++) {
        for(int i=0;i<n;i++) values[c][i]=hist?s->hist[c][i]:s->profile[c][i];
        opd_smooth(values[c],n);
        for(int i=0;i<n;i++) if(values[c][i]>peak) peak=values[c][i];
    }
    /* One Q8 sample per LCD column. Both fill and stroke use this very same
     * sample, not two independently resampled approximations. Draw all fills
     * first so translucent channels cannot paint over another outline. */
    int ys[4][160];
    int base=18+height-1;
    for(int pass=0;pass<2;pass++) for(int c=last;c>=first;c--) {
        int x=left+(parade?width*c/3+2:0),w=parade?width*(c+1)/3-width*c/3-4:width;
        for(int i=0;i<w;i++) {
            if(!pass) {
                int q=i*(n-1)*256/(w-1),j=q>>8;
                unsigned v=values[c][j]*(256-(q&255));
                if(j+1<n) v+=values[c][j+1]*(q&255);
                int y=ys[c][i]=base*256-(int)((v*(height-1)+peak/2)/peak);
                if(!aa) ys[c][i]=y=(y+128)&~255;
                int start=(y+255)>>8,h=base-start,mid=(h+1)/2;
                scope_rect(f,x+i,start,1,mid,parade?pt[c]:top[c]);
                scope_rect(f,x+i,start+mid,1,h-mid,parade?pb[c]:bot[c]);
                continue;
            }
            /* Integrate the vertical extent of this column. Neighbouring
             * columns meet at their midpoint even on steep parade peaks. */
            int y=ys[c][i],lo=y,hi=y+256;
            for(int k=i-1;k<=i+1;k+=2) if(k>=0 && k<w) {
                int edge=(y+ys[c][k])/2+128;
                if(edge<lo) lo=edge;
                if(edge>hi) hi=edge;
            }
            if(!aa) { lo=(lo+128)&~255; hi=(hi+128)&~255; }
            int a=(lo+255)>>8,b=hi>>8;
            uint32_t rgb=line[c]&0xffffff;
            if(lo&255) scope_rect(f,x+i,a-1,1,1,rgb|((uint32_t)(256-(lo&255))<<24));
            scope_rect(f,x+i,a,1,b-a,line[c]);
            if(hi&255) scope_rect(f,x+i,b,1,1,rgb|((uint32_t)(hi&255)<<24));
        }
    }
}
