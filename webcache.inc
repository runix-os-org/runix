/* ============================================================
   webcache.inc — кэш браузера: страницы, стили, шрифты, картинки.

   Два места:
     - в памяти (96..124 МБ, если памяти 128 МБ и больше): кольцо,
       новое пишется по кругу поверх старого — "назад" мгновенно;
     - на диске /data/webcache (раздел Data жёсткого диска): переживает
       перезагрузку. Имя файла — "отпечаток" адреса (8 шестнадцатеричных
       цифр), внутри — сначала сам адрес (проверить, что это он), потом данные.
   Стили, шрифты и картинки берём из кэша всегда; саму страницу — только
   при "назад"/"вперёд"/смене вкладки (wc_mode = 1). R — обновить: кэш
   не читаем (wc_mode = 2), только пишем свежее.
   ============================================================ */

#define WC_RAM       ((u8 *)0x6000000)
#define WC_RAM_SIZE  0x380000                 /* 3.5 МБ (96..99.5); 99.5..112 — большой экран (vga.c, фон стола и кадр), 112..124 — фоновые загрузки */
#define WC_N         512
#define WC_DIR       "/data/webcache"
static struct { u32 hash, off, len; } wct[WC_N];   /* записи в памяти (len 0 — пусто) */
static u32 wc_pos;
static int wc_next, wc_files = -1, wc_dir_ok;

static u32 wc_hash(const char *u)
{
    u32 h = 2166136261u;
    for (; *u; u++) { h ^= (u8)*u; h *= 16777619u; }
    return h;
}
static int wc_ram_ok(void) { return 1024 + BOOT_MEM_KB >= 128 * 1024; }
static void wc_name(u32 h, char *out) { ksprintf(out, WC_DIR "/%x.bin", h); }

/* запись: [длина адреса, 2 байта][адрес][флаг 1 байт][длина итогового адреса, 2][итоговый адрес][данные] */
static int wc_parse(const u8 *p, int n, const char *u, char *final, int *flag, int *hdr)
{
    if (n < 6) return 0;
    int ul = p[0] | p[1] << 8;
    if (ul + 5 > n || (int)strlen(u) != ul || memcmp(p + 2, u, ul)) return 0;
    int fl = p[2 + ul];
    int fln = p[3 + ul] | p[4 + ul] << 8;
    if (5 + ul + fln > n || fln > 199) return 0;
    if (final) { memcpy(final, p + 5 + ul, fln); final[fln] = 0; }
    if (flag) *flag = fl;
    *hdr = 5 + ul + fln;
    return 1;
}

/* найти адрес u в кэше: данные — в dst (не больше max); итоговый адрес (после перенаправлений) — в final */
static int wc_get(const char *u, u8 *dst, int max, char *final, int *flag)
{
    u32 h = wc_hash(u);
    int hdr;
    if (wc_ram_ok())
        for (int i = 0; i < WC_N; i++)
            if (wct[i].len && wct[i].hash == h && wc_parse(WC_RAM + wct[i].off, wct[i].len, u, final, flag, &hdr)) {
                int n = wct[i].len - hdr;
                if (n > max) n = max;
                memcpy(dst, WC_RAM + wct[i].off + hdr, n);
                return n;
            }
    char name[48];
    wc_name(h, name);
    u32 sz;
    if (fs_stat(name, &sz) != 1 || sz > (u32)max + 1000) return -1;
    int n = fs_read_file(name, dst, max);
    if (n <= 0 || !wc_parse(dst, n, u, final, flag, &hdr)) return -1;
    memmove(dst, dst + hdr, n - hdr);
    return n - hdr;
}

static void wc_disk_trim(void)                      /* файлов слишком много — очистить папку */
{
    static struct fs_item items[64];
    char p[64];
    for (int round = 0; round < 20; round++) {
        int n = fs_list(WC_DIR, items, 64);
        if (n <= 0) break;
        for (int i = 0; i < n; i++) { ksprintf(p, WC_DIR "/%s", items[i].name); fs_remove(p); }
    }
    wc_files = 0;
}

/* положить данные адреса u в кэш */
static void wc_put(const char *u, const char *final, int flag, const u8 *data, int n)
{
    if (!wc_ram_ok() || n <= 0) return;
    int ul = strlen(u), fln = strlen(final);
    if (ul > 760 || fln > 199) return;
    u32 total = 5 + ul + fln + n;
    if (total > 0x400000) return;                   /* больше 4 МБ — не кэшируем */
    if (wc_pos + total > WC_RAM_SIZE) { wc_pos = 0; for (int i = 0; i < WC_N; i++) wct[i].len = 0; }   /* по кругу: начать сначала */
    u32 h = wc_hash(u);
    u8 *p = WC_RAM + wc_pos;
    p[0] = ul; p[1] = ul >> 8;
    memcpy(p + 2, u, ul);
    p[2 + ul] = flag;
    p[3 + ul] = fln; p[4 + ul] = fln >> 8;
    memcpy(p + 5 + ul, final, fln);
    memcpy(p + 5 + ul + fln, data, n);
    int slot = -1;
    for (int i = 0; i < WC_N; i++) if (wct[i].len && wct[i].hash == h) slot = i;
    if (slot < 0) slot = wc_next++ % WC_N;
    wct[slot].hash = h; wct[slot].off = wc_pos; wct[slot].len = total;
    wc_pos += (total + 15) & ~15;
    /* и на диск, если есть раздел Data */
    u32 sz;
    if (!wc_dir_ok) {
        if (fs_stat("/data", &sz) != 2) return;
        if (fs_stat(WC_DIR, &sz) != 2) fs_mkdir(WC_DIR);
        wc_dir_ok = fs_stat(WC_DIR, &sz) == 2 ? 1 : 0;
        if (!wc_dir_ok) return;
    }
    if (wc_files < 0) {
        static struct fs_item items[8];
        wc_files = 0;
        int k = fs_list(WC_DIR, items, 8);
        if (k >= 8) wc_files = 300;                 /* много — точно посчитаем при очистке */
        else if (k > 0) wc_files = k;
    }
    if (wc_files >= 300) wc_disk_trim();
    char name[48];
    wc_name(h, name);
    if (fs_write_file(name, p, total)) wc_files++;
}
