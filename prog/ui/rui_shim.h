/* rui_shim.h — (4.3) то немногое из ядра, что нужно ttf.c внутри программы */
#ifndef RUI_SHIM_H
#define RUI_SHIM_H
#include <string.h>
#include <runix.h>
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
struct ttf_face {
    const u8 *head, *cmap, *hhea, *hmtx, *loca, *glyf, *maxp, *cmapsub;
    u32 cmap_len, hmtx_len, loca_len, glyf_len;
    int upem, locfmt, nglyphs, nhm, asc, desc, cmapfmt;
};
struct ttf_gent { u32 off; u16 xs, code; u8 px, fid, w, h; signed char left, top; };
struct ttf_cache { struct ttf_gent *tab; u8 *pool, *work; u32 size, used; };
void ttf_cache_clear(struct ttf_cache *c);
int ttf_gid(const struct ttf_face *f, u32 cp);
int ttf_scale(const struct ttf_face *f, int px);
int ttf_fs(int v, int S);
static unsigned short rui_cp[128];
static int code_to_cp(int c)
{
    c &= 255;
    if (c < 128) return c;
    if (!rui_cp[0]) for (int i = 0; i < 128; i++) rui_cp[i] = (unsigned short)rx_charmap(128 + i);
    return rui_cp[c - 128];
}
#endif
