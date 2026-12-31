/* ============================================================
   lxdaily.inc — Chrome на каждый день (часть lxbig.c): звук, память о
   входах на сайты, скачивание и отправка файлов.
   ============================================================ */

/* ---------- звук ----------
   Наша libasound (ext2/lxsnd) пишет готовый звук в /dev/runix-snd: 48000 Гц,
   стерео, 16 бит, и читает оттуда, сколько кадров ещё не сыграно. */
static volatile u32 snd_heard;                    /* когда был слышен настоящий звук, а не тишина */
static volatile u32 snd_last; static volatile int snd_run, snd_in; static U64 snd_end;
static u32 snd_queued(void)
{
    if (sound_hda()) return snd_run ? 16384 - 64 - hda_stream_space() : 0;
    U64 n = mono_ns(); return snd_end > n ? (u32)((snd_end - n) / 1000 * 48 / 1000) : 0;      /* карты нет — просто идёт время */
}
static long snd_write(const u8 *b, U64 len)
{
    for (U64 i = 0; i + 3 < len; i += 4) if (*(const u32 *)(b + i)) { snd_heard = timer_ticks() | 1; break; }
    U64 fr = len / 4; static short t[1024];      /* пишет один поток; стек задачи мал */
    snd_in = 1;
    if (sound_hda() && !snd_run) { hda_stop(); hda_stream_start(); snd_run = 1; klog("linux: sound is on"); }
    for (U64 d = 0; d < fr && !dying; ) {
        int k = fr - d > 512 ? 512 : (int)(fr - d);
        if (!snd_run) { U64 n = mono_ns(); if (snd_end < n) snd_end = n; snd_end += fr * 1000000 / 48; break; }
        snd_last = timer_ticks();
        if (16384 - 64 - hda_stream_space() > 14000) { sleep_ms(5); continue; }
        memcpy(t, b + d * 4, k * 4);
        hda_stream_write(t, k); d += k;
    }
    if (snd_run) hda_stream_quiet();             /* не успеют дописать — тишина, а не повтор старого */
    snd_last = timer_ticks(); snd_in = 0;
    return len;
}
static void snd_idle(int now) { if (snd_run && !snd_in && (now || timer_ticks() - snd_last > TIMER_HZ)) { snd_run = 0; hda_stop(); } }

/* ---------- профиль: входы на сайты, история, настройки ----------
   Пока Chrome работает, его папка — в памяти (/tmp/c). Закрылся — складываем её
   в один файл рядом с Chrome (у каждого пользователя Runix свой), запустился — раскладываем.
   Сначала пишем .new, потом меняем местами: свет погас посреди записи — цел прежний. */
#define PF_MAGIC 0x31505852u                     /* RXP1 */
struct pfh { u32 magic, size; u16 plen, kind; u32 sum; };
static int prof_ok; static u8 *prof_b, *prof_b2; /* 64 КБ: профиль; скачанное */
static void prof_name(char *o, int nw) { ksprintf_n(o, FS_PATH_MAX, "%s/profile-%s.%s", exedir, user_name(), nw ? "new" : "bin"); }
static int prof_skip(const char *p, U64 size)    /* то, что Chrome соберёт заново */
{
    static const char *const no[] = { "Cache", "BrowserMetrics", "Crash", "Singleton", "Service Worker", "Safe Browsing", "optimization_guide", "component", "Dawn", "WidevineCdm", "OnDevice", "screen_ai", "hyphen", "Wasm", ".pma", ".tmp", 0 };
    for (int i = 0; no[i]; i++) if (has(p, no[i])) return 1;
    return size > (16u << 20);
}
static u32 sum32(const u8 *b, u32 n, u32 s) { while (n--) s = (s ^ *b++) * 16777619u; return s; }
/* (4.6) У пользователя с паролем файл зашифрован: "RXPV", 16 случайных байт, 12 нулей | AES-256-CTR | печать HMAC-SHA256.
   Ключ (homelock.c: vault_key) открывает пароль при входе. Без пароля файл обычный: защищать его нечем. */
#define PV_MAGIC 0x56505852u
static struct aes256 pv_k; static struct sha256 pv_in, pv_ou; static u8 pv_iv[16]; static int pv_on, pv_alien;   /* pv_alien — чужой или старый ключ: файл не затирать */
static int pv_keys(void)
{
    u8 k[64], x[64]; if (!vault_key(k)) return 0;
    aes256_init(&pv_k, k);
    for (int i = 0; i < 64; i++) x[i] = (i < 32 ? k[32 + i] : 0) ^ 0x36;
    sha256_init(&pv_in); sha256_update(&pv_in, x, 64);
    for (int i = 0; i < 64; i++) x[i] ^= 0x36 ^ 0x5C;
    sha256_init(&pv_ou); sha256_update(&pv_ou, x, 64);
    wipe(k, 64); wipe(x, 64); return 1;
}
static void pv_ctr(u32 at, u8 *b, u32 n)
{
    u8 c[16], s[16];
    for (u32 i = 0; i < n; i++) {
        u32 q = at + i;
        if (!i || !(q & 15)) { memcpy(c, pv_iv, 16); u32 v = q >> 4; for (int k = 15, y = 0; k >= 0; k--) { y += c[k] + (k > 11 ? v >> (15 - k) * 8 & 255 : 0); c[k] = y; y >>= 8; } aes256_encrypt(&pv_k, c, s); }
        b[i] ^= s[q & 15];
    }
}
static void pv_seal(struct sha256 *in, u8 out[32]) { struct sha256 o = pv_ou; sha256_final(in, out); sha256_update(&o, out, 32); sha256_final(&o, out); }
static int pf_read(const char *p, u32 at, void *b, u32 n) { int k = fs_read_at(p, at + (pv_on ? 32 : 0), b, n); if (pv_on && k > 0) pv_ctr(at, b, k); return k; }
static int prof_check(const char *path)          /* цел ли файл: печать (если зашифрован), суммы и конец */
{
    u32 z, at = 0; struct pfh h; u32 hd[8]; u8 t[32], w[32];
    pv_on = 0;
    if (fs_stat(path, &z) != 1) return 0;
    if (z > 64 && fs_read_at(path, 0, hd, 32) == 32 && hd[0] == PV_MAGIC) {
        pv_alien = 1; if (!pv_keys()) return 0;
        struct sha256 in = pv_in; int d = 0;
        for (u32 q = 0; q < z - 32; ) { u32 k = z - 32 - q > 65536 ? 65536 : z - 32 - q; if (fs_read_at(path, q, prof_b, k) != (int)k) return 0; sha256_update(&in, prof_b, k); q += k; }
        pv_seal(&in, t); if (fs_read_at(path, z - 32, w, 32) != 32) return 0;
        for (int i = 0; i < 32; i++) d |= t[i] ^ w[i];
        if (d) return 0;
        pv_alien = 0; memcpy(pv_iv, hd + 1, 16); pv_on = 1; z -= 64;
    }
    while (at + sizeof(h) <= z) {
        if (pf_read(path, at, &h, sizeof(h)) != sizeof(h) || h.magic != PF_MAGIC) return 0;
        at += sizeof(h);
        if (h.kind == 0xFFFF) return 1;
        if (h.plen >= FS_PATH_MAX || h.size > z || at + h.plen + h.size > z) return 0;
        u32 s = 2166136261u;
        for (u32 d = 0, n = h.plen + h.size; d < n; ) { u32 k = n - d > 65536 ? 65536 : n - d; if (pf_read(path, at + d, prof_b, k) != (int)k) return 0; s = sum32(prof_b, k, s); d += k; }
        if (s != h.sum) return 0;
        at += h.plen + h.size;
    }
    return 0;
}
static __attribute__((noinline)) void prof_load(void)
{
    char p[FS_PATH_MAX], nm[FS_PATH_MAX]; struct pfh h; u32 at = 0; int n = 0;
    prof_ok = pv_on = pv_alien = 0; prof_b = pool_big(65536); prof_b2 = pool_big(65536); if (!prof_b || !prof_b2) return;
    prof_ok = 1;
    prof_name(p, 0);
    if (!prof_check(p)) {
        prof_name(p, 1);
        if (!prof_check(p)) { if (pv_alien) klog("linux: the browser profile is damaged or has another key - not opened"); return; }
    }
    while (pf_read(p, at, &h, sizeof(h)) == sizeof(h) && h.kind != 0xFFFF) {
        at += sizeof(h);
        if (pf_read(p, at, nm, h.plen) != h.plen) break;
        nm[h.plen] = 0; at += h.plen;
        int f = under(nm, "/tmp/c") ? file_new(h.kind == 3 ? 3 : 2, nm, 0) : 0;
        for (u32 d = 0; d < h.size; ) { u32 k = h.size - d > 65536 ? 65536 : h.size - d; if (pf_read(p, at + d, prof_b, k) != (int)k) break; if (f) file_io(f, d, prof_b, k, 1); d += k; }
        at += h.size; n++;
    }
    char m[80]; ksprintf(m, "linux: browser profile: %d files, %u KB%s", n, at >> 10, pv_on ? ", AES-256" : ""); klog(m);
}
static u32 pb_n, pb_at; static struct sha256 pb_in; static int pb_first, pb_bad; static char pb_path[FS_PATH_MAX];
static void pb_flush(void) { if (pv_on && pb_n) { pv_ctr(pb_at, prof_b, pb_n); sha256_update(&pb_in, prof_b, pb_n); pb_at += pb_n; } if ((pb_n || pb_first) && !pb_bad && !fs_append(pb_path, prof_b, (int)pb_n, pb_first)) pb_bad = 1; pb_first = 0; pb_n = 0; }
static void pb_put(const void *d, u32 n) { const u8 *b = d; while (n) { u32 k = 65536 - pb_n; if (k > n) k = n; memcpy(prof_b + pb_n, b, k); pb_n += k; b += k; n -= k; if (pb_n == 65536) pb_flush(); } }
static __attribute__((noinline)) void prof_save(void)                      /* все потоки программы уже остановлены */
{
    char b[FS_PATH_MAX]; u8 *q = prof_b2; u32 all = 0;
    if (!prof_ok) return;
    prof_ok = 0;
    prof_name(pb_path, 1); pb_n = pb_at = 0; pb_first = 1; pb_bad = 0;
    if ((pv_on = pv_keys())) {
        u32 hd[8] = { PV_MAGIC }; random_bytes(pv_iv, 16); memcpy(hd + 1, pv_iv, 16);
        pb_in = pv_in; sha256_update(&pb_in, hd, 32);
        if (!fs_append(pb_path, hd, 32, 1)) pb_bad = 1;
        pb_first = 0;
    }
    for (int i = 1; i < NFILE && !pb_bad; i++) {
        struct lf *f = &files[i];
        if ((f->kind != 2 && f->kind != 3) || f->dirty == 2 || !under(f->path, "/tmp/c") || prof_skip(f->path, f->size)) continue;
        struct pfh h = { PF_MAGIC, f->kind == 3 ? 0 : (u32)f->size, (u16)strlen(f->path), (u16)f->kind, 0 };
        h.sum = sum32((u8 *)f->path, h.plen, 2166136261u);
        for (u32 d = 0; d < h.size; ) { u32 k = h.size - d > 65536 ? 65536 : h.size - d; if (file_io(i, d, q, k, 0) != (long)k) { pb_bad = 1; break; } h.sum = sum32(q, k, h.sum); d += k; }
        pb_put(&h, sizeof(h)); pb_put(f->path, h.plen);
        for (u32 d = 0; d < h.size && !pb_bad; ) { u32 k = h.size - d > 65536 ? 65536 : h.size - d; if (file_io(i, d, q, k, 0) != (long)k) { pb_bad = 1; break; } pb_put(q, k); d += k; }
        all += h.size;
    }
    struct pfh e = { PF_MAGIC, 0, 0, 0xFFFF, 0 }; pb_put(&e, sizeof(e)); pb_flush();
    if (pv_on) { u8 t[32]; pv_seal(&pb_in, t); if (!fs_append(pb_path, t, 32, 0)) pb_bad = 1; }
    int alien = pv_alien, sealed = pv_on;
    if (!pb_bad && prof_check(pb_path)) {
        u32 z; prof_name(b, 0);
        if (alien && fs_stat(b, &z) == 1) { char o[FS_PATH_MAX]; ksprintf_n(o, sizeof(o), "%s/profile-%s.old", exedir, user_name()); if (fs_stat(o, &z)) fs_remove(o); fs_rename(b, o); klog("linux: the old browser profile has another key - kept as .old"); }
        if (fs_stat(b, &z)) fs_remove(b); if (!fs_rename(pb_path, b)) pb_bad = 1; }
    else pb_bad = 1;
    char m[100]; ksprintf(m, pb_bad ? "linux: browser profile is NOT saved: %s" : sealed ? "linux: browser profile saved, AES-256, %u KB" : "linux: browser profile saved, %u KB", pb_bad ? (U64)fs_error() : (U64)(all >> 10)); klog(m);
    wipe(&pv_k, sizeof pv_k); wipe(&pv_in, sizeof pv_in); wipe(&pv_ou, sizeof pv_ou); pv_on = pv_alien = 0;
    if (pb_bad) notify("The browser could not save its data (sign-ins, history)");
}

/* ---------- скачанное: из памяти — в папку Downloads на диске, где стоит Chrome ---------- */
static struct { char guid[40], name[100]; } dl_[6]; static int dl_n;
static void dl_dir(char *o) { ksprintf(o, "%s", !strncmp(exedir, "/data", 5) ? "/data/Downloads" : !strncmp(exedir, "/usb", 4) ? "/usb/Downloads" : "/Downloads"); }
static void dl_begin(const char *m)
{
    char u8n[200], s[150]; const char *g = jfind(m, "\"guid\":\""), *n = jfind(m, "\"suggestedFilename\":\""); if (!g || !n) return;
    int i = dl_n++ % 6; jstr(g, dl_[i].guid, 40); jstr(n, u8n, sizeof(u8n)); utf8_to_codes(u8n, dl_[i].name, sizeof(dl_[i].name));
    for (char *p = dl_[i].name; *p; p++) if ((u8)*p < 32 || *p == '/' || *p == '\\' || *p == ':' || *p == '*' || *p == '?' || *p == '"' || *p == '<' || *p == '>' || *p == '|') *p = '_';
    int l = strlen(dl_[i].name);                 /* имя — до 40 букв, конец (.pdf) сохраняем */
    if (l > 40) { char *e = dl_[i].name + l; int k = 0; while (k < 8 && *--e != '.') k++; if (*e != '.') e = dl_[i].name + l; int el = strlen(e); memmove(dl_[i].name + 40 - el, e, el + 1); }
    if (!dl_[i].name[0] || dl_[i].name[0] == '.') dl_[i].name[0] = '_', dl_[i].name[1] = dl_[i].name[1] ? dl_[i].name[1] : 0;
    ksprintf(s, "%s %s", T("Downloading:"), dl_[i].name); notify(s);
}
static void dl_done(const char *m)
{
    char g[40], src[64], dir[24]; static char dst[FS_PATH_MAX], s[180]; const char *p = jfind(m, "\"guid\":\""); u32 z; int i;
    if (!p) return;
    jstr(p, g, sizeof(g)); for (i = 0; i < 6 && strcmp(dl_[i].guid, g); i++) ;
    if (i == 6) return;
    if (jfind(m, "\"state\":\"canceled\"")) { ksprintf(s, "%s %s", T("Not downloaded:"), dl_[i].name); notify(s); dl_[i].guid[0] = 0; return; }
    if (!jfind(m, "\"state\":\"completed\"")) return;
    ksprintf(src, "/tmp/d/%s", g); int f = mfind(src); dl_dir(dir);
    if (fs_stat(dir, &z) != 2) fs_mkdir(dir);
    const char *dot = 0; for (const char *q = dl_[i].name; *q; q++) if (*q == '.' && q > dl_[i].name) dot = q;
    if (!dot) dot = dl_[i].name + strlen(dl_[i].name);
    ksprintf(dst, "%s/%s", dir, dl_[i].name);
    for (int k = 2; k < 100 && fs_stat(dst, &z); k++) { char b[100]; int bl = dot - dl_[i].name; memcpy(b, dl_[i].name, bl); b[bl] = 0; ksprintf(dst, "%s/%s-%d%s", dir, b, k, dot); }
    int ok = f && prof_b2;
    for (U64 at = 0; ok && (at < files[f].size || !at); ) { long n = file_io(f, at, prof_b2, 65536, 0); if (n < 0 || !fs_append(dst, prof_b2, (int)n, !at)) ok = 0; if (n <= 0) break; at += n; }
    if (ok && fs_stat(dst, &z) == 1 && z == files[f].size) ksprintf(s, "%s %s", T("Saved:"), dst);
    else { if (fs_stat(dst, &z)) fs_remove(dst); ksprintf(s, "%s %s", T("Not saved:"), f ? fs_error() : dl_[i].name); }
    notify(s); klog(s); if (f) files[f].path[0] = 0;
    dl_[i].guid[0] = 0;
}
