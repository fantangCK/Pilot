// SPDX-FileCopyrightText: 2026 Himpq and Pilot contributors (https://github.com/Himpq/Pilot)
// SPDX-License-Identifier: GPL-3.0-only
/* Synthetic Unicorn entry only. The caller supplies a freshly gathered Sony
 * stage, independent route evidence and the upstream two-slot display ABI. */
#include "../lcdcal/fx30_output.h"
#include "../lcdcal/src/display.h"
_Static_assert(offsetof(LcdDisplay,receipt)==5312,"unexpected display layout");
__attribute__((section(".text.entry")))
int replay_filter(LcdCpStage *s,const volatile LcdDisplay *d,const LcdCpRoute *r)
{
    uint32_t seq=d->generation;
    if(!seq || seq!=r->generation || r->epoch!=2 || r->channel || r->output!=1 ||
       r->selector || r->foreground!=1 || r->private_panel!=1 || r->hdmi || r->recording ||
       (r->scene!=LCD_CP_STILL && r->scene!=LCD_CP_PHOTO)) return 0;
    __asm__ volatile("dmb sy" ::: "memory");
    if(d->slot[seq&1].generation!=seq) return 0;
    const volatile LcdTransform *t=&d->slot[seq&1].value;
    uint16_t matrix[9],curve[3][49];
    if(t->tone[0] || t->tone[1280]!=1280) return 0;
    for(unsigned c=0;c<3;c++) {
        for(unsigned row=0;row<3;row++) {
            int acc=0;
            for(unsigned k=0;k<3;k++) {
                uint16_t raw=s->matrix[3*c+k];
                int q=coefficient(raw);
                if((raw>2047 && raw!=(uint16_t)q) || (c==k && q<128)) return 0;
                acc+=t->mix[3*k+row]*q;
            }
            int v=(acc+8192-(acc<0))>>14;
            if(v< -1024 || v>1023 || (row==c && v<128)) return 0;
            matrix[3*c+row]=v&2047;
        }
        if(s->curve[c][0] || s->curve[c][48]!=1280) return 0;
        for(unsigned i=0;i<49;i++) {
            unsigned x=s->curve[c][i];
            if(x>1280 || (i && x<s->curve[c][i-1])) return 0;
            unsigned y=t->tone[x];
            if(y>1280 || (i && y<curve[c][i-1])) return 0;
            curve[c][i]=y;
        }
    }
    __asm__ volatile("dmb sy" ::: "memory");
    if(d->generation!=seq || d->slot[seq&1].generation!=seq) return 0;
    for(unsigned i=0;i<9;i++) s->matrix[i]=matrix[i];
    for(unsigned c=0;c<3;c++) for(unsigned i=0;i<49;i++) s->curve[c][i]=curve[c][i];
    return 1;
}
