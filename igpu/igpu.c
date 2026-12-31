/* ============================================================
   igpu.c — (4.7) видеокарты Intel HD Graphics, UHD и Iris (с 2010 года).

   Картинку при включении даёт сам компьютер (UEFI или VESA). Здесь:
     - настоящая подсветка у всех поколений (регистры у них разные);
     - размер картинки меньше экрана: её растягивает сама видеокарта,
       с правильными пропорциями;
     - второй монитор HDMI или DVI (карты 2013–2020 годов: Haswell,
       Broadwell, Skylake, Kaby Lake, Coffee Lake, Comet Lake):
       та же картинка на обоих экранах.
   Регистры и порядок действий — по драйверу i915 (OpenBSD и Linux,
   лицензия MIT, Copyright Intel Corporation).

   Главное правило: чего не поняли — не трогаем. Экран ноутбука
   ни разу не выключается, поэтому чёрным он не останется.
   ============================================================ */
#include "../ath/compat.h"
#undef malloc
#undef free
#include "igpu.h"
#include "ddc.inc"

enum { ILK = 1, SNB, IVB, VLV, HSW, BDW, CHV, SKL, BXT, GLK, KBL, CFL, CML, ICL, EHL, TGL, RKL, ADL, XE };
static const char *const fam_name[] = { "", "Ironlake (2010)", "Sandy Bridge (2011)", "Ivy Bridge (2012)", "Bay Trail (2013)", "Haswell (2013)", "Broadwell (2014)", "Braswell (2015)",
    "Skylake (2015)", "Apollo Lake (2016)", "Gemini Lake (2017)", "Kaby Lake (2017)", "Coffee Lake (2018)", "Comet Lake (2019)", "Ice Lake (2019)", "Elkhart / Jasper Lake (2020)",
    "Tiger Lake (2020)", "Rocket Lake (2021)", "Alder / Raptor Lake (2022)", "Xe (2023)" };
static int fam_of(int d)
{
    switch (d >> 8) {
    case 0x00: return d == 0x42 || d == 0x46 ? ILK : 0;
    case 0x01: { int k = d & 0xFF; return k == 0x52 || k == 0x56 || k == 0x5A || k == 0x62 || k == 0x66 || k == 0x6A ? IVB : k == 0x02 || k == 0x06 || k == 0x0A || k == 0x12 || k == 0x16 || k == 0x22 || k == 0x26 ? SNB : 0; }
    case 0x04: case 0x0C: case 0x0D: return HSW;
    case 0x0A: return d == 0x0A84 ? BXT : HSW;
    case 0x0F: return VLV;
    case 0x16: return BDW;
    case 0x19: return SKL;
    case 0x1A: return BXT;
    case 0x5A: return d == 0x5A84 || d == 0x5A85 ? BXT : 0;
    case 0x22: return CHV;
    case 0x31: return GLK;
    case 0x59: return KBL;
    case 0x87: return d == 0x87C0 ? KBL : CFL;
    case 0x3E: return CFL;
    case 0x9B: return CML;
    case 0x8A: return ICL;
    case 0x45: case 0x4E: return EHL;
    case 0x9A: return TGL;
    case 0x4C: return RKL;
    case 0x46: case 0xA7: return ADL;
    case 0x7D: case 0x64: case 0xB0: case 0xFD: return XE;
    }
    return 0;
}
const char *ig_family(int d) { int f = fam_of(d); return f ? fam_name[f] : 0; }

static int fam, dev, bw, bh;                         /* семейство, номер, картинка от загрузчика */
static int newpwm;                                   /* подсветка: 0 — ILK..IVB, 1 — HSW..KBL, 2 — три отдельных регистра */
static int cur_w, cur_h;                             /* картинка сейчас */
static int g_big9;                                   /* SKL, KBL, CFL, CML */

/* ---------- каналы (pipe): 0 A, 1 B, 2 C, 3 D ---------- */
#define P(o, p) ((o) + (p) * 0x1000)
#define SRC(p)  P(0x6001C, p)                        /* размер картинки */
#define CNTR(p) P(0x70180, p)                        /* плоскость: бит 31 вкл. */
#define STRD(p) P(0x70188, p)
#define PSIZ(p) P(0x70190, p)                        /* с Skylake */
#define SURF(p) P(0x7019C, p)
#define PF(o, p) ((o) + (p) * 0x800)                 /* растягивание: 0x68070 место, 74 размер, 80 упр.; с Skylake 0x68170.. */
#define EDP     0xF                                  /* отдельный "передатчик" экрана ноутбука у HSW...CML */
static u32 trn(u32 o, int t) { return t == EDP ? o + 0xF000 : P(o, t); }        /* 0x60000 -> 0x6F000, 0x70008 -> 0x7F008 */
#define gen9 (fam >= SKL)
struct pipe { int on, p, t, w, h; u32 src, strd, size, pfc, pfp, pfs, cntr; };
static struct pipe A, B;                             /* A — экран, который включил компьютер; B — второй монитор, если включили мы */

static int wait_for(u32 r, u32 mask, u32 want, int ms) { for (int i = 0; i < ms * 20; i++) { if ((RD(r) & mask) == want) return 1; US(50); } return (RD(r) & mask) == want; }
static void upd(u32 r, u32 clr, u32 set) { WR(r, (RD(r) & ~clr) | set); }

static int find_pipe(void)                           /* какой канал показывает нашу картинку */
{
    int n = fam >= TGL ? 4 : fam >= IVB && fam != VLV ? 3 : 2, got = 0;
    for (int p = 0; p < n; p++) {
        struct pipe q = { 0 };
        q.p = q.t = p;
        if (fam >= HSW && fam <= CML && fam != CHV) {
            u32 f = RD(0x6F400), in = f >> 12 & 7;   /* выход EDP берёт картинку от канала A (0, 4), B (5) или C (6) */
            if ((RD(0x7F008) >> 31) && (f >> 31) && (in == 0 || in == 4 ? 0 : in == 5 ? 1 : in == 6 ? 2 : -1) == p) q.t = EDP;
        }
        if (!(RD(trn(0x70008, q.t)) >> 31)) continue;
        q.cntr = RD(CNTR(p));
        if (!(q.cntr >> 31)) continue;
        q.src = RD(SRC(p)); q.strd = RD(STRD(p)); q.size = gen9 ? RD(PSIZ(p)) : 0;
        q.w = (RD(trn(0x60000, q.t)) & 0x3FFF) + 1; q.h = (RD(trn(0x6000C, q.t)) & 0x3FFF) + 1;
        u32 o = gen9 ? 0x100 : 0;
        q.pfc = RD(PF(0x68080 + o, p)); q.pfp = RD(PF(0x68070 + o, p)); q.pfs = RD(PF(0x68074 + o, p));
        if (q.src != ((u32)(bw - 1) << 16 | (bh - 1))) continue;
        q.on = 1; got++;
        if (got == 1) A = q;
    }
    return got;
}
/* можно ли трогать этот канал: всё так, как мы думаем */
static int plain(const struct pipe *q)
{
    if (!q->on || q->w < 640 || q->h < 480) return 0;
    if (gen9) {
        if (q->cntr & 0x1C00) return 0;                                  /* "плитки" */
        if ((q->strd & 0xFFF) * 64 != (u32)bw * 4) return 0;
        if (q->size != ((u32)(bh - 1) << 16 | (bw - 1))) return 0;
        if ((q->cntr >> 24 & 15) != 4) return 0;                         /* 32 бита на точку */
        return 1;
    }
    if ((q->cntr & 0x400) || q->strd != (u32)bw * 4) return 0;
    return (q->cntr >> 26 & 15) == 6;
}

/* ---------- размер картинки ---------- */
static void fit(int w, int h, int W, int H, int *x, int *y, int *ow, int *oh)     /* вписать w x h в W x H, не меняя пропорций */
{
    int a = W, b = (int)((u32)h * (u32)W / (u32)w);
    if (b > H) { b = H; a = (int)((u32)w * (u32)H / (u32)h); }
    a &= ~1; b &= ~1;
    if (W - a < 4) a = W;                            /* почти во весь экран — на весь */
    if (H - b < 4) b = H;
    *ow = a; *oh = b; *x = (W - a) / 2 & ~1; *y = (H - b) / 2 & ~1;
}
static u32 phase(u32 scale)                          /* skl_scaler_calc_phase: scale — 16.16 */
{
    int ph = -0x8000 + (int)(scale / 2); u32 trip = 0;
    if (ph < 0) ph += 0x10000; else trip = 1;
    return ((u32)(ph >> 2) & 0xFFFE) | trip;
}
static u32 ratio(int a, int b) { return ((u32)a << 16) / (u32)b; }               /* a <= 4096: влезает в 32 бита */
static void scale_wr(const struct pipe *q, int w, int h)
{
    int x, y, ow, oh, p = q->p;
    if (w == q->w && h == q->h) {
        u32 o = gen9 ? 0x100 : 0;
        WR(PF(0x68080 + o, p), 0); WR(PF(0x68070 + o, p), 0); WR(PF(0x68074 + o, p), 0);
        return;
    }
    fit(w, h, q->w, q->h, &x, &y, &ow, &oh);
    if (gen9) {
        WR(PF(0x68180, p), 0x80000000u);
        WR(PF(0x68188, p), phase(ratio(h, oh))); WR(PF(0x68194, p), phase(ratio(w, ow)));
        WR(PF(0x68170, p), (u32)x << 16 | y); WR(PF(0x68174, p), (u32)ow << 16 | oh);
    } else {
        WR(PF(0x68080, p), 0x80000000u | 1u << 23 | (fam == IVB || fam == HSW ? (u32)p << 29 : 0));
        WR(PF(0x68070, p), (u32)x << 16 | y); WR(PF(0x68074, p), (u32)ow << 16 | oh);
    }
}
static void near_top(const struct pipe *q)           /* дождаться верхней половины кадра: всё ниже успеет записаться до его конца */
{
    for (int i = 0; i < 4000; i++) { u32 l = RD(P(0x70000, q->p)) & 0x1FFF; if (l > 1 && l < (u32)q->h / 2) return; US(10); }
}
static void next_frame(const struct pipe *q) { near_top(q); for (int i = 0; i < 4000; i++) { if ((RD(P(0x70000, q->p)) & 0x1FFF) > (u32)q->h / 2) break; US(10); } near_top(q); }
static void picture(const struct pipe *q, int w, int h)
{
    u32 s = RD(SURF(q->p));
    near_top(q);
    WR(SRC(q->p), (u32)(w - 1) << 16 | (h - 1));
    WR(STRD(q->p), gen9 ? (u32)w * 4 / 64 : (u32)w * 4);
    if (gen9) WR(PSIZ(q->p), (u32)(h - 1) << 16 | (w - 1));
    scale_wr(q, w, h);
    WR(SURF(q->p), s);                               /* запись начала картинки — всё вступает в силу со следующего кадра */
}
static int resizable;
static int fits_b(int w, int h) { int x, y, ow, oh; fit(w, h, B.w, B.h, &x, &y, &ow, &oh); return w <= ow * 2 && h <= oh * 2; }      /* сжимать больше чем вдвое не умеет */
int ig_native(void) { return A.on ? A.w << 16 | A.h : 0; }
int ig_can(int w, int h)
{
    if (!resizable) return 0;
    if (w == bw && h == bh) return 1;
    if (resizable == 2 || w < 640 || h < 480 || (w & 15)) return 0;
    return w <= A.w && h <= A.h && (u32)w * h <= (u32)bw * bh;           /* видеопамять — та же, что дал загрузчик */
}
int ig_size(int w, int h)
{
    if (!resizable) return 0;
    if (!w) { w = bw; h = bh; }
    if (!ig_can(w, h)) return 0;
    if (w == cur_w && h == cur_h) return 1;
    if (w == bw && h == bh) {                        /* как было — ровно теми же числами */
        u32 s = RD(SURF(A.p)), o = gen9 ? 0x100 : 0;
        near_top(&A);
        WR(SRC(A.p), A.src); WR(STRD(A.p), A.strd); if (gen9) WR(PSIZ(A.p), A.size);
        WR(PF(0x68080 + o, A.p), A.pfc); WR(PF(0x68070 + o, A.p), A.pfp); WR(PF(0x68074 + o, A.p), A.pfs);
        WR(SURF(A.p), s);
    } else picture(&A, w, h);
    if (B.on && fits_b(w, h)) picture(&B, w, h);
    else if (B.on) ig_clone(0);
    cur_w = w; cur_h = h;
    next_frame(&A);
    return 1;
}

/* ---------- подсветка ---------- */
#define CTL1 0xC8250
#define CTL2 0xC8254
#define DUTY 0xC8258
static u32 pwm2;                                     /* 0 или 0x100: второй регулятор */
static u32 light_max(void) { u32 v = newpwm == 2 ? RD(CTL2 + pwm2) : RD(CTL2) >> 16; return v == 0xFFFFFFFFu ? 0 : v; }
static int light_ok(void)
{
    if (fam == VLV || fam == CHV || fam == XE || RD(CTL1) == 0xFFFFFFFFu) return 0;
    if (newpwm == 2) { pwm2 = 0; if (!(RD(CTL1) >> 31) && (RD(CTL1 + 0x100) >> 31)) pwm2 = 0x100; return (RD(CTL1 + pwm2) >> 31) && light_max() > 1; }
    return (RD(CTL1) >> 31) && light_max() > 1;
}
static void light_mode(void)                         /* Haswell: яркостью мог управлять процессорный регистр — переключить на общий */
{
    if (newpwm != 1 || (fam != HSW && fam != BDW)) return;
    u32 c = RD(CTL1), u = RD(0x48250);
    if ((c >> 31) && !(c & 1u << 30) && (u >> 31)) {
        upd(CTL2, 0xFFFF, RD(0x48254) & 0xFFFF);
        WR(CTL1, c | 1u << 30); WR(0x48250, u & ~0x80000000u);
    }
}
int ig_light(int pct)
{
    if (!light_ok()) return 0;
    if (pct < 5) pct = 5;
    if (pct > 100) pct = 100;
    u32 m = light_max(), v = m / 100 * pct + m % 100 * pct / 100;
    if (!v) v = 1;
    if (newpwm == 2) { WR(DUTY + pwm2, v); return 1; }
    if (newpwm == 1) { light_mode(); upd(CTL2, 0xFFFF, v); return 1; }
    upd(0x48254, 0xFFFF, v);
    return 1;
}
int ig_light_get(void)
{
    if (!light_ok()) return -1;
    u32 m = light_max(), v = newpwm == 2 ? RD(DUTY + pwm2) : newpwm == 1 && !((fam == HSW || fam == BDW) && (RD(0x48250) >> 31) && !(RD(CTL1) & 1u << 30)) ? RD(CTL2) & 0xFFFF : RD(0x48254) & 0xFFFF;
    if (v > m) v = m;
    while (m > 0xFFFFFF) { m >>= 1; v >>= 1; }
    return (int)(v * 100 / m);
}
int ig_panel(int on)                                 /* только подсветка: питание матрицы не трогаем, связь с ней не рвётся */
{
    static int off;
    if (!light_ok() && !off) return 0;
    u32 c = RD(0xC7204);
    if (c == 0xFFFFFFFFu || !(c & 1)) return 0;      /* питанием экрана управляет не этот регистр */
    if (fam <= IVB) c = (c & 0xFFFF) | 0xABCD0000u;  /* замок от случайной записи */
    WR(0xC7204, on ? c | 4 : c & ~4u);
    off = !on;
    return 1;
}

/* ---------- EDID: о мониторе по двум проводкам (GMBUS) ---------- */
#define GMB(n) (0xC5100 + (n))
static int edid_read(int pin, int block, u8 *d)      /* 128 байт: 1 — прочитали */
{
    int ok = 0;
    if (g_big9) upd(0xC2020, 0, 1u << 31);           /* Display WA 0868: без экономии на время чтения */
    for (int t = 0; t < 2 && !ok; t++) {
        WR(GMB(0), pin);                             /* 100 кГц */
        WR(GMB(4), 0);
        WR(GMB(4), 0);
        WR(GMB(0x20), 0);
        WR(GMB(4), 1u << 30 | 1u << 25 | 2u << 25 | 128u << 16 | (u32)(block * 128) << 8 | 0x50 << 1 | 1);
        int n = 0;
        while (n < 128) {
            u32 s = 0; int i;
            for (i = 0; i < 1000; i++) { s = RD(GMB(8)); if (s & (1u << 11 | 1u << 10)) break; US(50); }
            if (i == 1000 || (s & 1u << 10)) break;
            u32 v = RD(GMB(0xC));
            for (int k = 0; k < 4; k++) d[n++] = v >> k * 8;
        }
        if (n == 128) {
            for (int i = 0; i < 1000 && !(RD(GMB(8)) & 1u << 14); i++) US(50);
            WR(GMB(4), 4u << 25 | 1u << 30);
            wait_for(GMB(8), 1u << 9, 0, 10);
            u8 s = 0; for (int i = 0; i < 128; i++) s += d[i];
            ok = !s;
        } else { wait_for(GMB(8), 1u << 9, 0, 10); WR(GMB(4), 1u << 31); WR(GMB(4), 0); }
        WR(GMB(0), 0);
    }
    if (g_big9) upd(0xC2020, 1u << 31, 0);
    return ok;
}
static int has_hdmi(void) { return fam == HSW || fam == BDW || g_big9; }
static int pin_of(int port) { static const u8 o[4] = { 0, 5, 4, 6 }, n[4] = { 0, 1, 2, 4 }; return newpwm == 2 ? n[port] : o[port]; }      /* порты B, C, D */
static struct mode mon; static int mon_port; static char mon_name[14];
static int find_monitor(void)
{
    u8 e[256];
    mon_port = 0;
    for (int port = 1; port <= 3; port++) {
        if (!(RD(0xC2014) & (4u >> (port - 1)))) continue;               /* такого выхода у компьютера нет */
        if (RD(0x64000 + port * 0x100) >> 31) continue;                 /* уже работает: включил сам компьютер */
        if (!edid_read(pin_of(port), 0, e) || !edid_ok(e)) continue;
        int more = e[126] && edid_read(pin_of(port), 1, e + 128);
        if (!edid_mode(e, more ? 256 : 128, &mon)) continue;
        edid_name(e, mon_name);
        mon_port = port;
        return 1;
    }
    return 0;
}
int ig_monitor(void) { if (!has_hdmi() || !A.on) return -1; return B.on ? 1 : find_monitor(); }

/* ---------- второй монитор ---------- */
static int b_pll, b_port;                            /* генератор: HSW 0..1, SKL 1..3 */
static u32 pll_reg(int n) { static const u32 r[4] = { 0x46010, 0x46014, 0x46040, 0x46060 }; return g_big9 ? r[n] : n ? 0x46060 : 0x46040; }
static int pll_on(int khz)
{
    int n;
    if (!g_big9) {
        unsigned r2, n2, p;
        for (n = 0; n < 2 && (RD(pll_reg(n)) >> 31); n++) ;
        if (n == 2) return 0;
        hsw_wrpll(khz * 1000, &r2, &n2, &p);
        b_pll = n;
        WR(pll_reg(n), 0x80000000u | 3u << 28 | r2 | n2 << 16 | p << 8);
        RD(pll_reg(n)); US(20);
        return 1;
    }
    u32 c1, c2;
    for (n = 1; n < 4 && (RD(pll_reg(n)) >> 31); n++) ;
    if (n == 4 || !skl_wrpll(khz, &c1, &c2)) return 0;
    b_pll = n;
    upd(0x6C058, 0x3Fu << n * 6, 0x21u << n * 6);    /* режим HDMI, свои числа */
    WR(0x6C040 + (n - 1) * 8, c1); WR(0x6C044 + (n - 1) * 8, c2);
    RD(0x6C040 + (n - 1) * 8); RD(0x6C044 + (n - 1) * 8);
    upd(pll_reg(n), 0, 0x80000000u);
    if (wait_for(0x6C060, 1u << n * 8, 1u << n * 8, 5)) return 1;
    upd(pll_reg(n), 0x80000000u, 0);
    ath_dbg("igpu: the monitor clock does not start");
    return 0;
}
static int well(int idx, int on)                     /* питание частей видеокарты */
{
    if (!on) { upd(0x45404, 2u << idx * 2, 0); return 1; }
    upd(0x45404, 0, 2u << idx * 2);
    return wait_for(0x45404, 1u << idx * 2, 1u << idx * 2, 5);
}
static int memory_split(int p)                       /* Skylake...: буфер строк (896 блоков) — пополам на два экрана */
{
    u32 a = RD(P(0x7027C, A.p)), l0 = RD(P(0x70240, A.p));
    int need = l0 & 0xFFF, bpl = (cur_w > bw ? cur_w : bw) * 4 / 512 + 2, want = bpl * 4 + 1;
    (void)a;
    if (need > 400 || want > 400) { ath_dbg("igpu: not enough line buffer for two screens"); return 0; }
    for (int k = 1; k < 8; k++) if ((RD(P(0x70240, A.p) + k * 4) & 0xFFF) > 400) WR(P(0x70240, A.p) + k * 4, 0);        /* глубокий сон памяти: столько про запас уже нет */
    WR(P(0x70268, A.p), 0);
    WR(P(0x7027C, A.p), 407u << 16 | 0);             /* экран ноутбука: 0..407 */
    WR(P(0x7017C, A.p), 439u << 16 | 408);           /* указатель (наш рисует процессор, но место оставим) */
    WR(SURF(A.p), RD(SURF(A.p)));
    next_frame(&A); next_frame(&A);                  /* пока не вступило в силу, второму экрану брать нельзя */
    WR(P(0x7027C, p), 859u << 16 | 440); WR(P(0x7017C, p), 0);
    WR(P(0x70240, p), 0x80000000u | 4u << 14 | want);
    for (int k = 1; k < 8; k++) WR(P(0x70240, p) + k * 4, 0);
    for (int k = 0; k < 8; k++) WR(P(0x70140, p) + k * 4, 0);
    WR(P(0x70268, p), 0); WR(P(0x70168, p), 0);
    return 1;
}
static void clone_off(void)
{
    int p = B.p, port = b_port;
    WR(CNTR(p), 0); WR(SURF(p), 0);
    if (RD(P(0x70008, p)) >> 31) {
        next_frame(&B);
        upd(P(0x70008, p), 0x80000000u, 0);
        wait_for(P(0x70008, p), 1u << 30, 0, 100);
    }
    upd(P(0x60400, p), 0xF7000000u, 0);              /* выход: выкл., без порта и вида */
    { u32 o = gen9 ? 0x100 : 0; WR(PF(0x68080 + o, p), 0); WR(PF(0x68070 + o, p), 0); WR(PF(0x68074 + o, p), 0); }
    WR(0x46140 + p * 4, 0);
    upd(0x64000 + port * 0x100, 0x80000000u, 0);
    wait_for(0x64000 + port * 0x100, 1u << 7, 1u << 7, 10);
    if (g_big9) { well(1 + port, 0); upd(0x6C05C, 0, 1u << (port + 15)); }
    else WR(0x46100 + port * 4, 7u << 29);
    if (b_pll >= 0) upd(pll_reg(b_pll), 0x80000000u, 0);
    B.on = 0; b_pll = -1;
}
int ig_cloned(void) { return B.on; }
int ig_clone(int on)
{
    if (!on) { if (B.on) clone_off(); return 1; }
    if (B.on) return 1;
    if (!has_hdmi() || !resizable || !find_monitor()) return 0;
    struct mode m = mon; int port = mon_port, p;
    /* второй канал: B, занят — C. С EDP экран ноутбука свой передатчик, поэтому канал A для монитора не берём */
    for (p = 1; p < 3 && (p == A.p || p == A.t || (RD(P(0x70008, p)) >> 31) || (RD(P(0x60400, p)) >> 31)); p++) ;
    if (p == 3) { ath_dbg("igpu: no free channel for the second screen"); return 0; }
    if (!well(15, 1)) { ath_dbg("igpu: the second screen has no power"); return 0; }
    if (g_big9 && !wait_for(0x42000, 1u << 25, 1u << 25, 5)) return 0;
    memset(&B, 0, sizeof(B)); B.p = B.t = p; B.w = m.w; B.h = m.h; b_pll = -1; b_port = port;
    if (!fits_b(cur_w, cur_h)) return 0;
    if (!g_big9) for (int k = 3; k > 0; k--) upd(0x45104 + k * 4, 0x80000000u, 0);      /* глубокие запасы памяти — только для одного экрана */
    if (g_big9 && !memory_split(p)) return 0;
    if (!pll_on(m.khz)) return 0;
    if (g_big9) {
        upd(0x6C05C, 1u << (port + 15) | 3u << (port * 3 + 1), (u32)b_pll << (port * 3 + 1) | 1u << port * 3);
        if (!well(1 + port, 1)) { clone_off(); return 0; }
    } else WR(0x46100 + port * 4, (u32)(4 + b_pll) << 29);
    WR(0x46140 + p * 4, (u32)(port + 1) << 29);
    WR(SRC(p), (u32)(cur_w - 1) << 16 | (cur_h - 1));
    if (fam != HSW) upd(P(0x70030, p), 0xF0 | 1u << 11, 0);              /* 8 бит на цвет, без точечного рисунка */
    WR(P(0x60028, p), 0);
    WR(P(0x60000, p), (u32)(m.ht - 1) << 16 | (m.w - 1)); WR(P(0x60004, p), (u32)(m.ht - 1) << 16 | (m.w - 1)); WR(P(0x60008, p), (u32)(m.he - 1) << 16 | (m.hs - 1));
    WR(P(0x6000C, p), (u32)(m.vt - 1) << 16 | (m.h - 1)); WR(P(0x60010, p), (u32)(m.vt - 1) << 16 | (m.h - 1)); WR(P(0x60014, p), (u32)(m.ve - 1) << 16 | (m.vs - 1));
    WR(P(0x6002C, p), 0);
    upd(0x420C0 + p * 4, 3u << 27, 0);
    WR(P(0x70008, p), 0);
    scale_wr(&B, cur_w, cur_h);
    WR(0x45270 + p * 4, (u32)m.ht * 8000 / m.khz);                       /* длина строки в 1/8 мкс */
    if (!g_big9) WR(p == 1 ? 0x45104 : 0x45200, 56u << 16 | 6);          /* запас строк в памяти */
    /* выход: DVI (звук по HDMI не нужен, а понимают его все) */
    WR(P(0x60400, p), 0x80000000u | (u32)port << 28 | 1u << 24 | (m.vp ? 1u << 17 : 0) | (m.hp ? 1u << 16 : 0));
    upd(P(0x70008, p), 0, 0x80000000u);
    RD(P(0x70008, p));
    {                                                /* сила сигнала: числа Intel по умолчанию */
        int y = dev == 0x191E || dev == 0x591E || dev == 0x591C || dev == 0x87C0 || dev == 0x87CA;
        u32 a = fam == HSW || fam == BDW ? 0x00FFFFFF : 0x80003015, b = fam == HSW ? 0x00040006 : fam == BDW ? 0x00140006 : y ? 0xC0 : 0xCD;
        WR(0x64E00 + port * 0x60 + 9 * 8, a); WR(0x64E00 + port * 0x60 + 9 * 8 + 4, b);
        if (g_big9) {
            upd(0x6C00C, 7u << (8 + 3 * port) | 1u << (23 + port), (u32)(y ? 3 : 1) << (8 + 3 * port));
            u32 r = 0x420C0 + (port - 1) * 4;        /* Display WA 1143 */
            upd(r, 0, 3u << 18); RD(r); US(1); upd(r, 3u << 18, 0);
        }
    }
    upd(0x64000 + port * 0x100, 0x0F000000u, 0x80000000u);
    RD(0x64000 + port * 0x100);
    US(600);
    WR(P(0x701A4, p), 0);
    if (!gen9 && fam < HSW) WR(P(0x70184, p), 0);
    WR(STRD(p), gen9 ? (u32)cur_w * 4 / 64 : (u32)cur_w * 4);
    if (gen9) { WR(P(0x7018C, p), 0); WR(PSIZ(p), (u32)(cur_h - 1) << 16 | (cur_w - 1)); }
    WR(CNTR(p), 0x80000000u | (gen9 ? 4u << 24 : 6u << 26));
    WR(SURF(p), RD(SURF(A.p)) & ~0xFFFu);
    B.on = 1;
    MS(40);
    u32 l1 = RD(P(0x70000, p)) & 0x1FFF; int moves = 0;
    for (int i = 0; i < 200 && !moves; i++) { US(50); moves = (RD(P(0x70000, p)) & 0x1FFF) != l1; }
    if (!(RD(P(0x70008, p)) >> 30 & 1) || !moves) { ath_dbg("igpu: the second screen did not start"); clone_off(); return 0; }
    ath_dbg("igpu: second screen on port %c: %dx%d, %d kHz", 'A' + port, m.w, m.h, m.khz);
    return 1;
}

/* ---------- начало и сведения ---------- */
int ig_start(int d, int isa, int w, int h)
{
    if (!(fam = fam_of(d))) return 0;
    dev = d; bw = cur_w = w; bh = cur_h = h;
    g_big9 = fam == SKL || fam == KBL || fam == CFL || fam == CML;
    int s = isa & 0xFF80, spt = s == 0xA100 || s == 0x9D00 || s == 0xA280 || s == 0xA380;
    newpwm = fam <= IVB ? 0 : fam <= BDW ? 1 : g_big9 && spt ? 1 : g_big9 && fam <= KBL ? 1 : 2;
    if (fam == VLV || fam == CHV || fam == XE) return 1;                 /* только название */
    if (RD(0x70008) == 0xFFFFFFFFu) return 1;
    memset(&A, 0, sizeof(A)); memset(&B, 0, sizeof(B)); b_pll = -1;
    int n = find_pipe();
    resizable = n == 1 && plain(&A);                 /* уже два экрана — их включил компьютер, ему виднее */
    if (resizable && fam == HSW && A.t == EDP && A.p == 0 && (RD(0x6F400) >> 12 & 7) == 0) resizable = 2;     /* "вечный" вход: растягивать нельзя, второй экран можно */
    return 1;
}
void ig_info(void)
{
    kprintf("Intel %s, %04x\n", fam_name[fam], dev);
    if (A.on) kprintf("Screen: %dx%d, picture %dx%d, channel %c%s\n", A.w, A.h, cur_w, cur_h, 'A' + A.p, A.t == EDP ? " (laptop screen)" : "");
    else kprintf("Screen: not recognized, nothing is changed\n");
    int l = ig_light_get();
    if (l >= 0) kprintf("Backlight: %d%%\n", l); else kprintf("Backlight: not here\n");
    if (!has_hdmi()) { kprintf("Second monitor: this driver can not do it on this graphics yet\n"); return; }
    if (B.on || find_monitor()) kprintf("Second monitor: %s, port %c, %dx%d, %s\n", mon_name[0] ? mon_name : "HDMI or DVI", 'A' + mon_port, mon.w, mon.h, B.on ? "on" : "off");
    else kprintf("Second monitor (HDMI or DVI): not found\n");
}
