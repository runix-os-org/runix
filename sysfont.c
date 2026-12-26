#include "runix.h"

/* ============================================================
   Системный шрифт Runix: /sys/font.ttf (DejaVu Sans) и /sys/fontb.ttf
   (жирный). Буква рисуется сглаженной и вписывается в клетку 8x8
   или 8x16, как старые буквы, — поэтому все окна остаются на месте.
   Память: 76..77 МБ (нужна верхняя память, >= 96 МБ).
   ============================================================ */
#define SYSFONT_MEM ((u8 *)0x4C00000)
static struct ttf_face sysf[3];              /* обычный, жирный, моноширинный (для Терминала и кода) */
int sysfont_mono;                            /* 1 — сейчас рисуется "код": моноширинным шрифтом */
static struct ttf_cache sysc;
static int sys_ok, sys_sharp;

/* (4.4) шрифт может лежать сжатым (RXZ1 — как модули): на дискете тесно */
static int font_read(const char *path, u8 *dst, u8 *tmp)
{
    int n = fs_read_file(path, (char *)tmp, 0x10000);
    if (n < 12 || memcmp(tmp, "RXZ1", 4)) { if (n > 0) memcpy(dst, tmp, n); return n; }
    int raw = tmp[4] | tmp[5] << 8 | tmp[6] << 16;
    return raw <= 0x10000 && inflate(tmp + 10, n - 10, dst, 0x10000) == raw ? raw : -1;
}
void sysfont_load(void)
{
    sys_ok = 0;
    if (!himem_ok() || !fs_ready()) return;
    u8 *mem = SYSFONT_MEM;
    u8 *tmp = mem + 0x30000;                                    /* (там потом кэш букв) */
    int n = font_read("/sys/font.ttf", mem, tmp);
    if (n <= 0 || !ttf_parse(&sysf[0], mem, n)) return;
    int m = font_read("/sys/fontb.ttf", mem + 0x10000, tmp);
    if (m <= 0 || !ttf_parse(&sysf[1], mem + 0x10000, m)) sysf[1] = sysf[0];
    int k = font_read("/sys/fontm.ttf", mem + 0x20000, tmp);
    if (k <= 0 || !ttf_parse(&sysf[2], mem + 0x20000, k)) sysf[2] = sysf[0];
    ttf_cache_init(&sysc, mem + 0x30000, 0xC0000 - 0x30000);   /* (последние 256 КБ — шрифт Юникода, uni.c) */
    sys_sharp = fs_setting_get(SET_SHARP);
    sys_ok = 1;
}

int sysfont_on(void) { return sys_ok && !sys_sharp; }
const struct ttf_face *sysfont_face(int which) { return sys_ok ? &sysf[which > 2 ? 0 : which < 0 ? 0 : which] : 0; }   /* 0 обычный, 1 жирный, 2 моноширинный */

/* буква ch системным шрифтом в клетке cw x ch (8x8 или 8x16) */
void sysfont_char(int x, int y, int ch, u16 c, int cw, int chh, int bold)
{
    ch &= 255;
    if (ch == ' ' || ch == 0 || ch == 1) return;
    int fi = sysfont_mono ? 2 : bold ? 1 : 0;
    const struct ttf_face *f = &sysf[fi];
    int px = chh >= 16 ? 15 : 12;
    int s = gfx_scaled() ? gfx_scale() : 256;
    if (s != 256) {                                         /* большой экран: буква сразу в настоящем размере — чёткая */
        int spx = px * s / 256, scw = cw * s / 256;
        int gid = ttf_gid(f, code_to_cp(ch));
        if (!gid && ch >= 128) return;
        int adv = ttf_adv64(f, spx, gid);
        int xs = adv > scw * 64 ? scw * 64 * 256 / adv : 256;
        const struct ttf_gent *g = ttf_glyph(&sysc, f, fi, spx, xs, code_to_cp(ch));
        if (!g || !g->w) return;
        int aw = adv * xs / 256;
        int gx = x * s / 256 + (scw * 64 - aw) / 128 + g->left, base = y * s / 256 + (chh >= 16 ? 12 : 8) * s / 256;
        const u8 *bm = sysc.pool + g->off;
        for (int j = 0; j < g->h; j++)
            for (int i = 0; i < g->w; i++) { int a = bm[j * g->w + i]; if (a) gfx_blend_phys(gx + i, base + g->top + j, c, a); }
        return;
    }
    int gid = ttf_gid(f, code_to_cp(ch));
    if (!gid && ch >= 128) return;
    int adv = ttf_adv64(f, px, gid);
    int xs = adv > cw * 64 ? cw * 64 * 256 / adv : 256;   /* широкая буква — сжимаем, чтобы влезла в клетку */
    const struct ttf_gent *g = ttf_glyph(&sysc, f, fi, px, xs, code_to_cp(ch));
    if (!g || !g->w) return;
    int aw = adv * xs / 256;
    int gx = x + (cw * 64 - aw) / 128 + g->left, base = y + (chh >= 16 ? 12 : 8);
    const u8 *bm = sysc.pool + g->off;
    for (int j = 0; j < g->h; j++)
        for (int i = 0; i < g->w; i++) {
            int a = bm[j * g->w + i];
            if (a) gfx_blend(gx + i, base + g->top + j, c, a);
        }
}
