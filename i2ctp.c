/* ============================================================
   i2ctp.c — (4.7) тачпады новых ноутбуков: HID поверх шины I2C.
   В модуле /sys/ext.bin.

   До 2015 года тачпад притворялся мышью PS/2 (mouse.c). У новых он
   висит на шине I2C: два провода, у каждого устройства адрес.
     контроллер шины — DesignWare I2C в чипсете Intel (PCI 00:15.x,
       00:19.x) или AMD (постоянные адреса 0xFEDC2000...);
     адрес тачпада записан в таблицах ACPI рядом с меткой PNP0C50;
     сам тачпад рассказывает о себе как USB-мышь: «описание отчёта»
       говорит, в каких битах лежат пальцы, координаты и кнопка.
   Прерываний не ждём: на каждом тике забираем ответы на прошлые
   вопросы и сразу задаём новые — процессор не стоит ни микросекунды.
   ============================================================ */
#include "runix.h"

/* ---------- контроллер DesignWare I2C ---------- */
enum { CON = 0x00, TAR = 0x04, DATA = 0x10, FS_H = 0x1C, FS_L = 0x20, MASK = 0x30, RAW = 0x34, RX_TL = 0x38, TX_TL = 0x3C,
       CLR = 0x40, CLR_ABRT = 0x54, ENABLE = 0x6C, STATUS = 0x70, RXN = 0x78, HOLD = 0x7C, EN_ST = 0x9C, PARAM = 0xF4, VERS = 0xF8, TYPE = 0xFC };
static u32 io;
static int fifo;                                    /* сколько команд влезает */
static u32 rd(int r) { return *(volatile u32 *)(unsigned long)(io + r); }
static void wr(int r, u32 v) { *(volatile u32 *)(unsigned long)(io + r) = v; }
static void on(int e) { for (int i = 0; i < 20000; i++) { wr(ENABLE, e); if ((int)(rd(EN_ST) & 1) == e) return; } }
static int ctl_init(void)
{
    if (rd(TYPE) != 0x44570140) return 0;
    on(0);
    wr(MASK, 0);
    wr(FS_H, 130); wr(FS_L, 290);                   /* не быстрее 400 кГц при любых тактах от 100 до 216 МГц */
    if (rd(VERS) >= 0x3131312A) wr(HOLD, 40);
    int t = (rd(PARAM) >> 16 & 255) + 1, r = (rd(PARAM) >> 8 & 255) + 1;
    fifo = t < r ? t : r;
    if (fifo < 8 || fifo > 64) fifo = fifo > 64 ? 64 : 8;
    wr(TX_TL, 0); wr(RX_TL, 0);
    wr(CON, 0x65);                                  /* ведущий, быстрый режим, повторный старт */
    return 1;
}
/* написать wn байт, прочитать rn; 1 — получилось */
static int xfer(int addr, const u8 *w, int wn, u8 *b, int rn)
{
    u32 end = timer_ticks() + 20;
    while (rd(STATUS) & 0x20) if ((int)(timer_ticks() - end) > 0) return 0;
    on(0); wr(TAR, addr); on(1); rd(CLR); rd(CLR_ABRT);
    int put = 0, got = 0, all = wn + rn;
    end = timer_ticks() + 50;
    while (put < all || got < rn) {
        if (rd(RAW) & 0x40) { rd(CLR_ABRT); on(0); return 0; }          /* никто не ответил */
        while (rd(RXN) && got < rn) b[got++] = rd(DATA);
        if (put < all && (rd(STATUS) & 2) && (put < wn || put - wn - got < fifo - 1)) {
            u32 c = put < wn ? w[put] : 0x100;
            if (put == wn && wn) c |= 0x400;                            /* повторный старт: теперь читаем */
            if (put == all - 1) c |= 0x200;                             /* стоп */
            wr(DATA, c); put++;
        }
        if ((int)(timer_ticks() - end) > 0) { on(0); return 0; }
    }
    end = timer_ticks() + 5;
    while (!(rd(RAW) & 0x240)) if ((int)(timer_ticks() - end) > 0) break;       /* стоп или отказ */
    int bad = rd(RAW) & 0x40;
    rd(CLR); rd(CLR_ABRT);
    return !bad;
}

/* ---------- описание отчёта HID: где что лежит ---------- */
struct fld { u16 bit; u8 size, id; };
static struct { struct fld tip, num, x, y; } F[5];  /* пальцы */
static struct fld f_cnt, f_btn, m_btn, m_x, m_y, m_w, c_mode;
static int nf, xmax, ymax, mode_len;                /* сколько пальцев в одном отчёте; размеры; длина отчёта «режим» */
static void hid_parse(const u8 *d, int n)
{
    static struct { u8 id; u16 bits[3]; } R[24];
    struct { int page, size, cnt, id, lmax; } g = { 0, 0, 0, 0, 0 }, st[4];
    u32 us[16]; int nu = 0, sp = 0, depth = 0, app = 0, finger = -1, nr = 0;
    u32 umin = 0;
    memset(F, 0, sizeof(F)); memset(R, 0, sizeof(R));
    f_cnt.size = f_btn.size = m_btn.size = m_x.size = m_y.size = m_w.size = c_mode.size = 0; nf = xmax = ymax = mode_len = 0;
    for (int i = 0; i < n; ) {
        int k = d[i], sz = k & 3, tag = k & 0xFC;
        if (sz == 3) sz = 4;
        if (k == 0xFE || i + 1 + sz > n) break;
        u32 v = 0;
        for (int j = 0; j < sz; j++) v |= (u32)d[i + 1 + j] << (8 * j);
        i += 1 + sz;
        u32 u = sz == 4 ? v : (u32)g.page << 16 | v;
        switch (tag) {
        case 0x04: g.page = v; break;
        case 0x24: g.lmax = v; break;
        case 0x74: g.size = v; break;
        case 0x94: g.cnt = v; break;
        case 0x84: g.id = v; break;
        case 0xA4: if (sp < 4) st[sp++] = g; break;
        case 0xB4: if (sp) g = st[--sp]; break;
        case 0x08: if (nu < 16) us[nu++] = u; break;
        case 0x18: umin = u; break;
        case 0x28: for (u32 a = umin; a <= u && nu < 16; a++) us[nu++] = a; break;
        case 0xA0:
            if (!depth) app = nu ? us[0] : 0;
            else if (nu && us[0] == 0x0D0022 && app == 0x0D0005) finger++;
            depth++; nu = 0; break;
        case 0xC0: if (depth) depth--; nu = 0; break;
        case 0x80: case 0x90: case 0xB0: {
            int t = tag == 0x80 ? 0 : tag == 0x90 ? 1 : 2, r = 0;
            while (r < nr && R[r].id != g.id) r++;
            if (r == nr) { if (nr == 24) return; R[nr++].id = g.id; }
            if ((u32)g.size > 32 || (u32)g.cnt > 4096) return;
            for (int c = 0; c < g.cnt; c++) {
                u32 w = nu ? us[c < nu ? c : nu - 1] : 0;
                struct fld f = { (u16)(R[r].bits[t] + c * g.size), (u8)g.size, (u8)g.id };
                if (v & 1) continue;                                    /* заполнитель */
                if (c >= 16) break;
                if (t == 0 && app == 0x0D0005) {
                    if (finger >= 0 && finger < 5) {
                        if (w == 0x0D0042) { F[finger].tip = f; if (finger >= nf) nf = finger + 1; }
                        if (w == 0x0D0051) F[finger].num = f;
                        if (w == 0x010030) { F[finger].x = f; xmax = g.lmax; }
                        if (w == 0x010031) { F[finger].y = f; ymax = g.lmax; }
                    }
                    if (w == 0x0D0054) f_cnt = f;
                    if (w == 0x090001) f_btn = f;
                }
                if (t == 0 && app == 0x010002) {
                    if (w == 0x090001) { m_btn = f; m_btn.size = 2; }   /* левая и правая — рядом */
                    if (w == 0x010030) m_x = f;
                    if (w == 0x010031) m_y = f;
                    if (w == 0x010038) m_w = f;
                }
                if (t == 2 && w == 0x0D0052) c_mode = f;
            }
            R[r].bits[t] += g.size * g.cnt;
            nu = 0; break; }
        }
        if ((tag & 0x0C) == 0) { nu = 0; umin = 0; }                    /* «главный» пункт: имена полей больше не действуют */
    }
    for (int r = 0; r < nr; r++) if (c_mode.size && R[r].id == c_mode.id) mode_len = (R[r].bits[2] + 7) / 8;
    if (xmax < 100 || ymax < 100) nf = 0;
    if (nf && (!F[0].x.size || !F[0].y.size)) nf = 0;
}
static u32 get(const struct fld *f, const u8 *p, int bits)              /* p — данные после номера отчёта */
{
    u32 v = 0;
    if (!f->size || f->bit + f->size > bits) return 0;
    for (int i = 0; i < f->size; i++) v |= (u32)(p[(f->bit + i) >> 3] >> ((f->bit + i) & 7) & 1) << i;
    return v;
}
static int gets_(const struct fld *f, const u8 *p, int bits) { int v = get(f, p, bits); return f->size && f->size < 32 && v >> (f->size - 1) ? v - (1 << f->size) : v; }

/* ---------- жесты ---------- */
struct pt { int id, x, y; };
static struct pt was[5], now[5];
static int nwas, nnow, want, most, travel, btn, rx_, ry_, wacc;
static u32 down_t, tap_up;
static int iabs_(int a) { return a < 0 ? -a : a; }
static void frame(int press)
{
    int dx = 0, dy = 0, same = 0, w = 0;
    u32 t = timer_ticks();
    for (int i = 0; i < nnow; i++) for (int j = 0; j < nwas; j++) if (now[i].id == was[j].id) { dx += now[i].x - was[j].x; dy += now[i].y - was[j].y; same++; }
    if (nnow && !nwas) { down_t = t; travel = most = wacc = rx_ = ry_ = 0; }
    if (nnow > most) most = nnow;
    if (same) { dx /= same; dy /= same; travel += iabs_(dx) + iabs_(dy); }
    if (press) most = 9;                                                /* нажатие — уже не касание */
    if (press && !btn) btn = nnow >= 2 || (nnow == 1 && now[0].y > ymax * 4 / 5 && now[0].x > xmax * 3 / 5) ? 2 : 1;   /* два пальца или правый нижний угол — правая */
    if (!press && btn && !tap_up) btn = 0;
    int mx = 0, my = 0;
    if (nnow == nwas && same == nnow && nnow == 1) {
        rx_ += dx * 1200; ry_ += dy * 1200;                             /* вся ширина — 1200 шагов «мыши» */
        mx = rx_ / xmax; my = ry_ / xmax; rx_ -= mx * xmax; ry_ -= my * xmax;
    }
    if (nnow == nwas && same == nnow && nnow == 2) {                    /* два пальца — прокрутка */
        int step = ymax / 24 + 1;
        wacc += dy;
        while (wacc >= step) { w++; wacc -= step; }
        while (wacc <= -step) { w--; wacc += step; }
    }
    if (!nnow && nwas && (int)(t - down_t) < 20 && travel < xmax / 40 && most <= 2) { btn = most; tap_up = t + 4; }    /* короткое касание — щелчок, двумя — правая */
    memcpy(was, now, sizeof(was)); nwas = nnow;
    mouse_usb(mx, my, btn, w, 0, 0, 0);
}
static void report(const u8 *b, int len)            /* отчёт целиком: 2 байта длины, номер, данные */
{
    int hasid = f_cnt.id | F[0].x.id | m_x.id, id = hasid ? b[2] : 0, bits = (len - (hasid ? 3 : 2)) * 8;
    const u8 *p = b + (hasid ? 3 : 2);
    if (bits <= 0) return;
    if (nf && id == F[0].x.id) {
        int c = f_cnt.size ? (int)get(&f_cnt, p, bits) : nf;
        if (c > 5) c = 5;
        if (c || !want) { want = c; nnow = 0; }     /* пальцев больше, чем влезло, — остальные в следующем отчёте, там счёт 0 */
        for (int i = 0; i < nf && want; i++, want--) {
            if (!get(&F[i].tip, p, bits) || nnow == 5) continue;
            struct pt q = { F[i].num.size ? (int)get(&F[i].num, p, bits) : i, (int)get(&F[i].x, p, bits), (int)get(&F[i].y, p, bits) };
            if (q.x <= xmax && q.y <= ymax) now[nnow++] = q;
        }
        if (!want) frame(get(&f_btn, p, bits));
    } else if (m_x.size && id == m_x.id) mouse_usb(gets_(&m_x, p, bits), gets_(&m_y, p, bits), get(&m_btn, p, bits), -gets_(&m_w, p, bits), 0, 0, 0);
}

/* ---------- опрос по таймеру ---------- */
static int rlen, per, fails, asked;                 /* длина чтения, чтений за тик */
static void ask(void)
{
    for (int k = 0; k < per; k++) for (int i = 0; i < rlen; i++) wr(DATA, 0x100 | (i == rlen - 1 ? 0x200 : 0));
    asked = 1;
}
static void poll(void)
{
    static u8 b[64];
    if (tap_up && (int)(timer_ticks() - tap_up) >= 0) { tap_up = 0; btn = 0; mouse_usb(0, 0, 0, 0, 0, 0, 0); }
    if (!asked) { ask(); return; }
    int n = rd(RXN), bad = rd(RAW) & 0x40;
    if (!bad && n < rlen * per) {                   /* не успел — подождать ещё тик */
        if (++fails < 10) return;
        bad = 1;
    }
    if (bad) {
        on(0); rd(CLR); rd(CLR_ABRT); on(1);
        if (++fails > 300) { if (timer_hook == poll) timer_hook = 0; else timer_hook2 = 0; klog("touchpad (I2C): does not answer any more"); return; }
        ask(); return;
    }
    fails = 0;
    for (int k = 0; k < per; k++) {
        for (int i = 0; i < rlen; i++) b[i] = rd(DATA);
        int len = b[0] | b[1] << 8;
        if (len > 2 && len != 0xFFFF) report(b, len > rlen ? rlen : len);
    }
    ask();
}

/* ---------- поиск ---------- */
static int has(const u8 *t, u32 n, const char *s, int l) { for (u32 i = 0; i + l <= n; i++) if (t[i] == (u8)s[0] && !memcmp(t + i, s, l)) return 1; return 0; }
/* адреса из таблицы ACPI: «соединение I2C» (0x8E) недалеко от метки PNP0C50; bus — номер из имени вида ...I2C1 или -1 */
struct cand { u8 addr; signed char bus; };
static int scan(const u8 *t, struct cand *c, int n, int *met)
{
    u32 len = t ? *(const u32 *)(t + 4) : 0;
    if (len < 60 || len > 0x100000) return n;
    if (!has(t, len, "PNP0C50", 7) && !has(t, len, "\x41\xD0\x0C\x50", 4)) return n;
    *met = 1;
    for (u32 i = 36; i + 20 < len && n < 8; i++) {
        const u8 *p = t + i;
        int l = p[1] | p[2] << 8;
        if (p[0] != 0x8E || l < 15 || l > 120 || i + 3 + l > len || p[5] != 1 || (p[10] | p[11] << 8) != 6) continue;       /* вид 1 — I2C, своих данных 6 байт */
        int a = p[16] | p[17] << 8;
        u32 lo = i > 3072 ? i - 3072 : 36, hi = i + 3072 < len ? i + 3072 : len;
        if (a < 8 || a > 0x77 || (!has(t + lo, hi - lo, "PNP0C50", 7) && !has(t + lo, hi - lo, "\x41\xD0\x0C\x50", 4))) continue;
        int bus = -1;
        for (int k = 18; k + 4 <= l + 3; k++) if (!memcmp(p + k, "I2C", 3) && p[k + 3] >= '0' && p[k + 3] <= '7') bus = p[k + 3] - '0';
        int dup = 0;
        for (int k = 0; k < n; k++) if (c[k].addr == a && c[k].bus == bus) dup = 1;
        if (!dup) { c[n].addr = a; c[n++].bus = bus; }
    }
    return n;
}
static int cmd(int addr, const u8 *h, int lo, int op) { u8 c[4] = { h[16], h[17], (u8)lo, (u8)op }; return xfer(addr, c, 4, 0, 0); }
static int try_dev(int addr)
{
    static const u8 regs[] = { 0x01, 0x20, 0x00, 0x02, 0x30, 0x2A };    /* где у них описание: 1 — Elan, 0x20 — Synaptics, ALPS */
    static u8 h[30], rep[1600];
    int ok = 0;
    for (u32 i = 0; i < sizeof(regs) && !ok; i++) {
        u8 r[2] = { regs[i], 0 };
        if (!xfer(addr, r, 2, h, 30) && !xfer(addr, r, 2, h, 30)) { if (!i) return 0; continue; }       /* первый раз мог проспать */
        ok = h[0] == 30 && !h[1] && !h[2] && h[3] == 1;
    }
    if (!ok) return 0;
    int n = h[4] | h[5] << 8, in = h[10] | h[11] << 8;
    if (n < 20 || n > (int)sizeof(rep) || in < 4) return 0;
    cmd(addr, h, 0, 8); sleep_ms(60);                                   /* проснуться */
    if (!cmd(addr, h, 0, 1)) return 0;                                  /* сброс: в ответ тачпад отдаёт два нуля */
    for (int i = 0; i < 30; i++) { u8 z[2] = { 1, 1 }; sleep_ms(20); if (xfer(addr, 0, 0, z, 2) && !z[0] && !z[1]) break; }
    u8 r[2] = { h[6], h[7] };
    if (!xfer(addr, r, 2, rep, n) && !xfer(addr, r, 2, rep, n)) return 0;
    hid_parse(rep, n);
    if (!nf && !m_x.size) return 0;                                     /* это не тачпад (например, экран) */
    if (nf && c_mode.size && c_mode.bit + c_mode.size <= 64 && mode_len <= 8) {                         /* режим «отдавай пальцы», иначе он изображает мышь */
        u8 w[20]; int k = 0, big = c_mode.id >= 15, l = 2 + (c_mode.id ? 1 : 0) + mode_len;
        w[k++] = h[16]; w[k++] = h[17]; w[k++] = (big ? 15 : c_mode.id) | 0x30; w[k++] = 3;
        if (big) w[k++] = c_mode.id;
        w[k++] = h[18]; w[k++] = h[19]; w[k++] = l; w[k++] = 0;
        if (c_mode.id) w[k++] = c_mode.id;
        memset(w + k, 0, mode_len);
        w[k + c_mode.bit / 8] = 3 << (c_mode.bit & 7);
        if (!xfer(addr, w, k + mode_len, 0, 0)) klog("touchpad (I2C): stays in mouse mode");
    }
    rlen = in > fifo ? fifo : in; per = fifo / rlen; if (per > 3) per = 3;
    char l[110];
    ksprintf(l, "touchpad (I2C): %04x:%04x at 0x%02x, %d fingers, %d x %d%s", h[20] | h[21] << 8, h[22] | h[23] << 8, addr, nf, xmax, ymax, m_x.size ? ", mouse mode too" : "");
    klog(l);
    return 1;
}
static u32 open_pci(u32 pa)                         /* включить контроллер Intel; адрес регистров или 0 */
{
    u32 cls = pci_cfg_r(pa, 8) >> 16, b0 = pci_cfg_r(pa, 0x10), b1 = pci_cfg_r(pa, 0x14);
    if ((pci_cfg_r(pa, 0) & 0xFFFF) != 0x8086 || (cls != 0x1180 && cls != 0x0C80) || (b0 & 1) || !(b0 & ~0xFu)) return 0;
    for (int c = pci_cfg_r(pa, 0x34) & 0xFC, k = 0; c && k < 16; k++, c = pci_cfg_r(pa, c) >> 8 & 0xFC)
        if ((pci_cfg_r(pa, c) & 0xFF) == 1 && (pci_cfg_r(pa, c + 4) & 3)) { pci_cfg_w(pa, c + 4, pci_cfg_r(pa, c + 4) & ~3u); sleep_ms(20); pci_cfg_w(pa, 0x10, b0); pci_cfg_w(pa, 0x14, b1); }   /* спал — разбудить */
    pci_cfg_w(pa, 4, (pci_cfg_r(pa, 4) & 0xFFFF) | 6);
    u32 r = pci_bar_map(pa, 0x10);
    if (!r) return 0;
    *(volatile u32 *)(unsigned long)(r + 0x204) = 7;                    /* снять сброс */
    sleep_ms(2);
    return r;
}
void i2ctp_init(void)
{
    static int done;
    static struct cand c[8];
    int n = 0, met = 0, found = 0;
    if (done || (timer_hook && timer_hook2)) return;
    done = 1;
    n = scan(acpi_dsdt(), c, n, &met);
    for (int i = 0; i < acpi_table_count(); i++) { const u8 *t = acpi_table_get(i); if (t && !memcmp(t, "SSDT", 4)) n = scan(t, c, n, &met); }
    if (!met) return;                                                   /* в ACPI таких устройств нет */
    if (!n) { c[0].addr = 0x15; c[1].addr = 0x2C; c[0].bus = c[1].bus = -1; n = 2; }       /* адрес вписывает BIOS: попробовать Elan и Synaptics */
    static const u16 at[8] = { 0x15 << 3, 0x15 << 3 | 1, 0x15 << 3 | 2, 0x15 << 3 | 3, 0x19 << 3, 0x19 << 3 | 1, 0x10 << 3, 0x10 << 3 | 1 };
    int ctl = 0;
    for (int b = 0; b < 12 && !found; b++) {                            /* 0..7 — Intel, 8..11 — AMD */
        if (b < 8) {
            io = pci_cfg_r(0x80000000u | (u32)at[b] << 8, 0) + 1 > 1 ? open_pci(0x80000000u | (u32)at[b] << 8) : 0;
        } else {
            if ((pci_cfg_r(0x80000000u, 0) & 0xFFFF) != 0x1022) break;
            io = 0xFEDC2000u + (b - 8) * 0x1000;
            if (b == 8) paging_map_4mb_nc(0xFEC00000u);
        }
        if (!io || !ctl_init()) continue;
        ctl++;
        for (int i = 0; i < n && !found; i++) if ((c[i].bus < 0 || b >= 8 || c[i].bus == b) && try_dev(c[i].addr)) found = c[i].addr;
        if (!found) on(0);
    }
    if (!found) { char l[90]; ksprintf(l, "touchpad (I2C): not found (%d controllers, %d addresses)", ctl, n); klog(l); return; }
    on(0); wr(TAR, found); on(1); rd(CLR); rd(CLR_ABRT);
    usb_hid_found(2);
    if (!timer_hook) timer_hook = poll; else timer_hook2 = poll;
}
