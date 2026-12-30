// SPDX-FileCopyrightText: 2026 Himpq and Pilot contributors (https://github.com/Himpq/Pilot)
// SPDX-License-Identifier: GPL-3.0-only
/* Module-scoped config.txt. Never overwrite foreign data or a changed draft. */
static const char *const keys[PARAMS]={"temp","tint","sat","contrast","gamma","red","green","blue"};
static const PilotFileApi *files;
static int draft[PARAMS],saved[PARAMS],loaded;
static int read_config(int values[PARAMS])
{
    char buf[192]; size_t len=0;
    if(!files || files->struct_size<offsetof(PilotFileApi,write_bytes) || !files->read_bytes) return 0;
    PilotStatus rc=files->read_bytes(files,"config.txt",buf,sizeof buf,&len);
    if(rc==PILOT_STATUS_NOT_FOUND) { memset(values,0,sizeof draft); return 1; }
    if(rc || !len || len>=sizeof buf || memchr(buf,0,len)) return 0;
    buf[len]=0;
    unsigned seen=0;
    for(char *p=buf;*p;) {
        unsigned k=0;
        for(;k<PARAMS;k++) {
            size_t n=strlen(keys[k]);
            if(!strncmp(p,keys[k],n) && p[n]=='=') { p+=n+1; break; }
        }
        if(k==PARAMS || (seen&(1u<<k))) return 0;
        seen|=1u<<k;
        int neg=*p=='-'; p+=neg;
        if(*p<'0' || *p>'7') return 0;
        values[k]=(*p++-'0')*(neg?-1:1);
        if(*p=='\r') p++;
        if(*p && *p++!='\n') return 0;
    }
    return seen==(1u<<PARAMS)-1 ? 2 : 0;
}
static int load_draft(void)
{
    int check[PARAMS];
    loaded=read_config(check);
    if(!loaded) return 0;
    memcpy(draft,check,sizeof draft); memcpy(saved,check,sizeof saved);
    return 1;
}
static int save_draft(void)
{
    int check[PARAMS]; char buf[192]; size_t used=0;
    if(!loaded || files->struct_size<offsetof(PilotFileApi,append_bytes) || !files->write_bytes ||
       read_config(check)!=loaded || memcmp(check,saved,sizeof saved)) return 0;
    for(int i=0;i<PARAMS;i++) {
        if(draft[i]<-7 || draft[i]>7) return 0;
        int n=snprintf(buf+used,sizeof buf-used,"%s=%d\n",keys[i],draft[i]);
        if(n<=0 || (size_t)n>=sizeof buf-used) return 0;
        used+=(size_t)n;
    }
    if(files->write_bytes(files,"config.txt",buf,used) || read_config(check)!=2 || memcmp(check,draft,sizeof draft)) {
        loaded=0; return 0;
    }
    loaded=2; memcpy(saved,draft,sizeof saved); return 1;
}
