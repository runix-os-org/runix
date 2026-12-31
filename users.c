/* ============================================================
   users.c — пользователи.

   Главный пользователь (тот, кого создал установщик) — номер 1,
   он администратор: ему можно всё. Его имя и пароль, как и
   раньше, лежат в секторе настроек.

   Остальных пользователей добавляет администратор командой
   useradd. Они записаны в файл /etc/passwd, по строке:
       имя:отпечаток_пароля:номер
   (отпечаток — 4 шестнадцатеричные цифры, "-" — без пароля).

   У каждого пользователя есть домашняя папка /home/имя.
   Файлы помнят своего хозяина (fs.c): чужие файлы можно
   читать, но нельзя менять и удалять.
   ============================================================ */
#include "runix.h"

#define USERS_MAX 16
#define PASSWD "/etc/passwd"

struct user {
    char name[16];
    u16  hash;
    int  has_pass;
    int  uid;
    int  admin;
    char strong[PW_LEN];                /* с 3.0: соль + SHA-256 из /etc/shadow ("" — ещё старый отпечаток) */
    char strong2[PW_LEN];               /* (3.3) второй пароль (вторая ступень) из /etc/shadow2; "" — нет */
};
#define SHADOW2 "/etc/shadow2"
#define SHADOW "/etc/shadow"
#define GUEST_UID 200                   /* гость: без пароля, папка очищается при каждом входе */
static int save(void);
static int save_shadow(void);

static struct user users[USERS_MAX];
static int user_n;
static struct user me;                  /* кто сейчас работает */
static int logged_in;

static int guest_on(void) { u32 sz; return fs_ready() && fs_stat("/etc/guest", &sz) == 1; }
/* /etc/shadow: "номер:$r1$..." — читать его может только администратор */
static char us_buf[2048];                 /* (4.3) один буфер на чтение/запись shadow и passwd (у 64-битного ядра тесно): функции не вложены */
static void read_shadow(void)
{
    char *t = us_buf;
    fs_set_user(user_uid(), 1);
    int n = fs_ready() ? fs_read_file(SHADOW, t, sizeof(us_buf) - 1) : -1;
    fs_set_user(user_uid(), user_is_admin());
    if (n > 0) {
        t[n] = 0;
        for (char *p = t; *p; ) {
            int uid = 0;
            char *c = p;
            while (*c >= '0' && *c <= '9') uid = uid * 10 + *c++ - '0'; while (*c && *c != ':' && *c != '\n') c++;
            if (*c == ':')
                for (int i = 0; i < user_n; i++)
                    if (users[i].uid == uid) { int k = 0; c++; while (c[k] && c[k] != '\n' && k < PW_LEN - 1) { users[i].strong[k] = c[k]; k++; } users[i].strong[k] = 0; }
            while (*p && *p != '\n') p++;
            if (*p) p++;
        }
    }
    fs_set_user(user_uid(), 1);                     /* (3.3) вторые пароли */
    n = fs_ready() ? fs_read_file(SHADOW2, t, sizeof(us_buf) - 1) : -1;
    fs_set_user(user_uid(), user_is_admin());
    if (n > 0) {
        t[n] = 0;
        for (char *p = t; *p; ) {
            int uid = 0;
            char *c = p;
            while (*c >= '0' && *c <= '9') uid = uid * 10 + *c++ - '0'; while (*c && *c != ':' && *c != '\n') c++;
            if (*c == ':')
                for (int i = 0; i < user_n; i++)
                    if (users[i].uid == uid) { int k = 0; c++; while (c[k] && c[k] != '\n' && k < PW_LEN - 1) { users[i].strong2[k] = c[k]; k++; } users[i].strong2[k] = 0; }
            while (*p && *p != '\n') p++;
            if (*p) p++;
        }
    }
    if (guest_on() && user_n < USERS_MAX) {     /* гость */
        struct user *g = &users[user_n++];
        memset(g, 0, sizeof(*g));
        memcpy(g->name, "guest", 6);
        g->uid = GUEST_UID;
    }
}
static int save_shadow(void)
{
    char *t = us_buf;
    int n = 0;
    for (int i = 0; i < user_n; i++)
        if (users[i].has_pass && users[i].strong[0] && users[i].uid != GUEST_UID) { ksprintf(t + n, "%d:%s\n", users[i].uid, users[i].strong); n += strlen(t + n); }
    fs_set_user(user_uid(), 1);
    int ok = fs_write_file(SHADOW, t, n);
    if (ok) fs_set_owner(SHADOW, OWNER_SYSTEM);
    fs_set_user(user_uid(), user_is_admin());
    return ok;
}
static int save_shadow2(void)
{
    char *t = us_buf;
    int n = 0;
    for (int i = 0; i < user_n; i++)
        if (users[i].strong2[0] && users[i].uid != GUEST_UID) { ksprintf(t + n, "%d:%s\n", users[i].uid, users[i].strong2); n += strlen(t + n); }
    fs_set_user(user_uid(), 1);
    u32 sz;
    int ok = n ? fs_write_file(SHADOW2, t, n) : (fs_stat(SHADOW2, &sz) != 1 || fs_remove(SHADOW2));
    if (ok && n) fs_set_owner(SHADOW2, OWNER_SYSTEM);
    fs_set_user(user_uid(), user_is_admin());
    return ok;
}
/* главному пользователю старый отпечаток больше не нужен — стереть (его легко подобрать) */
static void drop_legacy_main(void)
{
    u8 *s = fs_setting_ptr(0);
    s[SET_PASS_HASH] = s[SET_PASS_HASH + 1] = 0;
    fs_settings_save();
}
/* (4.1) зашифрованная папка: пароль верный — открыть ключ. До входа файловая
   система ещё не пускает в папку пользователя — тогда откроем в become() */
static char hk_name[16], hk_pass[32];
static void hk_unlock(const char *name, const char *pass)
{
    if (logged_in && (pw_net || !strcmp(name, user_name()))) { home_unlock(name, pass); return; }   /* su: папку другого ещё не видно — откроет become() */
    ksprintf(hk_name, "%s", name); ksprintf(hk_pass, "%s", pass);
}
static int pw2_ok(struct user *u, const char *pass)     /* второй пароль; старую запись тоже заменить */
{
    int ok = pw_verify(pass, u->strong2);
    if (ok && pw_old(u->strong2)) { pw_make(pass, u->strong2); save_shadow2(); }
    return ok;
}
/* верный ли пароль. Старый отпечаток подошёл — сразу заменить на новый */
static int pw_ok(struct user *u, const char *pass)
{
    if (!u->has_pass) return 1;
    if (u->strong[0]) {                     /* (4.1) зашифрованная папка — открыть ключ */
        int ok = pw_verify(pass, u->strong);
        if (ok) { hk_unlock(u->name, pass); if (pw_old(u->strong)) { pw_make(pass, u->strong); save_shadow(); } }   /* (4.6) запись 3.0–4.5 — заменить на PBKDF2 */
        return ok;
    }
    if (hash_str(pass) != u->hash) return 0;
    hk_unlock(u->name, pass);
    pw_make(pass, u->strong);
    if (save_shadow()) { if (u->uid == 1) drop_legacy_main(); else { u->hash = 0; save(); } }
    return 1;
}

/* Прочитать всех пользователей: главный + /etc/passwd */
static void load(void)
{
    struct user *u = &users[0];
    memset(users, 0, sizeof(users));
    memcpy(u->name, fs_setting_ptr(SET_USER), 15);
    u->has_pass = fs_setting_get(SET_PASS_SET) == 1;
    u->hash = fs_setting_get(SET_PASS_HASH) | (fs_setting_get(SET_PASS_HASH + 1) << 8);
    u->uid = 1;
    u->admin = 1;
    user_n = 1;

    static char text[2048];
    int n = fs_ready() ? fs_read_file(PASSWD, text, sizeof(text) - 1) : -1;
    if (n <= 0) { read_shadow(); return; }
    text[n] = 0;
    for (char *line = text; *line && user_n < USERS_MAX; ) {
        char *end = line;
        while (*end && *end != '\n') end++;
        int last = !*end;
        *end = 0;
        char *f[3] = { line, 0, 0 };
        int k = 1;
        for (char *p = line; *p && k < 3; p++) if (*p == ':') { *p = 0; f[k++] = p + 1; }
        if (k == 3 && f[0][0]) {
            u = &users[user_n];
            int l = strlen(f[0]);
            memcpy(u->name, f[0], l < 15 ? l : 15);
            u->has_pass = f[1][0] != '-';
            u->hash = 0;
            for (char *p = f[1]; *p && u->has_pass; p++)
                u->hash = u->hash * 16 + (*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10);
            int ok;
            u->uid = atoi(f[2], &ok);
            if (ok && u->uid > 1 && u->uid < OWNER_PUBLIC) user_n++;
        }
        if (last) break;
        line = end + 1;
    }
    read_shadow();
}

/* Записать /etc/passwd (без главного пользователя — он в настройках) */
static int save(void)
{
    char *text = us_buf;                    /* save_shadow ниже возьмёт тот же буфер — text к тому времени записан */
    int n = 0;
    for (int i = 1; i < user_n; i++) {
        if (users[i].uid == GUEST_UID) continue;
        char h[8];
        if (users[i].has_pass) ksprintf(h, "%04x", users[i].hash);
        else memcpy(h, "-", 2);
        ksprintf(text + n, "%s:%s:%d\n", users[i].name, h, users[i].uid);
        n += strlen(text + n);
    }
    fs_set_user(user_uid(), 1);                 /* файл системный — пишем как администратор */
    int ok = fs_write_file(PASSWD, text, n);
    fs_set_user(user_uid(), user_is_admin());
    return ok && save_shadow();
}

static struct user *find_user(const char *name)
{
    for (int i = 0; i < user_n; i++) if (strcmp(users[i].name, name) == 0) return &users[i];
    return 0;
}

/* (4.3) свой пользователь у задачи (SSH): имя, номер, администратор ли */
static struct { char name[16]; int uid, admin, set, sudo_was; } tu[TASK_MAX];
static int tu_on(void) { int t = task_current(); return t >= 0 && t < TASK_MAX && tu[t].set ? t : -1; }
static int sudo_was = -1, sudo_task = -1;
int user_task_as(int t, const char *name)          /* name 0 — снять */
{
    if (t < 0 || t >= TASK_MAX) return 0;
    if (!name) {
        tu[t].set = 0; fs_task_user(t, -1, 0);
        if (sudo_was >= 0 && sudo_task == t) { me.admin = sudo_was; sudo_was = -1; fs_set_user(me.uid, me.admin); }   /* (4.5) задачу убили посреди sudo: права администратора не остаются */
        return 1;
    }
    load();
    struct user *u = find_user(name);
    if (!u && (!name[0] || !strcmp(name, "admin"))) for (int i = 0; i < user_n; i++) if (users[i].uid == 1) u = &users[i];
    if (!u) return 0;
    memcpy(tu[t].name, u->name, 16); tu[t].uid = u->uid; tu[t].admin = u->admin; tu[t].sudo_was = -1; tu[t].set = 1;
    fs_task_user(t, u->uid, u->admin);
    return 1;
}
const char *user_name(void) { int t = tu_on(); return t >= 0 ? tu[t].name : me.name; }
int user_uid(void) { int t = tu_on(); return t >= 0 ? tu[t].uid : me.uid; }
int user_is_admin(void) { int t = tu_on(); return t >= 0 ? tu[t].admin : me.admin; }
/* (4.3) sudo: на время команды — права администратора */
void user_sudo(int on)
{
    int t = tu_on();
    if (t >= 0) {
        if (on) { if (tu[t].sudo_was < 0) tu[t].sudo_was = tu[t].admin; tu[t].admin = 1; }
        else if (tu[t].sudo_was >= 0) { tu[t].admin = tu[t].sudo_was; tu[t].sudo_was = -1; }
        fs_task_user(t, tu[t].uid, tu[t].admin);
        return;
    }
    if (on) { if (sudo_was < 0) { sudo_was = me.admin; sudo_task = task_current(); } me.admin = 1; }
    else if (sudo_was >= 0) { me.admin = sudo_was; sudo_was = -1; }
    fs_set_user(me.uid, me.admin);
}
int user_exists(const char *name) { load(); return find_user(name) != 0; }
int user_uid_of(const char *name) { load(); struct user *u = find_user(name); return u ? u->uid : -1; }

const char *user_name_of(int uid)
{
    if (uid == OWNER_SYSTEM) return "system";
    if (uid == OWNER_PUBLIC) return "everyone";
    for (int i = 0; i < user_n; i++) if (users[i].uid == uid) return users[i].name[0] ? users[i].name : "admin";
    return "?";
}

int users_count(void) { return user_n; }

/* стереть всё внутри папки (для гостя) */
static void empty_dir(const char *path, int depth)
{
    static struct fs_item it[32];
    if (depth > 6) return;
    for (int round = 0; round < 8; round++) {
        int n = fs_list(path, it, 32);
        if (n <= 0) return;
        for (int i = n - 1; i >= 0; i--) {
            char p[FS_PATH_MAX];
            if (strlen(path) + strlen(it[i].name) + 2 >= FS_PATH_MAX) continue;
            ksprintf(p, "%s/%s", path, it[i].name);
            if (it[i].is_dir) { empty_dir(p, depth + 1); n = fs_list(path, it, 32); if (i >= n) continue; }
            fs_remove(p);
        }
    }
}

/* Стать пользователем u: права, домашняя папка */
static void become(struct user *u)
{
    me = *u;
    logged_in = 1;
    fs_home_key_keep(u->name);                          /* (4.1) ключи других пользователей — забыть */
    parental_reset();
    { char l[64]; ksprintf(l, "User %s logged in", u->name[0] ? u->name : "administrator"); klog(l); }
    fs_set_user(user_uid(), user_is_admin());
    fs_set_home(me.name);
    perm_load();                                        /* (4.3) права chmod и группы */
    if (fs_setting_get(SET_TOTP_ASK) == 1 && me.admin && !totp_on(me.name)) { fs_setting_set(SET_TOTP_ASK, 0); totp_setup(me.name[0] ? me.name : "admin"); }   /* (4.3) выбрали при установке */
    trash_autoclean();                              /* (4.3) корзина: старше 30 дней — насовсем */
    char hp[32]; memcpy(hp, hk_pass, 32); hp[31] = 0;
    if (!hk_name[0] || strcmp(hk_name, u->name)) hp[0] = 0;
    wipe(hk_name, sizeof(hk_name)); wipe(hk_pass, sizeof(hk_pass));
    if (!me.name[0] || !fs_ready()) { home_unlock("", ""); wipe(hp, 32); return; }
    char home[40];
    ksprintf(home, "/home/%s", me.name);
    u32 sz;
    if (me.uid == GUEST_UID && fs_stat(home, &sz) == 2) {     /* гость: начать с чистой папки */
        fs_set_user(user_uid(), 1);
        empty_dir(home, 0);
        fs_set_user(user_uid(), user_is_admin());
    }
    if (fs_stat(home, &sz) != 2) {              /* домашней папки ещё нет — создаём */
        fs_set_user(user_uid(), 1);
        if (fs_mkdir(home)) fs_set_owner(home, me.uid);
        fs_set_user(user_uid(), user_is_admin());
    }
    if (hp[0] || !u->has_pass) home_unlock(me.name, hp);   /* (4.1) теперь папку видно — открыть её ключ; (4.6) и ключ браузера */
    wipe(hp, 32);
    fs_chdir(home);
}

/* (4.5) подбор пароля за самим компьютером: 5 неверных подряд — ждать 1 минуту, ещё 5 — 5 минут, дальше по 15.
   lg[0] — вход, блокировка экрана, sudo за этим компьютером; lg[1] — sudo в сессиях по сети (чтобы чужая сессия не заперла хозяина). */
static struct { u32 fails, until, step; } lg[2];
int login_wait(void)                                    /* сколько секунд ещё ждать (0 — можно) */
{
    u32 now = timer_ticks() / TIMER_HZ, u = lg[tu_on() >= 0].until;
    return u > now ? (int)(u - now) : 0;
}
int login_try(int ok, int last)                         /* итог проверки; last — все ступени пройдены */
{
    int i = tu_on() >= 0;
    if (ok) { if (last) lg[i].fails = lg[i].step = lg[i].until = 0; return 1; }
    if (++lg[i].fails >= 5) {
        static const u8 mins[] = { 1, 5, 15 };
        lg[i].fails = 0;
        lg[i].until = timer_ticks() / TIMER_HZ + mins[lg[i].step] * 60;
        if (lg[i].step < 2) lg[i].step++;
        klog("login: 5 wrong passwords at this computer - wait");
    }
    return 0;
}

/* Если пароль есть — спросить. 1 — верный */
static int check_password(struct user *u)
{
    if (!u->has_pass) return 1;
    char pass[32];
    for (int w, shown = 0; (w = login_wait()) > 0; sleep_ms(250))        /* (4.5) слишком много ошибок — подождать */
        if (w != shown) { shown = w; set_color(LIGHTRED, BLACK); kprintf("\r%s %d:%02d ", Tt("Too many mistakes. Wait"), w / 60, w % 60); }
    while (key_ready()) getkey();
    set_color(LIGHTGRAY, BLACK);
    kprintf("%s", Tt("Password: "));
    shell_read_line(pass, 30, 1);
    if (!login_try(pw_ok(u, pass), !totp_on(u->name) && !u->strong2[0])) {
        set_color(LIGHTRED, BLACK);
        kprintf("%s\n", Tt("Wrong password."));
        sfx_lose();
        return 0;
    }
    if (totp_on(u->name)) {                             /* (4.3) код с телефона */
        for (int t = 0; t < 3; t++) {
            set_color(LIGHTGRAY, BLACK);
            kprintf("%s", Tt("Code from the phone: "));
            shell_read_line(pass, 10, 0);
            if (login_try(totp_check(u->name, pass), !u->strong2[0])) break;
            if (login_wait()) return 0;
            set_color(LIGHTRED, BLACK); kprintf("%s\n", Tt("Wrong code.")); sfx_lose();
            if (t == 2) return 0;
        }
    }
    if (!u->strong2[0]) return 1;                       /* (3.3) вторая ступень */
    set_color(LIGHTGRAY, BLACK);
    kprintf("%s", Tt("Second password: "));
    shell_read_line(pass, 30, 1);
    if (login_try(pw2_ok(u, pass), 1)) return 1;
    set_color(LIGHTRED, BLACK);
    kprintf("%s\n", Tt("Wrong second password."));
    sfx_lose();
    return 0;
}

/* Вход в систему (при запуске и по команде logout) */
int login_cleared;                               /* (3.5) вход очистил экран (Runix Server покажет состояние ещё раз) */
int login_skip;                                  /* (4.7) пароль только что придумали в установщике — не спрашивать */
void login(void)
{
    load();
    if (user_n == 1) {                          /* один пользователь — как раньше */
        if (users[0].has_pass && !login_skip) {
            set_color(LIGHTGREEN, BLACK);
            kprintf("Runix login\n");
            set_color(LIGHTGRAY, BLACK);
            kprintf("User: ");
            set_color(YELLOW, BLACK);
            kprintf("%s\n", users[0].name);
            while (!check_password(&users[0])) { set_color(LIGHTGRAY, BLACK); }
            screen_clear(); login_cleared = 1;
        }
        become(&users[0]);
        return;
    }
    set_color(LIGHTGREEN, BLACK);
    kprintf("Runix login. Users:");
    for (int i = 0; i < user_n; i++) kprintf(" %s", users[i].name);
    kprintf("\n");
    for (;;) {
        char name[32];
        set_color(LIGHTGRAY, BLACK);
        kprintf("User: ");
        set_color(YELLOW, BLACK);
        shell_read_line(name, 15, 0);
        struct user *u = find_user(name);
        if (!u) { set_color(LIGHTRED, BLACK); kprintf("No such user.\n"); continue; }
        if (check_password(u)) {
            const char *why;
            if (!u->admin && !parental_login_ok(u->name, &why)) { set_color(YELLOW, BLACK); kprintf("%s\n", Tt(why)); continue; }   /* (3.3) родители */
            screen_clear(); login_cleared = 1; become(u); return;
        }
    }
}

/* ------------------------------------------------------------
   Аватарки: картинка 48x48 у каждого пользователя. 0 — логотип
   Runix, 1..8 — нарисованные. Хранятся в /etc/avatars: "имя номер".
   ------------------------------------------------------------ */
#define AVATARS 9
static int avatar_of_name(const char *name)
{
    char buf[400];
    int n = fs_read_file("/etc/avatars", buf, sizeof(buf) - 1);
    if (n <= 0) return 0;
    buf[n] = 0;
    int l = strlen(name);
    for (char *p = buf; *p; ) {
        if (!memcmp(p, name, l) && p[l] == ' ') return (p[l + 1] - '0') % AVATARS;
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return 0;
}
int user_avatar(void) { return avatar_of_name(me.name); }
void user_set_avatar(int a)
{
    char buf[400], out[420];
    int n = fs_read_file("/etc/avatars", buf, sizeof(buf) - 1), o = 0, l = strlen(me.name);
    if (n < 0) n = 0;
    buf[n] = 0;
    for (char *p = buf; *p; ) {                     /* все строки, кроме моей */
        char *e = p;
        while (*e && *e != '\n') e++;
        if (!(e - p > l && !memcmp(p, me.name, l) && p[l] == ' ') && e > p && o + (e - p) + 2 < 380) { memcpy(out + o, p, e - p); o += e - p; out[o++] = '\n'; }
        p = *e ? e + 1 : e;
    }
    out[o] = 0;
    ksprintf(out + o, "%s %d\n", me.name, a % AVATARS);
    o = strlen(out);
    fs_set_user(user_uid(), 1);                         /* /etc — системная папка: пишем от имени системы */
    fs_write_file("/etc/avatars", out, o);
    fs_set_user(user_uid(), user_is_admin());
}

void avatar_draw(int a, int x, int y)               /* 48 x 48 */
{
    static const u16 bgc[AVATARS] = { WHITE, LIGHTCYAN, LIGHTGRAY, BLUE, YELLOW, LIGHTGREEN, LIGHTRED, COLOR_ORANGE, DARKGRAY };
    gfx_rect(x, y, 48, 48, bgc[a % AVATARS]);
    int cx = x + 24, cy = y + 24;
    switch (a % AVATARS) {
    case 0: logo_draw(x + 4, y + 4, 40); break;
    case 1:                                         /* кот */
        gfx_disc(cx, cy + 4, 15, COLOR_ORANGE);
        for (int i = 0; i < 8; i++) { gfx_rect(cx - 14 + i, cy - 14 + i, 9 - i, 1, COLOR_ORANGE); gfx_rect(cx + 6, cy - 14 + i, 9 - i, 1, COLOR_ORANGE); }
        gfx_disc(cx - 6, cy + 1, 3, GREEN); gfx_disc(cx + 6, cy + 1, 3, GREEN);
        gfx_rect(cx - 1, cy + 7, 3, 2, LIGHTRED);
        gfx_line(cx - 16, cy + 8, cx - 5, cy + 9, BLACK); gfx_line(cx + 5, cy + 9, cx + 16, cy + 8, BLACK);
        break;
    case 2:                                         /* робот */
        gfx_rect(cx - 13, cy - 10, 26, 24, DARKGRAY);
        gfx_rect(cx - 9, cy - 4, 6, 6, LIGHTCYAN); gfx_rect(cx + 3, cy - 4, 6, 6, LIGHTCYAN);
        gfx_rect(cx - 7, cy + 7, 14, 3, BLACK);
        gfx_rect(cx - 1, cy - 18, 2, 8, BLACK); gfx_disc(cx, cy - 19, 3, RED);
        break;
    case 3:                                         /* ракета */
        gfx_rect(cx - 5, cy - 10, 10, 24, WHITE);
        for (int i = 0; i < 8; i++) gfx_rect(cx - i * 5 / 8, cy - 18 + i, i * 10 / 8 + 1, 1, RED);
        gfx_disc(cx, cy - 2, 3, LIGHTCYAN);
        gfx_rect(cx - 10, cy + 8, 5, 8, RED); gfx_rect(cx + 5, cy + 8, 5, 8, RED);
        gfx_rect(cx - 3, cy + 14, 6, 6, YELLOW);
        break;
    case 4:                                         /* смайлик */
        gfx_disc(cx, cy, 18, BLACK); gfx_disc(cx, cy, 17, YELLOW);
        gfx_disc(cx - 6, cy - 5, 3, BLACK); gfx_disc(cx + 6, cy - 5, 3, BLACK);
        for (int i = -8; i <= 8; i++) gfx_rect(cx + i, cy + 8 - (i * i) / 16, 1, 2, BLACK);
        break;
    case 5:                                         /* цветок */
        gfx_rect(cx - 1, cy + 4, 2, 18, GREEN);
        for (int k = 0; k < 6; k++) gfx_disc(cx + icos(k * 60) * 9 / 256, cy - 4 + isin(k * 60) * 9 / 256, 6, LIGHTRED);
        gfx_disc(cx, cy - 4, 5, YELLOW);
        break;
    case 6:                                         /* мяч */
        gfx_disc(cx, cy, 18, WHITE);
        gfx_disc(cx, cy, 6, BLACK);
        for (int k = 0; k < 5; k++) gfx_disc(cx + icos(k * 72 - 90) * 14 / 256, cy + isin(k * 72 - 90) * 14 / 256, 3, BLACK);
        break;
    case 7:                                         /* звезда */
        for (int r = 18; r > 0; r--)
            for (int k = 0; k < 5; k++) gfx_disc(cx + icos(k * 72 - 90) * (18 - r) / 256 * 1, cy + isin(k * 72 - 90) * (18 - r) / 256, r / 4 + 1, YELLOW);
        gfx_disc(cx, cy, 8, YELLOW);
        break;
    case 8:                                         /* привидение */
        gfx_disc(cx, cy - 4, 14, WHITE);
        gfx_rect(cx - 14, cy - 4, 28, 18, WHITE);
        for (int i = 0; i < 4; i++) gfx_disc(cx - 10 + i * 7, cy + 14, 3, bgc[8]);
        gfx_disc(cx - 5, cy - 6, 3, BLACK); gfx_disc(cx + 5, cy - 6, 3, BLACK);
        gfx_disc(cx, cy + 3, 3, BLACK);
        break;
    }
}

/* ------------------------------------------------------------
   Вход в графике: когда Runix сразу открывает рабочий стол.
   Вверх/вниз (или Tab) — другой пользователь, наберите пароль,
   Enter — войти. Без пароля — просто Enter.
   ------------------------------------------------------------ */
static void login_field(int x, int y, int w, const char *s, int active)
{
    gfx_rect(x, y, w, 14, WHITE);
    gfx_frame(x, y, w, 14, active ? BLUE : DARKGRAY);
    gfx_text(x + 4, y + 3, s, BLACK);
    if (active) gfx_rect(x + 4 + gfx_tw(s), y + 3, 2, 8, BLUE);
}

void login_graphics(void)
{
    load();
    vga_graphics(fs_setting_get(SET_THEME) % THEMES);
    sysfont_load();                             /* сглаженный шрифт Runix — уже на экране входа */
    int sel = 0, n = 0, wrong = 0, stage = 1;           /* stage 2 — второй пароль (3.3), 3 — код с телефона (4.5: раньше его спрашивал только текстовый вход) */
    const char *pwhy = "";                              /* wrong == 2: почему родители не пускают */
    char pass[32];
    while (key_ready()) getkey();
    for (;;) {
        int W = SCREEN_W, H = SCREEN_H, bw = 380, bh = 170, x = (W - bw) / 2, y = (H - bh) / 2;
        desk_lock_background();                                                             /* фон (Settings > Display) */
        gfx_rect(x + 4, y + 4, bw, bh, BLACK);                                              /* тень */
        gfx_rect(x, y, bw, bh, LIGHTGRAY);
        gfx_rect(x, y, bw, 14, BLUE);
        gfx_text(x + 6, y + 3, T("Runix login"), WHITE);
        struct user *u = &users[sel];
        gfx_rect(x + 14, y + 30, 52, 52, BLACK);
        avatar_draw(avatar_of_name(u->name), x + 16, y + 32);
        gfx_text(x + 84, y + 26, T("User:"), BLACK);
        login_field(x + 84, y + 38, 280, u->name[0] ? u->name : "admin", 0);
        if (user_n > 1) gfx_text(x + 84, y + 56, T("Up/Down - other user"), DARKGRAY);
        gfx_text(x + 84, y + 72, stage == 3 ? T("Code from the phone:") : stage == 2 ? T("Second password:") : T("Password:"), BLACK);
        char stars[32];
        int k;
        for (k = 0; k < n && k < 26; k++) stars[k] = '*';
        stars[k] = 0;
        login_field(x + 84, y + 84, 280, stars, 1);
        int wait = login_wait();
        if (wait) {                                                         /* (4.5) */
            char ws[90];
            ksprintf(ws, "%s", T("Too many mistakes. Wait"));
            gfx_rect(x + 82, y + 103, 284, 14, RED);
            gfx_text_fit(x + 86, y + 106, ws, WHITE, 232, 1);
            ksprintf(ws, "%d:%02d", wait / 60, wait % 60);
            gfx_text(x + 324, y + 106, ws, WHITE);
        } else if (wrong) {                                                 /* заметно: красная плашка */
            gfx_rect(x + 82, y + 103, 284, 14, wrong == 2 ? MAGENTA : RED);
            gfx_text_fit(x + 86, y + 106, wrong == 2 ? T(pwhy) : T("Wrong password. Try again."), WHITE, 278, 1);
        } else gfx_text(x + 84, y + 106, stage == 3 ? "" : stage == 2 ? T("Now the second password, press Enter") : u->has_pass ? T("Type the password, press Enter") : T("No password: just press Enter"), DARKGRAY);
        gfx_button(x + 84, y + 126, 80, 16, T("Log in"), GREEN);
        char s[40];
        ksprintf(s, "Runix %s \"%s\"", T(RUNIX_VERSION), T(RUNIX_ELEMENT));
        gfx_text(x + 6, y + bh - 12, s, DARKGRAY);
        struct datetime t;
        rtc_read(&t);
        ksprintf(s, "%02d:%02d", t.hour, t.min);
        gfx_rect(W - 52, 4, 46, 12, BLACK);
        gfx_text(W - 48, 6, s, WHITE);
        gfx_show();
        for (int i = 0; i < 50 && !key_ready(); i++) sleep_ms(20);   /* раз в секунду — обновить часы */
        if (!key_ready()) continue;
        int c = getkey();
        if (login_wait() && c != KEY_UP && c != KEY_DOWN && c != '\t') { n = 0; continue; }
        if (c == '\n') {
            pass[n] = 0;
            struct user *su = &users[sel];
            int okp = 0, two = su->has_pass && su->strong2[0], code = su->has_pass && totp_on(su->name);
            if (stage == 1 ? login_try(pw_ok(su, pass), !two && !code) : stage == 3 ? login_try(totp_check(su->name, pass), !two) : login_try(pw2_ok(su, pass), 1)) {
                int next = stage == 1 && code ? 3 : stage != 2 && two ? 2 : 0;
                if (!next) okp = 1;
                else { stage = next; n = 0; wrong = 0; }
            } else { wrong = 1; n = 0; stage = 1; }         /* неверно — с самого начала */
            if (okp) {
                const char *why;
                if (users[sel].admin || parental_login_ok(users[sel].name, &why)) break;
                wrong = 2; n = 0; stage = 1; pwhy = why;   /* (3.3) родители не разрешают */
            }
        }
        else if ((c == KEY_UP || c == KEY_DOWN || c == '\t') && user_n > 1 && stage == 1) {
            sel = (sel + (c == KEY_UP ? user_n - 1 : 1)) % user_n;
            n = 0; wrong = 0;
        }
        else if (c == KEY_ESC && stage > 1) { stage = 1; n = 0; }
        else if (c == '\b') { if (n) n--; }
        else if (c >= ' ' && c < 127 && n < 30) { pass[n++] = c; wrong = 0; }
    }
    sound_fx(880, 60);
    become(&users[sel]);
}

/* Пользователь — до первого входа (например, при старте) — главный */
static void ensure(void) { if (!logged_in) { load(); become(&users[0]); } }

/* ------------------------------------------------------------
   Команды
   ------------------------------------------------------------ */
static void err(const char *s) { set_color(LIGHTRED, BLACK); kprintf("%s\n", s); shell_set_color(0); }

void cmd_whoami(char *arg)
{
    (void)arg;
    ensure();
    kprintf("%s (user number %d, %s)\n", user_name()[0] ? user_name() : "(no name)", user_uid(),
            user_is_admin() ? "administrator" : "normal user");
    if (user_name()[0]) kprintf("Home folder: /home/%s\n", user_name());
}

void cmd_users(char *arg)
{
    (void)arg;
    ensure();
    load();
    kprintf("NR  NAME             ROLE           PASSWORD\n");
    for (int i = 0; i < user_n; i++) {
        struct user *u = &users[i];
        set_color(u->uid == user_uid() ? LIGHTGREEN : LIGHTGRAY, BLACK);
        kprintf("%2d  %s", u->uid, u->name[0] ? u->name : "(no name)");
        for (int k = strlen(u->name[0] ? u->name : "(no name)"); k < 17; k++) putch(' ');
        kprintf("%s  %s%s\n", u->admin ? "administrator" : "user         ", u->has_pass ? "yes" : "no ",
                u->uid == user_uid() ? "   <- you" : "");
    }
    shell_set_color(0);
}

static int name_ok(const char *n)
{
    int l = strlen(n);
    if (l < 1 || l > 15) return 0;
    for (const char *p = n; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_'))
            return 0;
    return 1;
}

/* Спросить пароль дважды: 1 — ок (пустой — без пароля) */
static char new_pass[32];
static int ask_pass(struct user *u)
{
    char a[32], b[32];
    kprintf("Password for %s (empty = no password): ", u->name);
    shell_read_line(a, 30, 2);
    if (!a[0]) { u->has_pass = 0; return 1; }
    kprintf("Repeat the password: ");
    shell_read_line(b, 30, 1);
    if (strcmp(a, b) != 0) { err("Passwords do not match."); return 0; }
    u->has_pass = 1;
    u->hash = 0;                        /* старый 16-битный отпечаток больше не пишем */
    pw_make(a, u->strong);
    ksprintf(new_pass, "%s", a); wipe(a, sizeof a); wipe(b, sizeof b);                        /* (4.1) для homelock: новый пароль для ключа папки */
    return 1;
}

void cmd_useradd(char *arg)
{
    ensure();
    if (!fs_ready()) { err("No disk."); return; }
    if (!user_is_admin()) { err("Only the administrator can add users."); return; }
    if (!arg[0]) { kprintf("Usage: useradd NAME\n"); return; }
    if (!name_ok(arg)) { err("Name: 1..15 letters, digits or _."); return; }
    load();
    if (find_user(arg) || strcmp(arg, "system") == 0 || strcmp(arg, "everyone") == 0) { err("This user already exists."); return; }
    if (user_n == USERS_MAX) { err("Too many users."); return; }
    struct user u;
    memset(&u, 0, sizeof(u));
    memcpy(u.name, arg, strlen(arg));
    u.uid = 2;
    for (int i = 0; i < user_n; i++) if (users[i].uid >= u.uid && users[i].uid != GUEST_UID) u.uid = users[i].uid + 1;
    if (!ask_pass(&u)) return;
    users[user_n++] = u;
    if (!save()) { err("Can not write /etc/passwd."); return; }
    char home[40];
    ksprintf(home, "/home/%s", u.name);
    u32 sz;
    if (fs_stat(home, &sz) != 2 && fs_mkdir(home)) fs_set_owner(home, u.uid);
    set_color(LIGHTGREEN, BLACK);
    kprintf("User %s added (number %d). Home folder: %s\n", u.name, u.uid, home);
    kprintf("To work as %s: su %s\n", u.name, u.name);
    shell_set_color(0);
}

void cmd_userdel(char *arg)
{
    ensure();
    if (!user_is_admin()) { err("Only the administrator can remove users."); return; }
    load();
    struct user *u = find_user(arg);
    if (!arg[0] || !u) { err("No such user. Usage: userdel NAME (see users)"); return; }
    if (u->uid == 1) { err("The administrator can not be removed."); return; }
    if (u->uid == user_uid()) { err("You can not remove yourself."); return; }
    int i = u - users;
    memmove(&users[i], &users[i + 1], (user_n - i - 1) * sizeof(users[0]));
    user_n--;
    if (!save()) { err("Can not write /etc/passwd."); return; }
    kprintf("User %s removed. Their files in /home/%s stay.\n", arg, arg);
}

void cmd_su(char *arg)
{
    if (tu_on() >= 0) { err("su works at the computer itself; over the network log in as that user."); return; }   /* (4.3) */
    ensure();
    load();
    struct user *u = arg[0] ? find_user(arg) : &users[0];
    if (!u) { err("No such user (see users)."); return; }
    if (!user_is_admin() && !check_password(u)) { shell_set_color(0); return; }
    become(u);
    kprintf("Now you are %s.\n", u->name[0] ? u->name : "the administrator");
}

void cmd_logout(char *arg)
{
    (void)arg;
    if (tu_on() >= 0) return;                   /* (4.3) по сети — выход делает сама сессия */
    screen_clear();
    logged_in = 0;
    login();
}

/* passwd для обычного пользователя (главный — в login.c) */
int users_passwd(void)
{
    ensure();
    if (user_uid() == 1) return 0;
    load();
    struct user *u = find_user(user_name());
    if (!u) return 1;
    if (u->has_pass) {
        kprintf("Current password: ");
        char old[32];
        shell_read_line(old, 30, 1);
        if (login_wait() || !login_try(pw_ok(u, old), 1)) { err("Wrong password."); return 1; }
    }
    if (!ask_pass(u)) return 1;
    if (save()) { set_color(LIGHTGREEN, BLACK); kprintf("Password saved.\n"); home_rewrap(u->name, u->has_pass ? new_pass : ""); }
    wipe(new_pass, sizeof(new_pass));
    shell_set_color(0);
    return 1;
}

/* chown ИМЯ ПУТЬ — отдать файл или папку другому хозяину */
void cmd_chown(char *arg)
{
    ensure();
    if (!user_is_admin()) { err("Only the administrator can change owners."); return; }
    char *path = arg;
    while (*path && *path != ' ') path++;
    if (*path) *path++ = 0;
    while (*path == ' ') path++;
    if (!arg[0] || !path[0]) { kprintf("Usage: chown USER PATH   (USER: a name, system or everyone)\n"); return; }
    load();
    int uid;
    struct user *u = find_user(arg);
    if (u) uid = u->uid;
    else if (strcmp(arg, "system") == 0) uid = OWNER_SYSTEM;
    else if (strcmp(arg, "everyone") == 0) uid = OWNER_PUBLIC;
    else { err("No such user (see users)."); return; }
    if (!fs_set_owner(path, uid)) { set_color(LIGHTRED, BLACK); kprintf("chown: %s.\n", fs_error()); shell_set_color(0); return; }
    kprintf("%s now belongs to %s.\n", path, user_name_of(uid));
}

/* Имя и пароль могли поменяться (команда clean): прочитать заново */
void users_refresh(void)
{
    logged_in = 0;
    ensure();
}

/* Для экрана блокировки (saver.c) */
int user_has_password(void)
{
    ensure();
    load();
    for (int i = 0; i < user_n; i++) if (users[i].uid == user_uid()) return users[i].has_pass;
    return 0;
}

int user_check_password(const char *pass)
{
    load();
    for (int i = 0; i < user_n; i++)
        if (users[i].uid == user_uid()) return !login_wait() && login_try(pw_ok(&users[i], pass), !users[i].strong2[0]);
    return 0;
}

/* (3.5) Runix Server: вход на страницу управления. Только администратор с паролем.
   Если у него есть второй пароль — "первый второй" через пробел */
static int check_user(const char *name, const char *pass, int need_admin);
static u32 cu_ip;                                   /* (4.3) с какого адреса входят (для кода с телефона) */
/* (4.3) код с телефона по сети: «пароль123456». Браузер шлёт пароль с каждым запросом, а код
   живёт 30 секунд, — поэтому адрес, с которого вошли с кодом, 12 часов помним: дальше хватает пароля */
static struct { u32 ip, until; int uid; } trusted[8];
static int totp_net(struct user *u, const char *pass, char *plain)
{
    int l = strlen(pass);
    if (l >= 64) return 0;
    memcpy(plain, pass, l + 1);
    if (!totp_on(u->name)) return 1;
    u32 now = timer_ticks() / TIMER_HZ;
    if (l > 6) {
        char c[8]; memcpy(c, pass + l - 6, 7);
        char t[64]; memcpy(t, pass, l - 6); t[l - 6] = 0;
        if (totp_check(u->name, c) && pw_ok(u, t)) {
            memcpy(plain, t, l - 5);
            if (cu_ip) { int k = 0; for (int i = 0; i < 8; i++) { if (trusted[i].ip == cu_ip && trusted[i].uid == u->uid) { k = i; break; } if (trusted[i].until < trusted[k].until) k = i; }
                trusted[k].ip = cu_ip; trusted[k].uid = u->uid; trusted[k].until = now + 12 * 3600; }
            return 1;
        }
    }
    for (int i = 0; i < 8; i++) if (cu_ip && trusted[i].ip == cu_ip && trusted[i].uid == u->uid && trusted[i].until > now) {
        if (l > 6) { char t[64]; memcpy(t, pass, l - 6); t[l - 6] = 0; if (pw_ok(u, t)) { memcpy(plain, t, l - 5); return 1; } }
        return 1;                                   /* пароль без кода — проверит check_user */
    }
    return 0;
}
/* (4.3) защита от подбора пароля по сети: 5 неверных с одного адреса — 15 минут не пускаем (и в журнал сервера) */
static struct { u32 ip, fails, until; } guard[16];
int users_net_check(u32 ip, const char *name, const char *pass, int need_admin)
{
    u32 now = timer_ticks() / TIMER_HZ;
    int k = -1, old = 0;
    if (ip) {
        for (int i = 0; i < 16; i++) { if (guard[i].ip == ip) { k = i; break; } if (guard[i].until < guard[old].until) old = i; }
        if (k >= 0 && guard[k].until > now) return 0;
    }
    cu_ip = ip;
    int ok = check_user(name, pass, need_admin);
    cu_ip = 0;
    if (!ip) return ok;
    if (ok) { if (k >= 0) guard[k].ip = guard[k].fails = guard[k].until = 0; return ok; }
    if (k < 0) { k = old; guard[k].ip = ip; guard[k].fails = 0; guard[k].until = now; }
    if (++guard[k].fails >= 5) {
        guard[k].fails = 0; guard[k].until = now + 15 * 60;
        char a[20], m[80]; ip_to_str(ip, a);
        ksprintf(m, "login: 5 wrong passwords from %s - blocked for 15 min", a);
        klog(m);                                     /* (журнал ядра: log; server.c — в модуле, отсюда не позвать) */
    } else guard[k].until = now;                     /* не заблокирован: until — когда была ошибка */
    return 0;
}
int user_is_admin_name(const char *name)
{
    load();
    struct user *u = find_user(name);
    if (!u && (!name[0] || !strcmp(name, "admin"))) for (int i = 0; i < user_n; i++) if (users[i].uid == 1) u = &users[i];
    return u && u->admin;
}
int users_check_admin(const char *name, const char *pass) { return check_user(name, pass, 1); }
int users_check_any(const char *name, const char *pass) { return check_user(name, pass, 0); }   /* (4.3) почтовый сервер: любой пользователь */
static int check_user1(const char *name, const char *pass, int need_admin);
static int check_user(const char *name, const char *pass, int need_admin) { pw_net = 1; int ok = check_user1(name, pass, need_admin); pw_net = 0; return ok; }
static int check_user1(const char *name, const char *pass, int need_admin)
{
    load();
    struct user *u = find_user(name);
    if (!u && (!name[0] || !strcmp(name, "admin")))     /* главный пользователь без имени — входит как "admin" */
        for (int i = 0; i < user_n; i++) if (users[i].uid == 1) u = &users[i];
    if (!u || (need_admin && !u->admin) || !u->has_pass) return 0;
    char plain[64];
    if (!totp_net(u, pass, plain)) return 0;        /* (4.3) код с телефона */
    pass = plain;
    if (!u->strong2[0]) return pw_ok(u, pass);
    char a[64];
    int l = strlen(pass);
    if (l >= (int)sizeof a) return 0;
    for (int i = 1; i < l; i++) if (pass[i] == ' ') {
        memcpy(a, pass, i); a[i] = 0;
        if (pw_ok(u, a) && pw2_ok(u, pass + i + 1)) return 1;
    }
    return 0;
}
int users_admin_with_password(void)
{
    load();
    for (int i = 0; i < user_n; i++) if (users[i].admin && users[i].has_pass) return 1;
    return 0;
}

/* (3.3) для parental.c */
int users_exists(const char *name) { load(); return find_user(name) != 0; }
int users_is_admin_name(const char *name) { load(); struct user *u = find_user(name); return u && u->admin; }

/* (3.3) второй пароль текущего пользователя */
int user_has_second(void)
{
    ensure();
    load();
    for (int i = 0; i < user_n; i++) if (users[i].uid == user_uid()) return users[i].has_pass && users[i].strong2[0];
    return 0;
}
int user_check_second(const char *pass)
{
    load();
    for (int i = 0; i < user_n; i++) if (users[i].uid == user_uid()) return !users[i].strong2[0] || (!login_wait() && login_try(pw2_ok(&users[i], pass), 1));
    return 0;
}
/* задать (pass) или убрать (0) второй пароль пользователя uid */
int users_set_second(int uid, const char *pass)
{
    load();
    for (int i = 0; i < user_n; i++) if (users[i].uid == uid) {
        if (pass && pass[0]) pw_make(pass, users[i].strong2); else users[i].strong2[0] = 0;
        return save_shadow2();
    }
    return 0;
}

/* passwd2 — второй пароль: добавить, поменять или убрать */
void cmd_passwd2(char *arg)
{
    (void)arg;
    ensure();
    load();
    struct user *u = 0;
    for (int i = 0; i < user_n; i++) if (users[i].uid == user_uid()) u = &users[i];
    if (!u || u->uid == GUEST_UID) { err(Tt("The guest can not have passwords.")); return; }
    if (!u->has_pass) { err(Tt("First set the first password: passwd")); return; }
    char a[32], b[32];
    kprintf("%s", Tt("First password: "));
    shell_read_line(a, 30, 1);
    if (!pw_ok(u, a)) { err(Tt("Wrong password.")); return; }
    int had = u->strong2[0] != 0;
    if (had) {
        kprintf("%s", Tt("Current second password: "));
        shell_read_line(b, 30, 1);
        if (!pw_verify(b, u->strong2)) { err(Tt("Wrong second password.")); return; }
    }
    kprintf("%s", had ? Tt("New second password (empty = remove it): ") : Tt("New second password: "));
    shell_read_line(b, 30, 1);
    if (!b[0]) {
        if (!had) { kprintf("%s\n", Tt("Nothing changed.")); return; }
        if (!users_set_second(u->uid, 0)) { err(Tt("Can not write /etc/shadow2.")); return; }
        set_color(YELLOW, BLACK); kprintf("%s\n", Tt("The second password is removed: now only the first one.")); shell_set_color(0);
        return;
    }
    if (!strcmp(a, b)) { err(Tt("The second password must be different from the first.")); return; }
    char c[32];
    kprintf("%s", Tt("Repeat the second password: "));
    shell_read_line(c, 30, 1);
    if (strcmp(b, c)) { err(Tt("Passwords do not match.")); return; }
    if (!users_set_second(u->uid, b)) { err(Tt("Can not write /etc/shadow2.")); return; }
    set_color(LIGHTGREEN, BLACK);
    kprintf("%s\n", Tt("Second password saved. Now Runix asks for both passwords."));
    shell_set_color(0);
}

/* ------------------------------------------------------------
   (с 3.0) пароль главного пользователя: login.c (passwd)
   ------------------------------------------------------------ */
int users_set_main_password(const char *pass)
{
    load();
    users[0].has_pass = 1;
    pw_make(pass, users[0].strong);
    if (!save_shadow()) return 0;
    home_rewrap(users[0].name, pass);                   /* (4.1) */
    u8 *s = fs_setting_ptr(0);
    s[SET_PASS_SET] = 1;
    drop_legacy_main();
    return 1;
}
int users_check_main(const char *pass) { load(); int ok = !login_wait() && login_try(pw_ok(&users[0], pass), 1); wipe(hk_pass, sizeof(hk_pass)); hk_name[0] = 0; return ok; }

/* guest on | guest off — гостевой вход без пароля */
void cmd_guest(char *arg)
{
    ensure();
    while (*arg == ' ') arg++;
    u32 sz;
    if (!strcmp(arg, "on") || !strcmp(arg, "off")) {
        if (!user_is_admin()) { err("Only the administrator can do this."); return; }
        fs_set_user(user_uid(), 1);
        if (arg[1] == 'n') fs_write_file("/etc/guest", "on\n", 3); else fs_remove("/etc/guest");
        fs_set_user(user_uid(), user_is_admin());
    } else if (arg[0]) { kprintf("Usage: guest on | guest off\n"); return; }
    kprintf("Guest login: %s. No password; your files are closed to the guest; an empty home each time.\n",
            fs_stat("/etc/guest", &sz) == 1 ? "on" : "off");
}

/* (3.3) Системный файл (/sys, /etc, /bin...) — только с паролем администратора.
   1 — можно. Пароля нет — спросить "точно?". */
int admin_confirm(const char *path)
{
    if (!sys_path_protected(path, 1)) return 1;
    if (!user_is_admin()) { shell_set_color(LIGHTRED); kprintf("%s\n", Tt("Only the administrator can change system files.")); shell_set_color(0); return 0; }
    shell_set_color(YELLOW);
    kprintf(Tt("%s is a system file: changing it can break Runix."), path);
    kprintf("\n");
    shell_set_color(0);
    char b[32];
    if (!user_has_password()) {
        kprintf("%s", Tt("Are you sure? (yes/no): "));
        shell_read_line(b, 8, 0);
        char u[16];
        runix_to_utf8(b, u, sizeof u);                         /* русские буквы Runix -> UTF-8 */
        return !strcmp(b, "yes") || !strcmp(b, "y") || !strcmp(u, "да");
    }
    kprintf("%s", Tt("Administrator password: "));
    shell_read_line(b, 30, 1);
    if (user_check_password(b)) {
        if (!user_has_second()) return 1;
        kprintf("%s", Tt("Second password: "));             /* (3.3) вторая ступень */
        shell_read_line(b, 30, 1);
        if (user_check_second(b)) return 1;
        shell_set_color(LIGHTRED); kprintf("%s\n", Tt("Wrong second password.")); shell_set_color(0);
        sfx_lose();
        return 0;
    }
    shell_set_color(LIGHTRED); kprintf("%s\n", Tt("Wrong password.")); shell_set_color(0);
    sfx_lose();
    return 0;
}
