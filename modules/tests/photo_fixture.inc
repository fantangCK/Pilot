/* Only the SDK memory reads are simulated. Optional stock ELF supplies the
 * actual getter code. Never execute it or infer sensor activity from the model. */
#define BASE ((uintptr_t)0x10000000)
static const unsigned cells[]={0x822ad98,0x8229ba0,0x83227dc,0x822aecc,0x822aeb8};
static unsigned values[]={2,1,0,0,0},calls,fail_at,tear_at;
static FILE *stock;
static unsigned recording,slot_busy,still_busy;
static unsigned burst_values[]={1,0,1,5,1,2};
static const unsigned burst_cells[]={0x831ebd8,0x8321714,0x831d9fc,0x831da10,0x831edb4,0x831edc4};
static const unsigned stat_cells[]={0x8229b80,0x8229b90,0x8321eec,0x8321f1c,0x8322414,0x8322424,
                                    0x8321edc,0x8321efc,0x8321f0c,0x832206c,0x83220ac,0x8229b70,0x8229ecc,0x8230d3a,0x8322434,0x83220bc};
static unsigned stats[]={0,0,298,298,0,0,24,0,298,0,0,0,0,0,0,0};
static unsigned tact_values[]={0,0};
static const unsigned tact_cells[]={0x8362ae4,0x8362b20};
static const unsigned rec_cells[]={0x8322c18,0x8322c28,0x8364da4,0x8364db4};
static const unsigned rec_leaves[]={0x293dae8,0x293db10,0x2944114,0x294413c};
static PilotStatus read_ap(uintptr_t address,void *out,size_t size)
{
    uintptr_t off=address-BASE;
    if(++calls==fail_at) return PILOT_STATUS_IO;
    if(size==20) {
        if(stock) {
            assert(!fseek(stock,(long)off,SEEK_SET) && fread(out,1,size,stock)==size);
        } else {
            const FxPhotoField *groups[]={photo_fields,burst_fields,tact_fields,stat_fields};
            const unsigned lengths[]={5,6,2,sizeof stat_fields/sizeof *stat_fields};
            const FxPhotoField *found=NULL;
            for(unsigned k=0;k<4;k++) for(unsigned j=0;j<lengths[k];j++)
                if(groups[k][j].leaf==off) found=&groups[k][j];
            if(found) memcpy(out,found->code,size);
            else {
                size_t i;
                for(i=0;i<4 && rec_leaves[i]!=off;i++);
                assert(i<4);
                const uint32_t last[]={0x911b6000,0x911ba000,0x91219000,0x9121d000};
                uint32_t words[]={i<2?0xf002c700:0x9002c6e0,0x91150000,
                                  i<2?0x91440800:0x91451000,last[i],0xd65f03c0};
                memcpy(out,words,size);
            }
        }
        if(calls==tear_at) ((unsigned char *)out)[0]^=1;
        return PILOT_STATUS_OK;
    }
    for(unsigned i=0;i<5;i++) if(off==cells[i]) {
        assert(size==(i==3?1:4));
        unsigned v=values[i]^(calls==tear_at);
        memcpy(out,&v,size); return PILOT_STATUS_OK;
    }
    for(unsigned i=0;i<sizeof stat_cells/sizeof *stat_cells;i++) if(off==stat_cells[i]) {
        unsigned v=stats[i]^(calls==tear_at);
        assert(size==(i==13?1:4));memcpy(out,&v,size);return PILOT_STATUS_OK;
    }
    for(unsigned i=0;i<2;i++) if(off==tact_cells[i]) {
        unsigned v=tact_values[i]^(calls==tear_at);
        assert(size==4);memcpy(out,&v,size);return PILOT_STATUS_OK;
    }
    for(unsigned i=0;i<6;i++) if(off==burst_cells[i]) {
        unsigned v=burst_values[i]^(calls==tear_at);
        assert(size==4);memcpy(out,&v,size);return PILOT_STATUS_OK;
    }
    for(unsigned i=0;i<4;i++) if(off==rec_cells[i]) {
        unsigned v=(i==0 && still_busy?2:i<2?recording:(i==2 && slot_busy?0:!recording))^(calls==tear_at);
        assert(size==4);memcpy(out,&v,size);return PILOT_STATUS_OK;
    }
    return PILOT_STATUS_RANGE;
}
static uint32_t cp_s1,cp_s2,cp_mask,cp_seq,cp_busy,cp_fault,cp_count;
static unsigned cancel_read,change_read,bad_gate,s1_flip;
static PilotStatus read_stage(uint64_t a,void *dst,size_t n)
{
    const uint32_t m=0x152fe30;
    if(++cp_count==cp_fault) return PILOT_STATUS_IO;
    if(cp_count==cancel_read) pilot_precapture_cancel_v1(); /* no module lock held */
    if(cp_count==change_read) stats[13]=1;
    uint32_t data[64]={0};assert(n<=sizeof data);
    if(a==m+0x10 && n==8) {data[0]=cp_s1;data[1]=1;}
    else if((a==m+0x40 && n==144) || (a==m+0xd0 && n==132)) {
        unsigned first=a==m+0x40?0:12;
        for(unsigned i=0;i<n/12;i++) data[i*3]=((first+i==1) && cp_s1)^(s1_flip==first+i+1);
    }
    else if(a==m+0x15c && n==212) {
        data[0]=0x40b451;data[1]=cp_s2;data[2]=1;
        for(unsigned i=0;i<13;i++) data[4+4*i]=(cp_mask>>i)&1;
    } else if(a==m+0x26c && n==48) {
        data[0]=m+0x158;data[1]=m+0x288;data[8]=cp_s1;
        if(bad_gate) data[bad_gate]^=1;
    } else if(a==0x154c110 && n==4) data[0]=cp_seq;
    else if(n==48 && (a==0x1550d8c || a==0x1550dbc || a==0x1550e4c)) {
        data[1]=data[2]=(uint32_t)a+4;data[5]=data[6]=(uint32_t)a+20;
        data[11]=1;
        if(a==0x1550dbc && cp_busy) data[cp_busy]^=cp_busy==11?256:1;
    } else {
        const char *path=getenv("PILOT_PHOTO_STOCK_CP");
        assert(n==16);
        if(path) {
            FILE *f=fopen(path,"rb");assert(f);
            assert(!fseek(f,(long)(a-0x108000),SEEK_SET) && fread(data,1,n,f)==n);
            fclose(f);
        } else {
            unsigned k=0;
            for(;k<sizeof fx_cp_fields/sizeof *fx_cp_fields;k++) if(a==fx_cp_fields[k].va) break;
            assert(k<sizeof fx_cp_fields/sizeof *fx_cp_fields);
            memcpy(data,fx_cp_fields[k].expected,n);
        }
    }
    memcpy(dst,data,n);return PILOT_STATUS_OK;
}
