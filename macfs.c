/* ============================================================
   macfs.c — общая папка с Mac: /mac в Runix = ~/RunixShare на Mac.
   (в модуле /sys/ext.bin)

   На Mac её раздаёт помощник ./repo.sh (tools/mac_helper.py) по
   адресу http://10.0.2.2:8000/share/... Мы говорим с ним по HTTP:
     GET    папка -> список строк "d имя" / "f имя размер"; файл -> байты
     PUT    записать файл        DELETE  удалить     MKCOL  создать папку
   Списки папок помним 3 секунды — окно Files рисуется часто, а
   спрашивать Mac каждый раз долго.
   Русские имена: на Mac — UTF-8, в Runix — наши коды букв.
   ============================================================ */
#include "runix.h"

int web_fetch_big(const char *u, u8 **data);

#define HOST_IP "10.0.2.2"
static const char *err = "";
static int avail = -1;
static u32 avail_time;

/* наши буквы -> адрес (UTF-8, %XX) */
static void enc(const char *path, char *out, int max)
{
    static const char hx[] = "0123456789ABCDEF";
    int n = 0;
    for (const u8 *p = (const u8 *)path; *p && n < max - 7; p++) {
        int idx = cyr_index(*p);
        if (idx >= 0) {
            int small = idx >= 33, i = idx % 33;
            int cp = i == 6 ? (small ? 0x451 : 0x401) : 0x410 + (i > 6 ? i - 1 : i) + (small ? 0x20 : 0);
            u8 b1 = 0xC0 | (cp >> 6), b2 = 0x80 | (cp & 0x3F);
            out[n++] = '%'; out[n++] = hx[b1 >> 4]; out[n++] = hx[b1 & 15];
            out[n++] = '%'; out[n++] = hx[b2 >> 4]; out[n++] = hx[b2 & 15];
        } else if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '/' || *p == '.' || *p == '-' || *p == '_') out[n++] = *p;
        else { out[n++] = '%'; out[n++] = hx[*p >> 4]; out[n++] = hx[*p & 15]; }
    }
    out[n] = 0;
}

/* UTF-8 -> наши буквы */
static void dec(const char *s, char *out, int max)
{
    int n = 0;
    for (const u8 *p = (const u8 *)s; *p && n < max - 1; p++) {
        if ((*p == 0xD0 || *p == 0xD1) && p[1]) { out[n++] = (char)cyr_from_utf8(p[0], p[1]); p++; }
        else if (*p >= 0x80) { while ((p[1] & 0xC0) == 0x80) p++; out[n++] = '_'; }
        else out[n++] = *p;
    }
    out[n] = 0;
}

int web_fetch(const char *u, u8 **data);
/* GET: длина ответа (данные в *d) или -1. small — в маленький буфер страницы,
   а не в память больших загрузок (там может собираться резервная копия) */
static int get_to(const char *path, u8 **d, int small)
{
    char e[400], u[460];
    enc(path, e, sizeof(e));
    ksprintf(u, "http://" HOST_IP ":8000/share/%s", e);
    return small ? web_fetch(u, d) : web_fetch_big(u, d);
}
static int get(const char *path, u8 **d) { return get_to(path, d, 0); }

/* PUT / DELETE / MKCOL — сами, по TCP (браузер умеет только GET). 1 — "200 OK" */
static int request_raw(const char *method, const char *where, const void *data, int len);
static int request(const char *method, const char *path, const void *data, int len)
{
    char e[400], w[420];
    enc(path, e, sizeof(e));
    ksprintf(w, "/share/%s", e);
    return request_raw(method, w, data, len);
}
static int request_raw(const char *method, const char *where, const void *data, int len)
{
    static char req[600];
    for (int i = 0; i < 300 && !tcp_trylock(); i++) sleep_ms(10);   /* соединение у системы одно */
    if (!net_up() && !net_init()) { tcp_unlock(); err = "no network"; return 0; }
    if (!tcp_connect(str_to_ip(HOST_IP), 8000)) { tcp_unlock(); err = "the Mac does not answer (run ./repo.sh on the Mac)"; return 0; }
    ksprintf(req, "%s %s HTTP/1.0\r\nHost: mac\r\nContent-Length: %d\r\nConnection: close\r\n\r\n", method, where, len);
    int ok = tcp_write(req, strlen(req)) > 0;
    if (ok && len) ok = tcp_write(data, len) > 0;
    u8 resp[64];
    int n = ok ? tcp_read(resp, sizeof(resp) - 1, 10000) : 0;
    tcp_finish();
    tcp_unlock();
    if (n < 12) { err = "no answer from the Mac"; return 0; }
    resp[n] = 0;
    if (resp[9] != '2') { err = "the Mac refused"; return 0; }
    return 1;
}

/* ---------- память списков ---------- */
#define CACHE 3                                 /* по 1.9 КБ: память модуля тесная */
struct mcache { char path[FS_PATH_MAX]; u32 t; int n; struct fs_item it[48]; };
/* Промежуточный буфер для чтения и записи. Нельзя давать VirtualBox адрес
   программы (её память 4..8 МБ или 0x40000000...): ответ приходит позже, а пока
   мы ждём, может работать другая задача со своей таблицей страниц — и данные
   лягут не туда (так Doom иногда получал 0 байт). Буфер ядра виден всем задачам.
   Пользуемся им только под замком sf_lock. */
#define BOUNCE ((u8 *)(KBUF + 0x3F0000))
#define BOUNCE_SIZE 0x4000
#define cache ((struct mcache *)(KBUF + 0x3EC000))     /* в свободном конце KBUF (модулю тесно); до 80 КБ */
static int cache_next;
static void forget(void) { for (int i = 0; i < CACHE; i++) cache[i].path[0] = 0; }

/* ============================================================
   Общая папка VirtualBox (служба VBoxSharedFolders, без помощника):
   в настройках машины — общая папка с именем "mac" (Mac: ~/RunixShare).
   Имена — UTF-8 (SET_UTF8), разделитель "/". Структуры службы:
     строка  SHFLSTRING: u16 размер буфера, u16 длина, буквы, ноль;
     открытие SHFLCREATEPARMS (108 байт): handle 0, результат 8,
             флажки 12, сведения о файле с 16 (размер 16, режим 64).
   Если такой папки нет — работаем через помощника (HTTP), как раньше.
   ============================================================ */
static int sf_client = -1, sf_root = -1;
static u8 sf_str[2][4 + FS_PATH_MAX * 3];               /* две строки-пути */
static u8 sf_cp[108] __attribute__((aligned(8)));
#define P32(v)  ((struct hgcm_parm){ 1, (u32)(v), 0 })
#define P64(lo, hi) ((struct hgcm_parm){ 2, (u32)(lo), (u32)(hi) })
#define PIN(p, n)  ((struct hgcm_parm){ 5, (u32)(n), (u32)(p) })
#define POUT(p, n) ((struct hgcm_parm){ 6, (u32)(n), (u32)(p) })
#define PIO(p, n)  ((struct hgcm_parm){ 4, (u32)(n), (u32)(p) })

static u8 *sf_string(int k, const char *path)           /* путь Runix (наши буквы) -> SHFLSTRING в UTF-8 */
{
    u8 *s = sf_str[k], *o = s + 4;
    int n = 0;
    if (path[0] != '/') o[n++] = '/';
    for (const u8 *p = (const u8 *)path; *p && n < FS_PATH_MAX * 3 - 4; p++) {
        int cp = *p < 128 ? *p : code_to_cp(*p);
        if (cp < 0x80) o[n++] = cp;
        else if (cp < 0x800) { o[n++] = 0xC0 | cp >> 6; o[n++] = 0x80 | (cp & 63); }
        else { o[n++] = 0xE0 | cp >> 12; o[n++] = 0x80 | (cp >> 6 & 63); o[n++] = 0x80 | (cp & 63); }
    }
    o[n] = 0;
    *(u16 *)s = n + 1; *(u16 *)(s + 2) = n;
    return s;
}
static int sf_ready(void)
{
    static u32 tried;
    if (sf_root >= 0) return 1;
    if (sf_client == 0) return 0;                       /* служб VirtualBox нет совсем */
    if (tried && timer_ticks() - tried < 10 * TIMER_HZ) return 0;   /* папки нет — спросим снова через 10 секунд */
    tried = timer_ticks() | 1;
    if (sf_client < 0) {
        sf_client = hgcm_connect("VBoxSharedFolders");
        if (!sf_client) return 0;
        hgcm_call(sf_client, 16, 0, 0);                 /* имена — в UTF-8 */
    }
    u8 *nm = sf_string(0, "mac");                       /* "/mac" -> "mac": имя папки без "/" */
    memmove(nm + 4, nm + 5, *(u16 *)(nm + 2));
    *(u16 *)(nm + 2) -= 1; *(u16 *)nm -= 1;
    struct hgcm_parm p[4] = { PIN(nm, 4 + *(u16 *)nm), P32(0), P32('/'), P32(1) };
    int r = hgcm_call(sf_client, 17, p, 4);             /* подключить папку "mac" (SHFL_FN_MAP_FOLDER) */
    if (r < 0) { char l[60]; ksprintf(l, "Shared folder \"mac\": none (rc %d)", r); klog(l); return 0; }
    sf_root = p[1].a;
    klog("Shared folder \"mac\" (VirtualBox): ready");
    return 1;
}
/* открыть (флажки — SHFL_CF_*); handle в *h или -1; результат службы в *res */
static int sf_open(const char *path, u32 flags, u32 *hlo, u32 *hhi, u32 *res)
{
    memset(sf_cp, 0, sizeof(sf_cp));
    *(u32 *)(sf_cp + 0) = *(u32 *)(sf_cp + 4) = 0xFFFFFFFFu;   /* SHFL_HANDLE_NIL */
    *(u32 *)(sf_cp + 12) = flags;
    u8 *s = sf_string(0, path);
    struct hgcm_parm p[3] = { P32(sf_root), PIN(s, 4 + *(u16 *)s), PIO(sf_cp, sizeof(sf_cp)) };
    int r = hgcm_call(sf_client, 3, p, 3);
    *hlo = *(u32 *)sf_cp; *hhi = *(u32 *)(sf_cp + 4);
    *res = *(u32 *)(sf_cp + 8);
    return r;
}
static void sf_close(u32 lo, u32 hi) { struct hgcm_parm p[2] = { P32(sf_root), P64(lo, hi) }; hgcm_call(sf_client, 4, p, 2); }
static int sf_list(const char *path, struct fs_item *it, int max)
{
    u32 lo, hi, res;
    if (sf_open(path[0] ? path : "/", 0x4 | 0x100 | 0x1000, &lo, &hi, &res) < 0 || (lo == 0xFFFFFFFFu && hi == 0xFFFFFFFFu)) { err = "not found on the Mac"; return -1; }
    u8 buf[2048];                                   /* в стеке задачи (память модуля тесная) */
    int n = 0;
    u32 resume = 0;
    for (;;) {
        struct hgcm_parm p[8] = { P32(sf_root), P64(lo, hi), P32(0), P32(sizeof(buf)), PIN(0, 0), POUT(buf, sizeof(buf)), P32(resume), P32(0) };
        p[4].type = 5; p[4].a = 0; p[4].b = 0;
        int r = hgcm_call(sf_client, 8, p, 8);
        int cnt = p[7].a;
        u32 used = p[3].a, off = 0;
        for (int k = 0; k < cnt && off + 126 <= used && n < max; k++) {
            u8 *e = buf + off;
            u16 nsize = *(u16 *)(e + 122), nlen = *(u16 *)(e + 124);
            char nm[64];
            memcpy(nm, e + 126, nlen < 63 ? nlen : 63); nm[nlen < 63 ? nlen : 63] = 0;
            off += 126 + nsize;
            if (!strcmp(nm, ".") || !strcmp(nm, "..") || nm[0] == '.') continue;   /* и скрытые файлы Mac (.DS_Store) */
            memset(&it[n], 0, sizeof(it[n]));
            utf8_to_codes(nm, it[n].name, sizeof(it[n].name));
            it[n].is_dir = (*(u32 *)(e + 48) & 0xF000) == 0x4000;
            it[n].size = *(u32 *)e;
            it[n].owner = OWNER_PUBLIC;
            n++;
        }
        resume = p[6].a;
        if (r < 0 || cnt == 0 || n >= max) break;
    }
    sf_close(lo, hi);
    return n;
}
static int sf_read(const char *path, void *buf, int max)
{
    u32 lo, hi, res;
    if (sf_open(path, 0x100 | 0x1000, &lo, &hi, &res) < 0 || lo == 0xFFFFFFFFu) { err = "not found on the Mac"; return -1; }
    int got = 0;
    while (got < max) {
        int want = max - got > BOUNCE_SIZE ? BOUNCE_SIZE : max - got;
        struct hgcm_parm p[5] = { P32(sf_root), P64(lo, hi), P64(got, 0), P32(want), POUT(BOUNCE, want) };
        if (hgcm_call(sf_client, 5, p, 5) < 0 || p[3].a == 0) break;
        if ((int)p[3].a > want) p[3].a = want;
        memcpy((u8 *)buf + got, BOUNCE, p[3].a);
        got += p[3].a;
    }
    if (got == max) {                                   /* может, файл больше буфера? */
        u8 one;
        struct hgcm_parm p[5] = { P32(sf_root), P64(lo, hi), P64(got, 0), P32(1), POUT(&one, 1) };
        if (hgcm_call(sf_client, 5, p, 5) >= 0 && p[3].a) { sf_close(lo, hi); err = "file is too big"; return -1; }
    }
    sf_close(lo, hi);
    return got;
}
static int sf_write(const char *path, const void *buf, int len)
{
    u32 lo, hi, res;
    if (sf_open(path, 0x20 | 0x2000, &lo, &hi, &res) < 0 || lo == 0xFFFFFFFFu) { err = "can not write on the Mac"; return 0; }   /* создать или заменить */
    int put = 0;
    while (put < len) {
        int n = len - put > BOUNCE_SIZE ? BOUNCE_SIZE : len - put;
        memcpy(BOUNCE, (const u8 *)buf + put, n);
        struct hgcm_parm p[5] = { P32(sf_root), P64(lo, hi), P64(put, 0), P32(n), PIN(BOUNCE, n) };
        if (hgcm_call(sf_client, 6, p, 5) < 0 || p[3].a == 0) break;
        put += p[3].a;
    }
    sf_close(lo, hi);
    return put == len;
}
static int sf_mkdir(const char *path)
{
    u32 lo, hi, res;
    if (sf_open(path, 0x4 | 0x10 | 0x1000, &lo, &hi, &res) < 0) { err = "can not create the folder"; return 0; }
    if (lo != 0xFFFFFFFFu) sf_close(lo, hi);
    return res == 4;                                    /* SHFL_FILE_CREATED */
}
static int sf_remove(const char *path)
{
    u8 *s = sf_string(0, path);
    struct hgcm_parm p[3] = { P32(sf_root), PIN(s, 4 + *(u16 *)s), P32(1) };
    if (hgcm_call(sf_client, 11, p, 3) >= 0) return 1;  /* файл */
    p[2].a = 2;
    return hgcm_call(sf_client, 11, p, 3) >= 0;         /* пустая папка */
}

/* кусок файла: чтение и запись с нужного места (большие видео в общей папке) */
static volatile int sf_lock;
static void sf_take(void) { for (;;) { irq_off(); if (!sf_lock) { sf_lock = 1; irq_on(); return; } irq_on(); sleep_ms(2); } }
int macfs_size(const char *path)                    /* размер файла в общей папке (имя любой длины) или -1 */
{
    if (!sf_ready()) return -1;
    sf_take();
    u32 lo, hi, res;
    int r = sf_open(path, 0x100 | 0x1000, &lo, &hi, &res);
    if (r < 0 || lo == 0xFFFFFFFFu) { sf_lock = 0; return -1; }
    u32 sz = *(u32 *)(sf_cp + 16);                   /* SHFLFSOBJINFO.cbObject */
    sf_close(lo, hi);
    sf_lock = 0;
    return (int)sz;
}
int macfs_read_at(const char *path, u32 off, void *buf, int len)
{
    if (!sf_ready()) return -1;
    sf_take();
    u32 lo = 0xFFFFFFFFu, hi = 0, res = 0;
    int ok = 0;
    for (int tries = 0; tries < 3 && !ok; tries++) {
        ok = sf_open(path, 0x100 | 0x1000, &lo, &hi, &res) >= 0 && lo != 0xFFFFFFFFu;
        if (!ok && (res == 1 || res == 2)) break;     /* нет такой папки (1) или файла (2) — повторять незачем */
        if (!ok) { char l[64]; ksprintf(l, "macfs: open failed (res %u), retry", res); klog(l); sleep_ms(20); }
    }
    if (!ok) { sf_lock = 0; err = "not found on the Mac"; return -1; }
    int got = 0;
    while (got < len) {
        int want = len - got > BOUNCE_SIZE ? BOUNCE_SIZE : len - got;
        int r = -1, tries;
        struct hgcm_parm p[5];
        for (tries = 0; tries < 3; tries++) {           /* сбой — ещё раз (редко бывает при нагрузке на Mac) */
            struct hgcm_parm q[5] = { P32(sf_root), P64(lo, hi), P64(off + got, 0), P32(want), POUT(BOUNCE, want) };
            memcpy(p, q, sizeof(p));
            r = hgcm_call(sf_client, 5, p, 5);
            if (r >= 0) break;
            { char l[64]; ksprintf(l, "macfs: read failed (rc %d) at %u, retry", r, off + got); klog(l); }
            sleep_ms(20);
        }
        if (r < 0 || p[3].a == 0) break;
        if ((int)p[3].a > want) p[3].a = want;
        memcpy((u8 *)buf + got, BOUNCE, p[3].a);
        got += p[3].a;
    }
    sf_close(lo, hi);
    sf_lock = 0;
    return got;
}
int macfs_write_at(const char *path, u32 off, const void *buf, int len, int create)   /* create: новый файл (старый — заменить) */
{
    if (!sf_ready()) return 0;
    sf_take();
    forget();
    u32 lo, hi, res;
    if (sf_open(path, create ? 0x20 | 0x2000 : 0x100 | 0x2000, &lo, &hi, &res) < 0 || lo == 0xFFFFFFFFu) { sf_lock = 0; err = "can not write on the Mac"; return 0; }
    int put = 0;
    while (put < len) {
        int n = len - put > BOUNCE_SIZE ? BOUNCE_SIZE : len - put;
        memcpy(BOUNCE, (const u8 *)buf + put, n);
        int r = -1;
        struct hgcm_parm p[5];
        for (int tries = 0; tries < 3; tries++) {
            struct hgcm_parm q[5] = { P32(sf_root), P64(lo, hi), P64(off + put, 0), P32(n), PIN(BOUNCE, n) };
            memcpy(p, q, sizeof(p));
            r = hgcm_call(sf_client, 6, p, 5);
            if (r >= 0) break;
            { char l[64]; ksprintf(l, "macfs: write failed (rc %d), retry", r); klog(l); }
            sleep_ms(20);
        }
        if (r < 0 || p[3].a == 0) break;
        put += p[3].a;
    }
    sf_close(lo, hi);
    sf_lock = 0;
    return put == len;
}

int macfs_available(void)
{
    if (sf_ready()) return 1;                           /* общая папка VirtualBox — помощник не нужен */
    if (avail >= 0 && (timer_ticks() - avail_time < (avail ? 10 : 60) * TIMER_HZ || net_busy())) return avail;   /* нет Mac — спрашиваем реже */
    u8 *d;
    avail = get_to("", &d, 1) >= 0;
    avail_time = timer_ticks();
    return avail;
}

int macfs_list(const char *path, struct fs_item *items, int max)
{
    for (int i = 0; i < CACHE; i++)
        if (cache[i].path[0] && !strcmp(cache[i].path, path[0] ? path : "/") && timer_ticks() - cache[i].t < 3 * TIMER_HZ) {
            int n = cache[i].n < max ? cache[i].n : max;
            memcpy(items, cache[i].it, n * sizeof(struct fs_item));
            return n;
        }
    if (sf_ready()) {                               /* общая папка VirtualBox (под замком: задач много) */
        sf_take();
        int c = cache_next++ % CACHE;
        cache[c].path[0] = 0;
        int n = sf_list(path, cache[c].it, 48);
        if (n < 0) { sf_lock = 0; return -1; }
        ksprintf(cache[c].path, "%s", path[0] ? path : "/");
        cache[c].n = n; cache[c].t = timer_ticks();
        int k = n < max ? n : max;
        memcpy(items, cache[c].it, k * sizeof(struct fs_item));
        sf_lock = 0;
        return k;
    }
    u8 *d;
    int len = get_to(path, &d, 1);
    if (len < 0) { err = "not found on the Mac"; return -1; }
    d[len] = 0;
    int c = cache_next++ % CACHE, n = 0;
    ksprintf(cache[c].path, "%s", path[0] ? path : "/");
    for (char *p = (char *)d; *p && n < 48; ) {
        char *line = p;
        while (*p && *p != '\n') p++;
        if (*p) *p++ = 0;
        if ((line[0] != 'd' && line[0] != 'f') || line[1] != ' ') continue;
        struct fs_item *it = &cache[c].it[n];
        memset(it, 0, sizeof(*it));
        it->is_dir = line[0] == 'd';
        char *nm = line + 2, *sz = 0;
        if (!it->is_dir) { sz = nm + strlen(nm); while (sz > nm && sz[-1] != ' ') sz--; if (sz > nm) { sz[-1] = 0; int ok; it->size = atoi(sz, &ok); } }
        dec(nm, it->name, sizeof(it->name));
        it->owner = OWNER_PUBLIC;
        n++;
    }
    cache[c].n = n;
    cache[c].t = timer_ticks();
    int k = n < max ? n : max;
    memcpy(items, cache[c].it, k * sizeof(struct fs_item));
    return k;
}

int macfs_stat(const char *path, u32 *size)
{
    if (!path[0]) return 2;
    char dir[FS_PATH_MAX];                          /* смотрим в списке папки, где он лежит */
    const char *b = path;
    for (const char *p = path; *p; p++) if (*p == '/') b = p + 1;
    int dl = b - path - 1;
    if (dl < 0) dl = 0;
    memcpy(dir, path, dl); dir[dl] = 0;
    static struct fs_item it[48];
    int n = macfs_list(dir, it, 48);
    for (int i = 0; i < n; i++)
        if (!strcmp(it[i].name, b)) { if (size) *size = it[i].size; return it[i].is_dir ? 2 : 1; }
    return 0;
}

int macfs_read(const char *path, void *buf, int max)
{
    if (sf_ready()) { sf_take(); int r = sf_read(path, buf, max); sf_lock = 0; return r; }
    u8 *d;
    int n = get(path, &d);
    if (n < 0) { err = "not found on the Mac"; return -1; }
    if (n > max) { err = "file is too big"; return -1; }
    memcpy(buf, d, n);
    return n;
}

int macfs_write(const char *path, const void *buf, int len)
{
    forget();
    if (!sf_ready()) return request("PUT", path, buf, len);
    sf_take(); int r = sf_write(path, buf, len); sf_lock = 0; return r;
}
int macfs_mkdir(const char *path)  { forget(); if (!sf_ready()) return request("MKCOL", path, 0, 0); sf_take(); int r = sf_mkdir(path); sf_lock = 0; return r; }
int macfs_remove(const char *path) { forget(); if (!sf_ready()) return request("DELETE", path, 0, 0); sf_take(); int r = sf_remove(path); sf_lock = 0; return r; }
const char *macfs_error(void) { return err; }


/* ---------- общий буфер обмена с Mac ----------
   Помощник на Mac (repo.sh) отвечает на /clip: GET — что скопировано
   на Mac (pbpaste), PUT — положить текст в буфер Mac (pbcopy).
   Текст Runix — в наших кодах букв, на Mac — UTF-8. */
int macclip_get(char *out, int max)                 /* длина или -1 (Mac не отвечает) */
{
    if (!macfs_available()) return -1;
    u8 *d;
    int n = web_fetch("http://" HOST_IP ":8000/clip", &d);
    if (n < 0) return -1;
    if (n > 3 * max) n = 3 * max;
    d[n] = 0;
    utf8_to_codes((const char *)d, out, max);
    return strlen(out);
}

int macclip_put(const char *t, int len)
{
    if (!macfs_available()) return 0;
    static char small[3072];                        /* без верхней памяти — только начало текста */
    char *u = himem_ok() ? (char *)0x5FF8000 : small;  /* 94..96 МБ: 32 КБ за таблицей режима чтения */
    int um = himem_ok() ? 0x8000 : (int)sizeof(small);
    int n = 0;
    for (int i = 0; i < len && n < um - 4; i++) {
        int cp = (u8)t[i] < 128 ? (u8)t[i] : code_to_cp((u8)t[i]);
        if (cp < 0x80) u[n++] = cp;
        else if (cp < 0x800) { u[n++] = 0xC0 | cp >> 6; u[n++] = 0x80 | (cp & 63); }
        else { u[n++] = 0xE0 | cp >> 12; u[n++] = 0x80 | (cp >> 6 & 63); u[n++] = 0x80 | (cp & 63); }
    }
    return request_raw("PUT", "/clip", u, n);
}
