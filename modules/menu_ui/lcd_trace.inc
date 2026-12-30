/* SPDX-License-Identifier: GPL-3.0-only */
/* FX30 6.01 live lab. Canvas independently checks AP, CP and fresh samples. */
#define FX_LCD_TRACE 1
static _Atomic unsigned fx_lcd_raw,fx_lcd_boundary;
static void fx_lcd_tick(void *presenter)
{
    if (presenter) ++fx_lcd_raw;
}
static void fx_lcd_enter_menu(void)
{
    fx_lcd_boundary=fx_lcd_raw;
    g_in_pilot_293=1;
}
__attribute__((visibility("default"))) unsigned pilot_fx30_lcd_updates_v1(void)
{
    return fx_lcd_raw;
}
__attribute__((visibility("default"))) int pilot_fx30_lcd_menu_v1(void)
{
    /* Only the LCD worker may disregard a stale navigation flag. */
    if (!g_in_pilot_293) return 0;
    unsigned boundary=fx_lcd_boundary,raw=fx_lcd_raw;
    uint32_t menu,top[2],again;
    if (!g_api || !g_api->memory_read || !g_appfw_base ||
        g_api->memory_read(g_appfw_base+0x82205e4,&menu,sizeof menu) || menu ||
        g_api->memory_read(g_appfw_base+0x83694b0,top,sizeof top) || top[0] || top[1] ||
        g_api->memory_read(g_appfw_base+0x82205e4,&again,sizeof again) || again) {
        fx_lcd_boundary=fx_lcd_raw;
        return 1;
    }
    return raw-boundary<2u || boundary!=fx_lcd_boundary;
}
