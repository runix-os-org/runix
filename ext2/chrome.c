/* ============================================================
   chrome.c — ruinst install chrome, ruinst install brave (4.6):
   браузер на флешку или на раздел Data.

   Раздавать Chrome сами мы не можем, поэтому берём всё там же, где
   его берут все: сам Chrome — с сервера Google (Chrome for Testing,
   архив zip; Brave — со страницы Brave на GitHub), библиотеки и шрифты — из Debian 12 (пакеты .deb).
   Соединение — только HTTPS с проверкой сертификата; оглавление
   архива сверяем с отпечатком SHA-256, каждый файл из него — с CRC32,
   каждый пакет Debian — с SHA-256 из списка пакетов.

   Архив распаковывается прямо в памяти: на компьютере, где Chrome
   сможет работать, её хватает и на это. Пока идёт установка, память
   JavaScript — наша (lx_big).
   ============================================================ */
#include "js.h"
#ifdef __x86_64__
#include "chrome_libs.inc"
static const char *const ci_want0[] = { "icudtl.dat", "v8_context_snapshot.bin", "chrome_100_percent.pak", "chrome_200_percent.pak", "resources.pak", "locales/en-US.pak", "locales/ru.pak",
    "libEGL.so", "libGLESv2.so", "libvk_swiftshader.so", "libvulkan.so.1", "vk_swiftshader_icd.json", "chrome", 0 };   /* сама программа — последней: она есть — значит, всё готово */
static const char *const ci_want1[] = { "icudtl.dat", "v8_context_snapshot.bin", "chrome_100_percent.pak", "chrome_200_percent.pak", "brave_100_percent.pak", "brave_200_percent.pak", "brave_resources.pak", "resources.pak",
    "locales/en-US.pak", "locales/ru.pak", "libvk_swiftshader.so", "libvulkan.so.1", "vk_swiftshader_icd.json", "brave", 0 };
static const struct ci_br {
    const char *name, *title, *ver, *host, *path, *top; int moved;   /* top — папка внутри архива; moved — сервер отправляет на другой адрес */
    u32 size, dir; const char *const *want; u8 sha[32];              /* весь архив; где в нём оглавление; SHA-256 оглавления */
} ci_brs[2] = {
    { "chrome", "Chrome", "159.0.8154.112", "storage.googleapis.com", "/chrome-for-testing-public/159.0.8154.112/linux64/chrome-linux64.zip", "chrome-linux64/", 0, 209036698u, 209003638u, ci_want0,
      { 0xec,0x7a,0xf3,0xe8,0x00,0xb2,0xef,0x7d,0xe7,0xbc,0x78,0x89,0x89,0x94,0xcb,0x9e,0x47,0x40,0x1a,0x64,0x9d,0x93,0x40,0x43,0xaa,0x7d,0x16,0xaf,0xb8,0xbd,0x52,0x09 } },
    { "brave", "Brave", "1.101.68", "github.com", "/brave/brave-browser/releases/download/v1.101.68/brave-browser-1.101.68-linux-amd64.zip", "", 1, 222063185u, 222019465u, ci_want1,
      { 0x80,0x99,0x09,0x41,0x28,0xe4,0xca,0x11,0xb2,0x50,0x3f,0x7c,0x93,0x3b,0xe3,0x72,0xd0,0x6a,0xb4,0xde,0xca,0x51,0x4d,0xc1,0xd6,0xa5,0xcf,0xeb,0xe0,0xfc,0x05,0x47 } } };
static const struct ci_br *B;
static char ci_host[80], ci_path[2048];          /* откуда качать архив сейчас */
#define DEB_HOST "deb.debian.org"
#define CI_MEM   (0xA400000UL + ((DEEP_MB + wifi_mb()) << 20))   /* 176 МБ и выше: ниже — слои цвета экрана (runix.h) */
#define CI_NEED  (450u << 20)                    /* столько места на диске */
static u8 *ci_a, *ci_b; static u32 ci_bmax;      /* скачанное; распакованное */
static u32 ci_kb, ci_t0;
static char ci_dir[24];

extern int term_pct;                              /* полоска в Терминале (term.c) */
static u32 ci_base, ci_sum;                      /* сколько архива уже есть и сколько нужно всего */
static void ci_pct(int p) { if (p != term_pct) { term_pct = p; desk_redraw(); } }
static u32 le32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static int fail(const char *what) { shell_set_color(LIGHTRED); kprintf("\nE: %s\n", Tt(what)); shell_set_color(0); return 0; }

/* Brave лежит на GitHub: тот даёт временный адрес на другом сервере. Кончился срок — спросить снова */
static int ci_where1(void);
static int ci_where(void) { for (int i = 0; i < 6; i++) { if (ci_where1()) return 1; sleep_ms(1500); } return 0; }   /* (4.7) по Wi-Fi запрос мог потеряться */
static int ci_where1(void)
{
    if (!B->moved) { ksprintf(ci_host, "%s", B->host); ksprintf(ci_path, "%s", B->path); return 1; }
    static char loc[2048]; u8 *t = ci_a - 0x10000;          /* сюда — ответ */
    u32 ip = dns_lookup(B->host); loc[0] = 0; http_loc_full = loc; http_loc_max = sizeof(loc);
    int k = ip ? http_fetch_range(ip, 443, B->host, B->path, "bytes=0-0", t, 0xE000, HTTP_BIG | HTTP_TLS) : -1;
    http_loc_full = 0;
    if (k > -300 || k <= -400 || strncmp(loc, "https://", 8)) return 0;
    int n = 0; const char *s = loc + 8; while (*s && *s != '/' && n < 79) ci_host[n++] = *s++; ci_host[n] = 0;
    if (*s != '/') return 0;
    ksprintf(ci_path, "%s", s); return 1;
}
/* ---------- скачать кусок файла: кусками по 2 МБ, с повтором ---------- */
static int ci_get(const char *host, const char *path, u32 off, u32 len, u8 *to, int show)
{
    u32 got = 0; int bad = 0, last = -1;
    while (got < len) {
        char r[48]; u32 n = len - got > 0x200000 ? 0x200000 : len - got;
        if (term_interrupted()) return fail("Stopped.");
        ksprintf(r, "bytes=%u-%u", off + got, off + got + n - 1);
        u32 ip = dns_lookup(host);
        int k = ip ? http_fetch_range(ip, 443, host, path, r, to + got, (int)n, HTTP_BIG | HTTP_TLS) : -1;
        if (k != (int)n) { if (host == ci_host) ci_where(); if (++bad > 5) { kprintf("\n%s%.60s (%d)", host, path, k); return fail("Can not download. Check the internet and try again: what is ready will not be downloaded twice."); } sleep_ms(1000 * bad); continue; }
        bad = 0; got += n; ci_kb += n >> 10; if (ci_sum) ci_pct(31 + (int)((u64)(ci_base + got) * 66 / ci_sum));
        int pc = (int)((u64)got * 100 / len);
        if (show && pc != last) { kprintf("%s%d%%", last < 0 ? "" : last < 10 ? "\b\b" : "\b\b\b", pc); last = pc; }
    }
    return 1;
}
static int ci_save(const char *path, const u8 *d, u32 n)   /* на диск: по 1 МБ, чтобы другие программы не ждали диск */
{
    u32 at = 0;
    if (!fs_append(path, d, 0, 1)) { kprintf("\n%s", path); return fail(fs_error()); }
    while (at < n) { u32 k = n - at > 0x100000 ? 0x100000 : n - at; if (!fs_append(path, d + at, (int)k, 0)) { kprintf("\n%s", path); return fail(fs_error()); } at += k;
        if (ci_sum && n > 64u << 20) { ci_pct(97 + (int)((u64)at * 3 / n)); sleep_ms(5); } }   /* (4.7) 324 МБ пишутся долго: полоска идёт, стол успевает рисовать */
    return 1;
}
static int ci_have(const char *path, u32 size) { u32 z = 0; return fs_stat(path, &z) == 1 && (size ? z == size : z > 0); }

/* ---------- xz (LZMA2): библиотеки Debian сжаты им ---------- */
struct lz { const u8 *in, *end; u8 *out; u32 pos, max, base, range, code; int bad, lc, lp, pb, st; u32 rep[4];
    u16 match[12][16], rep0l[12][16], isrep[12], g0[12], g1[12], g2[12], slot[4][64], spec[128], align[16];
    struct ld { u16 c1, c2, lo[16][8], mid[16][8], hi[256]; } ml, rl; u16 lit[0x300 << 4]; };
static u8 lz_b(struct lz *z) { if (z->in >= z->end) { z->bad = 1; return 0; } return *z->in++; }
static int lz_bit(struct lz *z, u16 *p)
{
    if (z->range < 1u << 24) { z->range <<= 8; z->code = z->code << 8 | lz_b(z); }
    u32 b = (z->range >> 11) * *p;
    if (z->code < b) { z->range = b; *p += (2048 - *p) >> 5; return 0; }
    z->range -= b; z->code -= b; *p -= *p >> 5; return 1;
}
static u32 lz_tree(struct lz *z, u16 *p, int n) { u32 m = 1; for (int i = 0; i < n; i++) m = m << 1 | (u32)lz_bit(z, p + m); return m - (1u << n); }
static u32 lz_rev(struct lz *z, u16 *p, int n) { u32 m = 1, r = 0; for (int i = 0; i < n; i++) { u32 b = lz_bit(z, p + m); m = m << 1 | b; r |= b << i; } return r; }
static u32 lz_len(struct lz *z, struct ld *l, int ps) { if (!lz_bit(z, &l->c1)) return 2 + lz_tree(z, l->lo[ps], 3); if (!lz_bit(z, &l->c2)) return 10 + lz_tree(z, l->mid[ps], 3); return 18 + lz_tree(z, l->hi, 8); }
static void lz_reset(struct lz *z) { for (u16 *p = z->match[0]; p < (u16 *)(z + 1); p++) *p = 1024; z->st = 0; z->rep[0] = z->rep[1] = z->rep[2] = z->rep[3] = 0; }
static void lz_run(struct lz *z, u32 stop)
{
    while (z->pos < stop && !z->bad) {
        int ps = (z->pos - z->base) & ((1 << z->pb) - 1); u32 len, d;
        if (!lz_bit(z, &z->match[z->st][ps])) {
            u32 prev = z->pos > z->base ? z->out[z->pos - 1] : 0;
            u16 *p = z->lit + 0x300 * ((((z->pos - z->base) & ((1 << z->lp) - 1)) << z->lc) + (prev >> (8 - z->lc)));
            u32 m = 1;
            if (z->st >= 7) {
                if (z->rep[0] >= z->pos - z->base) { z->bad = 1; return; }
                u32 b = z->out[z->pos - z->rep[0] - 1];
                while (m < 0x100) { u32 mb = b >> 7 & 1; b <<= 1; u32 k = lz_bit(z, p + ((1 + mb) << 8) + m); m = m << 1 | k; if (k != mb) break; }
            }
            while (m < 0x100) m = m << 1 | (u32)lz_bit(z, p + m);
            z->out[z->pos++] = (u8)m;
            z->st = z->st < 4 ? 0 : z->st < 10 ? z->st - 3 : z->st - 6;
            continue;
        }
        if (!lz_bit(z, &z->isrep[z->st])) {
            z->rep[3] = z->rep[2]; z->rep[2] = z->rep[1]; z->rep[1] = z->rep[0];
            len = lz_len(z, &z->ml, ps); z->st = z->st < 7 ? 7 : 10;
            u32 s = lz_tree(z, z->slot[len - 2 < 3 ? len - 2 : 3], 6);
            if (s < 4) d = s;
            else {
                int nb = (int)(s >> 1) - 1; d = (2 | (s & 1)) << nb;
                if (s < 14) d += lz_rev(z, z->spec + d - s, nb);
                else {
                    u32 v = 0;
                    for (int i = nb - 4; i > 0; i--) { if (z->range < 1u << 24) { z->range <<= 8; z->code = z->code << 8 | lz_b(z); } z->range >>= 1; v <<= 1; if (z->code >= z->range) { z->code -= z->range; v |= 1; } }
                    d += (v << 4) + lz_rev(z, z->align, 4);
                }
            }
            z->rep[0] = d;
        } else {
            if (!lz_bit(z, &z->g0[z->st])) {
                if (!lz_bit(z, &z->rep0l[z->st][ps])) { if (z->rep[0] >= z->pos - z->base) { z->bad = 1; return; } z->out[z->pos] = z->out[z->pos - z->rep[0] - 1]; z->pos++; z->st = z->st < 7 ? 9 : 11; continue; }
            } else {
                if (!lz_bit(z, &z->g1[z->st])) d = z->rep[1];
                else { if (!lz_bit(z, &z->g2[z->st])) d = z->rep[2]; else { d = z->rep[3]; z->rep[3] = z->rep[2]; } z->rep[2] = z->rep[1]; }
                z->rep[1] = z->rep[0]; z->rep[0] = d;
            }
            len = lz_len(z, &z->rl, ps); z->st = z->st < 7 ? 8 : 11;
        }
        if (z->rep[0] >= z->pos - z->base || len > stop - z->pos) { z->bad = 1; return; }
        for (u8 *o = z->out + z->pos, *f = o - z->rep[0] - 1; len; len--, z->pos++) *o++ = *f++;
    }
}
/* n байт xz -> out; сколько вышло или 0 */
static u32 unxz(const u8 *in, u32 n, u8 *out, u32 max, struct lz *z)
{
    static const u8 mg[6] = { 0xFD, '7', 'z', 'X', 'Z', 0 }, ck[16] = { 0, 4, 4, 4, 8, 8, 8, 16, 16, 16, 32, 32, 32, 64, 64, 64 };
    if (n < 24 || memcmp(in, mg, 6)) return 0;
    z->out = out; z->max = max; z->pos = 0; z->bad = 0; z->end = in + n;
    int chk = ck[in[7] & 15]; z->in = in + 12;
    while (!z->bad && z->in < z->end && *z->in) {
        const u8 *b = z->in; u32 hs = (b[0] + 1u) * 4; if (hs + 8 > (u32)(z->end - b)) return 0;
        u32 i = 2; for (int f = 0; f < 2; f++) if (b[1] & 0x40 << f) while (i < hs && b[i++] & 0x80) ;
        if ((b[1] & 3) || i + 2 >= hs || b[i] != 0x21) return 0;       /* только LZMA2, без фильтров */
        z->in = b + hs; int props = 0; z->base = z->pos;
        for (;;) {
            u32 c = lz_b(z), us, cs; if (!c || z->bad) break;
            if (c < 0x80) {
                if (c > 2) return 0;
                us = lz_b(z) << 8; us = (us | lz_b(z)) + 1; if (c == 1) z->base = z->pos;
                if (us > (u32)(z->end - z->in) || us > max - z->pos) return 0;
                memcpy(out + z->pos, z->in, us); z->in += us; z->pos += us; continue;
            }
            us = (c & 0x1F) << 16; us |= lz_b(z) << 8; us = (us | lz_b(z)) + 1; cs = lz_b(z) << 8; cs = (cs | lz_b(z)) + 1;
            int rs = c >> 5 & 3; if (rs == 3) z->base = z->pos;
            if (rs >= 2) { int p = lz_b(z); if (p >= 225) return 0; z->lc = p % 9; p /= 9; z->lp = p % 5; z->pb = p / 5; if (z->lc + z->lp > 4) return 0; props = 1; }
            if (!props || us > max - z->pos || cs < 5 || cs > (u32)(z->end - z->in)) return 0;
            if (rs) lz_reset(z);
            const u8 *stop = z->in + cs, *e = z->end; z->end = stop;
            z->in++; z->range = 0xFFFFFFFF; z->code = 0; for (int k = 0; k < 4; k++) z->code = z->code << 8 | lz_b(z);
            lz_run(z, z->pos + us); if (z->bad) return 0;
            z->in = stop; z->end = e;
        }
        while ((z->in - in) & 3) z->in++;
        z->in += chk;
    }
    return z->bad ? 0 : z->pos;
}

/* ---------- Chrome: файлы архива zip ---------- */
static u32 ci_crc(const u8 *d, u32 n)
{
    static u32 t[256]; if (!t[1]) for (u32 i = 0; i < 256; i++) { u32 c = i; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1; t[i] = c; }
    u32 c = 0xFFFFFFFF; while (n--) c = t[(c ^ *d++) & 255] ^ c >> 8; return ~c;
}
static int ci_chrome(void)
{
    const char *const *want = B->want;
    u8 h[32]; u32 dn = B->size - B->dir; char nm[64], p[80]; u8 *cd = ci_b + ci_bmax;      /* оглавление — за распакованным */
    if (!ci_where()) return fail("Can not download. Check the internet and try again: what is ready will not be downloaded twice.");
    if (!ci_get(ci_host, ci_path, B->dir, dn, cd, 0)) return 0;
    sha256(cd, (int)dn, h); if (memcmp(h, B->sha, 32)) return fail("The archive is not the one we know. Nothing was installed.");
    u32 sum = 0;
    for (int w = 0; want[w]; w++) {                          /* сколько всего качать — для полоски */
        ksprintf(nm, "%s%s", B->top, want[w]); u32 at = 0; int nl = strlen(nm);
        while (at + 46 < dn && le32(cd + at) == 0x02014B50) { u8 *e = cd + at; int l = e[28] | e[29] << 8; if (l == nl && !memcmp(e + 46, nm, l)) { sum += le32(e + 20); break; } at += 46 + l + (e[30] | e[31] << 8) + (e[32] | e[33] << 8); }
    }
    ci_base = 0; ci_sum = sum;
    for (int w = 0; want[w]; w++) {
        u32 at = 0, ok = 0; ksprintf(nm, "%s%s", B->top, want[w]); int nl = strlen(nm);
        while (at + 46 < dn && le32(cd + at) == 0x02014B50) {
            u8 *e = cd + at; int l = e[28] | e[29] << 8; at += 46 + l + (e[30] | e[31] << 8) + (e[32] | e[33] << 8);
            if (l != nl || memcmp(e + 46, nm, l)) continue;
            u32 crc = le32(e + 16), cs = le32(e + 20), us = le32(e + 24), off = le32(e + 42); int m = e[10];
            ksprintf(p, "%s/%s", ci_dir, want[w]);
            if (ci_have(p, us)) { ok = 1; ci_base += cs; break; }
            if (cs > (u32)(ci_b - ci_a) - 8192 || us > ci_bmax || (m && m != 8)) return fail("Not enough memory.");
            kprintf("  %s, %u KB: ", want[w], cs >> 10);
            if (!ci_get(ci_host, ci_path, off, cs + 512 < B->dir - off ? cs + 512 : B->dir - off, ci_a, 1)) return 0;
            u32 sk = 30 + (ci_a[26] | ci_a[27] << 8) + (ci_a[28] | ci_a[29] << 8); if (le32(ci_a) != 0x04034B50 || sk > 512) return fail("The archive is damaged.");
            u8 *d = ci_a + sk;
            if (m) { if (inflate(d, (int)cs, ci_b, (int)ci_bmax) != (int)us) return fail("The archive is damaged."); d = ci_b; }
            if (ci_crc(d, us) != crc) return fail("The archive is damaged.");
            kprintf(", %s", Tt("writing"));
            if (!ci_save(p, d, us)) return 0;
            kprintf(" - ok\n"); ok = 1; ci_base += cs; break;
        }
        if (!ok) return fail("The archive is damaged.");
    }
    return 1;
}

/* ---------- Debian: список пакетов -> .deb -> data.tar.xz -> библиотека ---------- */
static const char *ci_field(const char *p, const char *k) { int n = strlen(k); for (; *p && !(p[0] == '\n' && p[1] == '\n'); p++) if (*p == '\n' && !strncmp(p + 1, k, n)) return p + 1 + n; return 0; }
static const u8 *ci_tar(const u8 *t, u32 n, const char *want, u32 *size)   /* файл по имени (без папок); ссылка — идём по ней */
{
    char w[64], link[64]; ksprintf(w, "%s", want);
    for (int hop = 0; hop < 4; hop++) {
        link[0] = 0;
        for (u32 at = 0; at + 512 <= n && t[at]; ) {
            const u8 *h = t + at; u32 z = 0; char nm[101]; memcpy(nm, h, 100); nm[100] = 0;
            for (int i = 124; i < 136; i++) if (h[i] >= '0' && h[i] <= '7') z = z * 8 + h[i] - '0';
            const char *b = nm; for (char *q = nm; *q; q++) if (*q == '/') b = q + 1;
            if (z > n - at - 512) return 0;
            if (!strcmp(b, w)) {
                if (h[156] == '0' || !h[156]) { *size = z; return h + 512; }
                if (h[156] == '2') { char l[101]; memcpy(l, h + 157, 100); l[100] = 0; const char *lb = l; for (char *q = l; *q; q++) if (*q == '/') lb = q + 1; ksprintf_n(link, sizeof(link), "%s", lb); }
            }
            at += 512 + ((z + 511) & ~511u);
        }
        if (!link[0]) return 0;
        ksprintf(w, "%s", link);
    }
    return 0;
}
static int has_ttf(const char *s) { int l = strlen(s); return l > 4 && !strcmp(s + l - 4, ".ttf"); }
static void lib_path(char *o, int max, const char *name) { ksprintf_n(o, max, "%s/%s/%s", ci_dir, has_ttf(name) ? "root/usr/share/fonts" : !strncmp(name, "LC_", 3) ? "root/usr/lib/locale/C.utf8" : "lib", name); }
static const char *word(const char *s, char *o, int max) { int n = 0; while (*s && *s != ' ' && *s != '\n' && n < max - 1) o[n++] = *s++; o[n] = 0; return *s == ' ' ? s + 1 : s; }
#define LIB_PATH(o, name) lib_path(o, sizeof(o), name)
static int ci_debian(void)
{
    struct lz *z = (struct lz *)(ci_b + ci_bmax); char p[120], pk[40], nm[64]; int np = 0, all = 0, miss = 0;
    for (const char *s = ci_libs; *s; s++) all += *s == '\n';
    /* чего ещё нет (после обрыва — только остальное) */
    for (const char *s = ci_libs; *s; s++) { s = word(s, pk, sizeof(pk)); while (*s != '\n') { s = word(s, nm, sizeof(nm)); LIB_PATH(p, nm); if (!ci_have(p, 0)) miss++; } }
    if (!miss) return 1;
    static const char list[] = "/debian/dists/bookworm/main/binary-amd64/Packages.xz";
    kprintf("  Debian 12: "); int okl = 0;
    for (int i = 0; i < 8 && !okl; i++) {                    /* (4.7) раньше пробовали один раз: по Wi-Fi запрос терялся, и всё кончалось */
        if (i) sleep_ms(1500);
        if (term_interrupted()) return fail("Stopped.");
        u32 ip = dns_lookup(DEB_HOST); http_total = 0;
        okl = ip && http_fetch_range(ip, 443, DEB_HOST, list, "bytes=0-1023", ci_a, 1024, HTTP_BIG | HTTP_TLS) == 1024 && http_total >= 1024 && http_total <= 0x2000000;
    }
    if (!okl) return fail("Can not download the list of Debian packages.");
    u32 xn = http_total; if (!ci_get(DEB_HOST, list, 0, xn, ci_a, 1)) return 0;
    u8 *txt = ci_b, *work = ci_b + 0x6000000;                /* список — до 96 МБ, дальше — место для пакетов */
    u32 tn = unxz(ci_a, xn, txt + 1, 0x6000000 - 8, z); if (!tn) return fail("The archive is damaged.");
    txt[0] = '\n'; txt[tn + 1] = 0; kprintf(" - ok\n");
    for (const char *s = ci_libs; *s; s++) {
        s = word(s, pk, sizeof(pk)); const char *names = s; int need = 0; np++;
        while (*s != '\n') { s = word(s, nm, sizeof(nm)); LIB_PATH(p, nm); if (!ci_have(p, 0)) need = 1; }
        if (!need) continue;
        char key[60]; ksprintf(key, "\nPackage: %s\n", pk); int kl = strlen(key); const char *q = (char *)txt;
        for (; *q; q++) if (*q == '\n' && q[1] == 'P' && !strncmp(q, key, kl)) break;
        if (!*q) { kprintf("\n%s", pk); return fail("There is no such package in Debian."); }
        const char *fn = ci_field(q, "Filename: "), *sz = ci_field(q, "Size: "), *sh = ci_field(q, "SHA256: "); char path[200]; u32 dn = 0; u8 h[32], hw[32];
        if (!fn || !sz || !sh) return fail("The archive is damaged.");
        int l = 0; ksprintf(path, "/debian/"); l = 8; while (*fn && *fn != '\n' && l < 198) path[l++] = *fn++; path[l] = 0;
        while (*sz >= '0' && *sz <= '9') dn = dn * 10 + *sz++ - '0';
        for (int i = 0; i < 32; i++) { int v = 0; for (int k = 0; k < 2; k++) { char c = sh[i * 2 + k]; v = v * 16 + (c >= 'a' ? c - 'a' + 10 : c - '0'); } hw[i] = v; }
        if (dn < 200 || dn > 0x4000000) return fail("The archive is damaged.");
        kprintf("  [%d/%d] %s", np, all, pk); ci_pct(2 + np * 28 / all);
        if (!ci_get(DEB_HOST, path, 0, dn, ci_a, 0)) return 0;
        sha256(ci_a, (int)dn, h); if (memcmp(h, hw, 32) || memcmp(ci_a, "!<arch>\n", 8)) return fail("The package is damaged (SHA-256).");
        u32 at = 8, ts = 0, n = 0;                          /* .deb — архив ar: нужен data.tar.xz */
        while (at + 60 <= dn) { u32 k = 0; for (int i = 48; i < 58; i++) if (ci_a[at + i] >= '0' && ci_a[at + i] <= '9') k = k * 10 + ci_a[at + i] - '0'; if (k > dn - at - 60) break; if (!memcmp(ci_a + at, "data.tar.xz", 11)) { ts = at + 60; n = k; break; } at += 60 + k + (k & 1); }
        u32 tl = ts ? unxz(ci_a + ts, n, work, ci_bmax - 0x6000000, z) : 0; if (!tl) return fail("The archive is damaged.");
        for (const char *w = names; *w != '\n'; ) {
            u32 fz = 0; w = word(w, nm, sizeof(nm)); const u8 *f = ci_tar(work, tl, nm, &fz); LIB_PATH(p, nm);
            if (!f || !fz) { kprintf("\n%s", nm); return fail("There is no such file in the package."); }
            if (!ci_save(p, f, fz)) return 0;
        }
        kprintf(" - ok\n");
    }
    return 1;
}
static const char ci_fonts[] = "<?xml version=\"1.0\"?>\n<!DOCTYPE fontconfig SYSTEM \"fonts.dtd\">\n<fontconfig>\n<dir>/usr/share/fonts</dir>\n<cachedir>/tmp/fc</cachedir>\n"
    "<alias><family>sans-serif</family><prefer><family>Liberation Sans</family></prefer></alias>\n<alias><family>serif</family><prefer><family>Liberation Serif</family></prefer></alias>\n"
    "<alias><family>monospace</family><prefer><family>Liberation Mono</family></prefer></alias>\n</fontconfig>\n";

#include "lxsnd.inc"                              /* ci_snd: наша libasound (ext2/lxsnd) — звук в карту Runix */

/* 1 — установлен */
int chrome_install(int which)
{
    static const char *const dirs[] = { "", "/lib", "/locales", "/root", "/root/etc", "/root/etc/fonts", "/root/usr", "/root/usr/share", "/root/usr/share/fonts", "/root/usr/lib", "/root/usr/lib/locale", "/root/usr/lib/locale/C.utf8", 0 };
    char p[FS_PATH_MAX]; u32 z, mb = (1024 + BOOT_MEM_KB) / 1024;
    B = &ci_brs[which == 1];
    if (which == 1 ? brave_path(p) : chrome_path(p)) { kprintf("%s: %s\n", B->title, p); return 1; }
    if (!tls_check) return fail("The certificate check is off (tlscheck on turns it on). The browser is downloaded only with it.");
    if (lx_busy() || prog_big_busy() || web_mem_lent_get()) return fail("Memory is busy (big program or 720p video).");
    ci_dir[0] = 0;
    static const char *const disks[] = { "/data", "/usb", 0 };
    for (int i = 0; disks[i] && !ci_dir[0]; i++) { ksprintf(p, "%s/%s", disks[i], B->name); if (fs_stat(p, &z) == 2 && fs_append(disks[i], 0, 32 << 20, 2)) ksprintf(ci_dir, "%s", p); }   /* начатое — продолжить там же */
    for (int i = 0; disks[i] && !ci_dir[0]; i++) if (fs_stat(disks[i], &z) == 2 && fs_append(disks[i], 0, CI_NEED, 2)) ksprintf(ci_dir, "%s/%s", disks[i], B->name);
    if (!ci_dir[0]) return fail("A disk with 450 MB of free space is needed: a USB flash drive (/usb) or the Data partition (/data).");
    if (mb > 3000) mb = 3000;
    lx_big = 1; lx_owner = task_current(); web_mem_lend(1);
    ci_a = (u8 *)CI_MEM; ci_b = ci_a + (144u << 20); ci_bmax = 330u << 20;       /* архив 141 МБ, сама программа — до 324 МБ, 1 МБ — черновики */
    ci_kb = 0; ci_t0 = timer_ticks(); int ok = 0; ci_sum = 0; ci_pct(0);
    if (CI_MEM + (476ul << 20) > (u64)mb << 20) { fail("Not enough memory."); goto out; }
    kprintf("%s %s -> %s\n", B->title, B->ver, ci_dir); kprintf(Tt("From: %s (the browser) and Debian (libraries). About 200 MB to download, 430 MB on the disk."), B->host); kprintf("\n");
    for (int i = 0; dirs[i]; i++) { ksprintf(p, "%s%s", ci_dir, dirs[i]); if (fs_stat(p, &z) != 2 && !fs_mkdir(p)) { kprintf("\n%s", p); fail(fs_error()); goto out; } }
    ksprintf(p, "%s/root/etc/fonts/fonts.conf", ci_dir);
    char pa[FS_PATH_MAX]; ksprintf(pa, "%s/lib/libasound.so.2", ci_dir);
    if (!ci_save(p, (const u8 *)ci_fonts, sizeof(ci_fonts) - 1) || !ci_save(pa, ci_snd, sizeof(ci_snd)) || !ci_debian() || !ci_chrome()) goto out;
    ok = 1; fs_setting_set(SET_CHROME, 3);                      /* больше не предлагать; интернет ему разрешён */
    { u32 s = (timer_ticks() - ci_t0) / TIMER_HZ; char m[90]; ksprintf(m, "ruinst: %s installed: %u MB in %u s", B->name, ci_kb >> 10, s); klog(m); }
    shell_set_color(LIGHTGREEN); kprintf(Tt("%s is ready: type %s, or Runix menu - Programs - %s."), B->title, B->name, B->title); kprintf("\n"); shell_set_color(0);
out:
    ci_sum = 0; ci_pct(-1);
    web_mem_lend(0); lx_owner = -1; lx_big = 0;
    return ok;
}
#else
int chrome_install(int which) { (void)which; return 0; }
#endif
