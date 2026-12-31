/* ============================================================
   homelock.c — (4.1) шифрование домашней папки, в модуле /sys/ext.bin.

     homelock          зашифрована ли моя папка
     homelock on       зашифровать /home/ИМЯ (спросит пароль)
     homelock off      расшифровать обратно

   Как устроено (похоже на LUKS в Linux):
   - "главный ключ" — 64 случайных байта; им шифруется каждый сектор
     файлов в папке (fs.c зовёт home_xts: AES-256-XTS, с 4.6);
   - главный ключ лежит в /home/ИМЯ/.homekey, но закрытый ключом из
     пароля (PBKDF2, pwhash.c: kdf). Без пароля его не открыть;
   - при входе (верный пароль) ключ открывается и живёт только в памяти;
   - сменили пароль — .homekey перезаписывается с новым паролем,
     файлы перешифровывать не надо.
   Имена файлов и их размеры видны, содержимое — нет.
   Папки, зашифрованные в 4.1–4.5 (AES-128, ключ 32 байта), открываются
   как раньше; homelock off, потом on — перейти на AES-256.

   (4.6) Рядом — /home/ИМЯ/.vault: такой же ключ для входов и истории
   браузера (ext2/lxdaily.inc). Он есть у каждого, у кого есть пароль.
   ============================================================ */
#include "runix.h"

#define HK_OLD   "RXHK"                             /* 4.1–4.5 */
#define HK_MAGIC "RXH2"
#define HK_LEN   120
#define HK_ITER  20000                              /* старые: повторов SHA-256 */
#define HK_BUF   ((u8 *)0xC00000)                   /* 12..28 МБ: файл целиком (до 15 МБ) */
#define HK_BUFSZ 0xF00000

/* ---------- AES-XTS одного сектора (зовёт fs.c) ---------- */
static u8 last_key[64];
static struct aes256 k1, k2;                        /* для старых папок в них лежит ключ AES-128 */
static int have_last;                               /* длина ключа, для которого готовы k1 и k2 */
#define A128(k) ((struct aes128 *)(k))
void home_xts(const u8 *key, u16 first, u32 idx, u8 *d, int enc)     /* enc: бит 0 — зашифровать, бит 1 — ключ 64 байта. key 0 — забыть всё */
{
    if (!key) { wipe(last_key, 64); wipe(&k1, sizeof k1); wipe(&k2, sizeof k2); have_last = 0; return; }
    int big = enc & 2, kl = big ? 64 : 32; enc &= 1;
    if (have_last != kl || memcmp(key, last_key, kl)) {
        have_last = 0; memcpy(last_key, key, kl);
        if (big) { aes256_init(&k1, key); aes256_init(&k2, key + 32); } else { aes128_init(A128(&k1), key); aes128_init(A128(&k2), key + 16); }
        have_last = kl;
    }
    u8 t[16] = { 0 }, x[16];
    t[0] = idx; t[1] = idx >> 8; t[2] = idx >> 16; t[3] = idx >> 24; t[4] = first; t[5] = first >> 8;
    if (big) aes256_encrypt(&k2, t, t); else aes128_encrypt(A128(&k2), t, t);
    for (int b = 0; b < 512; b += 16) {
        for (int i = 0; i < 16; i++) x[i] = d[b + i] ^ t[i];
        if (big) { if (enc) aes256_encrypt(&k1, x, x); else aes256_decrypt(&k1, x, x); }
        else if (enc) aes128_encrypt(A128(&k1), x, x); else aes128_decrypt(A128(&k1), x, x);
        for (int i = 0; i < 16; i++) d[b + i] = x[i] ^ t[i];
        int c = t[15] >> 7;                                 /* t *= x в GF(2^128) */
        for (int i = 15; i > 0; i--) t[i] = (u8)(t[i] << 1 | t[i - 1] >> 7);
        t[0] = (u8)(t[0] << 1) ^ (c ? 0x87 : 0);
    }
}

/* ---------- ключ из пароля и файлы .homekey, .vault ---------- */
/* "RXH2", повторы 4, соль 16, закрытый главный ключ 64, печать HMAC 32 = 120 байт
   (старый: "RXHK", соль 16, закрытый ключ 32, проверка 16 = 68) */
static void kek_old(const char *pass, const u8 salt[16], u8 out[32])
{
    u8 b[16 + 64 + 32];
    int pl = strlen(pass); if (pl > 64) pl = 64;
    memcpy(b, salt, 16); memcpy(b + 16, pass, pl);
    sha256(b, 16 + pl, out);
    for (int i = 0; i < HK_ITER; i++) { memcpy(b, out, 32); memcpy(b + 32, salt, 16); sha256(b, 48, out); }
    wipe(b, sizeof b);
}
static void kek_new(const char *pass, const u8 *f, u8 out[64])       /* 32 — закрыть ключ, 32 — печать */
{
    const char *p = pw_bytes(pass);
    kdf(p, strlen(p), f + 8, 16, (u32)f[4] << 24 | f[5] << 16 | f[6] << 8 | f[7], out, 64);
    wipe((void *)p, 200);
}
static void key_path(const char *name, char *p, int vault) { ksprintf(p, vault ? "/home/%s/.vault" : "/home/%s/.homekey", name); }
static int write_keyfile(const char *name, const char *pass, const u8 master[64], int vault)
{
    u8 f[HK_LEN], kek[64]; u32 it = kdf_iter();
    struct aes256 a;
    memcpy(f, HK_MAGIC, 4); f[4] = it >> 24; f[5] = it >> 16; f[6] = it >> 8; f[7] = it;
    random_bytes(f + 8, 16);
    kek_new(pass, f, kek);
    aes256_init(&a, kek);
    for (int i = 0; i < 64; i += 16) aes256_encrypt(&a, master + i, f + 24 + i);
    hmac_sha256(kek + 32, 32, f, 88, f + 88);
    wipe(kek, 64); wipe(&a, sizeof a);
    char p[FS_PATH_MAX], q[FS_PATH_MAX]; key_path(name, p, vault); ksprintf(q, "%s.new", p);
    u32 z; int had = fs_stat(p, &z) == 1, ok;
    fs_home_key_pause(1);                           /* сначала рядом: свет погас посреди записи — прежний ключ цел */
    ok = fs_write_file(q, f, HK_LEN);
    if (ok && had) ok = fs_remove(p);
    if (ok) ok = fs_rename(q, p);
    fs_home_key_pause(0);
    return ok;
}
static int key_file(const char *name, u8 f[HK_LEN], int vault)       /* сколько байт прочли; .new — если обрыв был между удалением и переименованием */
{
    char p[FS_PATH_MAX]; key_path(name, p, vault);
    fs_home_key_pause(1);
    int n = fs_read_file(p, f, HK_LEN);
    for (int k = 0; ; k++) {
        if (n == HK_LEN && !memcmp(f, HK_MAGIC, 4)) break;
        if (n == 68 && !vault && !memcmp(f, HK_OLD, 4)) break;
        n = 0; if (k) break;
        ksprintf(p + strlen(p), ".new"); n = fs_read_file(p, f, HK_LEN);
    }
    fs_home_key_pause(0);
    return n;
}
static int read_master(const char *name, const char *pass, u8 master[64], int vault)   /* длина ключа — открыли, 0 — неверный пароль, -1 — нет такого */
{
    u8 f[HK_LEN], kek[64], chk[32]; int n = key_file(name, f, vault), ok;
    if (!n) return -1;
    if (n == 68) {
        struct aes128 a; const char *p = pw_bytes(pass);        /* (4.5) буквы со значками — по Юникоду (pwhash.c) */
        kek_old(p, f + 4, kek); wipe((void *)p, 200);
        aes128_init(&a, kek);
        aes128_decrypt(&a, f + 20, master); aes128_decrypt(&a, f + 36, master + 16);
        sha256(master, 32, chk); ok = !memcmp(chk, f + 52, 16);
        wipe(&a, sizeof a); n = 32;
    } else {
        struct aes256 a; int d = 0;
        kek_new(pass, f, kek);
        hmac_sha256(kek + 32, 32, f, 88, chk);
        for (int i = 0; i < 32; i++) d |= chk[i] ^ f[88 + i];
        ok = !d; n = 64;
        if (ok) { aes256_init(&a, kek); for (int i = 0; i < 64; i += 16) aes256_decrypt(&a, f + 24 + i, master + i); wipe(&a, sizeof a); }
    }
    wipe(kek, 64);
    if (!ok) { wipe(master, 64); return 0; }
    return n;
}
static int is_locked(const char *name) { u8 f[HK_LEN]; int n = key_file(name, f, 0); return n; }

/* ---------- ключ браузера ---------- */
static u8 v_key[64]; static char v_name[16]; static int v_on;
static void vault_close(void) { v_on = 0; wipe(v_key, 64); wipe(v_name, 16); }
static void vault_new(const char *name, const char *pass)
{
    vault_close(); random_bytes(v_key, 64);
    if (!write_keyfile(name, pass, v_key, 1)) { vault_close(); return; }
    ksprintf(v_name, "%s", name); v_on = 1;
}
static void vault_open(const char *name, const char *pass)
{
    if (v_on && !strcmp(v_name, name)) return;
    vault_close();
    int n = read_master(name, pass, v_key, 1);
    if (n > 0) { ksprintf(v_name, "%s", name); v_on = 1; }
    else if (pass[0]) { vault_new(name, pass); klog(n ? "vault: new key for the browser data" : "vault: the password was changed elsewhere - new key for the browser data"); }
}
int vault_key(u8 out[64])                           /* ключ того, кто сейчас вошёл; 0 — нет (пользователь без пароля) */
{
    if (!v_on || strcmp(v_name, user_name())) return 0;
    memcpy(out, v_key, 64); return 1;
}

/* при входе: верный пароль — открыть ключ (users.c) */
void home_unlock(const char *name, const char *pass)
{
    if (!name || !name[0]) { vault_close(); return; }
    if (!strcmp(name, user_name())) vault_open(name, pass);     /* по сети может войти и другой: его ключ браузера не нужен */
    u8 m[64];
    if (fs_home_key_get(name, m)) { wipe(m, 64); return; }      /* уже открыт (браузер шлёт пароль с каждой страницей) */
    if (!is_locked(name)) return;
    int r = read_master(name, pass, m, 0);
    if (r > 0) fs_home_key(name, m, r);
    char l[80]; ksprintf(l, "homelock: %s - %s", name, r > 0 ? "key opened" : "key NOT opened");
    klog(l);
    wipe(m, 64);
}
/* сменили пароль: тот же главный ключ — под новый пароль (ключ уже открыт при входе) */
void home_rewrap(const char *name, const char *newpass)
{
    if (!name || !name[0]) return;
    if (!newpass) newpass = "";
    if (v_on && !strcmp(v_name, name)) write_keyfile(name, newpass, v_key, 1);     /* пароль убрали — ключ под пустым: данные не пропадут, но и не защищены */
    else if (newpass[0] && !strcmp(name, user_name())) vault_new(name, newpass);
    int old = is_locked(name);
    if (!old) return;
    u8 m[64];
    if (!fs_home_key_get(name, m)) { kprintf("%s\n", T("homelock: the home folder key is not open - the old password still opens it.")); return; }
    if (!newpass[0]) kprintf("%s\n", T("homelock: without a password the home folder can not stay encrypted - the old password still opens it."));
    else if (old == 68) {                           /* старая папка: ключ 32 байта, и файл его остаётся старого вида */
        u8 f[68], kek[32], chk[32]; struct aes128 a; const char *p = pw_bytes(newpass);
        memcpy(f, HK_OLD, 4); random_bytes(f + 4, 16);
        kek_old(p, f + 4, kek); wipe((void *)p, 200);
        aes128_init(&a, kek); aes128_encrypt(&a, m, f + 20); aes128_encrypt(&a, m + 16, f + 36);
        sha256(m, 32, chk); memcpy(f + 52, chk, 16); wipe(kek, 32); wipe(&a, sizeof a);
        char q[FS_PATH_MAX]; key_path(name, q, 0);
        fs_home_key_pause(1); int ok = fs_write_file(q, f, 68); fs_home_key_pause(0);
        if (!ok) kprintf("%s\n", T("homelock: could not save the new key."));
    }
    else if (!write_keyfile(name, newpass, m, 0)) kprintf("%s\n", T("homelock: could not save the new key."));
    wipe(m, 64);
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
        if (!strncmp(items[i].name, ".homekey", 8) || !strncmp(items[i].name, ".vault", 6)) continue;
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
    int ok = user_check_password(b); wipe(b, sizeof b);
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
        u8 m[64];
        int open = fs_home_key_get(name, m); wipe(m, 64);
        kprintf("%s: %s\n", home, !locked ? T("not encrypted (homelock on - encrypt)") : open ? T("encrypted, open (your password opened it)") : T("encrypted, CLOSED"));
        if (locked == 68) kprintf("%s\n", T("Cipher: AES-128. For AES-256 type homelock off, then homelock on."));
        else if (locked) kprintf("%s\n", T("Cipher: AES-256."));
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
        if (!user_check_password(pass_kept)) { shell_set_color(LIGHTRED); kprintf("%s\n", Tt("Wrong password.")); shell_set_color(0); wipe(pass_kept, 32); return; }
        char b[8]; kprintf("%s", T("Are you sure? (Y/N) ")); shell_read_line(b, 6, 0);
        if (b[0] != 'y' && b[0] != 'Y') { kprintf("%s\n", T("Cancelled.")); wipe(pass_kept, 32); return; }
        u8 m[64];
        random_bytes(m, 64);
        if (!write_keyfile(name, pass_kept, m, 0)) { kprintf("%s\n", T("homelock: could not save the key.")); wipe(m, 64); wipe(pass_kept, 32); return; }
        wipe(pass_kept, 32);
        fs_home_key(name, m, 64); wipe(m, 64);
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
        u8 m[64];
        if (!fs_home_key_get(name, m)) { kprintf("%s\n", T("The key is closed: log in again with your password.")); return; }
        wipe(m, 64);
        if (!ask_pass_ok()) return;
        char b[8]; kprintf("%s", T("Decrypt the home folder? (Y/N) ")); shell_read_line(b, 6, 0);
        if (b[0] != 'y' && b[0] != 'Y') { kprintf("%s\n", T("Cancelled.")); return; }
        nfiles = nbad = 0;
        redo(home, 0);
        kprintf("\n");
        if (nbad) { kprintf("%s\n", T("Some files failed - the folder stays encrypted.")); return; }
        char p[FS_PATH_MAX]; key_path(name, p, 0);
        fs_remove(p);
        fs_home_key(name, 0, 0);
        kprintf(T("Done: %d files decrypted."), nfiles); kprintf("\n");
        return;
    }
    kprintf("%s\n", T("Usage: homelock | homelock on | homelock off"));
}
