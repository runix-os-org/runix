/* ============================================================
   kguard.c — (4.5) замок ядра: проверка при включении.
   При сборке автор подписывает ядро своим ключом (tools/ksign.sh):
   файл /sys/runix-kernel.sig — строка "runix-kernel ДЛИНА SHA256"
   и подпись RSA этой строки. При включении читаем ядро прямо
   с секторов диска (то, что загрузится в следующий раз), считаем
   SHA-256 и сверяем. Совпало — держим запасную копию ядра
   /sys/runix-kernel.bak (на флешке Live не держим: сама флешка —
   копия). Не совпало — kernel_check = 2: kernel.c покажет экран
   "ядро, возможно, подменили" (recovery.c kguard_menu).
   Сектора ядра и эти файлы менять нельзя (fs.c: kernel_unlock).
   ============================================================ */
#include "runix.h"

#define KG_SIG "/sys/runix-kernel.sig"
#define KG_BAK "/sys/runix-kernel.bak"
#define KG_BUF ((u8 *)0xC00000)                    /* 12 МБ: при загрузке свободно (ext.c тоже берёт его) */

static u32 kg_lba(int i) { return i < 300 ? 400 + i : i < 436 ? 264 + (i - 300) : i < 535 ? 1 + (i - 436) : 101 + (i - 535); }   /* как update.c */

static int kg_info(const char *sg, u32 *len, u8 want[32])   /* подпись ядра верна? длина и хеш */
{
    static u8 f[600];
    int n = fs_read_file(sg, f, sizeof(f));
    int nl = 0;
    while (nl < n && f[nl] != '\n') nl++;
    if (n <= 0 || nl >= n || n - nl - 1 != 256 || memcmp(f, "runix-kernel ", 13)) return 0;
    if (!sign_check(f, nl + 1, f + nl + 1, 256)) return 0;
    u32 l = 0; const u8 *p = f + 13;
    while (*p >= '0' && *p <= '9') l = l * 10 + *p++ - '0';
    if (*p++ != ' ' || l < 10000 || l > 698 * 512) return 0;
    for (int i = 0; i < 32; i++) {                  /* хеш — 64 знака после длины */
        int a = p[i * 2], b = p[i * 2 + 1];
        a = a <= '9' ? a - '0' : a - 'a' + 10; b = b <= '9' ? b - '0' : b - 'a' + 10;
        if (a < 0 || a > 15 || b < 0 || b > 15) return 0;
        want[i] = a << 4 | b;
    }
    *len = l;
    return 1;
}

void kguard_boot(void)
{
    u32 len; u8 want[32], got[32];
    if (!kg_info(KG_SIG, &len, want)) { kernel_check = 3; return; }
    for (u32 i = 0; i < (len + 511) / 512; i++) if (!disk_read(kg_lba(i), KG_BUF + i * 512)) { kernel_check = 2; return; }
    sha256(KG_BUF, len, got);
    if (memcmp(got, want, 32)) { kernel_check = 2; klog("kernel: the kernel on the disk does not match its signature!"); return; }
    kernel_check = 1;
    if (ramdisk_active()) return;                   /* Live: копия — сама флешка */
    u32 s;
    if (fs_stat(KG_BAK, &s) == 1 && s == len && fs_read_file(KG_BAK, KG_BUF + 0x60000, len) == (int)len) {
        sha256(KG_BUF + 0x60000, len, got);
        if (!memcmp(got, want, 32)) return;          /* копия уже есть и верная */
    }
    if (fs_free_bytes() < len + 1024 * 1024) return;   /* мало места — без копии */
    kernel_unlock = 1;
    if (fs_write_file(KG_BAK, KG_BUF, len)) klog("kernel: spare copy of the kernel saved");
    kernel_unlock = 0;
}

/* (4.7) файл — ядро, и подпись sg к нему подходит? Да — оно в KG_BUF, ответ — длина */
int kguard_good(const char *sg, const char *file)
{
    u32 len, s; u8 want[32], got[32];
    if (!kg_info(sg, &len, want) || fs_stat(file, &s) != 1 || s != len || fs_read_file(file, KG_BUF, len) != (int)len) return 0;
    sha256(KG_BUF, len, got);
    return memcmp(got, want, 32) ? 0 : (int)len;
}
/* (4.7) ядро из секторов — в файл (update.c: прошлая версия) */
int kguard_save(const char *file)
{
    u32 len; u8 want[32], got[32];
    if (!kg_info(KG_SIG, &len, want) || fs_free_bytes() < len + 512 * 1024) return 0;
    for (u32 i = 0; i < (len + 511) / 512; i++) if (!disk_read(kg_lba(i), KG_BUF + i * 512)) return 0;
    sha256(KG_BUF, len, got);
    return !memcmp(got, want, 32) && fs_write_file(file, KG_BUF, len);
}
/* вернуть ядро из запасной копии. 1 — получилось */
int kguard_restore(void) { return kguard_put(KG_SIG, KG_BAK); }
int kguard_put(const char *sg, const char *file)   /* ядро из файла — в его секторы, если подпись верна */
{
    u32 len = kguard_good(sg, file);
    if (!len) return 0;
    memset(KG_BUF + len, 0, 512);
    int was = kernel_unlock, ok = 1;
    kernel_unlock = 1;
    for (u32 i = 0; i < (len + 511) / 512 && ok; i++) ok = disk_write(kg_lba(i), KG_BUF + i * 512);
    kernel_unlock = was;
    klog(ok ? "kernel: written to the disk" : "kernel: disk error while restoring");
    return ok;
}

/* ============================================================
   (4.5) Подпись программ .rux и «клетка».
   /sys/rux.sig (сборка, tools/ruxsign.py): "RUXSIG1\n", число программ (2 байта),
   по 16 байт SHA-256 каждого встроенного .rux и подпись RSA всего этого (256 байт).
   Программа не из списка — «неизвестный автор»: работает в клетке. В клетке видна
   только своя папка /home/ИМЯ/apps/ПРОГРАММА и файлы (папки), названные в команде.
   ============================================================ */
int rux_signed(const char *path)                   /* 0x100 | права — .rux из подписанного списка Runix; 0 — нет */
{
    u8 *L = CAGE_LIST;
    int n = fs_read_file("/sys/rux.sig", L, 0x800);
    if (n < 10 + 256 || memcmp(L, "RUXSIG2\n", 8)) return 0;
    int k = L[8] | L[9] << 8, body = 10 + k * 17;
    if (body + 256 != n || !sign_check(L, body, L + body, 256)) return 0;
    u32 size = 0, at = 0;
    if (fs_stat(path, &size) != 1 || size > 0x100000) return 0;
    struct sha256 c;
    sha256_init(&c);
    while (at < size) {
        int g = fs_read_at(path, at, CAGE_SCR, 4096);
        if (g <= 0) return 0;
        sha256_update(&c, CAGE_SCR, g);
        at += g;
    }
    u8 h[32];
    sha256_final(&c, h);
    for (int i = 0; i < k; i++) if (!memcmp(L + 10 + i * 17, h, 16)) return 0x100 | L[10 + i * 17 + 16];
    return 0;
}

static int cage_norm(const char *p, char *o, const char *c)      /* полный путь без . и .., маленькими буквами (o — 256 байт); c — текущая папка. (4.5) 0 — слишком длинный */
{
    char t[400];
    int n = 0, m = 0;
    o[0] = 0;
    if (strlen(p) > 255) return 0;
    if (*p != '/') { while (*c && n < FS_PATH_MAX) t[n++] = *c++; t[n++] = '/'; }
    while (*p) t[n++] = *p++;
    t[n] = 0;
    for (char *s = t; *s; ) {
        while (*s == '/') s++;
        char *b = s;
        while (*s && *s != '/') s++;
        int l = s - b;
        if (!l || (l == 1 && b[0] == '.')) continue;
        if (l == 2 && b[0] == '.' && b[1] == '.') { while (m > 0 && o[--m] != '/') ; continue; }
        if (m + l + 2 > 255) { o[0] = 0; return 0; }
        o[m++] = '/';
        for (int i = 0; i < l; i++) o[m++] = b[i] >= 'A' && b[i] <= 'Z' ? b[i] + 32 : b[i];
    }
    if (!m) o[m++] = '/';
    o[m] = 0;
    return 1;
}
static int cage_under(const char *full, const char *dir)   /* full — это dir или внутри неё */
{
    int l = strlen(dir);
    return l == 1 || (!strncmp(full, dir, l) && (full[l] == 0 || full[l] == '/'));
}
static void cage_home(int t, char *o)
{
    const char *u = user_name();
    char nm[32];                                    /* (4.5) имя вида "..rux" или "...rux" давало папку "." или ".." — то есть весь дом */
    int l = 0;
    for (const char *s = CAGE[t].name; *s && l < 28; s++) nm[l++] = *s == '/' || (u8)*s <= ' ' || (*s == '.' && s == CAGE[t].name) ? '_' : *s;
    if (!l) nm[l++] = '_';
    nm[l] = 0;
    ksprintf_n(o, 160, "/home/%s/apps/%s", u[0] ? u : "admin", nm);
}
int cage_dir(int t, char *o)                       /* своя папка программы (создать) */
{
    char p[160];
    cage_home(t, p);
    for (char *s = p + 1; ; s++)
        if (*s == '/' || !*s) { char c = *s; *s = 0; u32 z; if (fs_stat(p, &z) != 2) fs_mkdir(p); *s = c; if (!c) break; }
    if (o) memcpy(o, p, strlen(p) + 1);
    return 1;
}
int cage_ok(int t, const char *path, int write)    /* 1 — можно */
{
    struct cage *c = &CAGE[t];
    if (!c->on) return 1;
    (void)write;
    char full[256], d[256], hd[160];
    if (!cage_norm(path, full, fs_cwd())) return 0;
    if (c->rights & CR_ALL) return 1;                /* (4.6) встроенная без ограничений, у которой отобрали только интернет (rights.c) */
    if ((c->rights & CR_VAR) && (cage_under(full, "/var") || cage_under(full, "/mac/runix-records"))) {
        if (!cage_under(full, "/var/ruinst") && !cage_under(full, "/var/bt.dat") && !cage_under(full, "/var/log.txt")) return 1;
    }
    if (c->rights & CR_FILES) {                     /* файлы человека: всё, кроме системы и чужих песочниц */
        static const char *sys[] = { "/sys", "/etc", "/bin", "/boot", "/var" };
        int bad = 0;
        for (int i = 0; i < 5; i++) if (cage_under(full, sys[i])) bad = 1;
        if (!strncmp(full, "/home/", 6)) { const char *a = full + 6; while (*a && *a != '/') a++; if (cage_under(a, "/apps") || cage_under(a, "/.mail")) bad = 1; }   /* (4.6) и пароль от почты */
        if (!bad) return 1;
    }
    cage_home(t, hd);
    if (cage_norm(hd, d, "/") && cage_under(full, d)) return 1;
    for (const char *a = c->args; *a; ) {           /* файлы и папки, названные в команде */
        while (*a == ' ') a++;
        char w[200], q = 0;
        int l = 0;
        if (*a == '"' || *a == '\'') q = *a++;
        while (*a && (q ? *a != q : *a != ' ') && l < 199) w[l++] = *a++;
        if (q && *a) a++;
        w[l] = 0;
        if (w[0] == '-') {                          /* (4.6) --имя=/путь: этот путь человек тоже назвал сам */
            char *e = w; while (*e && *e != '=') e++;
            if (e[0] != '=' || e[1] != '/') continue;
            l = strlen(e + 1); memmove(w, e + 1, l + 1);
        }
        if (!l) continue;
        if (!cage_norm(w, d, CAGE_CWD(t))) continue;   /* (4.5) от папки запуска (программа могла уйти в другую: "." стала бы ею) */
        if (cage_under(full, d)) return 1;
    }
    return 0;
}
