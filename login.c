/* ============================================================
   login.c — окно "Welcome to Runix!", вход по паролю, passwd.

   Пароль не хранится как есть — хранится "отпечаток" (хеш):
   h = 5381, затем для каждой буквы h = h*33 + буква (16 бит).
   Формула та же, что в Runix v0.8, поэтому пароль, заданный
   в одной версии, подходит и в другой. Защита учебная!
   ============================================================ */
#include "runix.h"

u16 hash_str(const char *s)
{
    u16 h = 5381;
    while (*s) h = (u16)(h * 33 + (u8)*s++);
    return h;
}

/* ------------------------------------------------------------
   Окно приветствия (текстовый режим): синий фон, серое окно
   с двойной рамкой, тень и кнопка OK
   ------------------------------------------------------------ */
void welcome_window(void)
{
    const u8 blue = WHITE | (BLUE << 4), win = BLACK | (LIGHTGRAY << 4);
    screen_cursor_visible(0);
    for (int y = 0; y < 25; y++)
        for (int x = 0; x < 80; x++) screen_put(x, y, ' ', blue);
    /* окно 56x12 с тенью; слева — логотип, справа — текст */
    const int L = 12, R = 67, T0 = 6, B0 = 17;
    for (int y = T0 + 1; y <= B0 + 1; y++) { screen_put(R + 1, y, ' ', 0); screen_put(R + 2, y, ' ', 0); } /* тень */
    for (int x = L + 2; x <= R + 2; x++) screen_put(x, B0 + 1, ' ', 0);
    for (int y = T0; y <= B0; y++)
        for (int x = L; x <= R; x++) {
            char c = ' ';
            int top = y == T0, bottom = y == B0, left = x == L, right = x == R;
            if ((top || bottom) && (left || right))      /* ╔ ╗ ╚ ╝ */
                c = (char)(top ? (left ? 0xC9 : 0xBB) : (left ? 0xC8 : 0xBC));
            else if (top || bottom) c = (char)0xCD;     /* ═ */
            else if (left || right) c = (char)0xBA;     /* ║ */
            screen_put(x, y, c, win);
        }
    logo_text(L + 3, T0 + 2, LIGHTGRAY);
    const char *lines[4] = { "Welcome to Runix!", "A tiny operating system", "with a kernel written in C.", "Version " RUNIX_VERSION };
    const int rows[4] = { 8, 10, 11, 13 };
    for (int i = 0; i < 4; i++) {
        int x = 33;
        u8 attr = i == 0 ? (BLUE | (LIGHTGRAY << 4)) : i == 3 ? (DARKGRAY | (LIGHTGRAY << 4)) : win;
        for (const char *p = lines[i]; *p; p++) screen_put(x++, rows[i], *p, attr);
    }
    const char *ok = "[   OK   ]";
    for (int i = 0; ok[i]; i++) screen_put(41 + i, 15, ok[i], WHITE | (GREEN << 4));
    sound_fx(523, 100);
    int k;
    do k = getkey(); while (k != '\n' && k != ' ');
    for (int i = 0; ok[i]; i++) screen_put(41 + i, 15, ok[i], WHITE | (BLACK << 4));
    sleep_ms(150);
    screen_cursor_visible(1);
    screen_clear();
}

/* Вход в систему (login) — теперь в users.c: пользователей может быть несколько */

/* Спросить новый пароль дважды. 1 — сохранили */
static int ask_new_password(void)
{
    char a[32], b[32];
    kprintf("New password (empty = no password): ");
    shell_read_line(a, 30, 2);
    if (!a[0]) {
        fs_setting_set(SET_PASS_SET, 0);
        if (user_has_second()) { users_set_second(1, 0); kprintf("%s\n", Tt("The second password is removed too.")); }   /* (3.3) без первого второго не бывает */
        return 1;
    }
    kprintf("Repeat new password: ");
    shell_read_line(b, 30, 1);
    if (strcmp(a, b) != 0) {
        set_color(LIGHTRED, BLACK);
        kprintf("Passwords do not match.\n");
        return 0;
    }
    if (!users_set_main_password(a)) { set_color(LIGHTRED, BLACK); kprintf("Can not write /etc/shadow.\n"); return 0; }
    return 1;
}

void cmd_passwd(char *arg)
{
    (void)arg;
    if (users_passwd()) return;             /* не главный пользователь — его пароль в /etc/passwd */
    if (fs_setting_get(SET_PASS_SET) == 1) {
        char old[32];
        kprintf("Current password: ");
        shell_read_line(old, 30, 1);
        if (!users_check_main(old)) {
            set_color(LIGHTRED, BLACK);
            kprintf("Wrong password.\n");
            shell_set_color(0);
            return;
        }
    }
    if (ask_new_password()) {
        set_color(LIGHTGREEN, BLACK);
        kprintf("Password settings saved.\n");
    }
    shell_set_color(0);
}
