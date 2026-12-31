/* ddc.inc — (4.7) что за монитор (EDID) и какой частотой ему светить.
   Расчёт частоты — intel_dpll_mgr.c из драйвера i915 (лицензия MIT, Copyright Intel Corporation). */
struct mode { int khz, w, hs, he, ht, h, vs, ve, vt, hp, vp; };
#define MAX_KHZ 165000                               /* предел обычного HDMI/DVI */
static int edid_ok(const u8 *e) { static const u8 h[8] = { 0, 255, 255, 255, 255, 255, 255, 0 }; return !memcmp(e, h, 8) && (e[20] & 0x80); }
static int dtd(const u8 *d, struct mode *m)          /* одна запись о размере: 18 байт */
{
    int k = (d[0] | d[1] << 8) * 10, hb, vb, ho, hw, vo, vw;
    if (!k || (d[17] & 0x80)) return 0;              /* нет или через строку */
    m->khz = k;
    m->w = d[2] | (d[4] & 0xF0) << 4; hb = d[3] | (d[4] & 15) << 8;
    m->h = d[5] | (d[7] & 0xF0) << 4; vb = d[6] | (d[7] & 15) << 8;
    ho = d[8] | (d[11] & 0xC0) << 2; hw = d[9] | (d[11] & 0x30) << 4;
    vo = d[10] >> 4 | (d[11] & 0x0C) << 2; vw = (d[10] & 15) | (d[11] & 3) << 4;
    m->hs = m->w + ho; m->he = m->hs + hw; m->ht = m->w + hb;
    m->vs = m->h + vo; m->ve = m->vs + vw; m->vt = m->h + vb;
    m->hp = (d[17] & 0x18) == 0x18 && (d[17] & 2); m->vp = (d[17] & 0x18) == 0x18 && (d[17] & 4);
    return k >= 25000 && k <= MAX_KHZ && m->w >= 640 && m->h >= 480 && m->w <= 2560 && m->h <= 1600 && hw && vw && m->he <= m->ht && m->ve <= m->vt;
}
static const struct mode std_mode[] = {              /* обычные размеры: 1080p, 720p, 1024x768, 640x480 — все 60 Гц */
    { 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1 }, { 74250, 1280, 1390, 1430, 1650, 720, 725, 730, 750, 1, 1 },
    { 65000, 1024, 1048, 1184, 1344, 768, 771, 777, 806, 0, 0 }, { 25175, 640, 656, 752, 800, 480, 490, 492, 525, 0, 0 } };
static int edid_mode(const u8 *e, int len, struct mode *m)
{
    struct mode t; int got = 0;
    m->w = m->h = 0;
    for (int i = 54; i < 126; i += 18) if (dtd(e + i, &t)) { if (i == 54) { *m = t; return 1; } if (t.w * t.h > m->w * m->h) { *m = t; got = 1; } }
    if (len >= 256 && e[128] == 2) {                 /* второй блок (телевизоры и мониторы HDMI) */
        int d = e[130];
        for (int i = 4; i < d && i < 127; ) {        /* список размеров по номерам: 16 — 1080p, 4 — 720p */
            int tag = e[128 + i] >> 5, n = e[128 + i] & 31;
            if (tag == 2) for (int k = 1; k <= n && i + k < 127; k++) {
                int v = e[128 + i + k] & 0x7F, s = v == 16 ? 0 : v == 4 ? 1 : -1;
                if (s >= 0 && std_mode[s].w * std_mode[s].h > m->w * m->h) { *m = std_mode[s]; got = 1; }
            }
            i += n + 1;
        }
        if (d >= 4) for (int i = d; i + 18 <= 127; i += 18) if (dtd(e + 128 + i, &t) && t.w * t.h > m->w * m->h) { *m = t; got = 1; }
    }
    if (!got && (e[36] & 8)) { *m = std_mode[2]; got = 1; }
    if (!got) { *m = std_mode[3]; got = 1; }         /* это обязаны понимать все */
    return got;
}
static void edid_name(const u8 *e, char *o)
{
    int n = 0;
    for (int i = 54; i < 126; i += 18) if (!e[i] && !e[i + 1] && e[i + 3] == 0xFC) for (int k = 5; k < 18 && e[i + k] != 10 && n < 13; k++) o[n++] = e[i + k] >= 32 && e[i + k] < 127 ? e[i + k] : '?';
    o[n] = 0;
}

/* ---------- генератор частоты Haswell и Broadwell ---------- */
typedef unsigned long long ull;
static ull adiff(ull a, ull b) { return a > b ? a - b : b - a; }
static ull div64(ull a, ull b) { ull q = 0, r = 0; for (int i = 63; i >= 0; i--) { r = r << 1 | (a >> i & 1); if (r >= b) { r -= b; q |= 1ull << i; } } return q; }     /* в 32-битном ядре деления 64 бит нет */
static int budget_of(int hz)
{
    static const int exact[] = { 25175, 25200, 27000, 27027, 40500, 40541, 54000, 54054, 59341, 59400, 72000, 74176, 74250, 81000, 81081, 89012, 89100, 108000, 108108, 111264, 111375, 148352, 148500, 162000, 162162 };
    if (hz == 37762500 || hz == 37800000) return 0;
    for (unsigned i = 0; i < sizeof(exact) / 4; i++) if (exact[i] * 1000 == hz) return 0;
    return 1000;
}
static void hsw_wrpll(int hz, unsigned *r2o, unsigned *n2o, unsigned *po)
{
    ull f = (unsigned)hz / 100; unsigned bud = budget_of(hz), bp = 0, bn = 0, br = 0;
    for (unsigned r2 = 2700 * 2 / 400 + 1; r2 <= 2700 * 2 / 48; r2++)
        for (unsigned n2 = 2400 * r2 / 2700 + 1; n2 <= 4800 * r2 / 2700; n2++)
            for (unsigned p = 2; p <= 64; p += 2) {
                int take = 0;
                if (!bp) take = 1;
                else {
                    ull a = f * bud * p * r2, b = f * bud * bp * br, df = adiff(f * p * r2, 5400000ull * n2), db = adiff(f * bp * br, 5400000ull * bn), c = 1000000 * df, d = 1000000 * db;
                    if (a < c && b < d) take = bp * br * df < p * r2 * db;
                    else if (a >= c && b < d) take = 1;
                    else if (a >= c && b >= d) take = n2 * br * br > bn * r2 * r2;
                }
                if (take) { bp = p; bn = n2; br = r2; }
            }
    *r2o = br; *n2o = bn; *po = bp;
}

/* ---------- генератор частоты Skylake...Comet Lake (опорная 24 МГц) ---------- */
static int skl_wrpll(int khz, u32 *c1, u32 *c2)
{
    static const u8 even[] = { 4, 6, 8, 10, 12, 14, 16, 18, 20, 24, 28, 30, 32, 36, 40, 42, 44, 48, 52, 54, 56, 60, 64, 66, 68, 70, 72, 76, 78, 80, 84, 88, 90, 92, 96, 98 }, odd[] = { 3, 5, 7, 9, 15, 21, 35 };
    static const int cen[3] = { 8400, 9000, 9600 };
    ull afe = (ull)khz * 5000, best = ~0ull; unsigned bp = 0; int bc = 0;
    for (int o = 0; o < 2 && !bp; o++)
        for (int c = 0; c < 3; c++)
            for (unsigned i = 0; i < (o ? sizeof(odd) : sizeof(even)); i++) {
                unsigned p = o ? odd[i] : even[i];
                ull f = p * afe, z = cen[c] * 1000000ull, dev = div64(10000 * adiff(f, z), z);
                if (dev < (f >= z ? 100 : 600) && dev < best) { best = dev; bp = p; bc = c; }
            }
    if (!bp) return 0;
    unsigned p0 = 0, p1 = 1, p2 = 1, h = bp / 2;
    if (!(bp & 1)) {
        if (h == 1 || h == 2 || h == 3 || h == 5) { p0 = 2; p2 = h; }
        else if (!(h % 2)) { p0 = 2; p1 = h / 2; p2 = 2; }
        else if (!(h % 3)) { p0 = 3; p1 = h / 3; p2 = 2; }
        else if (!(h % 7)) { p0 = 7; p1 = h / 7; p2 = 2; }
    } else if (bp == 3 || bp == 9) { p0 = 3; p2 = bp / 3; }
    else if (bp == 7) p0 = 7;
    else if (bp == 15) { p0 = 3; p2 = 5; }
    else if (bp == 21) { p0 = 7; p2 = 3; }
    else if (bp == 35) { p0 = 7; p2 = 5; }
    if (!p0) return 0;
    ull dco = bp * afe; u32 in = (u32)div64(dco, 24000000), fr = (u32)div64((div64(dco, 24) - in * 1000000ull) * 0x8000, 1000000);
    *c1 = 0x80000000u | fr << 9 | in;
    *c2 = p1 << 8 | (p1 != 1) << 7 | (u32)(p2 == 5 ? 0 : p2 == 2 ? 1 : p2 == 3 ? 2 : 3) << 5 | (u32)(p0 == 2 ? 1 : p0 == 3 ? 2 : 4) << 2 | (u32)(bc == 0 ? 3 : bc == 1 ? 1 : 0);
    return 1;
}
