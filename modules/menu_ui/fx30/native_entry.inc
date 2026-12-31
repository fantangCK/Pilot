/* FX30 6.01 QEMU only. Settings is the final tab; the bytes after it in
 * appFw are unrelated pointers. Extend only the private copy, never appFw. */
__attribute__((visibility("default")))
int pilot_fx30_bind_entry_v1(const FxNativeEntryPolicy *p, size_t bytes)
{
    enum { tab=0xbe58, stride=0x1f0, end=tab+16+14*stride };
    static const uint32_t settings[]={7,0x02006243,14,0};
    static const uint32_t last[]={0x3a,0x0200633e,17,0};
#ifdef FX_DIRECT_GROUPS
    static const uint32_t pilot[]={0x3c,PILOT_RID_MENU_LABEL,FX_GROUPS,0};
    FxLayout layout={0};
    FxLayoutRead read_layout=(FxLayoutRead)dlsym(RTLD_DEFAULT,"pilot_fx30_menu_layout_v1");
    if(!read_layout || !read_layout(&layout,sizeof layout)) return 0;
    size_t order[FX_GROUPS], ranks[FX_GROUPS];
    for(size_t i=0;i<FX_GROUPS;i++) {
        size_t rank=layout.groups[i];
        fx_insert(order,ranks,i,i,rank?rank:SIZE_MAX);
    }
#else
    static const uint32_t pilot[]={0x3c,PILOT_RID_MENU_LABEL,1,0};
    const struct menu_row_entry row={PILOT_GROUP_ID,0,(uintptr_t)g_desc};
#endif
    _Static_assert(end==0xd988 && end+stride<=sizeof g_menu_table,"clone capacity");
    uintptr_t got=0;
    if(!p || bytes!=sizeof *p || p->version!=1 || p->enabled!=1 ||
       p->menu_kind!=1 || p->after_setup_options!=1 || !g_installed || !g_api) return 0;
    pthread_mutex_lock(&g_lock);
    int ok=0;
    if(read_appfw_bytes(g_appfw_base+APPFW_GOT_MENU_TABLE,&got,sizeof got)!=PILOT_STATUS_OK ||
       got!=(uintptr_t)g_menu_table || memcmp(g_menu_table+tab,settings,sizeof settings) ||
       memcmp(g_menu_table+end-stride,last,sizeof last)) goto done;
    memset(g_menu_table+end,0,stride);
    memcpy(g_menu_table+end,pilot,sizeof pilot);
#ifdef FX_DIRECT_GROUPS
    for(size_t i=0;i<FX_GROUPS;i++) {
        uintptr_t expected=fx_ids[i]==PILOT_GROUP_ID?(uintptr_t)g_desc:0;
        if(g_fx30_nonsetting_array[fx_ids[i]]!=expected) goto done;
    }
    for(size_t i=0;i<FX_GROUPS;i++) {
        size_t id=order[i];
        uint32_t rid=FX_NATIVE_RID+(uint32_t)id;
        memcpy(fx_desc[id],g_desc,sizeof g_desc);
        memcpy(fx_desc[id],&rid,sizeof rid);
        g_fx30_nonsetting_array[fx_ids[id]]=(uintptr_t)fx_desc[id];
        struct menu_row_entry row={fx_ids[id],0,(uintptr_t)fx_desc[id]};
        memcpy(g_menu_table+end+16+i*sizeof row,&row,sizeof row);
    }
    fx_direct_ready=1;
#else
    memcpy(g_menu_table+end+16,&row,sizeof row);
#endif
    __atomic_store_n((uint32_t *)(g_menu_table+tab+8),15u,__ATOMIC_RELEASE);
    ok=1;
done:
    pthread_mutex_unlock(&g_lock);
    ui_log(ok?"PILOT_UI_NATIVE appended Settings group":"PILOT_UI_ERR native entry refused");
    return ok;
}
