/* ============================================================
   usbnet.c — (4.7) сеть по USB: адаптеры «USB — Ethernet» и телефон,
   который раздаёт интернет по кабелю. В модуле /sys/ext.bin.

   Четыре языка, на которых такие устройства принимают кадры Ethernet:
     ECM   — кадр как есть, одна передача — один кадр (Realtek RTL8152/8153/8156/8157…);
     NCM   — несколько кадров в одной передаче, с оглавлением (новые Android);
     RNDIS — заголовок 44 байта, придуман Microsoft (Android постарше);
     AX    — свой язык ASIX AX88179 / AX88178A (по драйверу axen из OpenBSD).
   Самим USB занимаются xhci.c и ehci.c (struct unet_hw).
   Память (кольца приёма и отправки) — UNET_MEM, поэтому нужно 320 МБ.

   Последовательность включения AX88179 — по if_axen.c (OpenBSD),
   Copyright (c) 2013 Yojiro UO, лицензия ISC.
   ============================================================ */
#include "runix.h"

enum { U_NONE, U_ECM, U_NCM, U_RNDIS, U_AX };
static const char *const uname[] = { "", "USB Ethernet (ECM)", "USB Ethernet (NCM)", "USB phone or Ethernet (RNDIS)", "USB Ethernet (ASIX AX88179)" };
static struct unet_hw *H;
static int kind, ifc, seq, ndiv, nrem;
static u8 mac[6];
static u8 *rp;                                      /* текущая передача: начало, длина, где читаем */
static int rlen, rat, rcnt, rhdr;
static u32 frames_in, frames_out, bad;

static u32 g16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 g32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static void p16(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; }
static void p32(u8 *p, u32 v) { p16(p, v); p16(p + 2, v >> 16); }
static int ctl(u8 rt, u8 rq, u32 val, u32 idx, int len, void *b) { return H->ctrl(rt, rq, val, idx, len, b); }

/* ---------- RNDIS: вопросы и ответы через управляющую точку ---------- */
static int rndis(u8 *m, int len)                    /* m — 512 байт; ответ туда же, длина или 0 */
{
    u32 type = g32(m);
    p32(m + 4, len); p32(m + 8, ++seq);
    if (ctl(0x21, 0, 0, ifc, len, m) < 0) return 0;
    for (int i = 0; i < 25; i++) {
        sleep_ms(20);
        memset(m, 0, 512);
        if (ctl(0xA1, 1, 0, ifc, 512, m) < 0) continue;
        if (g32(m) == (type | 0x80000000u) && g32(m + 8) == (u32)seq) return g32(m + 12) == 0;
    }
    return 0;
}
static int rndis_start(void)
{
    static u8 m[512];
    memset(m, 0, 512);
    p32(m, 2); p32(m + 12, 1); p32(m + 20, H->rxsz);                    /* INITIALIZE, версия 1.0 */
    if (!rndis(m, 24)) return 0;
    memset(m, 0, 512);
    p32(m, 4); p32(m + 12, 0x01010101); p32(m + 16, 48); p32(m + 20, 20);                /* QUERY: постоянный адрес */
    if (!rndis(m, 28 + 48)) return 0;
    u32 n = g32(m + 16), at = g32(m + 20) + 8;
    if (n < 6 || at > 500) return 0;
    memcpy(mac, m + at, 6);
    memset(m, 0, 512);
    p32(m, 5); p32(m + 12, 0x0001010E); p32(m + 16, 4); p32(m + 20, 20); p32(m + 28, 0x0D);   /* SET: свои, всем, групповые */
    return rndis(m, 32);
}

/* ---------- ASIX AX88179 ---------- */
static int ax(int wr, u8 cmd, u32 val, u32 idx, int len, void *b) { return ctl(wr ? 0x40 : 0xC0, cmd, val, idx, len, b); }
static void ax1(u32 reg, u8 v) { ax(1, 1, reg, 1, 1, &v); }
static void ax2(u32 reg, u32 v) { u8 b[2]; p16(b, v); ax(1, 1, reg, 2, 2, b); }
static u32 axphy(int r) { u8 b[2] = { 0, 0 }; ax(0, 2, 3, r, 2, b); return g16(b); }
static void axphyw(int r, u32 v) { u8 b[2]; p16(b, v); ax(1, 2, 3, r, 2, b); }
static u32 ax_was;
static void ax_link(void)                           /* скорость сменилась — сказать карте */
{
    u32 s = axphy(0x11) & 0xE400;                   /* 15..14 скорость, 13 полный дуплекс, 10 связь есть */
    if (s == ax_was) return;
    ax_was = s;
    if (!(s & 0x400)) return;
    u32 m = 0x100 | 0x04 | 0x10 | 0x20;             /* приём, «всегда 1», паузы в обе стороны */
    if (s & 0x2000) m |= 2;
    if ((s & 0xC000) == 0x8000) m |= 1 | 8;         /* 1 Гбит/с и такт 125 МГц */
    else if ((s & 0xC000) == 0x4000) m |= 0x200;    /* 100 Мбит/с */
    ax2(0x22, m);
}
static int ax_start(void)
{
    u8 b[8] = { 0 }, v = 0;
    ax2(0x26, 0); ax2(0x26, 0x20); sleep_ms(200);                       /* питание PHY */
    ax1(0x33, 3); sleep_ms(100);                                        /* такты */
    if (ax(0, 1, 0x10, 6, 6, mac) < 0) return 0;
    ax1(0x24, 0);
    ax(0, 1, 0x02, 1, 1, &v);                                           /* шина: 1, 2 или 3 */
    static const u8 q[3][5] = { { 7, 0xCC, 0x4C, 7, 8 }, { 7, 2, 0xA0, 15, 0xFF }, { 7, 0x4F, 0, 23, 0xFF } };
    if (!(v & 7)) return 0;
    memcpy(b, q[v & 4 ? 2 : v & 2 ? 1 : 0], 5);
    ax(1, 1, 0x2E, 5, 5, b);                                            /* сколько кадров копить в одной передаче */
    ax(1, 1, 0x10, 6, 6, mac);
    ax1(0x55, 0x34); ax1(0x54, 0x52);                                   /* паузы: когда просить */
    ax1(0x34, 0); ax1(0x35, 0);                                         /* суммы считаем сами */
    memset(b, 0, 8); ax(1, 1, 0x16, 8, 8, b);
    ax1(0x24, 0x04 | 0x20 | 0x40);
    ax2(0x22, 0x100 | 4 | 0x10 | 0x20 | 3); sleep_ms(100);
    axphyw(0x1F, 5); axphyw(0x0C, 0); axphyw(1, axphy(1) | 0x80); axphyw(0x1F, 0);
    axphyw(0, 0x1200);                                                  /* договориться о скорости */
    ax1(0x28, 1);
    ax2(0x0B, 0x0200 | 0x0100 | 0x80 | 0x20 | 0x10 | 0x08 | 0x02);      /* принимать: свои, всем, групповые */
    ax_was = 1;
    return 1;
}
static const u32 ax_ids[] = { 0x0B951790, 0x0B95178A, 0x20014A00, 0x0DF60072, 0x17EF304B, 0x04E8A100, 0x09300A13, 0x050D0128, 0x04B43610, 0x13B10041 };

/* ---------- найти в описании устройства сетевую часть ---------- */
struct uconf { int kind, ifc, data, alt, bin, bout, bin_mps, bout_mps, macs, cfg; };
static int parse(const u8 *d, int len, struct uconf *c)
{
    int num = 0, alt = 0, cls = 0, want = U_NONE;
    memset(c, 0, sizeof(*c));
    c->cfg = d[5];
    for (int q = 0; q + 2 <= len && d[q] >= 2 && q + d[q] <= len; q += d[q]) {
        const u8 *p = d + q;
        if (p[1] == 4 && p[0] >= 9) {
            if (c->bin && c->bout) break;           /* данные уже нашли */
            num = p[2]; alt = p[3]; cls = p[5];
            c->bin = c->bout = 0;
            int k = cls == 2 && p[6] == 6 ? U_ECM : cls == 2 && p[6] == 13 ? U_NCM :
                    (cls == 0xE0 && p[6] == 1 && p[7] == 3) || (cls == 2 && p[6] == 2 && p[7] == 0xFF) || (cls == 0xEF && p[6] == 4 && p[7] == 1) ? U_RNDIS : U_NONE;
            if (k && !want) { want = k; c->ifc = num; }
        }
        if (p[1] == 0x24 && p[0] >= 13 && p[2] == 0x0F && want) c->macs = p[3];
        if (p[1] == 5 && p[0] >= 7 && (p[3] & 3) == 2 && (cls == 0x0A || cls == 0xFF)) {
            if (p[2] & 0x80) { if (!c->bin) { c->bin = p[2] & 15; c->bin_mps = g16(p + 4) & 0x7FF; } }
            else if (!c->bout) { c->bout = p[2] & 15; c->bout_mps = g16(p + 4) & 0x7FF; }
            c->data = num; c->alt = alt;
        }
    }
    if (!c->bin || !c->bout || !c->bin_mps || !c->bout_mps) return 0;
    c->kind = want;
    return 1;
}
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static int mac_string(int i)                        /* адрес карты записан строкой «0012AB…» */
{
    static u8 s[256];
    memset(s, 0, 256);
    if (!i || ctl(0x80, 6, 0x0300 | i, 0x409, 255, s) < 0 || s[0] < 26) return 0;
    for (int k = 0; k < 12; k++) {
        int v = hexv(s[2 + k * 2]);
        if (v < 0) return 0;
        mac[k / 2] = k & 1 ? mac[k / 2] | v : v << 4;
    }
    return !(mac[0] & 1);
}

/* Устройство подключено, у него есть адрес. Наше — включить и вернуть 1.
   dd — его описание (18 байт) */
int unet_probe(struct unet_hw *h, const u8 *dd)
{
    static u8 cd[512];
    struct uconf best, c;
    if (kind || usb_low) return 0;                  /* одного хватит; мало памяти */
    if (dd[4] == 9 || dd[4] == 8 || dd[4] == 3) return 0;
    H = h;
    memset(&best, 0, sizeof(best));
    u32 id = g16(dd + 8) << 16 | g16(dd + 10);
    int isax = 0;
    for (u32 i = 0; i < sizeof(ax_ids) / 4; i++) if (ax_ids[i] == id && g16(dd + 12) < 0x200) isax = 1;   /* с 2.00 — AX88179A, он умеет ECM */
    for (int i = 0; i < dd[17] && i < 4; i++) {
        memset(cd, 0, 9);
        if (ctl(0x80, 6, 0x0200 | i, 0, 9, cd) < 9) continue;
        int tl = g16(cd + 2);
        if (tl > 512) tl = 512;
        if (tl < 9 || ctl(0x80, 6, 0x0200 | i, 0, tl, cd) < tl) continue;
        if (!parse(cd, tl, &c)) continue;
        if (isax) c.kind = U_AX;
#ifdef UNET_ONLY                                    /* для проверки в QEMU: только один язык */
        if (c.kind != UNET_ONLY) continue;
#endif
        if (c.kind && (!best.kind || c.kind < best.kind)) best = c;     /* чем проще язык, тем лучше */
    }
    if (!best.kind) return 0;
    ifc = best.ifc; seq = 0;
    h->rxsz = best.kind == U_AX ? 24576 : best.kind == U_NCM ? 16384 : 2048;
    rp = 0; ax_was = 0; frames_in = frames_out = bad = 0;
    if (!h->open(best.bin, best.bin_mps, best.bout, best.bout_mps, best.cfg)) { klog("USB network: the device did not start"); return 0; }
    int ok = 0;
    if (best.kind == U_AX) ok = ax_start();
    else if (best.kind == U_RNDIS) ok = rndis_start();
    else {
        ok = mac_string(best.macs);
        if (best.kind == U_NCM) {
            memset(cd, 0, 28);
            if (ctl(0xA1, 0x80, 0, ifc, 28, cd) < 28) ok = 0;
            ndiv = g16(cd + 20); nrem = g16(cd + 22);
            if (ndiv < 4 || ndiv > 512 || (ndiv & (ndiv - 1))) ndiv = 4;
            if (g16(cd + 2) & 2) ctl(0x21, 0x84, 0, ifc, 0, 0);                    /* короткий вид оглавления */
            if (g32(cd + 4) > 16384) { p32(cd, 16384); ctl(0x21, 0x86, 0, ifc, 4, cd); }
        }
        if (best.alt || best.data != best.ifc) ctl(0x01, 0x0B, best.alt, best.data, 0, 0);   /* SET_INTERFACE: данные пошли */
        ctl(0x21, 0x43, 0x0E, ifc, 0, 0);                                          /* принимать: свои, всем, групповые */
    }
    if (!ok || (mac[0] & 1)) { klog("USB network: the device does not answer"); h->close(); return 0; }
    h->run();
    kind = best.kind;
    char l[90];
    ksprintf(l, "USB network: %s, %02x:%02x:%02x:%02x:%02x:%02x", uname[kind], mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    klog(l);
    net_usb(1);
    return 1;
}
void unet_gone(void)                                /* выдернули */
{
    if (!kind) return;
    kind = 0; rp = 0;
    klog("USB network: unplugged");
    net_usb(0);
}
void unet_tick(void) { if (kind == U_AX) ax_link(); }       /* раз в секунду, из задачи */

/* ---------- кадры ---------- */
int unet_init(void) { return kind != 0; }
void unet_mac(u8 *m) { memcpy(m, mac, 6); }
const char *unet_name(void) { return uname[kind]; }

static unsigned long cli_(void) { unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f)); return f; }
static void sti_(unsigned long f) { if (f & 0x200) __asm__ volatile("sti"); }

static int wrap(u8 *b, const void *f, int len)      /* кадр — на языке устройства; длина передачи */
{
    int at = 0;
    if (kind == U_RNDIS) { at = 44; memset(b, 0, 44); p32(b, 1); p32(b + 4, len + 44); p32(b + 8, 36); p32(b + 12, len); }
    if (kind == U_AX) { at = 8; p32(b, len); p32(b + 4, 0); }
    if (kind == U_NCM) {
        for (at = 28; ((at + 14) & (ndiv - 1)) != (nrem & (ndiv - 1)); at++) { }
        memset(b, 0, at);
        memcpy(b, "NCMH", 4); p16(b + 4, 12); p16(b + 6, seq++); p16(b + 8, at + len); p16(b + 10, 12);
        memcpy(b + 12, "NCM0", 4); p16(b + 16, 16); p16(b + 20, at); p16(b + 22, len);
    }
    memcpy(b + at, f, len);
    return at + len;
}
int unet_send(const void *f, int len)
{
    if (len < 14 || len > 1514) return 0;
    for (int i = 0; i < 20000; i++) {               /* все буферы заняты — немного подождать */
        unsigned long fl = cli_();
        if (!kind) { sti_(fl); return 0; }
        u8 *b = H->txbuf();
        if (b) { int r = H->tx(wrap(b, f, len)); frames_out++; sti_(fl); return r; }
        sti_(fl);
        __asm__ volatile("pause");
    }
    return 0;
}

/* следующий кадр из передачи rp: длина и *f, 0 — больше нет */
static int unwrap(u8 **f)
{
    while (rat < rlen) {
        if (kind == U_ECM) { *f = rp; rat = rlen; return rlen; }
        if (kind == U_RNDIS) {
            u8 *p = rp + rat;
            if (rlen - rat < 44) break;
            u32 ml = g32(p + 4), off = g32(p + 8), n = g32(p + 12), left = rlen - rat;
            if (g32(p) != 1 || ml < 44 || ml > left || off > ml - 8 || n > ml - 8 - off) { bad++; break; }
            rat += ml;
            *f = p + 8 + off;
            if (n) return n;
        }
        if (kind == U_NCM) {                        /* rat — место записи в оглавлении; rcnt — сколько осталось */
            if (!rcnt) {
                int next = rhdr ? (int)g16(rp + rhdr + 6) : rlen >= 28 && g32(rp) == 0x484D434E ? (int)g16(rp + 10) : 0;
                if (next < 12 || (next & 3) || next + 16 > rlen || next <= rhdr) { if (next) bad++; break; }     /* только вперёд: по кругу не ходим */
                int nl = g16(rp + next + 4);
                if ((g32(rp + next) & 0xFEFFFFFF) != 0x304D434E || nl < 16 || next + nl > rlen) { bad++; break; }
                rhdr = next; rat = next + 8; rcnt = (nl - 8) / 4;
            }
            u32 at = g16(rp + rat), n = g16(rp + rat + 2);
            rat += 4; rcnt--;
            if (!at || !n) { rcnt = 0; rat = 1; continue; }
            if (at + n > (u32)rlen) { bad++; continue; }
            *f = rp + at;
            return n - (rp[rhdr + 3] == '1' && n > 4 ? 4 : 0);          /* «NCM1» — с контрольной суммой в конце */
        }
        if (kind == U_AX) {                         /* rcnt — кадров осталось, rhdr — где их описания */
            if (!rhdr) {
                u32 h = rlen >= 8 ? g32(rp + rlen - 4) : 0;
                rcnt = h & 0xFFFF; rhdr = h >> 16; rat = 0;
                if (!rcnt || rhdr < 8 || (rhdr & 3) || rhdr + rcnt * 4 > rlen - 4) { if (rcnt) bad++; break; }
            }
            if (!rcnt) break;
            u32 h = g32(rp + rhdr);
            int n = h >> 16 & 0x1FFF, at = rat;
            rhdr += 4; rcnt--; rat += (n + 7) & ~7;
            if (!rcnt) rat = rlen;                  /* это был последний */
            if (!n) continue;
            if (at + n > rlen || rp[at] != 0xEE || rp[at + 1] != 0xEE) { bad++; break; }
            if ((h & 0xA0000000u) || n <= 20) { bad++; continue; }
            *f = rp + at + 2;
            return n - 6;                           /* 2 байта впереди и 4 в конце — не наши */
        }
    }
    return 0;
}
int unet_receive(void *out, int max)
{
    unsigned long fl = cli_();
    int got = 0;
    while (kind && !got) {
        if (!rp) {
            int n = H->rx(&rp);
            if (n < 0) { rp = 0; if (n == -1) continue; break; }        /* -1 — передача с ошибкой, её уже вернули */
            if (!rp) break;
            rlen = n; rat = rcnt = rhdr = 0;
        }
        u8 *f = 0;
        int n = unwrap(&f);
        if (!n) { rp = 0; H->rx_done(); continue; }
        if (n >= 14 && n <= max && n <= 1518) { memcpy(out, f, n); got = n; frames_in++; }
        else bad++;
    }
    sti_(fl);
    return got;
}
void unet_info(void) { if (kind) kprintf("%s: %u frames in, %u out, %u bad\n", uname[kind], frames_in, frames_out, bad); }
void usb_rescan(void) { i2ctp_init(); uvc_tick(); xhci_rescan(); ehci_rescan(); unet_tick(); }      /* раз в секунду: что подключили и выдернули */
