/* ============================================================
   runix.h — общий заголовок ядра Runix.
   Здесь типы и список функций, которыми пользуются разные файлы.

   У нас нет стандартной библиотеки C (printf, strlen и т.п.):
   ядро работает на "голом" компьютере, где ничего этого нет.
   Поэтому всё нужное мы пишем сами (lib.c).
   ============================================================ */
#ifndef RUNIX_H
#define RUNIX_H

#include <stdarg.h>     /* это не библиотека, а возможности самого
                           компилятора: функции с "..." */

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef signed int     i32;

#ifdef DISTRO                             /* своя система на базе Runix: distro.conf -> tools/distro.py -> distro.h */
#include "distro.h"
#endif
#define RUNIX_BASE    "4.6-NV"             /* версия самого Runix */
#ifndef RUNIX_VERSION
#define RUNIX_VERSION RUNIX_BASE
#define RUNIX_DATE    "31.12.2026"        /* дата выпуска */
/* (с 3.3) у каждой версии — имя химического элемента: номер версии без точки = атомный номер
   (3.3 — 33 мышьяк, 3.4 — 34 селен ... 11.8 — 118 оганесон). Перевод — в lang_ru.txt */
#define RUNIX_ELEMENT "Palladium"
#define RUNIX_SYMBOL  "Pd"
#define RUNIX_AUTHOR  "Runix"
#endif
#ifndef DISTRO_UPDATE_URL
#define DISTRO_UPDATE_URL "https://runix-os.org/repo/"
#endif
#ifndef DISTRO_HOST
#define DISTRO_HOST "runix"               /* имя компьютера и приглашение консоли */
#endif
#ifdef DISTRO_OWN_KEY
int sign_check_store(const void *data, int len, const unsigned char *sig, int slen);
#else
#define sign_check_store sign_check
#endif
#ifdef __x86_64__
#define RUNIX_BITS    "64-bit"
#else
#define RUNIX_BITS    "32-bit"
#endif

/* Сведения от загрузчика (boot.asm кладёт их по адресу 0x500).
   Читаем ассемблерной вставкой: иначе новый GCC думает, что
   по "странному" адресу 0x504 ничего нет, и ругается. */
static inline unsigned int boot_mem_kb(void)
{
    unsigned int v;
    __asm__ volatile("movl 0x504, %0" : "=r"(v));
    return v;
}
static inline unsigned char boot_drive(void)
{
    unsigned char v;
    __asm__ volatile("movb 0x500, %0" : "=q"(v));
    return v;
}
/* Ядро читает их один раз (страница 0 потом пропадёт — paging.c) */
extern u32 boot_mem_saved;
extern u8  boot_drive_saved;
extern u32 boot_rsdp_saved;
extern u32 himem_start_mb, himem_mb, himem_total_mb;   /* (4.3) total — вся память выше 4 ГБ (сервер: до 512 ГБ и больше) */
u32 mem_total_mb(void);
int fw_allow(u32 src, u16 port);
u16 net_app_last_sport(void); u16 net_app_port(void); int net_app_reply(u32 dst, u16 dport, const void *data, int len);   /* (4.3) net.c */
int disk_smart(u8 *out); int ahci_smart(u8 *out); int nvme_health(u8 *out);   /* (4.3) здоровье диска */   /* (4.3) firewall.c */
void cmd_firewall(char *a);
int users_net_check(u32 ip, const char *name, const char *pass, int need_admin);   /* (4.3) users.c: пароль по сети, с защитой от подбора */
extern u32 net_rx_kb, net_tx_kb;   /* (4.3) net.c: трафик, КБ */          /* (с 3.1) память выше 4 ГБ (UEFI), в МБ; 0 — нет */                  /* (с 3.1) от загрузчика UEFI: где "RSD PTR " (0 — нет) */
#define BOOT_MEM_KB  boot_mem_saved
#define BOOT_DRIVE   boot_drive_saved

/* Цвета текстового режима */
enum {
    BLACK, BLUE, GREEN, CYAN, RED, MAGENTA, BROWN, LIGHTGRAY,
    DARKGRAY, LIGHTBLUE, LIGHTGREEN, LIGHTCYAN, LIGHTRED, PINK,
    YELLOW, WHITE
};

/* ---- порты ввода-вывода (через них говорим с устройствами) ---- */
static inline void outb(u16 port, u8 v)  { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port)); }
static inline void outw(u16 port, u16 v) { __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(port)); }
static inline u8 inb(u16 port) {
    u8 v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline u16 inw(u16 port) {
    u16 v;
    __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void outl(u16 port, u32 v) { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(port)); }
static inline u32 inl(u16 port) {
    u32 v;
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void halt(void)       { __asm__ volatile("hlt"); }
static inline void irq_on(void)     { __asm__ volatile("sti"); }
static inline void irq_off(void)    { __asm__ volatile("cli"); }

/* ---- lib.c: строки и печать ---- */
int   strlen(const char *s);
int   strcmp(const char *a, const char *b);
int   strncmp(const char *a, const char *b, int n);
int   memcmp(const void *a, const void *b, u32 n);
void *memset(void *d, int v, u32 n);
void *memcpy(void *d, const void *s, u32 n);
void *memmove(void *d, const void *s, u32 n);
int   atoi(const char *s, int *ok);
void  kprintf(const char *fmt, ...);
void  kvprintf(const char *fmt, va_list ap);
/* (3.4) ksprintf сама узнаёт размер буфера (если компилятор его видит: char buf[N],
   поле структуры) и обрезает текст, а не портит память. Размер неизвестен — как раньше. */
void  ksprintf_n(char *buf, unsigned long size, const char *fmt, ...);
#define ksprintf(buf, ...) ksprintf_n((buf), __builtin_object_size((buf), 1), __VA_ARGS__)
extern int ksprintf_cut;                     /* сколько раз пришлось обрезать (для проверки) */

/* ---- screen.c: текстовый экран 80x25 ---- */
void screen_init(void);
void screen_clear(void);
void putch(char c);
void puts(const char *s);
void set_color(u8 fg, u8 bg);
u8   get_color(void);
void screen_put(int x, int y, char c, u8 attr); /* буква прямо в клетку */
void screen_cursor(int x, int y);               /* мигающий курсор */

/* ---- idt.c: прерывания ---- */
#ifdef __x86_64__
struct regs {                                   /* 64-битное ядро (arch64/entry64.asm): имена — как у 32 бит */
    unsigned long r15, r14, r13, r12, r11, r10, r9, r8;
    unsigned long edi, esi, ebp, ebx, edx, ecx, eax;
    unsigned long int_no, err_code;
    unsigned long eip, cs, eflags, useresp, ss; /* кладёт процессор (в 64 битах — всегда со стеком) */
};
#else
struct regs {
    u32 gs, fs, es, ds;                         /* push в isr_common */
    u32 edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax; /* pusha */
    u32 int_no, err_code;                       /* из заглушки */
    u32 eip, cs, eflags;                        /* кладёт процессор */
};
#endif
typedef void (*irq_handler_t)(struct regs *r);
void idt_init(void);
void irq_install(int irq, irq_handler_t h);
extern volatile u32 irq_count[16];

/* ---- timer.c: таймер, 100 тиков в секунду ---- */
#define TIMER_HZ 100
void timer_init(void);
u32  timer_ticks(void);
void sleep_ms(u32 ms);

/* ---- keyboard.c ---- */
/* особые клавиши (обычные приходят как буквы ASCII) */
#define KEY_UP     0x80
#define KEY_DOWN   0x81
#define KEY_LEFT   0x82
#define KEY_RIGHT  0x83
#define KEY_HOME   0x84
#define KEY_END    0x85
#define KEY_DELETE 0x86
#define KEY_PGUP   0x87
#define KEY_PGDN   0x88
#define KEY_LANG   0x8F
#define KEY_WHEEL_UP   0x9C  /* колесо мыши */
#define KEY_WHEEL_DOWN 0x9D
#define KEY_MAXIMIZE 0x9E    /* F11 или Ctrl+Up: развернуть окно */
#define KEY_SNAP_L 0x99      /* Ctrl+Left: окно — в левую половину экрана */
#define KEY_SNAP_R 0x9A      /* Ctrl+Right: в правую */
#define KEY_SNAP_D 0x9B      /* Ctrl+Down: вернуть как было */
#define KEY_PRTSC  0x9F      /* PrintScreen: снимок экрана */
#define KEY_ALTTAB 0x96      /* Alt+Tab: следующее окно */
#define KEY_ALT_UP 0x97      /* Alt отпустили: выбрать окно */
void kbd_inject(u8 k);     /* переключили раскладку (Ctrl+Пробел) */
#define KEY_WS1    0x8A     /* F1..F4 — рабочий стол 1..4, F5 — перенести окно на следующий */
#define KEY_WS5    0x8E
#define KEY_NOTES  0x1C     /* F12: центр уведомлений (0xB0 — не русская буква) */
#define KEY_F8     0x1D     /* F8 при загрузке: меню восстановления */
#define KEY_REC    0x1E     /* F9: запись экрана в MP4 (gifrec.c, h264enc.c) */
/* (Shift+F9 — запись в GIF: Shift проверяет desk.c; коды 0xA0..0xFF — все буквы) */
#define KEY_CLIPHIST 0x7F   /* (4.3) Win+V: история буфера обмена */
#define KEY_SAY    0x1F     /* (3.6) F7: Руни читает вслух текст из буфера обмена */
#define KEY_VOICE  0x98     /* (3.4) F6: голосовая команда (0x98 — не буква и не Shift+клавиша) */
#define KEY_MENU   0x89     /* F10 или клавиша меню: "правая кнопка мыши" */
#define KEY_SHIFT  0x10     /* стрелка с Shift: KEY_UP | KEY_SHIFT = 0x90 */

/* ---- clip.c: буфер обмена (Ctrl+C / Ctrl+V) ---- */
#define CLIP_MAX 8192
void clip_set(const char *text, int len);
const char *clip_text(int *len);
void clip_set_file(const char *path);       /* "скопирован файл" (окно Files) */
const char *clip_file(void);
void cmd_copy(char *arg);
int  trash_put(const char *path);            /* 1 — в корзину, 2 — стёрто, 0 — ошибка */
void cmd_trash(char *arg);
int  trash_empty_all(void);
int  in_trash(const char *path);
int  shell_confirm(const char *question);   /* y — да */
int  macfs_size(const char *path);
int  macfs_read_at(const char *path, u32 off, void *buf, int len);   /* модуль: кусок файла в общей папке Mac (путь без /mac) */
int  macfs_write_at(const char *path, u32 off, const void *buf, int len, int create);
int  desk_confirm(const char *question);    /* вопрос в окне на столе */
extern u32 desk_ask_until;                      /* (4.7) до этого тика ждать ответа, потом — "нет"; 0 — ждать сколько угодно */
int  desk_ask(const char *title, const char *question, const char *yes, const char *no, int warn);   /* (4.3) свои кнопки; warn — знак ⚠ */
void desk_urchin_icon(int x, int y, int w, int h);   /* (4.3) морской ёж */
void desk_warn(const char *title, const char *text);   /* предупреждение с кнопкой OK */
void users_refresh(void);
void trash_path(char *out);
int  trash_count(void);
extern volatile int trash_version;
int  file_copy(const char *from, const char *to);
void cmd_cp(char *arg);
void cmd_paste(char *arg);
#define KEY_ESC    27
#define letter_key(k) ((unsigned)(k) - 0xA0u < 0x60u)   /* (4.5) буква не из ASCII: кириллица или со значком */
void keyboard_init(void);
int  getkey(void);          /* ждать клавишу */
int  key_ready(void);       /* есть ли нажатая клавиша */
int  key_ready_for(int task);

/* ---- rtc.c: часы компьютера ---- */
struct datetime { int sec, min, hour, day, month, year; };
void rtc_read(struct datetime *t);
void rtc_write(const struct datetime *t);
int  net_ntp(u32 server, u32 *secs1900);

/* ---- clock.c: часы, точное время, будильник ---- */
#define SET_TZ         36    /* часовой пояс: четверти часа + 64 */
#define SET_TZ_SET     37
#define SET_ALARM_ON   38
#define SET_ALARM_H    39
#define SET_ALARM_M    40
void clock_start(void);
#define SET_DIRTY      41    /* 1 — система работает (не снята — значит, была авария) */
extern int safe_mode;        /* безопасный режим (recovery.c) */
int  boot_menu(int asked);
void reboot_menu_keep(void); /* перезагрузка, после которой снова будет меню */
void cmd_fsck(char *arg);
void cmd_memtest(char *arg);
int  clock_ringing(void);
void clock_draw(int x, int y, int w, int h);
void clock_click(int x, int y);
int  clock_key(int k);
void cmd_clock(char *arg);
void cmd_alarm(char *arg);
int  user_has_password(void);
int  login_wait(void);                          /* (4.5) users.c: сколько секунд ждать после 5 неверных паролей */
int  login_try(int ok, int last);
int  user_check_password(const char *pass);
void user_sudo(int on);                         /* (4.3) debsrv.c: sudo */
int  user_exists(const char *name);
int  user_uid_of(const char *name);
void perm_load(void);                           /* (4.3) debsrv.c: права и группы */
int  perm_write_ok(const char *abs);
int  perm_read_ok(const char *abs, int owner);
int  perm_member(const char *user, const char *group);
int  svc_held(const char *name);
int  net_static_get(u32 *ip, u32 *mask, u32 *gw, u32 *dns);
void ipv6_info(void);
int  proxy_port(const char *host);             /* (4.3) обратный прокси: /etc/proxy.conf */
void proxy_pass(int port, char *req, int len, int (*w)(const void *, int), int secure);
void tcp_aux(int on); int http_raw(const char *host, u16 port, int tls, const u8 *req, int rlen, u8 *out, int max);
                          /* (4.3) второе соединение той же задачи (прокси) */
void cmd_chmod(char *a); void cmd_chgrp(char *a); void cmd_groupadd(char *a); void cmd_groupdel(char *a);
void cmd_usermod(char *a); void cmd_gpasswd(char *a); void cmd_groups(char *a); void cmd_id(char *a);
void cmd_sudo(char *a); void cmd_ipconf(char *a); void cmd_ping6(char *a); void cmd_proxy(char *a); void cmd_timedatectl(char *a); void cmd_totp(char *a); void cmd_raid(char *a); void raid_boot(void); int user_is_admin_name(const char *name); int user_task_as(int t, const char *name); void fs_task_user(int t, int uid, int admin); void prog_service(int t); int trash_autoclean(void); u32 clock_utc_now(void); u32 task_get_esp0(void); void task_set_esp0(u32 esp0); void tcp_aux_release(void); extern int in_panic; int rjs_render(const char *path, const char *target, char **out); int prog_task_bg(void); void cmd_https(char *a); extern int https_reload;
int  totp_on(const char *user); int totp_check(const char *user, const char *code); int totp_split(const char *user, char *pass); int totp_setup(const char *user);
u32  clock_utc_now(void);
void lock_screen(void);
void cmd_lock(char *arg);

/* ---- shell.c и calc.c ---- */
void shell_run(void);
int  calc_eval(const char *s, char *out, const char **err);   /* out — не меньше 40 байт */
void calc_set_degrees(int on);
int  calc_get_degrees(void);

/* ---- floppy.c: дисковод ---- */
int  floppy_init(void);
int  floppy_read(u32 lba, void *buf);           /* 1 — получилось */
int  floppy_write(u32 lba, const void *buf);

/* ---- fs.c: файлы и папки (RunixFS2) ---- */
#define FILE_MAX    262144   /* самый большой файл (256 КБ) */
/* Большие буферы лежат не в переменных ядра, а в отдельной области памяти
   8..12 МБ (программы живут в 4..8 МБ): каждому — свой кусок BIG(n). */
#define BIG_BASE    0x800000
#define BIG_SIZE    0x44000
#define BIG(n)      (BIG_BASE + (n) * BIG_SIZE)
void big_lock(void); void big_unlock(void);      /* trash.c (4.5): BIG(0), BIG(1) — архив и копирование по очереди */
#define BIG_END     (BIG_BASE + 14 * BIG_SIZE)
/* занятые: 0,1 archive; 2 edit; 3 shell (и Руни); 4,5 каналы; 6 shell; 7 ruinst/Руни/Bluetooth; 8 xhci; 9 tcp; 10 httpd, tlss (копирование с 4.5 — в 1);
   11 web; 12 файл Просмотра картинок; 13: 0 lang, +0x10000 needs_window, +0x18000 аргументы для linux.c, +0x20000 превью Галереи */
/* (4.5) «клетка» (kguard.c): программа неизвестного автора и программы Linux видят только свою папку
   /home/ИМЯ/apps/ПРОГРАММА и файлы, которые им дали в команде; интернет — если человек разрешил.
   Её память — сразу за BIG_END (16 КБ, проверка памяти их не трогает) */
struct cage { u8 on, net, rights; char name[29]; char args[220]; };
enum { CR_VAR = 1, CR_FILES = 2, CR_NET = 4, CR_ALL = 0x80 };   /* права (tools/ruxsign.py) */
#define CAGE       ((struct cage *)BIG_END)          /* по задаче (TASK_MAX) */
#define CAGE_ASK   ((char *)BIG_END + 0x2000)        /* разрешение перед запуском: путь (128) и байт «интернет» */
#define CAGE_LIST  ((u8 *)BIG_END + 0x2100)          /* /sys/rux.sig: подписанный список встроенных программ (до 2 КБ) */
#define CAGE_SCR   ((u8 *)BIG_END + 0x2900)          /* 4 КБ: черновик для хеша .rux */
#define CAGE_CWD(t) ((char *)BIG_END + 0x4000 + (t) * FS_PATH_MAX)   /* (4.5) из какой папки запустили: от неё считаем файлы, названные в команде */
#define CAGE_MEM   0x5000                            /* дальше — WEB_IMG_FILE (web.c, 256 КБ) до 0xC00000 */
int  rux_warn(const char *path);                 /* prog.c: перед запуском — 0, если человек отказался */
int  rux_signed(const char *path);               /* kguard.c (модуль) */
int  cage_ok(int t, const char *path, int write);
int  cage_dir(int t, char *out);
#define FS_PATH_MAX 128
struct fs_item { char name[48]; u32 size; int is_dir; int owner; };   /* имя — до 47 букв (с 2.7) */
#define OWNER_SYSTEM 0
#define OWNER_PUBLIC 255
#define FS_WEB_BIT   0x100        /* (4.3) в fs_item.owner: файл скачан с http-сайта (морской ёж) */
void fs_set_user(int uid, int admin);
int  fs_owner(const char *path);
int  fs_set_owner(const char *path, int uid);
int  fs_web_mark(const char *path);              /* (4.3) морской ёж: скачан с http-сайта (снять нельзя) */
int  fs_web_marked(const char *path);
int  web_url_unsafe(const char *u);              /* webmark.c */
void web_mark_download(const char *path, const char *u);
int  fs_init(void);
int  fs_ready(void);
const char *fs_error(void);                     /* текст последней ошибки */
const char *fs_cwd(void);                       /* текущая папка */
int  fs_chdir(const char *path);
int  fs_list(const char *path, struct fs_item *items, int max); /* -1 — ошибка */
int  fs_stat(const char *path, u32 *size);      /* 0 нет, 1 файл, 2 папка */
int  fs_read_file(const char *path, void *buf, int max);        /* размер или -1 */
int  fs_write_file(const char *path, const void *buf, int size);
int  fs_mkdir(const char *path);
int  fs_remove(const char *path);
int  fs_rename(const char *from, const char *to);
u32  fs_free_bytes(void);
u32  fs_total_bytes(void);

/* ---- edit.c ---- */
void edit_file(const char *path);

/* ---- vga.c: переключение текст <-> графика ---- */
extern int gfx_w, gfx_h;     /* размер экрана: 640x480 или 320x200 */
#define SCREEN_W     gfx_w
#define SCREEN_H     gfx_h
#define PANEL_H 16                                          /* высота панели (4.4: было 12) */
#define TASKBAR_Y    (gfx_h - (panel_vert == 1 ? 0 : PANEL_H))   /* низ рабочей области */
enum { ST_95 = 1, ST_AERO, ST_GNOME };
extern int gfx_style;                                       /* (4.7) особый вид: Windows 95, Frutiger Aero, Gnome */
#define RGBX(r, g, b) rgb_dither(r, g, b, 1, 1)             /* точный цвет (65 тысяч цветов) или ближайший из палитры */
void gfx_bevel(int x, int y, int w, int h, int down);
void gfx_gloss(int x, int y, int w, int h);
extern int gfx_square; extern u16 gfx_accent;               /* (4.4) единый стиль: gfx.c */
void gfx_round(int x, int y, int w, int h, int r, u16 c);
void gfx_shadow(int x, int y, int w, int h);
void gfx_box(int x, int y, int w, int h);
void gfx_card(int x, int y, int w, int h, const char *title);
void gfx_button(int x, int y, int w, int h, const char *s, u16 bg);
void gfx_switch(int x, int y, int on);
#define PANEL_VW     (panel_vert == 2 ? 40 : 64)                                 /* ширина панели сбоку */
#define WORK_W       (gfx_w - (panel_vert ? PANEL_VW : 0))   /* ширина рабочей области */
extern int panel_vert;       /* gfx.c: 1 — панель задач сбоку (слева или справа); 2 — полоса сверху и док слева (Gnome) */
#define COLOR_ORANGE 42      /* свой цвет в палитре */
#define COLOR_BG     254     /* "цвет фона стола в этой строке" */
#define TRANSPARENT  255     /* "прозрачный" для картинок */
#define COLOR_EXTRA  384     /* 384..508: ещё 125 цветов (5x5x5) для Paint */
#define COLOR_CUBE   512     /* 512..1842: куб 11x11x11 (1331 цвет) */
#define COLOR_GREY   1856    /* 1856..1919: 64 оттенка серого. Всего в палитре 2048 цветов */
u16 rgb_color(int r, int g, int b);
void gfx_aa_disc(int cx, int cy, int r, u16 c);                      /* (3.1) гладкий круг, всё в 1/256 точки */
void gfx_aa_line(int x0, int y0, int x1, int y1, int half, u16 c);  /* гладкая линия толщиной 2*half */
void gfx_aa_fill(int x, int y, int w, int h, int (*col)(int X, int Y, void *ctx), void *ctx);         /* gfx.c: ближайший из 2048 цветов */
void gfx_blend(int x, int y, u16 c, int a);  /* gfx.c: точка с прозрачностью 0..255 */
int  code_to_cp(int code);                   /* cyr.c: наш код буквы -> Юникод */

/* ---- ttf.c: шрифты TrueType (системный шрифт и шрифты сайтов) ---- */
struct ttf_face {
    const u8 *head, *cmap, *hhea, *hmtx, *loca, *glyf, *maxp, *cmapsub;
    u32 cmap_len, hmtx_len, loca_len, glyf_len;
    int upem, locfmt, nglyphs, nhm, asc, desc, cmapfmt;
};
struct ttf_gent { u32 off; u16 xs, code; u8 px, fid, w, h; signed char left, top; };   /* (4.5) code — символ Юникода */   /* готовая буква в кэше */
struct ttf_cache { struct ttf_gent *tab; u8 *pool, *work; u32 size, used; };
int  ttf_take(struct ttf_face *f, u32 tag, const u8 *p, u32 len);
int  ttf_finish(struct ttf_face *f);
int  ttf_parse(struct ttf_face *f, const u8 *d, int n);
int  ttf_gid(const struct ttf_face *f, u32 cp);
int  ttf_scale(const struct ttf_face *f, int px);
int  ttf_fs(int v, int S);
int  ttf_adv64(const struct ttf_face *f, int px, int gid);
void ttf_cache_init(struct ttf_cache *c, u8 *mem, u32 size);
void ttf_cache_clear(struct ttf_cache *c);
const struct ttf_gent *ttf_glyph(struct ttf_cache *c, const struct ttf_face *f, int fid, int px, int xs, int code);
void sysfont_load(void);                     /* /sys/font.ttf -> память 76..77 МБ */
#define UNI_MARK 0x02                         /* в строке: дальше — UTF-8 (uni.c, с 3.0) */
int  uni_ready(void);                        /* uni.c: шрифт Юникода загружен */
int  uni_text(int x, int y, const char *utf8, u16 c, int big);   /* нарисовать UTF-8; ширина в точках */
int  utf8_decode(const char *s, unsigned *out, int max);
void uni_from_utf8(const char *in, char *out, int max);         /* перевод -> коды или метка + UTF-8 */
int  uni_to_codes(const char *s, char *out, int max);
int  uni_width(const char *s, int big);
int  gfx_tw(const char *s);                    /* ширина надписи в точках (с Юникодом) */           /* для текстового режима; 0 — были буквы без замены */
int  sysfont_on(void);                       /* сглаженные буквы включены */
const struct ttf_face *sysfont_face(int which);  /* системный шрифт: 0 обычный, 1 жирный, 2 моноширинный (0 — не загружен) */
extern int sysfont_mono;                     /* sysfont.c: 1 — рисовать моноширинным (Терминал, код) */
void sysfont_char(int x, int y, int ch, u16 c, int cw, int chh, int bold);
/* Память выше 64 МБ ("верхняя"): если её не меньше 96 МБ, браузер берёт 64..96 МБ себе
   (шрифты 64..68, картинки 68..76, системный шрифт 76..77), а слот программ 56..60 МБ остаётся программам */
#define HIMEM_BASE   0x4000000
int  himem_ok(void);
int  paging_nx(void);                       /* (3.3) 1 — данные нельзя выполнять (NX, 64 бита) */                        /* paging.c: памяти >= 96 МБ */
#define WEB_FONT_MEM ((u8 *)(himem_ok() ? 0x4000000 : 0x3800000))   /* шрифты сайтов; без верхней памяти — 56..60 МБ (на Live CD там RAM-диск) */
u16 rgb_dither(int r, int g, int b, int x, int y);   /* то же с узором 4x4 — для картинок и переходов */
u16 rgb16(int r, int g, int b);                    /* (4.0) прямой цвет RGB565 (65 тысяч цветов; номера 0..2047 — палитра) */
u16 gfx_pal_of(u16 c);                             /* (4.0) цвет -> ближайший номер палитры (GIF, режим 320x200) */
extern int rgb16_on;                               /* (4.0) 1 — картинки и видео прямыми цветами */
/* Буферы большого экрана: 640x480 — 30..31.2 МБ; 800x600 и 1024x768
   (по 1.5 МБ) — 60..63 МБ, если памяти 64 МБ и больше */
#define HIRES_BACK   ((u16 *)0x1E00000)
#define HIRES_BG     ((u16 *)0x1EA0000)
#define BIGRES_BACK  ((u16 *)0x3C00000)
#define BIGRES_BG    ((u16 *)0x3D80000)
/* больше 1024x768 (нужно 128 МБ): 104..108.5 МБ — кадр, 99.5..104 МБ — фон стола в настоящем размере
   (до 1920x1200; кэш браузера — 96..99.5 МБ) */
#define HUGE_BACK    ((u16 *)0x6800000)
#define HUGE_BG      ((u16 *)0x6380000)
#define SET_WIDGETS_OFF 47  /* 1 — без виджетов; иначе биты: 2 часы, 4 календарь, 8 заметка выкл., 16 "компьютер" вкл. */
#define SET_RECENT     48    /* 48..52: последние программы (номер + 1) */
#define SET_RES      46    /* размер экрана: номер в таблице vga.c (0 — 640x480 ... 11 — 1920x1200), RES_AUTO — как окно */
#define RES_N        12
#define RES_AUTO     15
#define SET_SCALE    58    /* масштаб: 0 Авто, 1 100%, 2 125%, 3 150%, 4 175%, 5 200% */
#define SET_TZ_DST   59    /* летнее время: 0 нет, 1 как в Европе, 2 как в США */
#define SET_CITY     60    /* город из списка (clock.c, установка): номер + 1; 0 — не выбран */
#define SET_MOUSE_SPEED 62 /* скорость указателя: 0 Авто (по ширине экрана), 1..6 — 50, 75, 100, 150, 200, 300% */
#define SET_CLICK_OFF 63   /* 1 — без звука щелчка при каждом изменении (Настройки, Часы) */
#define SET_LIVE_OFF 64    /* 1 — обои не двигаются (без "живых обоев") */
#define SET_AUTOBK_DAY 65  /* день месяца последней автокопии на Mac (0 — ещё не было) */
#define SET_WIDGETS2 66    /* ещё виджеты: бит 1 — "Биткоин" */
#define SET_NIGHT    61    /* 1 — "ночной режим": тёмные окна сами с 20:00 до 7:00 */
u16 *vga_hires_bg(void);
int  vga_set_res(int r);                    /* сменить размер экрана; 1 — получилось */
int  vga_res_ok(int r);
int  vga_size_ok(int w, int h);
int  vga_res_w(int r), vga_res_h(int r);
int  vga_auto_size(int *w, int *h);         /* "Авто": размер окна VirtualBox. 1 — знаем */
int  vga_set_size(int w, int h);
int  vga_cur_w(void), vga_cur_h(void);      /* настоящий размер экрана */
int  vmm_display_size(int *w, int *h);      /* vmmdev.c: какой размер просит VirtualBox */
int  mouse_speed_pct(void);                  /* mouse.c: скорость указателя сейчас, % */
int  wall_is_live(int n);                    /* wall.c: у этих обоев что-то движется */
void wall_live(int n, u32 ticks);            /* нарисовать движущееся поверх фона */
void vmm_mouse_enable(int on);               /* vmmdev.c: мышь без захвата */
int  vmm_mouse(int *x, int *y);              /* 1 — положение мыши от VirtualBox (0..65535) */
int  vmm_host_time(u32 *unix_sec);           /* 1 — время Mac (UTC, секунды с 1970) */
struct hgcm_parm { u32 type, a, b; };        /* 1 — число a; 4/5/6 — буфер: a размер, b адрес */
int  hgcm_connect(const char *service);      /* vmmdev.c: службы VirtualBox (HGCM) */
int  hgcm_call(int client, int fn, struct hgcm_parm *p, int n);
int  vbclip_get(char *out, int max);         /* буфер обмена VirtualBox: текст с Mac; -1 — выключен */
int  vbclip_put(const char *t, int len);
void vbclip_start(void);
struct city { const char *name, *country; signed char q; u8 dst; short lat, lon; const char *lang; };   /* q — пояс в четвертях часа, dst — летнее время (0 нет, 1 Европа, 2 США, 3 юг); lat/lon — градусы x10; lang — язык страны */
#define MAP_HALF 0x1C                          /* знак "нижняя половина клетки" (карта в установщике) */
#define MAP_UHALF 0x1D                         /* (3.3) "верхняя половина клетки" (Chip-8, игры) */
u32  clock_utc_now(void);                     /* clock.c: сейчас по UTC */
int  clock_city_offset(int c, u32 utc);      /* clock.c: смещение города от UTC (секунды, с летним временем) */
extern const struct city cities[];
extern const int city_count;
extern int city_version;                     /* растёт, когда выбрали другой город (погода перечитает) */
void clock_set_city(int c);                  /* clock.c: пояс, летнее время, погода */
void clock_host_sync(void);                  /* clock.c: часы = время Mac (VirtualBox) */
void clock_add(int min);                     /* clock.c: подвинуть часы на min минут */
int  nearest_city(int lat, int lon);          /* install.c: ближайший город (градусы x10) */
int  clock_auto(void);                       /* weather.c: сверить часы самим, когда есть сеть */
int  clock_sync(void);                       /* clock.c: сверить с сервером времени (NTP) */
void acpi_init(void);                        /* power.c: кнопка питания ACPI */
int  power_button(void);                     /* 1 — нажали кнопку питания (один раз) */
void desk_set_res(int r);
void desk_bigfont_changed(int was_big);
void cmd_res(char *arg);
extern int vga_safe;         /* безопасный режим: только 320x200 */
void vga_graphics(int theme);
void vga_text(void);
void vga_palette(int theme);
int  vga_is_graphics(void);
int  vga_hires(void);


/* ---- gfx.c: рисование ---- */
struct surface { u16 *p; int w, h; u8 *e; };
/* (4.7) 16,7 миллиона цветов. Точка — 2 байта, как раньше (номер палитры или RGB565), и третий байт в отдельном
   слое e: младшие биты красного (3), зелёного (2) и синего (3), сложенные (xor) с тем, что даёт сам RGB565.
   Поэтому e = 0 — "ровно как раньше", и код, который о слое не знает, работает. Цвет целиком: точка | e << 16.
   Слои — 12 МБ со 164 МБ, если памяти от 512 МБ: экран, фон стола, два кадра редактора снимков, обои */
#define DEEP_MB  12
#define DEEP_OK  (1 + BOOT_MEM_KB / 1024 >= 500)
#define DEEP_AT(i)  ((u8 *)0xA400000 + (i) * 0x240000)
u32  gfx_c24(int r, int g, int b);
void gfx_put(u16 *p, u32 c);                /* точка текущей поверхности */
void gfx_blit24(const u16 *src, const u8 *e, int sw, int sh, int x, int y, int w, int h);
extern struct surface screen;
const u8 *vga_font16(int ch);
void gfx_char16(int x, int y, char ch, u16 c);
void gfx_text16(int x, int y, const char *s, u16 c);
void gfx_dark(int on);                      /* тёмные окна: перекраска на время рисования */
int  gfx_dark_get(void);
void gfx_target(struct surface *s);
struct surface *gfx_current(void);
u16 *desk_scratch(void);
void desk_make_shortcut(const char *what, const char *label);
extern int bg_dirty;                    /* desk.c: фон со значками — нарисовать заново */
extern char desk_dir[];                 /* desk.c: папка стола */
extern int gfx_busy;                         /* указатель — часики (занят) */
void desk_file_icon(const char *name, int is_dir, int x, int y, int w, int h);
int  picture_thumb(const char *path, u16 *dst, int tw, int th, int *w, int *h);         /* куда рисовать (0 — экран) */
void gfx_offset(int dx, int dy);
void gfx_set_mode(int w, int h, u16 *buffer, u32 *fb);
void gfx_set_mode_scaled(int w, int h, int s, u16 *buffer, u32 *fb);   /* настоящий размер и масштаб (256 = 100%) */
int  gfx_phys_w(void), gfx_phys_h(void);    /* настоящий размер экрана (gfx_w/gfx_h — логический) */
void gfx_blend_px(u16 *p, u32 c, int a);    /* смешать точку буфера с цветом (a 0..255) */
void gfx_rrect(int x, int y, int w, int h, int r, u16 c);   /* скруглённый прямоугольник (значки) */
void gfx_vgrad(int x, int y, int w, int h, u16 c1, u16 c2);  /* переход цвета сверху вниз */
void gfx_glass(int x, int y, int w, int h, u16 c, u16 c2, int a);   /* (4.6) полупрозрачная заливка: переход c -> c2 слева направо, a 0..255 */
void gfx_darken(int x, int y, int w, int h, int a);          /* затемнить (тень), a 0..255 */
void gfx_corners_save(int x, int y, int w, int h, int r);    /* скруглённые углы окна: запомнить, что под ними */
void gfx_corners_restore(int top_only);                      /* ... и вернуть за краем дуги */
void gfx_zoom(int x, int y, int sx256, int sy256);   /* рисовать "в клетках": x -> x + клетка * sx / 256 (значки) */
void gfx_zoom_off(void);
int  gfx_zooming(void);
void gfx_blit8(const u8 *src, int sw, int sh, const u16 *map, int x, int y, int w, int h);
int  inflate(const u8 *src, int len, u8 *dst, int max);   /* inflate.c: распаковать deflate (без заголовка zlib) */
extern const char *inflate_error;
void gfx_blit16(const u16 *src, int sw, int sh, int x, int y, int w, int h);   /* картинка в цветах экрана, растянутая */   /* 8-битная картинка, растянутая */
int  gfx_scale(void);                       /* масштаб: 256 — 100%, 384 — 150% */
int  gfx_scaled(void);                      /* рисуем на экран с масштабом (не 100%) */
void gfx_blend_phys(int x, int y, u32 c, int a);   /* точка в настоящих координатах (чёткие буквы) */
void gfx_set_color(int i, int r, int g, int b);
void gfx_show(void);
void gfx_blank(void);
u16  gfx_bg_color(int y);
void gfx_rect(int x, int y, int w, int h, u32 c);
void gfx_frame(int x, int y, int w, int h, u16 c);
void gfx_pixel(int x, int y, u32 c);
void gfx_char(int x, int y, char ch, u16 c);
void gfx_text(int x, int y, const char *s, u16 c);
void gfx_text_fit(int x, int y, const char *s, u16 c, int maxw, int center);   /* не шире maxw (с 3.1) */
void gfx_text_shadow(int x, int y, const char *s, u16 c);
extern int gfx_plain;
void gfx_disc(int cx, int cy, int r, u16 c);
void gfx_ellipse(int cx, int cy, int rx, int ry, u16 c);
void gfx_line(int x0, int y0, int x1, int y1, u16 c);
void gfx_blit_scaled(struct surface *src, int x, int y, int w, int h, u16 transparent);
void gfx_copy(struct surface *dst, struct surface *src);
void gfx_cursor(int x, int y);
extern int gfx_magnify;                     /* (3.6) лупа: 0 — нет, 2 или 3 — во сколько раз (F8) */
void gfx_present(int mx, int my);
int  isqrt(int n);
int  isin(int deg);         /* sin * 256 */
int  icos(int deg);

/* ---- wall.c: обои ---- */
#define WALL_COUNT 14                 /* (4.4) + Рассвет, Море, Холмы, Дюны */
extern const char *wall_names[WALL_COUNT];
void wall_draw(int n);

/* ---- mouse.c ---- */
int  mouse_init(void);
int  mouse_boot(void);                  /* один раз при загрузке: мышь и тачпад (mouse.c) */
void mouse_watch(void);                 /* стол: нет мыши или тачпад сбросился — попробовать ещё */
const char *mouse_name(void);
int  mouse_get(int *x, int *y, int *buttons);   /* 1 — двигалась */
int  mouse_rel(int *dx, int *dy);               /* для игр: сдвиг с прошлого раза, вернёт кнопки */
u32  pwin_mouse_rel(int i);
void mouse_move(int dx, int dy);

/* ---- fs.c: настройки в секторе подписи (как в Runix v0.8) ---- */
#define SET_USER       8     /* 16 байт: имя пользователя */
#define SET_PASS_HASH  24    /* 2 байта: отпечаток пароля */
#define SET_PASS_SET   26
#define SET_COLOR      27
#define THEMES 17                             /* сколько тем (desk.c) */
#define SET_THEME      28
#define SET_SOUND_OFF  29
#define SET_WELCOME_OFF 30
#define SET_WALL       31
#define SET_SAVER      32    /* заставка: 0 Matrix, 1 Saturn, 2 выключена */
#define SET_SAVER_MIN  34    /* через сколько минут (0 — 2 минуты) */
#define SET_DISPLAY_OFF 35   /* выключить экран через (0 — 15 минут, 255 — никогда) */

/* ---- saver.c ---- */
enum { SAVER_MATRIX, SAVER_SATURN, SAVER_OFF };
int  saver_run(int kind, u32 off_at);     /* 1 — экран выключался */
int  saver_kind(void);
int  saver_minutes(void);
int  display_off_minutes(void);
void cmd_saver(char *arg);
void saver_draw(int x, int y, int w, int h);
void saver_click(int x, int y);
void vga_display(int on);
int  fs_setting_get(int offset);
void fs_setting_set(int offset, int value);
u8  *fs_setting_ptr(int offset);
void fs_settings_save(void);
int  fs_on_hard_disk(void);
int  disk_read(u32 lba, void *buf);
int  disk_write(u32 lba, const void *buf);

/* ---- ata.c: жёсткий диск ---- */
int  ata_init(void);
u32  ata_sectors(void);
int  ata_read(u32 lba, void *buf);
int  ata_read_n(u32 lba, u8 *b, int n);      /* (4.7) подряд n секторов */
int  ata_write(u32 lba, const void *buf);

/* ---- sound.c ---- */
int  sound_init(void);
int  sound_card(void);
int  sound_hda(void);
int  hda_init(void);                         /* hda.c: Intel HD Audio */
int  hda_present(void);
void hda_tone(int freq, int ms);
void hda_stop(void);
void hda_stream_start(void);
int  hda_stream_space(void);
void hda_stream_quiet(void);
void hda_stop(void);
void hda_stream_write(const short *lr, int frames);
void hda_pause(int on);
int  hda_playing(void);
int  wav_record(void);
int  hda_rec_start(void);                    /* hda.c: запись с микрофона */
int  hda_rec_read(short *lr, int max);
void hda_rec_stop(void);
void sound_note(int freq, int ms);
void sound_fx(int freq, int ms);
int  music_note(int freq, int ms);
int  music_pending(void);
void music_stop(void);
void sound_music(void);
void sfx_win(void);
void sfx_lose(void);

/* ---- games.c ---- */
void game_guess(void);
void game_snake(void);
void game_blocks(void);
void game_paddle(void);
void game_xo(void);
void game_piano(void);

/* ---- login.c ---- */
void welcome_window(void);
void login(void);
const char *user_name(void);
const char *user_name_of(int uid);
int  user_uid(void);
int  user_is_admin(void);
int  users_count(void);
int  users_passwd(void);
void cmd_whoami(char *arg);
void cmd_users(char *arg);
void cmd_useradd(char *arg);
void cmd_guest(char *arg);
void cmd_userdel(char *arg);
void cmd_su(char *arg);
void cmd_logout(char *arg);
void cmd_chown(char *arg);
void cmd_passwd(char *arg);
u16  hash_str(const char *s);
#define PW_LEN 112                              /* "$r2$соль$повторы$хеш" (pwhash.c, с 4.6) */
void wipe(void *p, unsigned long n);            /* стереть секрет: компилятор это не выбросит */
void kdf(const char *pass, int pl, const u8 *salt, int sl, u32 iter, u8 *out, int olen);   /* PBKDF2-HMAC-SHA256 */
u32  kdf_iter(void);                            /* сколько повторов по силам этому компьютеру (~0,3 с) */
int  pw_old(const char *stored);
extern int pw_net;
void pw_make(const char *pass, char out[PW_LEN]);
int  pw_verify(const char *pass, const char *stored);
int  users_set_main_password(const char *pass); /* пароль главного пользователя -> /etc/shadow */
int  users_check_main(const char *pass);
void fs_set_home(const char *name);
void lang_reload(void);
const char *Tt(const char *en);                 /* lang.c: перевод для текстовых экранов (или английский) */                         /* lang.c: перечитать перевод (пакет lang-XX) */
int  office_read_text(const char *path, char *out, int max);   /* office.c: .docx .odt .rtf -> текст (-1 — не такой файл) */
int  office_write_text(const char *path, const char *t, int len);
int  office_read_xlsx(const char *path, void (*set)(int r, int c, const char *v));
int  fs_journal_on(void);                       /* fs.c: журнал включён (жёсткий диск) */             /* чья домашняя папка своя (чужие закрыты) */

/* ---- install.c ---- */
void cmd_install(char *arg);

/* ---- клавиатура: что делать, пока ждём клавишу ---- */
extern void (*getkey_wait_hook)(void);

/* ---- shell.c: прочитать строку ---- */
void shell_read_line(char *line, int max, int secret);
int pw_strength(const char *p);   /* pwhash.c: 0 слабый, 1 средний, 2 надёжный */
void shell_exec_raw(char *line);        /* shell.c: строка без скриптов */
int  shell_capture(char *cmd, char *out, int max);
int  shell_is_long(const char *line);   /* shell.c: программа /bin или скрипт — Terminal запустит в своей задаче */
int  term_task(void);                   /* term.c: задача команды из окна Terminal (0 — нет) */
int  term_key_ready(void);
int  term_getkey(void);
int  term_interrupted(void);            /* нажали Ctrl+C (и сбросить) */
void prog_request_stop(int task);
void term_ansi(int op, int a, int b);
void screen_ansi_done(void);
int  screen_is_fb(void);                /* screen.c: консоль рисуется нами (1) или VGA текстом (0) */
int  code_plain(int c);                 /* cyr.c: буква со значком -> без значка (для текстового режима VGA) */            /* screen.c: программа кончилась — сбросить ANSI (и очистить экран, если она рисовала) */   /* term.c: коды ANSI в окне Terminal (H J K A B C D; S/s — экран программы) */
int  term_size(void);                   /* term.c: столбцов | строк << 16 (видимых) */
int  prog_owner(int task);              /* prog.c: поток -> задача его программы */       /* prog.c: программе задачи — завершиться (Ctrl+C) */
extern int shell_status;
int  script_wants(const char *line);    /* script.c: скрипты оболочки (с 2.7) */
void script_line(char *line);
int  script_run_file(const char *path, char *args);
void cmd_sh(char *arg);
const char *script_get(const char *name);
void script_set(const char *name, const char *val);
void shell_set_color(u8 c);
void screen_cursor_visible(int on);

/* ---- screen.c: перехват печати (для окна Terminal) ---- */
extern int serial_on; void serial_start(void); void serial_putch(char c); void serial_poll(void);   /* (4.7) log.c: консоль на COM1 */
extern void (*putch_hook)(char c);
extern void (*putch_capture)(char c);
extern int capture_task;
int  shell_stdin_read(char *buf, int max);     /* вход из канала |; -1 — канала нет */

/* ---- shell.c ---- */
void shell_exec(char *line);
int  prog_in_spawn(void);                       /* prog.c: идёт команда из программы (system) */

/* ---- desk.c: RuniDesk ---- */
struct app {
    const char *name;           /* подпись под иконкой */
    const char *title;          /* заголовок окна */
    int w, h;                   /* размер окна (0 — без окна, просто действие) */
    void (*icon)(void);         /* нарисовать иконку в картинке 32x24 */
    void (*open)(void);         /* окно открыли */
    void (*draw)(int x, int y, int w, int h); /* нарисовать содержимое */
    void (*click)(int x, int y);              /* щелчок (координаты внутри окна) */
    int  (*key)(int k);                       /* клавиша; 1 — "моя" */
    void (*drag)(int x, int y);               /* мышь тащат с нажатой кнопкой */
    void (*release)(void);                    /* кнопку отпустили */
    int  (*pen)(void);                        /* 1 — стрелки рисуют (Paint) */
};
enum { APP_CALC, APP_FILES, APP_PAINT, APP_CAL, APP_TERMINAL, APP_SETTINGS, APP_SYSTEM,
       APP_MONITOR, APP_UTIL, APP_WIFI, APP_CLOCK, APP_VIEWER, APP_TASKS, APP_STORE, APP_BROWSER, APP_READER, APP_WEATHER, APP_PLAYER, APP_NOTEPAD, APP_SHEET, APP_COMPOSER, APP_MAIL, APP_PROG0 = 74 /* окна программ — после всех иконок */ };
#define APP_LEARN (APP_PROG0 - 7)            /* (3.6) "Учёба" (модуль ext2/learn.c) */
#define APP_LAN   (APP_PROG0 - 6)            /* (3.6) "Передача файлов" (окно — в модуле ext2/lan.c) */
int  desk_has_window(int app);               /* (3.6) desk.c: такое окно открыто */
int  x2q(int op, int n, char *buf, const char *s);   /* (3.6) как x2, но без загрузки модуля и без сообщений */
#define APP_GALLERY (APP_PROG0 - 5)          /* Галерея (gallery.c, с 3.3) */
#define APP_RUNI  (APP_PROG0 - 4)            /* окно-чат Руни (runi.c, с 3.3) */
#define APP_VIDEO (APP_PROG0 - 3)            /* окно "Видео" (video.c) */
#define APP_TUBE  (APP_PROG0 - 2)            /* окно "YouTube" (tube.c) */
void desk_maximize_top(void);
void desk_set_app_size(int app, int w, int h);               /* развернуть верхнее окно / вернуть */
void desk_run(void);
void desk_open(int app);
void desk_redraw(void);
void fbcon_set(u32 *lfb, int w, int h);      /* screen.c: консоль в кадровом буфере (0 — выключить) */
int  fbcon_on(void);
void fbcon_snapshot(void);
void fbcon_hold(void);                          /* (4.1) VESA: консоль не рисует (экран у стола) */
extern int vga_vesa;                            /* (4.1) экран VESA от загрузчика (настоящий компьютер) */
void vga_vesa_boot(void);
int gma_present(void);                          /* (4.1) gma.c: Intel GMA 900/950/X3100/4500MHD */
const char *gma_name(int dev_id);
int gma_intel_old(int dev);
int gma_backlight_ok(void);
int gma_backlight_set(int pct);
int gma_backlight_get(void);
int gma_panel(int on);
void cmd_gma(char *arg);
int gma_monitor(void), gma_vga_on(void), gma_display(int mode);   /* (4.3) внешний монитор VGA */
void gma_display_boot(void), cmd_display(char *arg);
#define SET_DISPLAY 76      /* (4.3) монитор: 0 авто (оба), 1 оба, 2 только монитор, 3 только ноутбук */
void vga_vesa_start(void);
void vga_vesa_map(void);
int vga_vesa_w(void);
void vga_vesa_size(int w, int h);               /* (4.7) panelfit.c сменил размер экрана ноутбука */
int panel_fit(int op);
int vga_vesa_h(void);
u32 *vga_lfb(void);
#define APP_TEXTWIN (APP_PROG0 - 1)          /* окно консольной игры (textwin.c) */
extern int textwin_task;                     /* screen.c: задача игры в окне */
const u16 *textwin_cells(void);
void textwin_reset(void);
int  textwin_key_ready(void), textwin_getkey(void);
extern char textwin_title[24];
void textwin_start(const char *title, void (*game)(void));
int  textwin_running(void), textwin_finished(void);
void textwin_close(void);
void textwin_draw(int x, int y, int w, int h);
int  textwin_key(int k);
void term_click(int x, int y);                /* term.c: вкладки */
int  gifrec_start(int pw, int ph);           /* модуль: запись экрана в GIF */
void gifrec_frame(const u16 *buf, int pw, int ph);
int  gifrec_stop(const char *path, char *err);
int  gifrec_active(void), gifrec_full(void);
void gifrec_set_mp4(int on);                 /* модуль: F9 — MP4 (1) или GIF (0) */
void desk_bg_changed(void);
void desk_exit(void);
void desk_set_look(int theme, int wallpaper);
int  desk_theme(void);
int  desk_wallpaper(void);
int  desk_mouse_ok(void);
void desk_leave_graphics(void);
void desk_return_graphics(void);
void desk_flush(void);
void notify(const char *text);              /* всплывающее уведомление на столе */
extern int desk_undo_ready, desk_start_terminal;

/* ---- приложения (apps.c, paint.c, term.c) ---- */
void calc_draw(int x, int y, int w, int h);
void calc_click(int x, int y);
int  calc_key(int k);
void files_draw(int x, int y, int w, int h);
void files_click(int x, int y);
void cal_open(void);
void cal_draw(int x, int y, int w, int h);
void cal_click(int x, int y);
void set_draw(int x, int y, int w, int h);
void set_click(int x, int y);
void sys_draw(int x, int y, int w, int h);
void paint_open(void);
void paint_set_file(const char *path);
int  files_key(int k);
void files_open_path(const char *dir, const char *name);
int  files_path_at(int x, int y, char *path, int *is_dir);
void files_rclick(int x, int y, int sx, int sy);
int  desk_menu(const char **items, int n, int x, int y);    /* выбранный пункт или -1 */
extern int desk_prompt_hide;                 /* 1 — вводить звёздочками */
int  text_is_utf8(const char *s, int n);      /* uni.c: текст в UTF-8 (есть хоть одна не латинская буква) */
int  doc_read(const char *path, char *out, int max);              /* office.c: текст любого вида -> наши буквы */
int  doc_write(const char *path, const char *t, int len);
int  doc_locked(const char *path);
int  doc_unlock(const char *path, const char *pass, char *out, int max);
int  doc_lock_write(const char *path, const char *t, int len, const char *pass);
int  wlan_setup(int op, int i, const char *pass, char *out);       /* wlan.c: Wi-Fi в установщике */
int  desk_prompt(const char *title, char *buf, int max);     /* 1 — ввели, 0 — отмена */
void paint_draw(int x, int y, int w, int h);
void paint_click(int x, int y);
int  paint_key(int k);
void paint_drag(int x, int y);
void paint_release(void);
int  paint_pen(void);
void term_open(void);
void term_draw(int x, int y, int w, int h);
int  term_key(int k);

/* ---- pci.c ---- */
u32  pci_read(int dev, int reg);
void pci_write(int dev, int reg, u32 value);
int  pci_find(u16 vendor, u16 device);

/* ---- thermal.c (4.3): температура процессора ---- */
int  cpu_temp(void);                         /* °C или -1 — датчика нет */
int  cpu_temp_max(void);
int  cpu_temp_cached(void);                  /* для панели: раз в 2 секунды */
void cmd_temp(char *arg);
int  sensors_get(u32 *o, char *cpu_name, char *gpu_name);   /* (4.3) пакет «Датчики» */

/* ---- pcnet.c: сетевая карта ---- */
int  vnet_init(void); void vnet_mac(u8 *m); int vnet_send(const void *f, int len); int vnet_receive(void *f, int max);   /* (4.7) virtio.c: сеть и диск облака */
int  vdisk_init(void); u32 vdisk_sectors(void); int vdisk_read(u32 lba, void *b); int vdisk_write(u32 lba, const void *b, int flush);
extern int vio_busy;
void *nvme_mem(int *n); void *pcnet_mem(int *n); void *e1000_mem(int *n);   /* память карт, которых нет, — очередям VirtIO */
const char *disk_kind(void);                     /* ata.c: "IDE", "NVMe"... */
int  e1000_init(void);                   /* e1000.c: Intel PRO/1000 */
void e1000_mac(u8 *mac);
int  e1000_send(const void *frame, int len);
int  e1000_receive(void *frame, int max);
int  bcm_init(void);                     /* bcm.c: Broadcom BCM5906 (4.4) */
void bcm_mac(u8 *mac);
int  bcm_send(const void *frame, int len);
int  bcm_receive(void *frame, int max);
void bcm_stats(char *s, int n);
extern char bcm_diag[128];
const char *net_card_name(void);
void cmd_hwtest(char *arg);              /* (4.1) hwtest.c: отчёт для драйверов ноутбука */
void cmd_hwinfo(char *arg);              /* hwinfo.c: отчёт о железе */        /* net.c: какая сетевая карта */
int  pcnet_init(void);
void pcnet_mac(u8 *mac);
int  pcnet_send(const void *frame, int len);
int  pcnet_receive(void *frame, int max);

/* ---- net.c: сеть (адреса IP — в сетевом порядке байт) ---- */
int  net_init(void);
int  net_up(void);
void net_poll(void);
int  net_send_ip(u32 dst, u8 proto, const void *data, int len);
int  net_ping(u32 ip, int seq);
u32  dns_lookup(const char *name);
u32  str_to_ip(const char *s);
void ip_to_str(u32 ip, char *s);
void net_info(u8 *mac, u32 *ip, u32 *gw, u32 *mask, u32 *dns);
u32  net_my_ip(void);
int  net_local(void);                                    /* (3.4) сеть есть или хотя бы локальный адрес */
void net_app_bind(u16 port);                             /* (3.4) UDP для программ: свой порт (0 — отпустить) */
int  net_app_send(u32 dst, u16 port, const void *data, int len);   /* dst 0xFFFFFFFF — всем в своей сети */
int  net_app_recv(u32 *src, void *buf, int max);         /* пакет из очереди: длина или 0 */

/* ---- tcp.c ---- */
void tcp_input(u32 src, u8 *seg, int len);
int  tcp_sum_ok(u32 src, u32 dst, const u8 *seg, int len);   /* (4.5) контрольная сумма */
void tcp_tick(void);                            /* (4.5) повторить потерянное (зовёт net_poll) */
int  http_get(u32 ip, u16 port, const char *path, u8 *buf, int max);
#define HTTP_TRUNC 1                /* большой ответ — взять начало */
#define HTTP_TLS   2                /* https:// — через шифрование */
#define HTTP_BIG   4                /* большой файл: ответ сразу в buf (там max + 4 КБ места) */
extern const char *http_range;              /* "bytes=A-B" — запросить часть файла (ответ 206) */
extern volatile int http_expect;            /* (4.1) весь ответ в байтах (0 — неизвестно) */
extern u32 http_total;                      /* полный размер файла из Content-Range */
int http_fetch_range(u32 ip, u16 port, const char *host, const char *path, const char *range, u8 *buf, int max, int flags);
extern void (*http_progress)(int bytes);
extern const char *http_post;               /* tcp.c: данные формы для POST (0 — обычный GET) */   /* сколько уже пришло (для больших загрузок) */
int http_post_p(u32 ip, u16 port, const char *host, const char *path, const char *body, int len, const char *ctype, u8 *buf, int max, int flags);   /* (4.4) POST из своей задачи */
extern int http_post_len;                     /* (4.4) длина данных POST (-1 — строка) */
extern int http_last_status;
extern const char *http_post_type;            /* (4.4) Content-Type для POST (0 — форма) */
extern const char *http_post_hdrs;            /* (4.4) заголовки скрипта для POST */
int  http_fetch(u32 ip, u16 port, const char *host, const char *path, u8 *buf, int max, int flags);
int  http_fetch_p(u32 ip, u16 port, const char *host, const char *path, u8 *buf, int max, int flags, void (*progress)(int));
int  net_busy(void);                        /* tcp.c: соединение сейчас занято */
int  tcp_connect(u32 ip, u16 port);
int  tcp_write(const void *data, int len);
int  tcp_read(u8 *buf, int max, int timeout_ms);
void tcp_close(void);
int  tcp_accept(u16 port, int timeout_ms);
int  tcp_accept2(u16 port, u16 alt, int timeout_ms);
int  crypto_op(int op, u32 *a);              /* (4.3) ext: SYS_CRYPTO */
u16  tcp_port_now(void);
u32  tcp_peer_ip(void);   /* (4.3) 80 и 443 сразу: ответ — порт */
void tcp_finish(void);
int  tcp_trylock(void);
void tcp_lock_wait(void);                    /* (4.3) дождаться замка (TLS, загрузки) */
void tcp_unlisten(void);                     /* (4.3) перестать слушать порт */
void tcp_unlock(void);
void cmd_httpd(char *arg);
int  tls_connect(const char *host);
int  tls_connect_retry(const char *host, int (*reconnect)(void));   /* сайт не умеет x25519 — повтор с P-256/P-384 */
int  tls_write(const void *data, int len);
int  tls_read(u8 *buf, int max, int timeout_ms);
void tls_close(void);
int  tcp_side_now(void);                      /* (4.1) второе соединение (WebSocket браузера) */
int  tcp_side_mem(void *mem, int size);
void tcp_side(int on);
int  tcp_avail(void);
int  tls_side_mem(void *mem, int size);
int  tls_side_need(void);
int  tls_pending(void);
int  tls_try_read(u8 *buf, int max);
const char *tls_error(void);

/* ---- crypto.c ---- */
typedef unsigned long long u64;
struct sha256 { u32 h[8]; u64 len; u8 buf[64]; int n; };
struct aes128 { u8 rk[176]; };
struct aes256 { u8 rk[240]; };                 /* (4.6) */
void aes256_init(struct aes256 *a, const u8 key[32]);
void aes256_encrypt(const struct aes256 *a, const u8 in[16], u8 out[16]);
void aes256_decrypt(const struct aes256 *a, const u8 in[16], u8 out[16]);
void sha256_init(struct sha256 *c);
void sha256_update(struct sha256 *c, const void *data, int len);
void sha256_final(struct sha256 *c, u8 out[32]);
void sha256(const void *data, int len, u8 out[32]);
void hmac_sha256(const u8 *key, int klen, const void *data, int len, u8 out[32]);
void hkdf_extract(const u8 *salt, int slen, const u8 *ikm, int ilen, u8 out[32]);
void hkdf_expand_label(const u8 secret[32], const char *label, const u8 *ctx, int clen, u8 *out, int olen);
void x25519(u8 out[32], const u8 scalar[32], const u8 point[32]);
void x25519_base(u8 out[32], const u8 scalar[32]);
void aes128_init(struct aes128 *a, const u8 key[16]);
void aes128_encrypt(const struct aes128 *a, const u8 in[16], u8 out[16]);
void aes128_decrypt(const struct aes128 *a, const u8 in[16], u8 out[16]);   /* (3.3) */
/* wpa.c (3.3): защита Wi-Fi WPA2-PSK */
struct wpa_sta {
    u8 pmk[32], ptk[48], gtk[16], anonce[32], snonce[32], replay[8], aa[6], spa[6];
    int state, gtk_id, have_gtk, snonce_set, replay_ok;
    const char *error;
    const u8 *rsn;                                  /* описание защиты, которое ушло роутеру (0 — wpa_rsn_ie) */
};
extern const u8 wpa_rsn_ie[22];
void sha1(const void *d, int n, u8 out[20]);
void hmac_sha1(const u8 *key, int kl, const void *d, int n, u8 out[20]);
void wpa_pmk(const char *pass, const u8 *ssid, int sl, u8 pmk[32]);
void wpa_prf(const u8 *key, int kl, const char *label, const u8 *data, int dl, u8 *out, int ol);
void wpa_ptk(const u8 pmk[32], const u8 aa[6], const u8 spa[6], const u8 anonce[32], const u8 snonce[32], u8 ptk[48]);
int  aes_unwrap(const u8 kek[16], const u8 *in, int n, u8 *out);
int  ccmp_encrypt(const u8 tk[16], u64 pn, const u8 *hdr, int hl, const u8 *data, int len, int keyid, u8 *out);
int  ccmp_decrypt(const u8 tk[16], u8 *frame, int fl, int hl, u64 *pn_out);
void wpa_start(struct wpa_sta *s, const char *pass, const u8 *ssid, int sl, const u8 aa[6], const u8 spa[6]);
int  wpa_eapol_rx(struct wpa_sta *s, const u8 *f, int fl, u8 *out);
void aes_wrap(const u8 kek[16], const u8 *in, int n, u8 *out);
/* net.c (3.3): сеть через Wi-Fi и "сырой" провод */
int  net_raw_send(const void *f, int len);
int  net_raw_recv(void *f, int max);
int  net_raw_mac(u8 mac[6]);
void net_use_link(const char *name, const u8 mac[6], int (*s)(const void *, int), int (*r)(void *, int));
int  aes_gcm(const struct aes128 *a, const u8 iv[12], const u8 *aad, int alen,
             const u8 *in, u8 *out, int len, u8 tag[16], int enc);
void random_bytes(u8 *out, int len);
void net_random(void *out, int len);               /* (4.5) net.c: то же из ядра */
void sha512_384(const void *data, int len, u8 *out, int is384);
int  hash_any(int kind, const void *d, int len, u8 *out);
int  rsa_verify_pkcs1(const u8 *n, int nlen, const u8 *e, int elen, const u8 *sig, int slen, int hash_kind, const u8 *hash);
int  rsa_verify_pss(const u8 *n, int nlen, const u8 *e, int elen, const u8 *sig, int slen, int hash_kind, const u8 *mhash);
int  ecdsa_verify(int bytes, const u8 *qx, const u8 *qy, const u8 *rb, int rlen, const u8 *sb, int slen, const u8 *hash, int hl);
int  x509_verify(const u8 **certs, const int *lens, int n, const char *host);
int  x509_verify_server_sig(int scheme, const u8 *data, int dlen, const u8 *sig, int slen);
const char *x509_error(void);
extern int tls_check, tls_cert_ok;
void cmd_tlscheck(char *arg);

/* ---- ext.c: модуль ядра /sys/ext.bin (браузер, HTTPS, картинки, игры, установщик) ---- */
#define EXT_BASE  0x1C00000                 /* 28..30 МБ */
#define EXT_MAX   0x200000
#define EXT_MAGIC 0x54584552                /* "REXT" */
/* (3.6) второй модуль /sys/ext2.bin — JavaScript для браузера: с 128 МБ, до 4 МБ;
   грузится, когда странице нужен JavaScript (и памяти >= 160 МБ) */
#define EXT2_BASE  0x8000000
#define EXT2_MAX   0x400000
#define EXT2_MAGIC 0x32584552                /* "REX2" */
#define ATH_MAGIC 0x48544152                 /* "RATH": (4.4) модуль /sys/ath.bin — Wi-Fi Atheros */
#define ATH_BASE  0x4F40000                  /* 79.25 МБ (>= 96 МБ памяти): за словарём Brotli, до 0x4FA0000. НЕ 0x4D00000 — там таблицы браузера (RICH_TABLES) */
#define ATH_MAX   0x20000
int ath_call(int op, int n, char *buf);
int ath5k_known(u32 ven, u32 dev);           /* (4.4) эту Wi-Fi карту умеет ath.bin */      /* wifi.c: 0 — включить карту (buf: struct wradio **), 1 — что с ней */
#define ATH9_MAGIC 0x39544152                /* "RAT9": (4.5) модуль /sys/ath9.bin — Wi-Fi Atheros 802.11n (ath9k) */
#define ATH9_BASE  0xA000000                 /* 160..164 МБ, только при 320 МБ и больше (там память JavaScript начинается с 164 МБ, ext2/js.c) */
#define ATH9_MAX   0x80000
#define RTW88_MAX  0x100000                  /* (4.7) модуль /sys/rtw88.bin — Wi-Fi Realtek 802.11ac, вместо ath9.bin на том же месте */
#define RTW89_BASE 0xB000000                 /* (4.7) модули rtw89a/b/c.bin — Wi-Fi 6 Realtek: 176..188 МБ, при 500 МБ и больше и только когда такая карта есть (wifi_mb) */
#define RTW89_MAX  0x300000
#define IWX_MAX    0x100000                  /* (4.7) модули iwx.bin (Wi-Fi 6 Intel) и mwx.bin (MediaTek), на том же месте; его память — следующие 11 МБ */
#define IWX_PACK   (ATH9_BASE + 0x200000)    /* сжатая группа прошивок для него, до 2 МБ: модуль к этому времени уже распакован */
#define LAN_BASE   0xBC00000                 /* (4.7) модуль lan.bin — новые проводные карты: 188..190 МБ, при 500 МБ и больше и только когда такая карта есть */
#define LAN_MAX    0x100000                  /* за ним — его кольца и пакеты */
#define LAN_MEM_MAX 0x100000
#define IGPU_BASE  0xBE00000                 /* (4.7) модуль igpu.bin — видеокарты Intel HD, UHD, Iris: 190..191 МБ, при 500 МБ и больше и только когда такая карта есть */
#define IGPU_PA    (0x80000000u | 2 << 11)   /* она всегда на шине PCI 00:02.0 */
int igpu_card(void);                         /* wifi.c: есть ли она */
int radeon_card(u32 *pa);                    /* видеокарта AMD, которую умеет модуль radeon.bin (на том же месте, что igpu.bin); pa — где она */
long igpu_do(int op, long b);                /* igpumod.c; из ядра — kbd_op(KBD_PANEL, IG_..., b) */
enum { IG_LIGHT = 10, IG_LIGHTGET, IG_PANEL, IG_INFO, IG_DISPLAY };
struct lan_ops { int (*tx)(const u8 *f, int len); int (*rx)(u8 *f, int max); const char *name; u8 mac[6]; };   /* отдаёт модуль: rx 0 — пусто, -1 — испорченный пакет */
int lan_known(u32 id);                       /* wifi.c: эту карту (номер << 16 | производитель) умеет lan.bin */
int lan_card(u32 *pa);                       /* есть ли такая карта в компьютере, где она на шине PCI */
int wfw_read(const char *name, u8 *t, u32 max, int from); void *mod_load(const char *name, u32 at, u32 max, int n, const u8 *t);   /* wlan.c */
#define WL_BASE    0xC000000                 /* (4.7) закрытый драйвер Broadcom (wl/): 192..216 МБ, только 64 бита и только когда такая карта есть */
#define WL_MAX     0x1800000
#define WL_FILE    "hybrid-v35_64-nodebug-pcoem-6_30_223_271.tar.gz"      /* его качает хозяин с сайта Broadcom ("wifi driver"); размер и адрес: wlan.c, ext2 */
#define WL_KEPT    "broadcom-wl.tar.gz"      /* он же, когда хозяин принял лицензию: включается сам */
#define WL_LEN     2928541
u32 wifi_mb(void);                           /* wifi.c: сколько МБ после 176 МБ заняты под карту Wi-Fi 6 (12), новую проводную (14) или видеокарту Intel (15), 0 — нисколько; память JavaScript и Linux начинается за ними */
#define ATH9_USB   2880                      /* с этого сектора флешки Runix (между разделами) лежит ath9.bin: "RATH9BIN", длина, сборка, данные */
int ath9k_known(u32 ven, u32 dev);           /* wifi.c: эту карту умеет ath9.bin */
/* (4.7) прошивки и модули Wi-Fi (Intel, Realtek): на флешке — после раздела EFI, на диске — WFW_SECT секторов перед ним.
   Первые 4 КБ: "RUNIX-FW", с байта 32 — записи wfw_ent (tools/mkfw.py). Ищет и отдаёт модулю ядро: wlan.c, wfw_read */
#define WFW_SECT 4096
#define WFW_MAX  126
struct wfw_ent { char name[16]; u32 at, len, sum, build; };   /* at — в секторах от начала, sum: s = s * 31 + байт, build — 0 или сборка (модуль) */
#define WFW_BUF  (ATH9_BASE + 0x390000)         /* сюда ядро кладёт сжатую прошивку (до 448 КБ) */
int wifi_files(const char **n);                 /* wifi.c: какие файлы нужны карте этого компьютера: сколько (0..2), сначала модуль, потом прошивка */
struct wradio { const char *name; u8 mac[6]; int (*tx)(const u8 *f, int len); int (*rx)(u8 *f, int max, int *rssi); void (*channel)(int ch); int (*key)(const u8 *tk, const u8 *gtk, int gtk_id); const u8 *rsn; };   /* key — карта шифрует сама (Broadcom): отдать ей ключи */   /* радио: wlan.c и модули; rsn — что карта сама написала роутеру о защите (0 — wpa_rsn_ie) */
int js2(int op, int n, char *buf, const char *s);
int x2(int op, int n, char *buf, const char *s);    /* (3.6) остальное в модуле: 30 фильтр картинки, 40.. приложения, 100 голос; -1 — модуля нет */   /* 1 страница, 2 щелчок, 3 таймеры, 4 ввод в поле, 5 отправка формы */
extern int js2_live;                          /* у открытой страницы работает JavaScript */
#ifndef BUILD_ID
#define BUILD_ID 0
#endif
struct ext_api {
    void (*cmd_get)(char *), (*cmd_install)(char *), (*cmd_tlscheck)(char *);
    void (*game_blocks)(void), (*game_guess)(void), (*game_paddle)(void), (*game_piano)(void), (*game_snake)(void), (*game_xo)(void);
    int  (*image_decode)(const u8 *, int, u8 **, int *, int *, const char **);
    int  (*tls_connect)(const char *);
    int  (*tls_read)(u8 *, int, int);
    int  (*tls_write)(const void *, int);
    void (*tls_close)(void);
    void (*web_browser)(void), (*web_set_url)(const char *);
    void (*webw_draw)(int, int, int, int), (*webw_click)(int, int);
    int  (*webw_key)(int);
    void (*weather_draw)(int, int, int, int), (*weather_click)(int, int);
    int  (*weather_key)(int);
    int  (*screenshot_save)(const char *);
    int  (*image_gif_frames)(const u8 *, int, int (*)(const u8 *, int, int, int), const char **);
    void (*cmd_usbdisk)(char *);
    int  (*usbfs_mounted)(void);
    int  (*usbfs_list)(const char *, struct fs_item *, int);
    int  (*usbfs_stat)(const char *, u32 *);
    int  (*usbfs_read)(const char *, void *, int);
    int  (*usbfs_read_at)(const char *, u32, void *, int);
    int  (*usbfs_append)(const char *, const void *, int, int);
    int  (*usbfs_write)(const char *, const void *, int);
    int  (*usbfs_mkdir)(const char *);
    int  (*usbfs_remove)(const char *);
    const char *(*usbfs_error)(void);
    int  (*ehci_init)(void), (*ehci_disk_present)(void);
    u32  (*ehci_disk_sectors)(void);
    int  (*ehci_disk_read)(u32, int, void *), (*ehci_disk_write)(u32, int, const void *);
    const char *(*ehci_info)(void);
    int  (*xhci_init)(void), (*xhci_disk_present)(void);
    u32  (*xhci_disk_sectors)(void);
    int  (*xhci_disk_read)(u32, int, void *), (*xhci_disk_write)(u32, int, const void *);
    const char *(*xhci_info)(void);
    int  (*xhci_hid_count)(void);
    void (*player_draw)(int, int, int, int), (*player_click)(int, int);
    int  (*player_key)(int), (*player_busy)(void), (*wav_open)(const char *), (*wav_play)(void);
    void (*cmd_wav)(char *);
    void (*notepad_open)(const char *), (*notepad_draw)(int, int, int, int), (*notepad_click)(int, int), (*notepad_drag)(int, int);
    int  (*notepad_key)(int), (*notepad_ask_close)(void);
    int  (*png_save)(const char *, const u16 *, int, int);
    void (*cmd_update)(char *);
    int  (*macfs_available)(void), (*macfs_list)(const char *, struct fs_item *, int), (*macfs_stat)(const char *, u32 *);
    int  (*macfs_read)(const char *, void *, int), (*macfs_write)(const char *, const void *, int);
    int  (*macfs_read_at)(const char *, u32, void *, int), (*macfs_write_at)(const char *, u32, const void *, int, int);
    int  (*macfs_mkdir)(const char *), (*macfs_remove)(const char *);
    const char *(*macfs_error)(void);
    const char *(*notepad_path)(void);
    void (*fatfs_select)(int);
    void (*sheet_open)(const char *), (*sheet_draw)(int, int, int, int), (*sheet_click)(int, int);
    int  (*sheet_key)(int), (*sheet_modified)(void);
    void (*cmd_pdf)(char *), (*pdf_open)(const char *);
    void (*composer_draw)(int, int, int, int), (*composer_click)(int, int);
    int  (*composer_key)(int);
    void (*mail_draw)(int, int, int, int), (*mail_click)(int, int);
    int  (*mail_key)(int);
    int  (*web_fetch_big)(const char *, u8 **);
    int  (*update_check)(char *);
    void (*webw_hover)(int, int);
    int  (*webw_animating)(void);
    void (*notepad_tick)(void);
    void (*weather_widget_refresh)(void);
    int  (*clock_auto)(void);
    int  (*weather_widget_draw)(int, int, int);
    int  (*macclip_get)(char *, int), (*macclip_put)(const char *, int);
    void (*web_tick)(void);
    /* перенесены из ядра в модуль (место в ядре) */
    void (*cmd_ruinst)(char *);
    void (*store_draw)(int, int, int, int);
    void (*store_click)(int, int);
    int  (*store_key)(int);
    void (*calc_draw)(int, int, int, int);
    void (*calc_click)(int, int);
    int  (*calc_key)(int);
    int  (*calc_eval)(const char *, char *, const char **);
    int  (*calc_get_degrees)(void);
    void (*calc_set_degrees)(int);
    void (*cmd_httpd)(char *);
    void (*cmd_pack)(char *), (*cmd_unpack)(char *);
    int  (*pak_create)(const char *, const char *);
    void (*pak_default_dest)(const char *, char *);
    const char *(*pak_error)(void);
    int  (*pak_extract)(const char *, const char *, int, int);
    void (*cmd_radio)(char *);
    void (*cmdr_open)(void), (*cmdr_draw)(int, int, int, int), (*cmdr_click)(int, int);
    int  (*cmdr_key)(int);
    void (*extra_widgets_refresh)(void);
    int  (*extra_widget_draw)(int, int, int, int);
    int  (*extra_widgets_ok)(void);
    int  (*gifrec_start)(int, int);
    void (*gifrec_frame)(const u16 *, int, int);
    int  (*gifrec_stop)(const char *, char *);
    int  (*gifrec_active)(void), (*gifrec_full)(void);
    /* Paint и Просмотр — тоже в модуле */
    void (*paint_click)(int, int), (*paint_drag)(int, int), (*paint_draw)(int, int, int, int);
    int  (*paint_key)(int);
    void (*paint_open)(void);
    int  (*paint_pen)(void);
    void (*paint_release)(void), (*paint_set_file)(const char *);
    int  (*picture_copy)(const char *, u16 *, int, int *, int *);
    int  (*picture_decode)(const u8 *, int, u16 *, int, int, int *, int *, const char **);
    int  (*picture_sniff)(const u8 *, int);
    int  (*picture_thumb)(const char *, u16 *, int, int, int *, int *);
    int  (*viewer_animating)(void);
    void (*viewer_click)(int, int), (*viewer_draw)(int, int, int, int);
    int  (*viewer_key)(int);
    void (*viewer_open)(const char *);
    const char *(*viewer_path)(void);
    void (*video_open)(const char *), (*video_draw)(int, int, int, int), (*video_click)(int, int);
    int  (*video_key)(int), (*video_animating)(void);
    void (*video_open_url)(const char *);
    void (*tube_open)(void), (*tube_draw)(int, int, int, int), (*tube_click)(int, int);
    int  (*tube_key)(int);
    int  (*tls_connect_retry)(const char *, int (*)(void));
    const char *(*tls_error)(void);
    void (*video_closed)(void);
    int (*video_inline_on)(void);
    void (*video_inline_stop)(void);
    void (*gifrec_set_mp4)(int);
    void (*web_mem_lend)(int);
    int (*web_mem_lent_get)(void);
    void (*cmd_git)(char *);                    /* (с 3.1) git.c */
    void (*cmd_print)(char *);                  /* (с 3.1) print.c */
    void (*cmd_fan)(char *);                    /* (4.5) ext_api.c */
    void (*wifi_fan)(int, int, int);
    void (*cmd_wpatest)(char *);                /* (с 3.3) wpa.c */
    void (*wlan_cmd)(char *);                   /* (с 3.3) wlan.c: wifi scan/connect/... */
    void (*bt_cmd)(char *);                     /* (с 3.3) bt.c: Bluetooth */
    void (*bt_boot)(void);
    void (*cmd_voice)(char *);                  /* (с 3.4) voice.c: голосовые команды */
    void (*voice_hotkey)(void);
    void (*cmd_server)(char *);                 /* (с 3.5) server.c: Runix Server */
    void (*server_boot)(void);
    int  (*update_get)(const char *, u8 **);    /* (с 3.6) update.c: один файл сборки, проверенный подписью */
    void (*home_xts)(const u8 *, u16, u32, u8 *, int);   /* (4.1) homelock.c: сектор домашней папки — AES-XTS */
    void (*cmd_homelock)(char *);
    void (*home_unlock)(const char *, const char *);
    void (*home_rewrap)(const char *, const char *);
    int  (*crypto_op)(int, u32 *);              /* (4.3) crypto.c: шифры для программ (SYS_CRYPTO — ssh-сервер rterm) */
    int  (*wav_listen_start)(void), (*wav_listen_poll)(void); const u8 *(*wav_listen_stop)(int *);   /* (4.3) звук к записи экрана */
    void (*cmd_zip)(char *), (*cmd_unzip)(char *);                                       /* (4.4) archive.c: архивы .zip */
    int  (*zip_extract)(const char *, const char *, int, int), (*zip_create1)(const char *, const char *), (*zip_skipped)(void);
    void (*zip_default_dest)(const char *, char *);
    int  (*rtl_init)(void); void (*rtl_mac)(u8 *); int (*rtl_send)(const void *, int), (*rtl_receive)(void *, int); const char *(*rtl_name)(void);   /* (4.4) rtl.c */
    int  (*bcm_init)(void); void (*bcm_mac)(u8 *); int (*bcm_send)(const void *, int), (*bcm_receive)(void *, int); void (*bcm_stats)(char *, int);   /* (4.7) bcm.c переехал из ядра */
    void (*usb_rescan)(void); int (*unet_init)(void); void (*unet_mac)(u8 *); int (*unet_send)(const void *, int), (*unet_receive)(void *, int); const char *(*unet_name)(void); void (*unet_info)(void);   /* (4.7) usbnet.c */
    int  (*lan_init)(void); void (*lan_mac)(u8 *); int (*lan_send)(const void *, int), (*lan_receive)(void *, int); const char *(*lan_name)(void); void (*lan_info)(void);   /* (4.7) lanmod.c */
    int  (*wlan_ui)(int, int, int, int);                                                 /* wlan.c: Settings > Wi-Fi, автоподключение */
    void (*cmd_runi)(char *); int (*runi_try)(const char *);                              /* (4.5) runi.c переехал из ядра в модуль */
    int  (*runi_installed)(void); const char *(*runi_path)(void);
    void (*runi_open)(void), (*runi_win_open)(void), (*runi_draw)(int, int, int, int), (*runi_click)(int, int);
    int  (*runi_key)(int);
    long (*kbd_do)(int, long, long);                                                      /* (4.5) kbdlay.c */
    int  (*runi_reply)(const char *, char *, int);                                        /* (4.7) Руни — программам */
};
void cmd_zip(char *a); void cmd_unzip(char *a);
int  zip_extract(const char *archive, const char *dest, int list_only, int verbose);   /* (4.4) archive.c: число файлов или -1 (pak_error) */
int  zip_create1(const char *archive, const char *path);
int  zip_skipped(void);
void zip_default_dest(const char *archive, char *dest);
void home_rewrap(const char *name, const char *newpass);
int  fs_home_key_get(const char *name, u8 *out);
void fs_home_key_keep(const char *name);
void home_xts(const u8 *key, u16 first, u32 idx, u8 *d, int enc);
void cmd_homelock(char *arg);
void home_unlock(const char *name, const char *pass);
int  fs_home_key(const char *name, const u8 *key, int len);
int  vault_key(u8 out[64]);                      /* (4.6) homelock.c: ключ для данных браузера */
void fs_home_key_pause(int off);
void fs_home_wipe(int on);
int  fs_home_crypt_path(const char *path);
int  update_get(const char *name, u8 **data);   /* (3.6) скачать файл этой же сборки (подпись + SHA-256), -1 — нет */
/* (3.5) Runix Server (server.c в модуле; отметка /server.on — vcs.c) */
int  server_mode(void);
void pwin_desk_tick(void);                     /* (3.6) pwin.c: просьбы окон программ — в задаче стола */
int  kids_mode(void);                           /* (3.6) образ Runix Kids: отметка /kids.on (vcs.c) */
int  retro_mode(void);                          /* (3.6) образ Runix Retro: отметка /retro.on — без модуля ext2 */
void fs_task_fresh(int task);                   /* (4.5) номер получила новая задача: чужих прав у неё нет */
int  fs_task_busy(int t);                       /* (4.5) задача сейчас внутри файловой системы (убивать нельзя) */
void fs_task_gone(int t);                       /* (4.5) задачу убили: её замки — свободны */
int  fs_abs(const char *path, char *out);       /* (4.5) полный путь (FS_PATH_MAX); 0 — слишком длинный */
void prog_task_fresh(int t);                    /* (4.5) prog.c: номер задачи начинают заново */
void net_task_gone(int t);                      /* (4.5) net.c: замки сети убитой задачи */
void fs_system_task(int task);                  /* (3.5) fs.c: у этой задачи — права системы (server.c) */
extern int login_skip;       /* users.c: login() без вопроса о пароле (первый запуск, установщик) */
extern int login_cleared;
void cmd_server(char *a);
void server_boot(void);
void server_log(const char *msg);
const char *server_store_dir(void);
void server_admin_page(int post);
int  ruinst_mirror(const char *dir);             /* ruinst.c: зеркало Магазина в папку */
int  httpd_running(void), httpd_served(void), httpd_hand_stopped(void), httpd_start_quiet(void);
const char *httpd_header(const char *name);
const char *httpd_body(int *len);
void httpd_send(int code, const char *status, const char *type, const char *body, int len);
void httpd_send_raw(const char *head, const char *body, int len);
int  httpd_secure(void);
int  users_check_admin(const char *name, const char *pass);
int  users_check_any(const char *name, const char *pass);   /* users.c: имя+пароль администратора (вход на /admin) */
int  users_admin_with_password(void);           /* есть ли администратор с паролем */
void cmd_voice(char *a);                         /* (3.4) voice.c: voice, voice learn, voice list... */
void voice_hotkey(void);                         /* (3.4) F6 на столе: послушать и выполнить */
extern int wav_ring_mode;                         /* (4.3) desk.c: звук записи экрана — в кольцо верхней памяти */
int  wav_listen_start(void);                     /* (3.4) wav.c: микрофон — в память (для голоса) */
int  wav_listen_poll(void);
const u8 *wav_listen_stop(int *n);
void runi_voice(const char *utf8, int on_desk);  /* (3.4) runi.c: фраза, узнанная голосом — Руни */
int  web_fetch_big(const char *u, u8 **data);   /* модуль: скачать (http/https) — длина или -1 */
#define MODS_USB  2880                          /* (4.7) большие модули на флешке Runix: сектор и сколько места (make_usb.sh) */
#define MODS_SECT 1216
void parts_reread(void);                        /* fs.c: заново прочитать таблицу разделов */
int  data_make(int make, void (*step)(int));    /* install.c: раздел Data из лишнего места (0 — сколько МБ выйдет) */
int  upd_op(int op, int *a);                     /* (4.7) update.c: 0 рисовать, 1 щелчок, 2 проверка раз в день, 3 вернуть прошлую версию */
void upd_boot(void);                            /* поставить скачанное (при включении) */
int  kguard_good(const char *sg, const char *file), kguard_save(const char *file), kguard_put(const char *sg, const char *file);
void settings_update_tab(void);                 /* apps.c */
int  update_check(char *ver);                   /* модуль: на Mac есть Runix новее? (тихо) */
/* (4.5) раскладки клавиатуры: kbdlay.c (модуль) */
enum { KBD_KEY, KBD_NEXT, KBD_NAME, KBD_LOAD, KBD_POPUP, KBD_DRAW, KBD_CLICK, KBD_TEST, KBD_KRESTORE, KBD_LXLOAD, KBD_LXSYS, KBD_RUXOK, KBD_CAGEOK, KBD_CAGEDIR, KBD_TASKGONE, KBD_RIGHT, KBD_RIGHTSET, KBD_WINOP, KBD_DAILY, KBD_PANEL, KBD_UPD, KBD_RAID, KBD_GNOME };   /* KBD_KRESTORE — (4.5) не раскладка: kguard_restore в модуле */
long kbd_op(int op, long a, long b);
void raid_cmd(char *arg);                       /* raid.c */
void ide_dma_init(void);                        /* idedma.c */
long gnome_op(int op, long b);                  /* gnome.c */
#define RD_BUF  ((char *)0x3F00000)              /* reader.c: текст в Читалке */
#define SHOT_FRAME ((u16 *)0x7000000)            /* кадр редактора снимков (desk.c) */
long ocr_screen(const int *a);                  /* ocr.c: кадр редактора снимков -> буфер обмена */
void gfx_mask(const u8 *m, int n, int x, int y, int w, int h, u32 c0, u32 c1);   /* gfx.c: гладкий рисунок из маски */
void ai_logo(int claude);                                /* ailogo.c */
int  rx_unpack(const u8 *t, int n, u8 *dst, u32 max);   /* lzma.c: модуль из файла */
int  smile_at(const char *t, int i, int n);      /* smile.c */
void smile_draw(int x, int y, int k, int z);
u32  smile_cp(int k);
const char *smile_of(u32 cp);
void smile_pick(void);
extern int smile_req;
long extras_op(int op, int *a);                 /* extras.c */
void usage_minute(void);
int  contacts_pick(char *to, int max);
void contacts_learn(const char *addr);
long comfort_op(int op, int *a);                /* comfort.c */
int  pipette(int *r, int *g, int *b);
void gfx_set_warm(int on); extern int gfx_warm;
int  ath_call(int op, int n, char *buf);
const char *pw_bytes(const char *pass);
const char *rux_path(const char *path, char *buf);   /* (4.5) .rux — программа Runix */
int rux_head(const char *path, u8 *h);
int exe_name(const char *n);                /* (4.6) имя кончается на .exe */
void rux_tidy(void);
extern int kernel_unlock, kernel_check;            /* (4.5) замок ядра: fs.c, kguard.c (0 не проверяли, 1 подпись верна, 2 ядро изменено, 3 подписи нет) */
int  paging_smep(void);
void user_access(int on);                       /* (4.7) SMAP */
int  kguard_menu(void);
void kguard_boot(void);
extern u32 lx_stack; extern u8 lx_on[]; extern unsigned long lx_fs[];   /* (4.5) программы Linux: prog.c + linux.c */
int  linux_trap(struct regs *r);
void prog_leave(int code);
long linux_load(const char *path, const char *args);
void linux_sys(struct regs *r);
int  kguard_restore(void);                             /* recovery.c: экран "ядро, возможно, подменили" */          /* pwhash.c: пароль для отпечатка (буквы со значками — UTF-8) */
#define kbd_name() ((const char *)kbd_op(KBD_NAME, 0, 0))   /* "RU", "UK"...; 0 — английская */
long kbd_do(int op, long a, long b);
int  kbd_install_step(void);
void kbd_text_font(int on);
void install_page(const char *step);
void install_text(int x, int y, const char *s, u8 attr);
struct ext_header { u32 magic, build_id; unsigned long bss_start, bss_end; const struct ext_api *api; };
int  ext_load(void);
int  ext_ready(void);
extern char http_location[160];
extern char *http_loc_full; extern int http_loc_max;
void web_set_url(const char *u);
void web_browser(void);
void cmd_get(char *arg);
void viewer_open(const char *path);
int  picture_decode(const u8 *data, int n, u16 *dst, int maxw, int maxh, int *pw, int *ph, const char **e);
int  picture_sniff(const u8 *data, int n);   /* viewer.c: PNG, JPEG, GIF, WebP или SVG? */
int  image_decode(const u8 *data, int len, u8 **rgb, int *w, int *h, const char **err);
int  picture_copy(const char *path, u16 *dst, int max, int *w, int *h);
int  wall_set_picture(const char *path);      /* 1 — получилось */
int  wall_has_picture(void);
void desk_wallpaper_from(const char *path);
void viewer_draw(int x, int y, int w, int h);
void viewer_click(int x, int y);
int  viewer_key(int k);
void store_draw(int x, int y, int w, int h);
void store_click(int x, int y);
int  store_key(int k);
void webw_draw(int x, int y, int w, int h);
void webw_click(int x, int y);
void webw_hover(int x, int y);              /* модуль: мышь сдвинулась над страницей браузера */
int  webw_animating(void);
void notepad_tick(void);
void weather_widget_refresh(void);
void cmd_radio(char *a);
void video_open(const char *path);           /* модуль: окно "Видео" (MP4) */
void vedit_open(const char *path);           /* (4.1) Видеоредактор с роликом (desk.c -> ext2/vedit.c) */
void video_open_url(const char *url);        /* модуль: видео из интернета (по кускам) */
void video_closed(void);                     /* модуль: окно Видео закрыли */
void desk_pip(int on);                       /* desk.c: картинка в картинке (маленькое видео поверх окон) */
void video_open_inline(const char *url, const char *key);   /* модуль: видео прямо на странице браузера (key — адрес как в странице) */
int  video_inline_is(const char *key);       /* модуль: это видео сейчас играет на странице */
int  video_inline_mse_on(void);              /* (4.4) видео страницы из MediaSource играет (нужно место на странице) */
void video_inline_stop(void);                /* модуль: страницу сменили — выключить */
int  video_inline_on(void);
int  web_vid_visible(void);
void tube_open(void);                        /* модуль: YouTube — поиск роликов */
void tube_draw(int x, int y, int w, int h);
void tube_click(int x, int y);
int  tube_key(int k);
void video_draw(int x, int y, int w, int h);
void video_click(int x, int y);
int  video_key(int k);
int  video_animating(void);
void cmdr_open(void);                        /* модуль: Коммандер (две панели) */
void cmdr_draw(int x, int y, int w, int h);
void cmdr_click(int x, int y);
int  cmdr_key(int k);                     /* модуль: интернет-радио */
void extra_widgets_refresh(void);            /* модуль: новости и биткоин */
int  extra_widget_draw(int k, int x, int y, int w);
int  extra_widgets_ok(void);          /* модуль: виджет погоды и курса валют */
int  weather_widget_draw(int x, int y, int w);
int  macclip_get(char *out, int max);       /* модуль: буфер обмена Mac (через repo.sh) */
int  macclip_put(const char *t, int len);
void web_tick(void);                        /* модуль: раз в секунду — фоновая загрузка кончилась? */                    /* модуль: Блокнот — автосохранение */                  /* модуль: на странице есть анимированный GIF */
int  webw_key(int k);
void weather_draw(int x, int y, int w, int h);
void weather_click(int x, int y);
int  weather_key(int k);
int  screenshot_save(const char *path);
int  png_save(const char *path, const u16 *pix, int w, int h);
void cmd_update(char *arg);
int  macfs_available(void);                     /* macfs.c: общая папка с Mac (/mac) */
int  macfs_list(const char *path, struct fs_item *items, int max);
int  macfs_stat(const char *path, u32 *size);
int  macfs_read(const char *path, void *buf, int max);
int  macfs_write(const char *path, const void *buf, int len);
int  macfs_mkdir(const char *path);
int  macfs_remove(const char *path);
const char *macfs_error(void);
const char *notepad_path(void);
void fatfs_select(int dev);
void sheet_open(const char *path);              /* sheet.c: Таблица */
void sheet_draw(int x, int y, int w, int h);
void sheet_click(int x, int y);
int  sheet_key(int k);
int  sheet_modified(void);
void cmd_pdf(char *arg);                        /* pdf.c: PDF -> текст */
void pdf_open(const char *path);
void composer_draw(int x, int y, int w, int h);   /* composer.c: нотный редактор */
void composer_click(int x, int y);
int  composer_key(int k);
void mail_draw(int x, int y, int w, int h);       /* mail.c: почта (POP3) */
void mail_click(int x, int y);
int  mail_key(int k);
void reader_open(const char *path);                     /* usbdisk.c: 0 флешка, 1 раздел Data */
int  data_partition(u32 *start, u32 *size);     /* fs.c: раздел Data (FAT) на жёстком диске */
u32  swap_partition_mb(void);
int  swap_partition(u32 *start, u32 *size);   /* fs.c: раздел подкачки Runix */
int  ata_write_fast(u32 lba, const void *buf);
int  ata_write_n(u32 lba, const u8 *b, int n, int flush); int ahci_write_n(u32 lba, const void *buf, int k);   /* (4.7) */
int  prog_swap_fault(struct regs *r);
int  task_waiting(int id);                    /* task.c: задача спит или ждёт клавишу */         /* prog.c: ошибка страницы — программа на диске? вернуть */
void cmd_swap(char *arg);
int  ata_read(u32 lba, void *buf);
int  ata_write(u32 lba, const void *buf);
const char *reader_path(void);
const char *viewer_path(void);
void desk_session_save(void);
#define SET_SESSION_OFF 53  /* 1 — не открывать окна прошлого сеанса */
#define SET_PANEL_TOP  54    /* 1 — панель задач сверху */
#define SET_BOOT_CONSOLE 55  /* 1 — при включении консоль, а не рабочий стол */
#define SET_SHARP      57    /* 1 — старые угловатые буквы 8x8 вместо сглаженного системного шрифта */
#define SET_LOCK_WALL  56    /* фон входа и блокировки: 0 — как у стола, 1 — простой, 2+N — обои N */
void desk_lock_background(void);   /* desk.c: нарисовать этот фон на весь экран */
extern int shell_autodesk;   /* shell.c: открыть рабочий стол при старте */
void login_graphics(void);
int  user_avatar(void);              /* users.c: аватарка вошедшего (0..8) */
void user_set_avatar(int a);
void avatar_draw(int a, int x, int y);   /* 48 x 48 */
void rec_draw(int x, int y, int w, int h);   /* apps.c: окно Records */
int  rec_key(int k);
int  pak_create(const char *archive, const char *path);   /* archive.c */
int  cal_key(int k);                 /* apps.c: календарь с напоминаниями */
void cal_check_reminders(void);   /* users.c: окно входа (имя и пароль) в графике */
void gfx_panel_edge(u16 c);  /* gfx.c: край панели одной толщины */
extern int gfx_shift;        /* gfx.c: на сколько строк "прокрутить" кадр (панель сверху) */
extern int gfx_xshift;       /* gfx.c: на сколько столбцов (панель слева) */
void desk_apply_panel(void);
int  battery_read(int *pct, int *charging);
int  aml_battery(int *pct, int *charging);     /* (4.4) батарея через ACPI (_BST/_BIF) — модуль ath.bin (ath/aml.c) */
int  aml_poll(void);                           /* (4.4) события EC (Fn): +1 ярче, -1 темнее */
int  aml_lid(void);
void panic_saved_check(void);                  /* (4.4) idt.c: отчёт о прошлой панике -> /var/panic.txt */
extern int panic_last;                            /* (4.4) крышка ноутбука: 1 открыта, 0 закрыта, -1 нет */
void cmd_acpi(char *arg);  /* power.c: заряд батареи (VirtualBox: батарея Mac) */
int  usb_bluetooth(void);
void settings_wifi_tab(void);        /* apps.c: открыть Settings на вкладке Wi-Fi */
void cmd_fan(char *arg); int acpi_mode(int on);  /* (4.5) */
void cmd_battery(char *arg);                    /* usb.c: вставлен адаптер Bluetooth */ /* desk.c: панель — куда сказано в настройках (SET_PANEL_TOP: 0 низ, 1 верх, 2 лево, 3 право) */
int  desk_widget_on(int k);  /* desk.c: 0 часы, 1 календарь, 2 заметка, 3 "компьютер" */        /* gfx.c: на сколько строк "прокрутить" кадр (панель сверху) */
int  disk_write(u32 lba, const void *buf);   /* shot.c: картинка -> PNG */
extern int box_on; extern int (*box_trap)(struct regs *);      /* (4.6) box.c: разбор чужих файлов вне ядра */
extern u32 box_runs, box_stops;
u32  task_get_cr3(void); u32 task_get_esp0(void);
void box_gone(int task);
int  box_selftest(int *all);
void space_open(const char *path), space_draw(int x, int y, int w, int h), space_click(int x, int y); int space_key(int k);
void hex_open(const char *path), hex_draw(int x, int y, int w, int h), hex_click(int x, int y); int hex_key(int k);
long win7_op(int op, int *a), right_get(const char *path, int task), right_set(const char *path, int v);
void tools_open(int app, const char *path);              /* desk.c: открыть одно из этих окон */
int  crl_info(u32 *day), crl_update(int now);            /* x509.c: отозванные сертификаты */
int  image_gif_frames(const u8 *data, int len, int (*cb)(const u8 *rgb, int w, int h, int delay), const char **err);
int  viewer_animating(void);
void cmd_usbdisk(char *arg);
int  usbfs_mounted(void);                        /* usbdisk.c: флешка как папка /usb */
int  usbfs_list(const char *path, struct fs_item *items, int max);
int  usbfs_stat(const char *path, u32 *size);
int  usbfs_read(const char *path, void *buf, int max);
int  usbfs_read_at(const char *path, u32 off, void *buf, int len);
int  usbfs_append(const char *path, const void *buf, int len, int create);
int  find_program(const char *name, char *path);
int  fs_append(const char *path, const void *buf, int len, int create);   /* fs.c: дописать в конец (/data, /usb, /mac) */   /* shell.c: /bin, /data/bin, /usb/bin, /mac/bin */
int  fs_read_at(const char *path, u32 off, void *buf, int len);   /* fs.c: кусок файла (любой величины), байт или -1 */
int  usbfs_write(const char *path, const void *buf, int len);
int  usbfs_mkdir(const char *path);
int  usbfs_remove(const char *path);
const char *usbfs_error(void);
int  ehci_init(void);                            /* ehci.c: USB 2.0 */
int  ehci_disk_present(void);
u32  ehci_disk_sectors(void);
int  ehci_disk_read(u32 lba, int count, void *buf);
int  ehci_disk_write(u32 lba, int count, const void *buf);
const char *ehci_info(void);
u32  pci_class_at(u32 cls, int n);                 /* (4.4) ehci.c: n-е устройство класса по всей шине PCI (0 — нет) */
u32  pci_cfg_r(u32 pa, int r); void pci_cfg_w(u32 pa, int r, u32 v);
extern int usb_low; u8 *usb_mem(void); void usb_note(const char *l);
void uhci_init(void);                           /* (4.4) uhci.c: USB 1.1 на платах Intel */
u32  uhci_disk_sectors(void); int uhci_disk_rw(u32 lba, int count, void *buf, int write);
void usb_hid_found(int kind); void usb_hid_tick(void);
int  rtl_init(void); void rtl_mac(u8 *m); int rtl_send(const void *f, int len); int rtl_receive(void *f, int max); const char *rtl_name(void);   /* (4.4) rtl.c: Realtek */
void usb_rescan(void); int unet_init(void); void unet_mac(u8 *m); int unet_send(const void *f, int len); int unet_receive(void *f, int max); const char *unet_name(void);   /* (4.7) usbnet.c */
int  lan_init(void); void lan_mac(u8 *m); int lan_send(const void *f, int len); int lan_receive(void *f, int max); const char *lan_name(void); void lan_info(void);   /* (4.7) lanmod.c */
int  xhci_init(void);                            /* xhci.c: USB 3.0 */
int  xhci_disk_present(void);
u32  xhci_disk_sectors(void);
int  xhci_disk_read(u32 lba, int count, void *buf);
int  xhci_disk_write(u32 lba, int count, const void *buf);
const char *xhci_info(void);
int  xhci_hid_count(void);
void player_draw(int x, int y, int w, int h);   /* wav.c: проигрыватель WAV */
void player_click(int x, int y);
int  player_key(int k);
int  player_busy(void);
int  wav_open(const char *path);
int  wav_play(void);
int  wav_mem(const u8 *d, int n);            /* (3.6) сыграть WAV из памяти (голос Руни); n = 0 — тишина */
void cmd_wav(char *arg);
void notepad_open(const char *path);            /* notepad.c: Блокнот */
void notepad_draw(int x, int y, int w, int h);
void notepad_click(int x, int y);
void notepad_drag(int x, int y);
int  notepad_key(int k);
int  notepad_ask_close(void);
int  sound_card(void);
extern void (*sound_irq_hook)(void);
void usb_hid_input(int kind, const u8 *report, int n);   /* usb.c: отчёт клавиатуры/мыши от xHCI */
extern void (*timer_hook2)(void);
u32  gfx_rgb(u32 c);

/* ---- ruinst.c ---- */
void cmd_ruinst(char *arg);
void cmd_git(char *arg);
void cmd_wpatest(char *arg);
void wlan_cmd(char *arg);
int  wlan_ui(int op, int x, int y, int w);
void cmd_print(char *arg);                      /* print.c (модуль, с 3.1) */
int  print_text(const char *t, int len, const char *name);
int  print_job(const char *t, int len, int kind, const char *name);   /* (4.1) 0 текст, 1 CSV, 2 слайды -> окно /bin/printer */
int  printer_installed(void);

/* ---- task.c: многозадачность ---- */
void task_init(void);
int  task_create(const char *name, void (*func)(void));
u32  task_switch(struct regs *r);
u32  task_yield_switch(struct regs *r);
void task_sleep_until(u32 tick);
void task_wait_key(void);
u32  syscall(struct regs *r);
void fpu_kernel(u32 *was);                       /* (4.5) task.c: дробные числа ядра — без ошибок, что бы ни настроила программа */
void fpu_user(const u32 *was);
void task_exit(void);
int  task_kill(int id);
void tcp_task_gone(int id);                      /* (3.5) tcp.c: убитая задача держала сетевой замок */
int  task_current(void);
void task_wake(int id);
void task_nap(u32 end);
int lx_busy(void); extern int lx_owner;
#define SET_WARM   99    /* (4.7) тёплый экран (comfort.c) */
#define SET_ECO    100   /* (4.7) экономный режим: 1 — выключен */
#define SET_AUTOCOL 102  /* (4.7) цвет заголовков и кнопок — от обоев */
#define SET_ECO_B  101   /* яркость до экономного режима; 0 — он не включён */
#define SET_NATIVE 98    /* (4.7) экран ноутбука точка в точку (panelfit.c): 0 и 1 — да, 2 — нет (выбрали растянутую) */
#define SET_GLASS  97    /* (4.6) 1 — полупрозрачные окна (15%) */
#define SET_CHROME 96                        /* (4.6) бит 0 — не предлагать Chrome, бит 1 — поставлен через ruinst (интернет разрешён) */
#define CHROME_MB  1000                      /* меньше памяти — Chrome не предлагаем: не запустится */
int brave_path(char *out);                   /* shell.c: то же для Brave */
int browser_path(char *out);                 /* любой из них: Chrome, нет его — Brave */
int chrome_path(char *out);                  /* shell.c: где Chrome; 0 — не установлен */
int pwin_is_ext(int i);
void lx_quit_wait(void);                     /* js2.c: перед выключением — закрыть Chrome и дождаться, пока он сохранит своё */
int chrome_fit(void);                        /* shell.c: компьютер потянет Chrome */
int fs_rm_tree(const char *path);            /* trash.c: стереть папку со всем содержимым */
extern int lx_big;                          /* (4.6) большая программа Linux (ext2/lxbig.c) */
#ifdef __x86_64__
extern u8 lx_on[];                          /* задача выполняет программу Linux: 1 — маленькую (linux.c), 2 — большую */
int lx_thread_enter(u32 tramp, u32 sp);
void lx_thread_ready(int on);
void lx_stop(int t);
int cage_net_ask(int t);
void prog_die(void); int pwin_ext_open(const char *title, int me); void pwin_ext_bye(int i); void pwin_ext_end(int i, int code);
u32 tcp_x_mem(u8 *mem); int tcp_x_open(u32 ip, u16 port); int tcp_x_state(int i); int tcp_x_avail(int i); int tcp_x_eof(int i); u32 tcp_x_gen(int i); u16 tcp_x_port(int i);
int tcp_x_room(int i); int tcp_x_read(int i, u8 *buf, int max, int peek); int tcp_x_write(int i, const u8 *d, int len); void tcp_x_close(int i);
extern int (*net_udp_more)(u32 src, u16 sport, u16 dport, const u8 *d, int len);
int net_udp_to(u32 dst, u16 sport, u16 dport, const void *data, int len);
int task_create_more(const char *name, void (*func)(void));
u32 task_more_size(int n);
void task_more(u8 *mem, int n);
u32 task_more_table(int id);
#endif
#ifdef __x86_64__
#define TASK_ALL 128                    /* (4.6) вместе с потоками больших программ Linux (номера 32..127: task_more) */
#else
#define TASK_ALL TASK_MAX
#endif
#define TASK_MAX 32                     /* (4.3) было 16; 16..31 — только при памяти от 128 МБ (task_limit) */
#define HI_TASK_MEM 0x7C00000            /* (4.3) 124..128 МБ: приём TCP 32x64 КБ, стеки и таблицы задач 16..31 */
int task_limit(void);
int  task_alive(int id);
void task_set_cr3(u32 cr3);             /* своя память у текущей задачи */
void task_set_esp0(u32 esp0);           /* свой стек ядра для прерываний из кольца 3 */
void task_list(void);
int  task_start_clock(void);
int  task_start_music(void);
int  task_start_counter(void);
u32  task_counter(void);
void sound_music_background(void);

/* ---- paging.c ---- */
void paging_init(void);
u32  paging_fault_address(void);
u32  paging_readonly_kb(void);
u32  paging_kernel_dir(void);
void paging_map_wc(u32 phys); void paging_pat(void);
void paging_map_4mb(u32 phys);
u32  paging_high(u32 lo, u32 hi);        /* (4.7) регистры выше 4 ГБ -> адрес окна ниже 4 ГБ или 0 */
u32  pci_bar_map(u32 pa, int r);         /* wifi.c: регистры устройства (0x80000000 | шина..., BAR) готовы к работе: адрес или 0 */
void paging_map_4mb_nc(u32 phys);       /* то же без кэша (регистры устройств) */
void paging_exec(unsigned long a, unsigned long len);   /* (4.4) 64 бита: снять NX с этих страниц (модуль ath.bin) */
int  ahci_init(void);                   /* ahci.c: диск SATA (AHCI) */
u32  ahci_sectors(void);
int  ahci_read(u32 lba, void *buf);
int  ahci_read_n(u32 lba, void *buf, int k);
extern u8 *disk_buf;
int  ahci_write(u32 lba, const void *buf, int flush);
int  ata_is_ahci(void);                 /* ata.c: диск — через AHCI (1) или NVMe (2) */
int  nvme_init(void);                   /* nvme.c: диск NVMe */
u32  nvme_sectors(void);
int  nvme_read(u32 lba, void *buf);
int  nvme_read_n(u32 lba, void *buf, int k);
int  nvme_write(u32 lba, const void *buf, int flush);          /* сделать видимыми 4 МБ по адресу phys (видеопамять) */
u32  paging_slot_dir(int task, u32 phys);   /* каталог страниц программы задачи task */
u32  paging_slot_dir_of(int task);
void paging_big_hi(u32 from_mb, u32 phys_mb, u32 mb);   /* (с 3.1, 64 бита) память выше 4 ГБ — большой программе */
void paging_slot_map(int task, u32 phys);  /* память программы задачи: phys или 0 ("на диске") */
void paging_big_map(int task, u32 phys, u32 size);   /* большая программа: адреса с 1 ГБ -> phys (size 0 — убрать) */
extern int prog_big_active;                /* prog.c: память браузера — у большой программы */
int  prog_big_busy(void);
void pwin_fb(int i, u32 phys, int w, int h, const u8 *pal);   /* pwin.c: кадр программы (8 бит + палитра) */
void web_mem_lend(int on);                 /* модуль: память браузера (64..76 МБ) — отдать / вернуть */
int  web_mem_lent_get(void);
void paging_switch(u32 dir);

/* ---- gdt.c, prog.c: программы в кольце 3 ---- */
void gdt_init(void);
void gdt_set_esp0(u32 esp0);
int  prog_run(const char *path, const char *args);    /* код выхода; -2 нет файла, -3 не программа */
int  prog_fault(struct regs *r);
int  prog_start(const char *path, const char *args, int win);  /* win: -1 — фон, 0.. — окно; номер задачи или <0 */
#define FONT_ADDR 0x2000
const u8 *glyph8(u8 ch);                    /* cyr.c: глиф 8x8 для любого символа */
int  cyr_index(int code);
int  cyr_code(int idx);
const u8 *cyr_glyph(int idx);
int  cyr_from_utf8(int lead, int next);
int  cp_to_code(unsigned cp);                       /* cyr.c: символ Юникода -> наш код */
void utf8_to_codes(const char *in, char *out, int max);
void cyr_init(void);
const char *T(const char *en);               /* lang.c: перевод надписи */
#define LANG_N 40                                   /* en ru uk de fr es it pt pl nl tr cs sv ro hu id sw be bg kk + 20 языков Юникода (lang.c) */
int  lang_find(const char *code);
void lang_name_text(int idx, char *out);             /* lang.c: название языка для текстового режима */                    /* lang.c: номер языка по коду ("de") или -1 */
int  lang_is_ru(void);
int  lang_cur(void);                                /* 0 en, 1 ru, 2 uk, 3 de, 4 fr, 5 es */
void lang_set(int idx);
const char *lang_code(int idx);
void lang_name(int idx, char *out);                 /* родное название языка (в наших кодах) */
void cmd_lang(char *arg);
#define SET_LANG       42
#define SET_DARK       43    /* тёмные окна */
#define SET_BIGFONT    44    /* крупный шрифт 8x16 */
#define SET_PWR_SLEEP  68    /* (с 3.1) 1 — кнопка питания: сон, а не выключение */
#define SET_LID_OFF    95    /* (4.4) 1 — не засыпать, когда закрыли крышку */
#define SET_TOUCHPAD   69    /* (4.1) тачпад Synaptics: прокрутка краем и касание; (4.4) 2 — выключен, иначе включён (mouse.c) */
#define SET_VOLUME     70    /* (4.1) общая громкость + 1 (0 — 100%) */
#define SET_MYFONT     71    /* (4.1) 1 — свой шрифт 8x8 из "Шрифтов" (~/myfont.r8f) */
#define SET_RAID       94    /* (4.3) 1 — зеркало RAID-1 включено (ata.c) */
#define SET_TOTP_ASK   93    /* (4.3) установщик: «включить коды с телефона» — спросить при первом входе */
#define SET_MYTHEME    80    /* (4.1) 80..92 своя тема: заголовок RGB, кнопки RGB, фон сверху RGB (0..63), фон снизу RGB (0..63), 92: 1 — тёмная панель */
#define SET_GFX        72    /* (4.1) 1 — графика только процессором (без драйверов видеокарт: BGA, VMware SVGA, Intel GMA) */
void cmd_set(char *arg);
#define APP_CAM    (APP_PROG0 - 23)       /* (4.7) "Камера" (uvc.c) */
#define APP_PODS   (APP_PROG0 - 21)       /* (4.7) "Подкасты" (extras.c) */
#define APP_SPACE  (APP_PROG0 - 19)       /* (4.6) "Место на диске", "Байты", "Права программ" (модуль: space.c, hex.c, rights.c) */
#define APP_HEX    (APP_PROG0 - 18)
#define APP_RIGHTS (APP_PROG0 - 17)
#define APP_G3D    (APP_PROG0 - 16)       /* (4.1) "Crystals 3D" — свой 3D-движок (ext2/g3d.c) */
#define APP_DUEL   (APP_PROG0 - 15)       /* (4.1) "Дуэль" — танки по сети (ext2/duel.c) */
#define APP_VEDIT  (APP_PROG0 - 14)       /* (4.1) "Видеоредактор" (ext2/vedit.c) */
#define APP_TRANSL (APP_PROG0 - 13)       /* (4.1) "Переводчик" (ext2/tr.c) */
#define APP_MAPS   (APP_PROG0 - 12)       /* (4.1) "Карты" (ext2/maps.c) */
#define APP_SLIDES (APP_PROG0 - 11)        /* (4.1) окна в модуле ext2 (apps2.c) */
#define APP_CODE   (APP_PROG0 - 10)
#define APP_FONTS  (APP_PROG0 - 9)
#define KEY_F5_APPS    KEY_WS5   /* F5 в окнах "Слайды" и "Код": показ / запуск */
extern int apps2_esc;            /* desk.c: окну нужен Esc (показ слайдов) */
extern u8 *user_font8;           /* gfx.c: свой шрифт 8x8 (0 — обычный) */
void apps2_open_file(const char *path);
void font_user_boot(void);
extern volatile int snd_mute, osd_kind; extern volatile u32 osd_until;
int sound_volume(void); int sound_gain(void); void sound_vol_key(int d); void sound_vol_save(void); void cmd_volume(char *a); extern volatile int snd_vol, snd_vol_dirty;
void cmd_touchpad(char *arg);
void touchpad_switch(int on);
void term_type(const char *s);
void clock_alarm_text(char *s);         /* (4.4) clock.c: ближайший будильник текстом */          /* (4.4) term.c: набрать команду в Терминале */           /* (4.4) mouse.c: Настройки — тачпад вкл/выкл */
int  touchpad_is_synaptics(void);
void touchpad_boot(void);
void power_sleep(void);
void cmd_powerbutton(char *arg);
void cmd_selftest(char *arg);                  /* selftest.c (с 3.1) */
void power_sleep_cmd(char *a);
#define SET_BRIGHT     67    /* (с 3.0) яркость 20..100, 0 — 100% */
void gfx_set_brightness(int pct);
void brightness_set(int pct);
int  brightness_get(void);
int  brightness_hw(void);
void brightness_restore(void);
void cmd_brightness(char *arg);
#define SET_ANIM_OFF   45    /* 1 — без анимации окон */
void logo_draw(int x, int y, int size);
int  splash_active(void);                   /* splash.c: экран загрузки с логотипом */
void splash_start(void), splash_step(const char *what), splash_stop(void), splash_done(void);
void logo_text(int col, int row, u8 bg);
void cmd_logo(char *arg);
void cmd_backup(char *arg);
void cmd_restore(char *arg);
int  backup_make(char *name);
const char *backup_error(void);
#define SET_USBBK      73    /* (4.1) копия на флешку по расписанию: 0 нет, 1 каждый день, 2 каждую неделю */
#define SET_USBBK_DAY  74    /* (4.1) номер дня последней такой копии (младший байт), 75: 1 — копия уже была */
void backup_usb_tick(void);                  /* (4.1) раз в минуту со стола: пора — копия на флешку */
int  backup_to_usb(char *name);              /* (3.6) копия на флешку: /usb/Runix-backups */
int  backup_restore_usb(void);               /* (3.6) вернуть самую новую копию с флешки: файлов или -1 */
int  backup_to_mac(char *name);              /* backup.c: копия в /mac/Runix-backups */
void fs_settings_restore(const u8 *s);
int  set_key(int k);
int  clock_fast(void);
void reader_open(const char *path);
void reader_draw(int x, int y, int w, int h);
int  reader_key(int k);
void reader_click(int x, int y);
void cmd_read(char *arg);
int  ext_loaded(void);
int  cpu_count(void);
void smp_init(void);
void smp_run(void (*fn)(int part, int parts), int parts);
struct apmail { volatile int pending; volatile u32 eax, ebx, ecx, edx; };   /* просьбы программы со второго процессора */
#define UP_MAX 4                     /* сколько программ сразу на втором процессоре */
#ifdef __x86_64__
struct uprog { volatile int used, waiting, killed, fault; u32 dir; unsigned long ctx[20]; struct apmail mail; };   /* 15 регистров + rip cs rflags rsp ss */
#else
struct uprog { volatile int used, waiting, killed, fault; u32 dir; u32 ctx[13]; struct apmail mail; };
#endif
extern struct uprog cpu2p[UP_MAX];
int  smp_add_user(u32 dir, u32 entry, u32 stack);   /* номер или -1 */
int  smp_user_alive(int id);
int  smp_user_fault(int id);
int  smp_user_count(void);
void smp_kill_user(int id);
void cmd_smp(char *arg);
void cmd_lsusb(char *arg);
void klog(const char *text);
extern void (*klog_hook)(const char *text);   /* (4.1) кому ещё показать строку журнала */
int js2_force(char *buf, int n, const char *url);   /* (4.1) js2.c: JavaScript и для страницы без скриптов */
int  cd_boot_init(void);                     /* cdrom.c: Live CD */
int  ramdisk_active(void);
int  usb_live_init(void);
int  live_save(void);                         /* cdrom.c: Runix на флешке — изменения обратно на флешку */
int  live_usb_active(void);                     /* cdrom.c: загрузились с флешки — система уже в памяти */
int  ramdisk_read(u32 lba, void *buf);
int  ramdisk_write(u32 lba, const void *buf);                 /* log.c: событие — в журнал */
void cmd_log(char *arg);
void usb_init(void);                         /* найти USB-клавиатуру и мышь, опрашивать их */
int  usb_mouse_present(void);
int  mouse_present(void);              /* mouse.c: есть ли мышь (PS/2) */
int  usb_keyboard_present(void);
int  usb_disk_present(void);
extern int usb_disk_gen;                    /* usb.c: номер вставленной флешки */
u32  usb_disk_sectors(void);
int  usb_disk_read(u32 lba, int count, void *buf);
int  usb_disk_write(u32 lba, int count, const void *buf);
void kbd_scancode(u8 sc);
int mouse_key(int sc, int ext, int released, int again);   /* (4.4) mouse.c: мышь с клавиатуры */
extern volatile u8 kbd_held[256];
int  desk_top_app(void);
int  desk_close_app(int app);                  /* (3.3) 1 — окно было и закрыто */
int  pwin_held(int i, int sc);
void mouse_usb(int dx, int dy, int b, int wheel, int abs, int ax, int ay);
extern void (*timer_hook)(void);
void vga_font_cyrillic(void);                /* vga.c: буквы — в шрифт текстового режима */
#define PWIN_COUNT 6
extern char pwin_title[PWIN_COUNT][24];
int  pwin_start(const char *path, const char *args);
void cmd_pack(char *arg);
void cmd_unpack(char *arg);
int  pak_extract(const char *archive, const char *dest, int list_only, int verbose);
void pak_default_dest(const char *archive, char *dest);
const char *pak_error(void);
void pwin_close(int i);
int  pwin_wants_esc(int app);
void pwin_rclick(int app, int x, int y);
void pwin_putc(int i, char c);
void pwin_color(int i, int c);
void pwin_clear(int i);
void pwin_text_mode(int i);
u32  pwin_mouse_abs(int i);
void pwin_text_mode_keep(int i);
void pwin_put_at(int i, int x, int y, int ch, int attr);
int  pwin_key_ready(int i);
int  pwin_getkey(int i);
void pwin_pixel(int i, int x, int y, int c);
void pwin_rect(int i, int x, int y, int w, int h, int c);
void pwin_text(int i, int x, int y, const char *s, int c);
u32  pwin_size(void);
void pwin_big(int i);
u32  pwin_mouse(int i);
void pwin_finished(int i, int code);
void pwin_draw0(int x, int y, int w, int h); int pwin_key0(int k); void pwin_click0(int x, int y);
void pwin_draw1(int x, int y, int w, int h); int pwin_key1(int k); void pwin_click1(int x, int y);
void pwin_draw2(int x, int y, int w, int h); int pwin_key2(int k); void pwin_click2(int x, int y);
void pwin_draw3(int x, int y, int w, int h); int pwin_key3(int k); void pwin_click3(int x, int y);
void pwin_draw4(int x, int y, int w, int h); int pwin_key4(int k); void pwin_click4(int x, int y);
void pwin_draw5(int x, int y, int w, int h); int pwin_key5(int k); void pwin_click5(int x, int y);
int  task_get(int i, char *name, u32 *ticks);
void tasks_draw(int x, int y, int w, int h);
void tasks_click(int x, int y);
int  tasks_key(int k);
void prog_forget(int task);
int  prog_slots_used(void);
int  prog_task_info(int t, int *cpu2);   /* диспетчер задач: программа ли, на каком процессоре */
#define SLOT_PHYS_LO 0x2000000              /* 32 МБ: память фоновых программ */
/* 52..56 МБ (бывший слот программ 6): большие буферы программ ядра и модуля —
   чтобы не занимать переменные ядра (они должны кончаться ниже 4 МБ) и модуля (2 МБ).
   Нули — при запуске (kernel.c). Свободно ещё ~1.9 МБ: с 0x210000. */
extern unsigned long big_stack_lo;           /* prog.c: (4.5) вёрстка браузера — на стеке 128 КБ */
int  big_stack_run(int (*fn)(const char *), const char *arg);
#define DEEP 0x100
int  deep_call(int (*fn)(int, int, char *), int op, int n, char *buf);   /* wifi.c */
void stack_panic(void *regs, const char *task);                          /* idt.c */
extern char web_arena[48 * 1024];             /* uni.c: для браузера */
#define KBUF         0x3400000
#define KBUF_SIZE    0x400000
#define KB_ANIM      (KBUF + 0x000000)       /* Просмотр: кадры GIF, 1 МБ */
#define KB_VIEW_IMG  (KBUF + 0x100000)       /* Просмотр: картинка и оригинал */
#define KB_VIEW_ORIG (KBUF + 0x118000)
#define KB_PAINT     (KBUF + 0x130000)       /* Paint: 4 холста по 64 КБ */
#define KB_PWIN      (KBUF + 0x170000)       /* окна программ /bin */
#define KB_WAV       (KBUF + 0x1B0000)       /* модуль: буферы AC97 (2 x 128 КБ) */
#define KB_NOTEPAD   (KBUF + 0x1F0000)       /* модуль: Блокнот, 2 x 64 КБ */
#define SLOT_PHYS_HI 0x3C00000              /* 60 МБ: слотов программ до 7 */

/* ---- wifi.c: Wi-Fi через хозяина и "где мы запущены" ---- */
#define WIFI_MAX 16
struct wifi_net { char ssid[32]; int rssi, channel, secure; };
extern struct wifi_net wifi_nets[WIFI_MAX], wifi_current;
extern int wifi_count, wifi_connected;
int  machine_is_virtual(void);
int  machine_is_virtualbox(void);
const char *machine_name(void);
int  wifi_refresh(void);
int  wifi_bars(int rssi);
void wifi_start_background(void);
int  wifi_join(const char *ssid, const char *pw, char *msg);   /* wifi.c: подключить Mac к сети (помощник) */
int  wifi_find_cards(void (*report)(u16 vendor, u16 device, const char *maker));
void cmd_wifi(char *arg);

/* ---- monitor.c, util.c ---- */
struct fs_check { int dirs, files, used, lost, broken; };
int  fs_check(int repair, struct fs_check *r);
u32  task_idle_ticks(void);
int  task_count(void);
void cmd_sysmon(char *arg);
void cmd_memtest(char *arg);
void cmd_fsck(char *arg);
void cmd_diskinfo(char *arg);
void mon_draw(int x, int y, int w, int h);
void util_draw(int x, int y, int w, int h);
void util_click(int x, int y);
void wifiw_draw(int x, int y, int w, int h);
void wifiw_click(int x, int y);
void wifi_draw_bars(int x, int y, int rssi, int known);

/* ---- power.c ---- */
void reboot(void);
void cpu_reset(void);                           /* (4.7) power.c: сброс сразу, без записи на диск */
void shutdown(void);

/* ---- runi.c: Руни, ассистент-нейросеть (с 3.3) ---- */
extern const struct app apps[];
extern const int app_count;
void cmd_runi(char *arg);                       /* runi ФРАЗА | runi — разговор */
int  runi_try(const char *line);
void security_init(void);
int  sys_path_protected(const char *path, int write);   /* prog.c: системный путь (/sys, /etc, /bin...) */
int  admin_confirm(const char *path);
int  user_has_second(void);                   /* (3.3) users.c: второй пароль (вторая ступень) */
int  user_check_second(const char *pass);
int  users_set_second(int uid, const char *pass);
void cmd_passwd2(char *arg);
void runix_to_utf8(const char *in, char *out, int max);
/* (3.3) sign.c (модуль): подписи пакетов и обновлений */
int  sign_check(const void *data, int len, const u8 *sig, int slen);
int  sign_lookup(const char *list, int n, const char *name, u8 out[32]);
int  sign_file_ok(const char *list, int n, const char *name, const void *data, int len);   /* runi.c: русские буквы Runix -> UTF-8 */         /* users.c: системный файл — пароль администратора */                     /* security.c: канарейка стека */
int  runi_installed(void);                     /* есть runi.net (ставится из Магазина) */
extern const char *const runi_places[];        /* /sys/runi.net, /data/..., /usb/..., /mac/... */
const char *runi_path(void);
#define RUNI_RAM_MAX 0x180000
int  runi_reply(const char *q, char *out, int max);   /* (4.7) Руни — программам: SYS_DESK 2, 3 */
int  runi_ram_put(const void *buf, int n);    /* (4.7) Live CD: Руни в памяти до выключения */
void runi_open(void);                          /* open runi: окно-чат или разговор в консоли */
int  vcs_choose(const char *title, const char **items, int n, int sel);   /* vcs.c: меню джойстиком (UTF-8), -1 — назад */
/* (3.3) Bluetooth: bt.c (модуль) <-> xhci.c */
/* (4.7) сеть по USB: usbnet.c <-> xhci.c, ehci.c */
#define UNET_MEM   (usb_mem() + 0xA0000)      /* 384 КБ в памяти контроллеров USB, только когда usb_low == 0: приём 256 КБ, отправка 64 КБ, записи EHCI */
#define UNET_RX    0x40000
#define UNET_NTX   32
struct unet_hw {
    int  (*ctrl)(u8 rt, u8 req, u32 val, u32 idx, int len, void *buf);                    /* длина или -1 */
    int  (*open)(int bin, int bin_mps, int bout, int bout_mps, int cfg);                  /* трубы и SET_CONFIGURATION; размер приёма — rxsz */
    void (*run)(void), (*close)(void);                                                    /* начать приём; бросить */
    int  (*rx)(u8 **p); void (*rx_done)(void);                                            /* *p = 0 — пусто; -1 — ошибка */
    u8  *(*txbuf)(void); int (*tx)(int len);                                              /* буфер 2 КБ (0 — все заняты), отправить */
    int  rxsz;
};
int  unet_probe(struct unet_hw *h, const u8 *dd); void unet_gone(void); void unet_info(void);
/* (4.7) веб-камеры: uvc.c <-> xhci.c, ehci.c. Память — 3 МБ под usb_mem (ext2/js.c и ext2/lxbig.c её обходят), когда usb_low == 0 */
#define CAM_MEM    (usb_mem() - 0x300000)
#define CAM_PKT    (CAM_MEM + 0x10000)           /* 1152 КБ: пакеты */
struct uvc_hw {
    int  (*ctrl)(u8 rt, u8 req, u32 val, u32 idx, int len, void *buf);                    /* длина (до 4 КБ) или -1 */
    int  (*open)(int ep, int iso, int mps, int burst, int mult, int interval, int size);  /* точка; size — байт за раз */
    void (*run)(void), (*close)(void);
};
int  uvc_probe(struct uvc_hw *h, const u8 *dd); void uvc_gone(void); void uvc_tick(void); long uvc_win(int op, int *a);
void uvc_packet(const u8 *p, int n); void uvc_bulk(const u8 *p, int n, int last);
void i2ctp_init(void);                        /* i2ctp.c: тачпад на шине I2C (один раз, после acpi_init) */
void xhci_rescan(void); void ehci_rescan(void); void net_usb(int on);
#define BT_MEM (BIG(7) + 0x38000)              /* 48 КБ: состояние Bluetooth и буферы USB (BIG(7): 0 — ruinst, 0x30000 — чат Руни) */
void bt_usb_attach(u16 vid, u16 pid);
void bt_usb_rx(int acl, const u8 *p, int n);
void xhci_bt_send_cmd(const u8 *p, int n);
void xhci_bt_send_acl(const u8 *p, int n);
void xhci_bt_poll(void);
void bt_cmd(char *arg);                        /* команда bt */
void bt_boot(void);                            /* при запуске: адаптер есть — включить, сопряжённые подключатся сами */
void runi_win_open(void);
void runi_draw(int x, int y, int w, int h);
void runi_click(int x, int y);
int  runi_key(int k);               /* русская строка в терминале: 1 — ответил Руни */
void desk_screenshot(void);                    /* desk.c: снимок стола в Pictures */

/* ---- pad.c: USB-джойстики и геймпады -> стрелки, Enter, Esc (с 3.3) ---- */
int  pad_parse(const u8 *desc, int len);       /* описание отчёта HID: 1 — джойстик */
void pad_report(int p, int xinput, const u8 *r, int n);
int  pad_commit(int key);
int  pad_slot(int key);
void pad_tick(void);                           /* по таймеру: повтор направления */

/* ---- vcs.c: Runix VCS — консольное меню для приставки Atari VCS (с 3.3) ---- */
void vcs_menu(void);                           /* вернуться — пункт "Терминал" */
int  vcs_mode(void);                           /* 1 — система Runix VCS (/vcs.on) */
int  parental_login_ok(const char *user, const char **why);   /* parental.c (3.3): родительский контроль */
int  parental_blocked(const char *name);
int  parental_tick(void);                      /* 1 — время вышло */
void parental_reset(void);
void parental_time_up(void);
void cmd_parent(char *arg);
int  users_exists(const char *name);
int  users_is_admin_name(const char *name);
void gallery_open(void);                       /* gallery.c (3.3): Галерея картинок */
void gallery_draw(int x, int y, int w, int h);
void gallery_click(int x, int y);
int  gallery_key(int k);
void gallery_tick(void);
int  gallery_count(void);
int  reminder_add(int y, int m, int d, int hh, int mm, const char *text);   /* apps.c (3.3): y = 0 — каждый год */

#endif
