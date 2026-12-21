/* ruinst: 1.1 | passman: password manager - all your passwords in one locked file, one master password (like KeePass) */
/* rxz */
/* ============================================================
   passman — (4.3) менеджер паролей, как KeePass / Bitwarden.
   Все пароли — в одном файле ~/.vault, зашифрованном AES-128-GCM.
   Ключ — из главного пароля: PBKDF2-HMAC-SHA256, 20000 кругов,
   своя «соль» у каждого файла. Без главного пароля файл — шум,
   а подмену GCM заметит («печать не сошлась»).

     passman                   список сайтов
     passman add САЙТ ИМЯ      добавить (пароль спросит; пусто — придумает)
     passman get САЙТ          показать имя и пароль (и в буфер обмена)
     passman del САЙТ          удалить
     passman gen [ДЛИНА]       просто придумать пароль
     passman master            сменить главный пароль

   Файл: "RVLT" 1 | соль 16 | iv 12 | печать 16 | шифр (строки «сайт\tимя\tпароль\n»)
   ============================================================ */
#include "srv.h"

#define SYS_CRYPTO 48
static int cr(int op, u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u32 a6, u32 a7, u32 a8)
{
    u32 a[10] = { a0, a1, a2, a3, a4, a5, a6, a7, a8, 0 };
    return sys(SYS_CRYPTO, op, (int)a, 0);
}
static void rnd_bytes(u8 *o, int n) { cr(0, (u32)o, n, 0, 0, 0, 0, 0, 0, 0); }
static void hmac(const u8 *k, int kl, const u8 *m, int ml, u8 *o) { cr(2, (u32)k, kl, (u32)m, ml, (u32)o, 0, 0, 0, 0); }
static int gcm(const u8 *key, const u8 *iv, u8 *in, u8 *out, int len, u8 *tag, int enc)
{
    static u8 aad[4] = "RVLT";
    return cr(4, (u32)key, (u32)iv, (u32)aad, 4, (u32)in, (u32)out, len, (u32)tag, enc);
}

#define MAXV 60000
static char plain[MAXV + 64];
static u8 file[MAXV + 128];
static int plain_n;
static char path[96];
static u8 key[16];

static void derive(const char *pw, const u8 *salt)    /* PBKDF2-HMAC-SHA256, 20000 кругов, первые 16 байт */
{
    u8 u[32], t[32], s[20];
    memcpy(s, salt, 16); s[16] = 0; s[17] = 0; s[18] = 0; s[19] = 1;
    int pl = slen(pw);
    hmac((const u8 *)pw, pl, s, 20, u);
    memcpy(t, u, 32);
    for (int i = 1; i < 20000; i++) {
        hmac((const u8 *)pw, pl, u, 32, u);
        for (int k = 0; k < 32; k++) t[k] ^= u[k];
    }
    memcpy(key, t, 16);
    memset(u, 0, 32); memset(t, 0, 32);
}

static void ask_hidden(const char *q, char *buf, int max)   /* пароль: на экране — звёздочки */
{
    puts(q);
    int n = 0;
    for (;;) {
        int k = getkey();
        if (!k || k == '\n' || k == '\r') break;      /* 0 — клавиатуры нет (ssh): не ждать вечно */
        if (k == 27) { n = 0; break; }
        if (k == '\b') { if (n) { n--; puts("\b \b"); } continue; }
        if (k >= ' ' && k < 256 && n < max - 1) { buf[n++] = (char)k; putc('*'); }
    }
    buf[n] = 0;
    putc('\n');
}

static int load(const char *pw)                     /* 1 — открыли (или файла ещё нет: пустой), 0 — не тот пароль */
{
    int n = read_file(path, file, sizeof file);
    if (n <= 0) { plain_n = 0; plain[0] = 0; return 2; }
    if (n < 49 || memcmp(file, "RVLT\1", 5)) { puts("~/.vault: not a passman file.\n"); return 0; }
    derive(pw, file + 5);
    int len = n - 49;
    if (len > MAXV) return 0;
    if (!gcm(key, file + 21, file + 49, (u8 *)plain, len, file + 33, 0)) return 0;
    plain_n = len; plain[len] = 0;
    return 1;
}
static int save(const char *pw, int new_salt)
{
    if (new_salt || memcmp(file, "RVLT\1", 5)) { memcpy(file, "RVLT\1", 5); rnd_bytes(file + 5, 16); derive(pw, file + 5); }
    rnd_bytes(file + 21, 12);                       /* новый iv каждый раз */
    gcm(key, file + 21, (u8 *)plain, file + 49, plain_n, file + 33, 1);
    return write_file(path, file, 49 + plain_n) >= 0;
}
static char *find(const char *site)                 /* строка сайта (или 0) */
{
    int sl = slen(site);
    for (char *l = plain; *l; ) {
        char *e = l; while (*e && *e != '\n') e++;
        if (e - l > sl && l[sl] == '\t' && !sncase(l, site, sl)) return l;
        l = *e ? e + 1 : e;
    }
    return 0;
}
static void del_line(char *l)
{
    char *e = l; while (*e && *e != '\n') e++;
    if (*e) e++;
    memmove(l, e, plain + plain_n - e + 1);
    plain_n -= e - l;
}
static void gen(char *o, int n)
{
    static const char abc[] = "abcdefghijkmnopqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789-_.!@#";
    u8 r[64]; if (n > 60) n = 60; if (n < 8) n = 8;
    rnd_bytes(r, n);
    for (int i = 0; i < n; i++) o[i] = abc[r[i] % (sizeof abc - 1)];
    o[n] = 0;
}
static const char *word(const char *p, char *w, int max)
{
    while (*p == ' ') p++;
    int i = 0; while (*p && *p != ' ' && i < max - 1) w[i++] = *p++;
    w[i] = 0; return p;
}

int main(const char *args)
{
    bss_clear();
    char cmd[16], a1[64], a2[64], pw[64];
    const char *p = word(args, cmd, sizeof cmd);
    p = word(p, a1, sizeof a1); p = word(p, a2, sizeof a2);
    char u[16]; user_name(u);
    fmt(path, sizeof path, u[0] ? "/home/%s/.vault" : "/.vault", u);
    if (!sncmp(cmd, "gen", 4)) { char g[64]; gen(g, a1[0] ? hnum(a1) : 16); puts(g); puts("\n"); return 0; }
    if (cmd[0] && sncmp(cmd, "add", 4) && sncmp(cmd, "get", 4) && sncmp(cmd, "del", 4) && sncmp(cmd, "list", 5) && sncmp(cmd, "master", 7)) {
        puts(T("passman              список\npassman add САЙТ ИМЯ добавить\npassman get САЙТ     показать\npassman del САЙТ     удалить\npassman gen [ДЛИНА]  придумать пароль\npassman master       сменить главный пароль\n",
               "passman              list\npassman add SITE NAME add\npassman get SITE     show\npassman del SITE     delete\npassman gen [LENGTH] make a password\npassman master       change the master password\n"));
        return 1;
    }
    if (sys(SYS_NET, 25, 0, 0) == 1 || in_bg()) {     /* из ssh / веб-консоли пароль не набрать скрытно */
        puts(T("passman спрашивает главный пароль — запустите его на экране Runix.\n", "passman asks for the master password - run it at the Runix screen.\n"));
        return 1;
    }
    ask_hidden(T("Главный пароль: ", "Master password: "), pw, sizeof pw);
    if (!pw[0]) return 1;
    puts(T("Открываю...\n", "Opening...\n"));
    int st = load(pw);
    if (!st) { color(12); puts(T("Не тот пароль (или файл испорчен).\n", "Wrong password (or the file is damaged).\n")); color(7); return 1; }
    if (st == 2) {
        char pw2[64]; ask_hidden(T("Новый сейф. Ещё раз главный пароль: ", "A new vault. The master password again: "), pw2, sizeof pw2);
        if (sncmp(pw, pw2, 64)) { puts(T("Не совпало.\n", "They differ.\n")); return 1; }
        puts(T("Не забудьте его: без него пароли не достать никак.\n", "Do not forget it: without it nobody can open the passwords.\n"));
    }
    if (!cmd[0] || !sncmp(cmd, "list", 5)) {
        int k = 0;
        for (char *l = plain; *l; ) {
            char *e = l; while (*e && *e != '\n') e++;
            char *t = l; while (t < e && *t != '\t') t++;
            char *t2 = t < e ? t + 1 : e; while (t2 < e && *t2 != '\t') t2++;
            char s[64], n[64]; int sl = t - l, nl = t2 - t - 1; if (sl > 63) sl = 63; if (nl < 0) nl = 0; if (nl > 63) nl = 63;
            memcpy(s, l, sl); s[sl] = 0; memcpy(n, t + 1, nl); n[nl] = 0;
            char o[160]; fmt(o, sizeof o, "  %-30s %s\n", s, n); puts(o); k++;
            l = *e ? e + 1 : e;
        }
        char o[80]; fmt(o, sizeof o, T("%d паролей. passman get САЙТ — показать\n", "%d passwords. passman get SITE - show\n"), k); puts(o);
        if (st == 2) save(pw, 1);
        return 0;
    }
    if (!sncmp(cmd, "get", 4)) {
        char *l = a1[0] ? find(a1) : 0;
        if (!l) { puts(T("Такого сайта нет.\n", "No such site.\n")); return 1; }
        char *e = l; while (*e && *e != '\n') e++;
        char *t = l; while (t < e && *t != '\t') t++;
        char *t2 = t + 1; while (t2 < e && *t2 != '\t') t2++;
        char n[64], ps[80]; int nl = t2 - t - 1, pl = e - t2 - 1; if (nl > 63) nl = 63; if (pl < 0) pl = 0; if (pl > 79) pl = 79;
        memcpy(n, t + 1, nl); n[nl] = 0; memcpy(ps, t2 + 1, pl); ps[pl] = 0;
        char o[200]; fmt(o, sizeof o, T("Имя:    %s\nПароль: %s\n", "Name:     %s\nPassword: %s\n"), n, ps); puts(o);
        return 0;
    }
    if (!sncmp(cmd, "add", 4)) {
        if (!a1[0] || !a2[0]) { puts(T("passman add САЙТ ИМЯ\n", "passman add SITE NAME\n")); return 1; }
        char np[64]; ask_hidden(T("Пароль для сайта (пусто — придумаю): ", "Password for the site (empty - I make one): "), np, sizeof np);
        if (!np[0]) { gen(np, 16); char o[100]; fmt(o, sizeof o, T("Придумал: %s\n", "Made: %s\n"), np); puts(o); }
        char *old = find(a1); if (old) del_line(old);
        char line[200]; int ll = fmt(line, sizeof line, "%s\t%s\t%s\n", a1, a2, np);
        if (plain_n + ll > MAXV) { puts(T("Сейф полон.\n", "The vault is full.\n")); return 1; }
        memcpy(plain + plain_n, line, ll + 1); plain_n += ll;
        if (!save(pw, st == 2)) { puts(T("Не записать ~/.vault\n", "Can not write ~/.vault\n")); return 1; }
        puts(T("Сохранено (зашифровано).\n", "Saved (encrypted).\n"));
        return 0;
    }
    if (!sncmp(cmd, "del", 4)) {
        char *l = a1[0] ? find(a1) : 0;
        if (!l) { puts(T("Такого сайта нет.\n", "No such site.\n")); return 1; }
        del_line(l); save(pw, 0);
        puts(T("Удалено.\n", "Deleted.\n"));
        return 0;
    }
    if (!sncmp(cmd, "master", 7)) {
        char n1[64], n2[64];
        ask_hidden(T("Новый главный пароль: ", "New master password: "), n1, sizeof n1);
        ask_hidden(T("Ещё раз: ", "Again: "), n2, sizeof n2);
        if (!n1[0] || sncmp(n1, n2, 64)) { puts(T("Не совпало.\n", "They differ.\n")); return 1; }
        save(n1, 1);
        puts(T("Главный пароль сменён.\n", "The master password is changed.\n"));
        return 0;
    }
    return 0;
}
