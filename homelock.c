/* ============================================================
   homelock.c — (4.1) шифрование домашней папки, в модуле /sys/ext.bin.

     homelock          зашифрована ли моя папка
     homelock on       зашифровать /home/ИМЯ (спросит пароль)
     homelock off      расшифровать обратно

   Как устроено (похоже на LUKS в Linux):
   - "главный ключ" — 32 случайных байта; им шифруется каждый сектор
     файлов в папке (fs.c зовёт home_xts: AES-128-XTS);
   - главный ключ лежит в /home/ИМЯ/.homekey, но закрытый ключом из
     пароля (соль + 20000 раз SHA-256). Без пароля его не открыть;
   - при входе (верный пароль) ключ открывается и живёт только в памяти;
   - сменили пароль — .homekey перезаписывается с новым паролем,
     файлы перешифровывать не надо.
   Имена файлов и их размеры видны, содержимое — нет.
   ============================================================ */
#include "runix.h"

#define HK_MAGIC "RXHK"
#define HK_ITER  20000
#define HK_BUF   ((u8 *)0xC00000)                   /* 12..28 МБ: файл целиком (до 15 МБ) */
#define HK_BUFSZ 0xF00000

/* ---------- AES-XTS одного сектора (зовёт fs.c) ---------- */
static u8 last_key[32];
static struct aes128 k1, k2;
static int have_last;
void home_xts(const u8 *key, u16 first, u32 idx, u8 *d, int enc)
{
    if (!have_last || memcmp(key, last_key, 32)) { memcpy(last_key, key, 32); aes128_init(&k1, key); aes128_init(&k2, key + 16); have_last = 1; }
    u8 t[16] = { 0 }, x[16];
    t[0] = idx; t[1] = idx >> 8; t[2] = idx >> 16; t[3] = idx >> 24; t[4] = first; t[5] = first >> 8;
    aes128_encrypt(&k2, t, t);
    for (int b = 0; b < 512; b += 16) {
        for (int i = 0; i < 16; i++) x[i] = d[b + i] ^ t[i];
        if (enc) aes128_encrypt(&k1, x, x); else aes128_decrypt(&k1, x, x);
        for (int i = 0; i < 16; i++) d[b + i] = x[i] ^ t[i];
        int c = t[15] >> 7;                                 /* t *= x в GF(2^128) */
        for (int i = 15; i > 0; i--) t[i] = (u8)(t[i] << 1 | t[i - 1] >> 7);
        t[0] = (u8)(t[0] << 1) ^ (c ? 0x87 : 0);
    }
}

/* ---------- ключ из пароля и файл .homekey ---------- */
/* .homekey: "RXHK", соль 16, закрытый главный ключ 32, проверка 16 = 68 байт */
static void kek_from(const char *pass, const u8 salt[16], u8 out[32])
{
    u8 b[16 + 64 + 32];
    pass = pw_bytes(pass);                          /* (4.5) буквы со значками — по Юникоду (pwhash.c) */
    int pl = strlen(pass); if (pl > 64) pl = 64;
    memcpy(b, salt, 16); memcpy(b + 16, pass, pl);
    sha256(b, 16 + pl, out);
    for (int i = 0; i < HK_ITER; i++) { memcpy(b, out, 32); memcpy(b + 32, salt, 16); sha256(b, 48, out); }
}
static void key_path(const char *name, char *p) { ksprintf(p, "/home/%s/.homekey", name); }
static int write_keyfile(const char *name, const char *pass, const u8 master[32])
{
    u8 f[68], kek[32], chk[32];
    struct aes128 a;
    memcpy(f, HK_MAGIC, 4);
    random_bytes(f + 4, 16);
    kek_from(pass, f + 4, kek);
    aes128_init(&a, kek);
    aes128_encrypt(&a, master, f + 20); aes128_encrypt(&a, master + 16, f + 36);
    sha256(master, 32, chk);
    memcpy(f + 52, chk, 16);
    memset(kek, 0, 32);
    char p[FS_PATH_MAX]; key_path(name, p);
    fs_home_key_pause(1);
    int ok = fs_write_file(p, f, 68);
    fs_home_key_pause(0);
    return ok;
}
static int read_master(const char *name, const char *pass, u8 master[32])    /* 1 — открыли, 0 — неверный пароль, -1 — не зашифрована */
{
    u8 f[68], kek[32], chk[32];
    char p[FS_PATH_MAX]; key_path(name, p);
    if (fs_read_file(p, f, 68) != 68 || memcmp(f, HK_MAGIC, 4)) return -1;
    struct aes128 a;
    kek_from(pass, f + 4, kek);
    aes128_init(&a, kek);
    aes128_decrypt(&a, f + 20, master); aes128_decrypt(&a, f + 36, master + 16);
    memset(kek, 0, 32);
    sha256(master, 32, chk);
    if (memcmp(chk, f + 52, 16)) { memset(master, 0, 32); return 0; }
    return 1;
}
static int is_locked(const char *name) { u32 sz; char p[FS_PATH_MAX]; key_path(name, p); return fs_stat(p, &sz) == 1 && sz == 68; }

/* при входе: верный пароль — открыть ключ (users.c) */
void home_unlock(const char *name, const char *pass)
{
    if (!name || !name[0] || !is_locked(name)) return;
    u8 m[32];
    int r = read_master(name, pass, m);
    if (r == 1) fs_home_key(name, m);
    char l[80]; ksprintf(l, "homelock: %s - %s", name, r == 1 ? "key opened" : "key NOT opened");
    klog(l);
    memset(m, 0, 32);
}
/* сменили пароль: тот же главный ключ — под новый пароль (ключ уже открыт при входе) */
void home_rewrap(const char *name, const char *newpass)
{
    if (!name || !name[0] || !is_locked(name)) return;
    u8 m[32];
    if (!fs_home_key_get(name, m)) { kprintf("%s\n", T("homelock: the home folder key is not open - the old password still opens it.")); return; }
    if (!newpass || !newpass[0]) kprintf("%s\n", T("homelock: without a password the home folder can not stay encrypted - the old password still opens it."));
    else if (!write_keyfile(name, newpass, m)) kprintf("%s\n", T("homelock: could not save the new key."));
    memset(m, 0, 32);
}

/* ---------- перешифровать все файлы папки ---------- */
static int nfiles, nbad;
static void redo(const char *dir, int enc)
{
    struct fs_item (*it)[64] = (struct fs_item (*)[64])0x1B60000;   /* 32 КБ: за буфером файла (модулю тесно) */
    static int depth;
    if (depth >= 8) return;
    struct fs_item *items = it[depth];
    int n = fs_list(dir, items, 64);
    for (int i = 0; i < n; i++) {
        char p[FS_PATH_MAX];
        if (strlen(dir) + strlen(items[i].name) + 2 >= FS_PATH_MAX) continue;
        ksprintf(p, "%s/%s", dir, items[i].name);
        if (items[i].is_dir) { depth++; redo(p, enc); depth--; continue; }
        if (!strcmp(items[i].name, ".homekey")) continue;
        if (items[i].size > HK_BUFSZ) { kprintf("  %s: %s\n", T("too big, skipped"), p); nbad++; continue; }
        fs_home_key_pause(enc);                 /* читать как было */
        int got = fs_read_file(p, HK_BUF, HK_BUFSZ);
        fs_home_key_pause(!enc);                /* писать как надо */
        if (got < 0 || !fs_write_file(p, HK_BUF, got)) { kprintf("  %s: %s\n", T("error"), p); nbad++; }
        else nfiles++;
        fs_home_key_pause(0);
        if ((nfiles & 15) == 0) kprintf(".");
    }
}

static int ask_pass_ok(void)
{
    char b[32];
    kprintf("%s", Tt("Password: "));
    shell_read_line(b, 30, 1);
    int ok = user_check_password(b);
    if (!ok) { shell_set_color(LIGHTRED); kprintf("%s\n", Tt("Wrong password.")); shell_set_color(0); }
    return ok ? 1 : 0;
}
static char pass_kept[32];
void cmd_homelock(char *arg)
{
    while (*arg == ' ') arg++;
    const char *name = user_name();
    char home[FS_PATH_MAX];
    if (!name[0]) { kprintf("%s\n", T("homelock: log in as a user with a home folder first.")); return; }
    ksprintf(home, "/home/%s", name);
    int locked = is_locked(name);
    if (!arg[0]) {
        u8 m[32];
        int open = fs_home_key_get(name, m); memset(m, 0, 32);
        kprintf("%s: %s\n", home, !locked ? T("not encrypted (homelock on - encrypt)") : open ? T("encrypted, open (your password opened it)") : T("encrypted, CLOSED"));
        return;
    }
    if (!strcmp(arg, "on")) {
        if (locked) { kprintf("%s\n", T("The home folder is already encrypted.")); return; }
        if (!user_has_password()) { kprintf("%s\n", T("Set a password first (passwd): the password opens the folder.")); return; }
        shell_set_color(YELLOW);
        kprintf("%s\n", T("All files in your home folder will be encrypted. Without your password nobody can read them - not even you, if you forget it!"));
        kprintf("%s\n", T("Do not turn off the computer until it is done."));
        shell_set_color(0);
        kprintf("%s", T("Password: ")); shell_read_line(pass_kept, 30, 1);
        if (!user_check_password(pass_kept)) { shell_set_color(LIGHTRED); kprintf("%s\n", Tt("Wrong password.")); shell_set_color(0); memset(pass_kept, 0, 32); return; }
        char b[8]; kprintf("%s", T("Are you sure? (Y/N) ")); shell_read_line(b, 6, 0);
        if (b[0] != 'y' && b[0] != 'Y') { kprintf("%s\n", T("Cancelled.")); memset(pass_kept, 0, 32); return; }
        u8 m[32];
        random_bytes(m, 32);
        if (!write_keyfile(name, pass_kept, m)) { kprintf("%s\n", T("homelock: could not save the key.")); memset(m, 0, 32); memset(pass_kept, 0, 32); return; }
        memset(pass_kept, 0, 32);
        fs_home_key(name, m); memset(m, 0, 32);
        nfiles = nbad = 0;
        fs_home_wipe(1);
        redo(home, 1);
        fs_home_wipe(0);
        kprintf("\n");
        kprintf(T("Done: %d files encrypted."), nfiles); kprintf("\n");
        return;
    }
    if (!strcmp(arg, "off")) {
        if (!locked) { kprintf("%s\n", T("The home folder is not encrypted.")); return; }
        u8 m[32];
        if (!fs_home_key_get(name, m)) { kprintf("%s\n", T("The key is closed: log in again with your password.")); return; }
        memset(m, 0, 32);
        if (!ask_pass_ok()) return;
        char b[8]; kprintf("%s", T("Decrypt the home folder? (Y/N) ")); shell_read_line(b, 6, 0);
        if (b[0] != 'y' && b[0] != 'Y') { kprintf("%s\n", T("Cancelled.")); return; }
        nfiles = nbad = 0;
        redo(home, 0);
        kprintf("\n");
        if (nbad) { kprintf("%s\n", T("Some files failed - the folder stays encrypted.")); return; }
        char p[FS_PATH_MAX]; key_path(name, p);
        fs_remove(p);
        fs_home_key(name, 0);
        kprintf(T("Done: %d files decrypted."), nfiles); kprintf("\n");
        return;
    }
    kprintf("%s\n", T("Usage: homelock | homelock on | homelock off"));
}
