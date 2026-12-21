/* ============================================================
   app.h — всё, что нужно программе для Runix.

   Программа не может сама трогать экран, клавиатуру или диск:
   она работает в кольце 3. Она просит ядро "системным вызовом":
   номер — в EAX, параметры — в EBX, ECX, EDX, затем int 0x80.
   ============================================================ */
#ifndef APP_H
#define APP_H

/* Метка "этой программе нужно окно": набрали её в Terminal на рабочем столе —
   Runix сам откроет её в окне (как win ИМЯ). Ставится одной строкой после include. */
#define RUNIX_WINDOW_APP static const char runix_window_app[] __attribute__((used)) = "@@RUNIX-WINDOW-APP@@"

static inline int sys(int n, int a, int b, int c)
{
    int r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}

/* номера системных вызовов (как в ядре, prog.c) */
/* коды особых клавиш (как в ядре) */
/* (3.3) рисовать клетками: эти знаки есть в шрифте Runix (коды 0x80..0xFF заняты буквами) */
#define CH_BLOCK  ((char)0xDB)                 /* вся клетка */
#define CH_LOWER  ((char)0x1C)                 /* нижняя половина */
#define CH_UPPER  ((char)0x1D)                 /* верхняя половина */
#define KEY_UP    0x80
#define KEY_DOWN  0x81
#define KEY_LEFT  0x82
#define KEY_RIGHT 0x83
#define KEY_HOME  0x84
#define KEY_END   0x85
#define KEY_DEL   0x86
#define KEY_PGUP  0x87
#define KEY_PGDN  0x88
#define KEY_ESC   27

#define SYS_EXIT 1
#define SYS_PUTC 2
#define SYS_PUTS 3
#define SYS_GETKEY 4
#define SYS_KEY_READY 5
#define SYS_SLEEP 6
#define SYS_TICKS 7
#define SYS_COLOR 8
#define SYS_CLEAR 9
#define SYS_PUT_AT 10
#define SYS_BEEP 11
#define SYS_READ_FILE 12
#define SYS_WRITE_FILE 13
#define SYS_TIME 14

static inline void exit(int code)        { sys(SYS_EXIT, code, 0, 0); }
static inline void putc(char c)          { sys(SYS_PUTC, c, 0, 0); }
static inline void puts(const char *s)   { sys(SYS_PUTS, (int)s, 0, 0); }
static inline int  getkey(void)          { return sys(SYS_GETKEY, 0, 0, 0); }
static inline int  key_ready(void)       { return sys(SYS_KEY_READY, 0, 0, 0); }
static inline void sleep_ms(int ms)      { sys(SYS_SLEEP, ms, 0, 0); }
static inline int  ticks(void)           { return sys(SYS_TICKS, 0, 0, 0); }   /* 100 в секунду */
static inline void color(int c)          { sys(SYS_COLOR, c, 0, 0); }
static inline void clear(void)           { sys(SYS_CLEAR, 0, 0, 0); }
static inline void put_at(int x, int y, char ch, int attr) { sys(SYS_PUT_AT, x, y, (unsigned char)ch | (attr << 8)); }
static inline void beep(int freq, int ms){ sys(SYS_BEEP, freq, ms, 0); }
static inline int  read_file(const char *path, void *buf, int max) { return sys(SYS_READ_FILE, (int)path, (int)buf, max); }
static inline int  write_file(const char *path, const void *buf, int n) { return sys(SYS_WRITE_FILE, (int)path, (int)buf, n); }
static inline int  time_hms(void)        { return sys(SYS_TIME, 0, 0, 0); }    /* 143005 = 14:30:05 */

/* Графика — только когда программа запущена в окне RuniDesk
   (Files > bin > программа, или в Terminal: win ИМЯ).
   Окно — 304 x 128 точек, цвета 0..15 (как у букв). */
#define SYS_GFX_PIXEL 15
#define SYS_GFX_RECT  16
#define SYS_GFX_SIZE  17
#define SYS_MOUSE     18
#define SYS_GFX_TEXT  19
#define SYS_READ_STDIN 20

/* Вход из канала: "cat readme.txt | grep folder" — grep получит
   то, что напечатал cat. -1 — программа запущена не в канале. */
static inline int  read_stdin(void *buf, int max) { return sys(SYS_READ_STDIN, (int)buf, max, 0); }
static inline int  in_window(void)       { return sys(SYS_GFX_SIZE, 0, 0, 0) != 0; }
static inline void big_window(void)      { sys(SYS_GFX_SIZE, 1, 0, 0); }    /* (3.3) окно в 2 раза больше (старый Runix — не заметит) */
static inline int  win_width(void)       { return sys(SYS_GFX_SIZE, 0, 0, 0) & 0xFFFF; }
static inline int  win_height(void)      { return (unsigned)sys(SYS_GFX_SIZE, 0, 0, 0) >> 16; }
static inline void pixel(int x, int y, int c) { sys(SYS_GFX_PIXEL, x, y, c); }
/* Кроме 16 цветов букв, в окне есть ещё 240: rgb(красный, зелёный, синий) — каждый 0..255
   (куб 6x6x6), и grey(0..23) — оттенки серого. */
static inline int rgb(int r, int g, int b) { return 16 + (r * 5 + 127) / 255 * 36 + (g * 5 + 127) / 255 * 6 + (b * 5 + 127) / 255; }
static inline int grey(int k) { return 232 + (k < 0 ? 0 : k > 23 ? 23 : k); }
static inline void fill_rect(int x, int y, int w, int h, int c) { sys(SYS_GFX_RECT, x | (y << 16), w | (h << 16), c); }
static inline void draw_text(int x, int y, const char *s, int c) { sys(SYS_GFX_TEXT, x | (y << 16), (int)s, c); }
/* щелчок мышью: 0 — не было, 1 — левой кнопкой, 2 — правой;
   координаты — в *x, *y */
static inline int  mouse_click(int *x, int *y)
{
    unsigned m = sys(SYS_MOUSE, 0, 0, 0);
    if (!(m & 0x80000000u)) return 0;
    *x = m & 0xFFFF; *y = (m >> 16) & 0x3FFF;
    return (m & 0x40000000u) ? 2 : 1;
}

/* Музыка в фоне: ноты встают в очередь и играют, пока программа
   работает дальше. */
#define SYS_NOTE  21
#define SYS_MUSIC 22
static inline int  note(int freq, int ms) { return sys(SYS_NOTE, freq, ms, 0); }   /* freq 0 — пауза */
static inline int  music_busy(void)       { return sys(SYS_MUSIC, 0, 0, 0); }      /* сколько нот осталось */
static inline void music_stop(void)       { sys(SYS_MUSIC, 1, 0, 0); }

/* Сеть: одно TCP-соединение (у всей системы одно — пока занято, другие ждут).
   net_connect("10.0.2.2", 7777) или net_connect("mac", 7777) — к компьютеру-хозяину;
   net_listen(7777, 500) — ждать гостя до 0.5 с (вызывать снова, пока не придёт);
   net_recv — не ждёт: 0 — пока пусто, -1 — соединение закрыто. */
#define SYS_NET 24
/* Держат ли клавишу прямо сейчас (только в окне RuniDesk, когда окно сверху). Для игр: бег без задержки */
#define SYS_KEY_HELD 25
#define HELD_LEFT  (128 + 0x4B)
#define HELD_RIGHT (128 + 0x4D)
#define HELD_UP    (128 + 0x48)
#define HELD_DOWN  (128 + 0x50)
#define HELD_SPACE 0x39
#define HELD_A 0x1E
#define HELD_D 0x20
#define HELD_W 0x11
static inline int key_held(int sc) { return sys(SYS_KEY_HELD, sc, 0, 0); }
static inline int net_connect(const char *host, int port) { return sys(SYS_NET, 0, (int)host, port); }
static inline int net_listen(int port, int ms)    { return sys(SYS_NET, 1, port, ms); }
static inline int net_send(const void *b, int n)  { return sys(SYS_NET, 2, (int)b, n); }
static inline int net_recv(void *b, int max)      { return sys(SYS_NET, 3, (int)b, max); }
static inline void net_close(void)                { sys(SYS_NET, 4, 0, 0); }
static inline unsigned net_my_ip(void)            { return (unsigned)sys(SYS_NET, 5, 0, 0); }
/* (4.3) для серверов: ждать на двух портах (ответ — порт, куда позвонили), адрес гостя, пароль администратора */
static inline int net_listen2(int port, int alt, int ms) { return sys(SYS_NET, 1, port | alt << 16, ms); }
static inline unsigned net_peer_ip(void)          { return (unsigned)sys(SYS_NET, 13, 0, 0); }
static inline int admin_ok(const char *name, const char *pass) { return sys(SYS_NET, 12, (int)name, (int)pass) == 1; }
static inline int user_ok_pw(const char *name, const char *pass) { return sys(SYS_NET, 14, (int)name, (int)pass) == 1; }
static inline int user_exists(const char *name) { return sys(SYS_NET, 15, (int)name, 0) == 1; }
static inline int sys_stats(unsigned *o8) { return sys(SYS_NET, 16, (int)o8, 0); }   /* (4.3) ЦП, трафик, диск, память */
static inline int disk_smart(void *b512) { return sys(SYS_NET, 19, (int)b512, 0); }   /* (4.3) 1 ATA SMART, 2 NVMe Health, 0 нет */
static inline int file_append(const char *path, const void *d, int n, int create) { unsigned h[3] = { (unsigned)d, (unsigned)n, (unsigned)create }; return sys(SYS_NET, 17, (int)path, (int)h); }   /* (4.3) /data, /usb, /mac */
static inline int net_recv_wait(void *b, int max) { return sys(SYS_NET, 7, (int)b, max); }   /* ждёт до 0,2 с */
/* (3.4) UDP: сообщения в своей сети. ip 0xFFFFFFFF — всем. Старый Runix — вернёт -1/0 */
#define UDP_ALL 0xFFFFFFFFu
static inline int udp_bind(int port)              { return sys(SYS_NET, 9, port, 0) == 1; }
static inline int udp_send(unsigned ip, int port, const void *d, int n) {
    unsigned b[2 + 128]; if (n < 0 || n > 512) return 0;
    b[0] = ip; b[1] = port; for (int i = 0; i < n; i++) ((char *)(b + 2))[i] = ((const char *)d)[i];
    return sys(SYS_NET, 10, (int)b, n) == 1;
}
static inline int udp_last_port(void) { return sys(SYS_NET, 20, 0, 0); }   /* (4.3) порт отправителя последнего пакета */
static inline int udp_reply(unsigned ip, int port, const void *d, int n) {   /* (4.3) с нашего порта — на его порт */
    unsigned b[2 + 128]; if (n < 0 || n > 512) return 0;
    b[0] = ip; b[1] = port; for (int i = 0; i < n; i++) ((char *)(b + 2))[i] = ((const char *)d)[i];
    return sys(SYS_NET, 21, (int)b, n) == 1;
}
static inline int udp_recv(unsigned *ip, void *d, int max) {
    unsigned b[1 + 128]; if (max > 512) max = 512;
    int n = sys(SYS_NET, 11, (int)b, 4 + max); if (n <= 0) return 0;
    *ip = b[0]; for (int i = 0; i < n; i++) ((char *)d)[i] = ((char *)(b + 1))[i];
    return n;
}

/* Кто вошёл в Runix (имя пользователя, до 15 букв) */
#define SYS_USER 23
static inline void user_name(char *buf16)  { buf16[0] = 0; sys(SYS_USER, (int)buf16, 0, 0); }

/* ---------- таблица рекордов: файл с 5 строками "очки имя" ----------
   hiscore_add — добавить результат; номер места (1..5) или 0.
   hiscore_draw — нарисовать таблицу в окне. */
struct hiscore { int score; char name[16]; };
static inline int hs_num(const char **p) { int v = 0; while (**p >= '0' && **p <= '9') v = v * 10 + *(*p)++ - '0'; return v; }
static inline int hiscore_load(const char *file, struct hiscore *t)
{
    char buf[200];
    int n = read_file(file, buf, 199), k = 0;
    if (n < 0) n = 0;
    buf[n] = 0;
    const char *p = buf;
    while (*p && k < 5) {
        t[k].score = hs_num(&p);
        if (*p == ' ') p++;
        int j = 0;
        while (*p && *p != '\n' && j < 15) t[k].name[j++] = *p++;
        t[k].name[j] = 0;
        while (*p && *p != '\n') p++;
        if (*p) p++;
        k++;
    }
    return k;
}
/* общая таблица на Mac: /var/snake.hi -> /mac/Runix-records/snake.hi (если есть общая папка) */
static inline void hiscore_mac_path(const char *file, char *out)
{
    const char *b = file;
    for (const char *p = file; *p; p++) if (*p == '/') b = p + 1;
    const char *pre = "/mac/Runix-records/";
    int n = 0;
    while (*pre) out[n++] = *pre++;
    while (*b && n < 60) out[n++] = *b++;
    out[n] = 0;
}
static inline int hiscore_add(const char *file, int score)
{
    struct hiscore t[6];
    char mac[64];
    hiscore_mac_path(file, mac);
    int n = hiscore_load(mac, t);                   /* сначала — общая таблица на Mac (рекорды всех копий Runix) */
    if (n <= 0) n = hiscore_load(file, t);
    int place = n;
    while (place > 0 && t[place - 1].score < score) place--;
    if (place >= 5 || score <= 0) return 0;
    for (int i = n < 5 ? n : 4; i > place; i--) t[i] = t[i - 1];
    t[place].score = score;
    user_name(t[place].name);
    if (n < 5) n++;
    char buf[200];
    int k = 0;
    for (int i = 0; i < n; i++) {
        char d[12]; int m = 0, v = t[i].score;
        do { d[m++] = '0' + v % 10; v /= 10; } while (v);
        while (m) buf[k++] = d[--m];
        buf[k++] = ' ';
        for (const char *q = t[i].name; *q; q++) buf[k++] = *q;
        buf[k++] = '\n';
    }
    write_file(file, buf, k);
    write_file(mac, buf, k);                        /* и на Mac (нет общей папки — просто не запишется) */
    return place + 1;
}
static inline void hiscore_draw(const char *file, int x, int y, int mark)
{
    struct hiscore t[5];
    char mac[64];
    hiscore_mac_path(file, mac);
    int n = hiscore_load(mac, t);                   /* общая таблица (Mac), иначе своя */
    if (n <= 0) n = hiscore_load(file, t);
    draw_text(x, y, "HIGH SCORES", 14);
    for (int i = 0; i < n; i++) {
        char s[32]; int k = 0, v = t[i].score;
        s[k++] = '1' + i; s[k++] = '.'; s[k++] = ' ';
        char d[12]; int m = 0;
        do { d[m++] = '0' + v % 10; v /= 10; } while (v);
        while (m) s[k++] = d[--m];
        s[k++] = ' ';
        for (const char *q = t[i].name; *q && k < 30; q++) s[k++] = *q;
        s[k] = 0;
        draw_text(x, y + 10 + i * 9, s, i + 1 == mark ? 10 : 15);
    }
    if (!n) draw_text(x, y + 10, "(none yet)", 8);
}

/* Частота ноты: n = 0..11 (C, C#, D ... B), octave = 1..7 (A4 = 440 Гц) */
static inline int note_freq(int n, int octave)
{
    static const int base[12] = { 4186, 4435, 4699, 4978, 5274, 5588, 5920, 6272, 6645, 7040, 7459, 7902 };   /* октава 8 */
    int f = base[n % 12];
    for (int o = octave; o < 8; o++) f = (f + 1) / 2;
    return f;
}

/* Сыграть мелодию, записанную буквами (как PLAY в старом BASIC):
     C D E F G A B  ноты;  # после ноты — диез;  R — пауза
     цифра после ноты — длительность: 1 целая, 2, 4, 8, 16;  точка — в полтора раза дольше
     O4 — октава,  > и < — октава выше/ниже,  L8 — длительность по умолчанию,  T120 — темп
   Пример: play("T140 L8 O4 E E F G G F E D C C D E E. D16 D4"); */
static inline void play(const char *s)
{
    static const int semitone[7] = { 9, 11, 0, 2, 4, 5, 7 };    /* A B C D E F G */
    int octave = 4, len = 4, tempo = 120;
    while (*s) {
        int c = *s++;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c == '>') { if (octave < 7) octave++; continue; }
        if (c == '<') { if (octave > 1) octave--; continue; }
        if (c == 'O' || c == 'L' || c == 'T') {
            int v = 0;
            while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0';
            if (c == 'O' && v >= 1 && v <= 7) octave = v;
            if (c == 'L' && v >= 1 && v <= 32) len = v;
            if (c == 'T' && v >= 30 && v <= 300) tempo = v;
            continue;
        }
        if ((c < 'A' || c > 'G') && c != 'R') continue;         /* пробелы и прочее */
        int n = c == 'R' ? -1 : semitone[c - 'A'];
        if (*s == '#' || *s == '+') { n++; s++; }
        int l = 0;
        while (*s >= '0' && *s <= '9') l = l * 10 + *s++ - '0';
        if (l < 1 || l > 32) l = len;
        int ms = 240000 / tempo / l;                            /* целая нота = 4 доли */
        if (*s == '.') { ms = ms * 3 / 2; s++; }
        int f = n < 0 ? 0 : note_freq(n % 12, octave + n / 12);
        while (!note(f, ms - ms / 8)) sleep_ms(50);             /* очередь полна — подождать */
        while (!note(0, ms / 8)) sleep_ms(50);                  /* маленькая пауза между нотами */
    }
}

/* маленькие помощники */
static inline void print_num(int v)
{
    char buf[12]; int i = 0;
    if (v < 0) { putc('-'); v = -v; }
    do { buf[i++] = '0' + v % 10; v /= 10; } while (v);
    while (i) putc(buf[--i]);
}

static inline int read_line(char *buf, int max)
{
    int n = 0;
    for (;;) {
        int k = getkey();
        if (k == '\n') break;
        if (k == '\b') { if (n) { n--; puts("\b \b"); } continue; }
        if (k >= ' ' && k < 127 && n < max - 1) { buf[n++] = k; putc(k); }
    }
    buf[n] = 0;
    putc('\n');
    return n;
}

static inline int str_len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static inline int str_eq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

/* "123" -> 123; *end — где кончилось число */
static inline int to_int(const char *s, const char **end)
{
    int v = 0;
    while (*s == ' ') s++;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    if (end) *end = s;
    return v;
}

/* Первое слово из args -> word; ответ — остаток после пробела */
static inline const char *next_word(const char *args, char *word, int max)
{
    int n = 0;
    while (*args == ' ') args++;
    while (*args && *args != ' ' && n < max - 1) word[n++] = *args++;
    word[n] = 0;
    while (*args == ' ') args++;
    return args;
}

static inline void print_hex(unsigned v, int digits)
{
    for (int i = digits - 1; i >= 0; i--) putc("0123456789ABCDEF"[(v >> (i * 4)) & 15]);
}

static inline void text_at(int x, int y, const char *s, int attr)
{
    for (; *s; s++) put_at(x++, y, *s, attr);
}

static unsigned int rnd_seed;
static inline int rnd(int n)
{
    rnd_seed = rnd_seed * 1103515245 + 12345;
    return (rnd_seed >> 16) % n;
}

#endif
