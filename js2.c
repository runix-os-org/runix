/* ============================================================
   js2.c — (3.6) загрузчик второго модуля /sys/ext2.bin: настоящий
   JavaScript для браузера. Модуль читается с диска только когда
   открыта страница со <script> и памяти не меньше 160 МБ.
   ============================================================ */
#include "runix.h"

/* (3.6) /sys/ext2.bin — JavaScript: грузим при первой странице со скриптами */
int js2_live;
static int (*E2)(int, int, char *, const char *);
static int e2_tried;
static int ext2_load(void)
{
    if (E2) return 1;
    if (e2_tried && (e2_tried == 1 || (int)(timer_ticks() - e2_tried) < 3000)) return 0;   /* не скачалось — снова через 30 с */
    e2_tried = 1;
    if (retro_mode()) { klog("ext2: Runix Retro - the big module is off"); return 0; }   /* (3.6) лёгкий образ */
    if (1024 + BOOT_MEM_KB < 160 * 1024) { klog("js: needs 160 MB of memory - scripts are off"); return 0; }
    u8 *base = (u8 *)EXT2_BASE, *tmp = (u8 *)(EXT2_BASE + EXT2_MAX);   /* 132 МБ: пока свободно (потом — память JavaScript) */
    int n = fs_read_file("/sys/ext2.bin", tmp, EXT2_MAX);
    if (n < 12 || memcmp(tmp, "RXZ1", 4)) {        /* на дискете и Live CD ему нет места: скачать проверенный */
        u8 *d;
        klog("js: downloading the JavaScript module ext2.bin ...");
        n = update_get("ext2.bin", &d);
        if (n < 12 || n > EXT2_MAX || memcmp(d, "RXZ1", 4)) { klog("js: no /sys/ext2.bin and can not download it - scripts are off"); e2_tried = timer_ticks() + 1; return 0; }
        memcpy(tmp, d, n);
        if (!fs_write_file("/sys/ext2.bin", tmp, n)) klog("js: no room on the disk for /sys/ext2.bin - it stays in memory");
    }
    u32 raw = tmp[4] | tmp[5] << 8 | tmp[6] << 16 | (u32)tmp[7] << 24;
    if (raw > EXT2_MAX || inflate(tmp + 10, n - 10, base, EXT2_MAX) != (int)raw) { klog("js: /sys/ext2.bin is broken"); return 0; }
    const struct ext_header *h = (const struct ext_header *)base;
    if (h->magic != EXT2_MAGIC || h->build_id != BUILD_ID) { klog("js: /sys/ext2.bin is from another build"); return 0; }
    if (h->bss_start < EXT2_BASE || h->bss_end > EXT2_BASE + EXT2_MAX) { klog("js: /sys/ext2.bin is too big"); return 0; }
    memset((void *)h->bss_start, 0, h->bss_end - h->bss_start);
    E2 = (int (*)(int, int, char *, const char *))(void *)h->api;
    E2(0, (int)((1024 + BOOT_MEM_KB) / 1024), 0, 0);     /* сколько памяти: куча JavaScript по размеру */
    return 1;
}
int js2(int op, int n, char *buf, const char *s)
{
    if (op == 1) {
        int sc = 0;
        for (int i = 0; i + 7 < n && !sc; i++) if (buf[i] == '<' && (buf[i + 1] | 32) == 's' && (buf[i + 2] | 32) == 'c' && (buf[i + 6] | 32) == 't') sc = 1;
        js2_live = 0;
        if (!sc) { if (E2) E2(1, n, buf, s); return n; }
        if (!ext2_load()) return n;
        n = E2(1, n, buf, s);
        js2_live = E2(6, 0, 0, 0);
        return n;
    }
    return js2_live && E2 ? E2(op, n, buf, s) : 0;
}

/* (4.1) консоль разработчика на странице без скриптов: всё равно поднять JavaScript для неё */
int js2_force(char *buf, int n, const char *url)
{
    if (!ext2_load()) return -1;
    n = E2(9, n, buf, url);
    js2_live = E2(6, 0, 0, 0);
    return n;
}
int js2_preload(void) { return ext2_load(); }      /* (4.0) до загрузки большой страницы: модуль качается через тот же буфер DL_BIG */
int x2q(int op, int n, char *buf, const char *s) { return E2 ? E2(op, n, buf, s) : -1; }
/* (3.6) всё остальное, что живёт в модуле ext2 (фильтры картинок, голос, приложения) */
int x2(int op, int n, char *buf, const char *s)
{
    if (!ext2_load()) { notify("This needs the Runix 3.6 module /sys/ext2.bin (160 MB of memory)"); return -1; }
    return E2(op, n, buf, s);
}

/* (4.3) JavaScript на сервере (страницы .rjs): выполнить <script> и отдать HTML.
   target — «/путь?запрос HTTP/1.1...» из запроса: скрипт видит его в location.
   Один на всех (движок один): остальные ждут. Буфер — большая память (нужно 160 МБ). */
int rjs_render(const char *path, const char *target, char **out)
{
    static int busy;
    if (task_limit() <= 16) return -1;
    while (busy) sleep_ms(10);
    busy = 1;
    char *b = (char *)(HI_TASK_MEM + 0x340000), url[300];
    memcpy(url, "http://localhost", 16); int k = 16, i = 0;
    while (target[i] && target[i] != ' ' && target[i] != '\r' && i < 250) { url[k + i] = target[i]; i++; }
    url[k + i] = 0;
    int n = fs_read_file(path, b, FILE_MAX - 1), m = -1;
    if (n >= 0) { b[n] = 0; m = js2_force(b, n, url); js2_live = 0; }   /* браузеру эта «страница» не своя */
    busy = 0;
    *out = b;
    return m;
}
