/* ============================================================
   mouse.c — драйвер мыши PS/2 (без BIOS).

   Мышь подключена к тому же контроллеру, что и клавиатура
   (микросхема 8042), ко второму его "порту". Команды мыши
   отправляем так: в порт 0x64 байт 0xD4 ("следующее — мыши"),
   потом команду в порт 0x60.

   Включённая мышь при каждом движении присылает пакет из 3 байт
   (каждый байт — прерывание IRQ 12):
     байт 0: кнопки (бит 0 — левая, 1 — правая), знаки сдвигов,
             бит 3 всегда 1 (по нему находим начало пакета);
     байт 1: сдвиг по X;  байт 2: сдвиг по Y (вверх — плюс).
   ============================================================ */
#include "runix.h"

static volatile int mx = 160, my = 100, buttons;
static volatile int moved;
static u8 packet[6];
static int syn_abs;                     /* (4.1) тачпад Synaptics в "абсолютном" режиме: пакеты по 6 байт */
static void syn_packet(void);
static int wheel_mouse;                 /* мышь с колёсиком: пакеты по 4 байта */
static int part;
static int present;
static int mk_buttons;                  /* (4.4) кнопки, нажатые клавишами (mouse_key) */
static int mk_new, mk_up;               /* нажатые, но ещё не увиденные столом; отпустить, когда увидит */
static int abs_mode;                    /* VirtualBox ведёт мышь сам (vmmdev.c): сдвиги PS/2 не нужны */
static u32 abs_tick;

/* Подождать, пока контроллер готов принять (bit 1 = 0) или отдать (bit 0 = 1) */
static void wait_write(void) { for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) ; }
static int  wait_read(void)
{
    for (int i = 0; i < 100000; i++) if (inb(0x64) & 1) return 1;
    return 0;
}
static void flush_8042(void) { for (int i = 0; i < 64 && (inb(0x64) & 1); i++) inb(0x60); }   /* старые байты — выбросить */

static u8 mouse_cmd(u8 cmd)
{
    wait_write(); outb(0x64, 0xD4);
    wait_write(); outb(0x60, cmd);
    if (!wait_read()) return 0;
    return inb(0x60);                       /* 0xFA = "принято" */
}

static int mouse_setup(int reset);
static volatile int replug;             /* тачпад сбросился сам (прислал AA 00): настроить заново */
static int booted;
u8 tp_id[4][3];                         /* ответы тачпада на вопрос "кто ты" (touchpad_boot) */

static void clamp(void)
{
    if (mx < 0) mx = 0;
    if (my < 0) my = 0;
    if (mx > SCREEN_W - 1) mx = SCREEN_W - 1;
    if (my > SCREEN_H - 1) my = SCREEN_H - 1;
}

/* Скорость: Авто — чем шире экран (в настоящих точках), тем быстрее (640 точек — 100%,
   1920 — 300%); или своя из настроек. Сдвиг мыши -> логические точки (с учётом масштаба). */
int mouse_speed_pct(void)
{
    static const short pct[7] = { 0, 50, 75, 100, 150, 200, 300 };
    int s = fs_setting_get(SET_MOUSE_SPEED);
    if (s >= 1 && s <= 6) return pct[s];
    int p = gfx_phys_w() * 100 / 640;
    return p < 100 ? 100 : p > 300 ? 300 : p;
}
static int fx, fy;                      /* остатки долей точки */
static int rdx, rdy;                    /* "сырой" сдвиг для игр (mouse_rel): не упирается в край экрана */
static void scaled_move(int dx, int dy)
{
    int k = mouse_speed_pct() * 256 / gfx_scale();      /* в сотых долях логической точки на шаг мыши */
    fx += dx * k; fy += dy * k;
    mx += fx / 100; my += fy / 100;
    fx %= 100; fy %= 100;
}

static void mouse_irq(struct regs *r)
{
    (void)r;
    u8 b = inb(0x60);
    static u8 prev;                         /* "AA 00" вместо пакета — мышь вставили или тачпад сбросился */
    if (b == 0 && prev == 0xAA && (part == 0 || (part == 1 && packet[0] == 0xAA))) { replug = 1; part = 0; prev = 0; return; }
    prev = b;
    if (syn_abs) {                          /* (4.1) Synaptics: байт 0 — 10xx0xxx, байт 3 — 11xx0xxx */
        if ((part == 0 && (b & 0xC8) != 0x80) || (part == 3 && (b & 0xC8) != 0xC0)) { part = 0; return; }
        packet[part++] = b;
        if (part == 6) { part = 0; syn_packet(); }
        return;
    }
    if (part == 0 && !(b & 0x08)) return;   /* не начало пакета — ждём начало */
    packet[part++] = b;
    if (part < (wheel_mouse ? 4 : 3)) return;
    part = 0;
    if (packet[0] & 0xC0) return;           /* переполнение — пакет испорчен */
    if (wheel_mouse) {                      /* 4-й байт: на сколько повернули колесо (-8..7) */
        int z = packet[3] & 0x0F;
        if (z & 0x08) z -= 16;
        if (z) kbd_inject(z < 0 ? KEY_WHEEL_UP : KEY_WHEEL_DOWN);   /* колесо — как особая "клавиша" */
    }
    int dx = packet[1] - ((packet[0] << 4) & 0x100); /* знак — из байта 0 */
    int dy = packet[2] - ((packet[0] << 3) & 0x100);
    if (!abs_mode) {
        rdx += dx; rdy -= dy;
        scaled_move(dx, -dy);               /* у мыши "вверх" — плюс */
        clamp();
    }
    buttons = (packet[0] & 3) | mk_buttons;
    moved = 1;
}

int mouse_init(void)
{
    /* Пока настраиваем, прерывания выключены: иначе ответ мыши
       "принято" (0xFA) заберёт себе обработчик IRQ 12, и мы его
       не дождёмся. */
    irq_off();
    int ok = mouse_setup(0);
    irq_on();
    if (!ok) {                              /* после включения тачпад ещё "думает" — сбросить и подождать */
        sleep_ms(200);
        irq_off();
        ok = mouse_setup(1);
        irq_on();
    }
    return ok;
}

/* Проверка при загрузке: PS/2 (мышь или тачпад). USB к этому времени уже включён */
int mouse_boot(void)
{
    if (!booted) { booted = 1; if (mouse_init()) touchpad_boot(); }
    return present;
}
const char *mouse_name(void)
{
    if (present && tp_id[0][1] == 0x47) return "Synaptics touchpad";
    if (present && (tp_id[3][0] == 0x73 || tp_id[3][0] == 0x63)) return "ALPS touchpad";
    return present ? "PS/2 mouse or touchpad" : usb_mouse_present() ? "USB mouse" : "not found";
}
/* Стол зовёт часто: нет ни одной мыши — до 4 попыток раз в 2 секунды; тачпад сбросился — настроить */
void mouse_watch(void)
{
    static int tries;
    static u32 next;
    if (replug && present) {
        replug = 0;
        syn_abs = wheel_mouse = part = 0;
        if (mouse_init()) touchpad_boot();
        klog("mouse: the touchpad was reset, set up again");
        return;
    }
    if (present || usb_mouse_present() || safe_mode || tries >= 4 || (int)(timer_ticks() - next) < 0) return;
    tries++;
    if (mouse_init()) { char l[64]; touchpad_boot(); ksprintf(l, "mouse: found on try %d (%s)", tries + 1, mouse_name()); klog(l); }
    next = timer_ticks() + 2 * TIMER_HZ;
}

/* (4.1) Тачпад: Synaptics отвечает на "E8 00 x4 + E9" байтом 0x47 в середине; ALPS — на "E6 x3 + E9" и "E7 x3 + E9" */
static void tp_e9(u8 *r) { if (mouse_cmd(0xE9) == 0xFA) for (int i = 0; i < 3; i++) r[i] = wait_read() ? inb(0x60) : 0xEE; }
static void tp_probe(void)
{
    for (int q = 0; q < 2; q++) {                       /* Synaptics: 0 — "кто ты", 2 — возможности */
        static const u8 qs[2] = { 0, 2 };
        mouse_cmd(0xE6);
        for (int k = 3; k >= 0; k--) { mouse_cmd(0xE8); mouse_cmd(qs[q] >> (k * 2) & 3); }
        tp_e9(tp_id[q]);
    }
    mouse_cmd(0xE6); mouse_cmd(0xE6); mouse_cmd(0xE6); tp_e9(tp_id[2]);
    mouse_cmd(0xE7); mouse_cmd(0xE7); mouse_cmd(0xE7); tp_e9(tp_id[3]);
}

static int setup_port(int reset);
static int mouse_setup(int reset)
{
    if (inb(0x64) == 0xFF) return 0;        /* порта PS/2 нет совсем (новые компьютеры) */
    wait_write(); outb(0x64, 0xAD);         /* клавиатура пока молчит: её байты не спутать с ответами мыши */
    flush_8042();
    int ok = setup_port(reset);
    wait_write(); outb(0x64, 0xAE);
    return ok;
}
static int setup_port(int reset)
{
    wait_write(); outb(0x64, 0xA8);         /* включить порт мыши */
    wait_write(); outb(0x64, 0x20);         /* прочитать настройки контроллера */
    if (!wait_read()) return 0;
    u8 cfg = inb(0x60);
    cfg |= 0x02;                            /* разрешить IRQ 12 */
    cfg &= ~0x30;                           /* включить часы порта мыши (и клавиатуры: бит 4 ставит команда AD) */
    wait_write(); outb(0x64, 0x60);
    wait_write(); outb(0x60, cfg);
    cfg = 0;
    if (reset) {                            /* полный сброс: FA, потом (до секунды) AA 00 */
        if (mouse_cmd(0xFF) != 0xFA) return 0;
        int k = 0;
        while (k < 10 && !wait_read()) k++;
        if (k == 10 || inb(0x60) != 0xAA) return 0;
        if (wait_read()) inb(0x60);
    }
    for (int k = 0; k < 3; k++) if ((cfg = mouse_cmd(0xF6)) != 0xFE) break;   /* настройки по умолчанию; FE — "повтори" */
    if (cfg != 0xFA) return 0;
    tp_probe();                             /* (4.1) какой тачпад (для hwtest) */
    mouse_cmd(0xF6);
    /* "Секретный стук" мыши IntelliMouse: частота 200, 100, 80 — после
       этого мышь с колёсиком отвечает номером 3 и шлёт пакеты по 4 байта */
    static const u8 knock[3] = { 200, 100, 80 };
    for (int i = 0; i < 3; i++) { mouse_cmd(0xF3); mouse_cmd(knock[i]); }
    wheel_mouse = mouse_cmd(0xF2) == 0xFA && wait_read() && inb(0x60) == 3;
    mouse_cmd(0xF3); mouse_cmd(100);        /* обычная частота: 100 раз в секунду */
    if (mouse_cmd(0xF4) != 0xFA) return 0;  /* начать присылать движения */
    irq_install(12, mouse_irq);             /* теперь движения — в обработчик */
    present = 1;
    vmm_mouse_enable(1);                    /* в VirtualBox — мышь без захвата */
    return 1;
}

int mouse_present(void) { return present; }

/* ------------------------------------------------------------
   (4.4) Мышь с клавиатуры — для компьютера без мыши (Raspberry Pi).
   Держать правый Alt: стрелки ведут указатель (чем дольше, тем
   быстрее), Enter — левая кнопка (держать — тащить), пробел —
   правая. Работает в любом окне: программа этих клавиш не видит.
   ------------------------------------------------------------ */
#define RALT (128 + 0x38)
static volatile u32 mk_start, mk_last;                  /* когда нажали стрелку; докуда уже сдвинули */

/* Отпустить кнопку. Быстрый щелчок не теряем: если стол ещё не видел нажатия — отпустим после (mouse_get) */
static void mk_release(int b)
{
    b &= mk_buttons;
    mk_up |= b & mk_new;
    b &= ~mk_new;
    buttons &= ~b; mk_buttons &= ~b;
    moved = 1;
}

/* keyboard.c: каждая клавиша. 1 — это "мышь", программам её не отдавать */
int mouse_key(int sc, int ext, int released, int again)
{
    if (ext && sc == 0x38 && released) mk_release(3);   /* Alt отпустили — и кнопки тоже */
    if (!kbd_held[RALT]) return 0;
    int b = sc == 0x1C ? 1 : sc == 0x39 && !ext ? 2 : 0;
    if (b) {
        if (released) mk_release(b);
        else if (!again) { buttons |= b; mk_buttons |= b; mk_new |= b; mk_up &= ~b; moved = 1; }
        return 1;
    }
    if (!ext || (sc != 0x48 && sc != 0x50 && sc != 0x4B && sc != 0x4D)) return 0;
    if (!released && !again) {                          /* короткое нажатие — ровно 2 точки */
        int dx = sc == 0x4B ? -2 : sc == 0x4D ? 2 : 0, dy = sc == 0x48 ? -2 : sc == 0x50 ? 2 : 0;
        mk_start = mk_last = timer_ticks();
        mx += dx; my += dy; rdx += dx; rdy += dy;
        clamp();
        moved = 1;
    }
    return 1;
}

static void mouse_keys_step(void)                       /* стрелку держат: двигать по времени, а не по автоповтору */
{
    if (!kbd_held[RALT]) return;
    int kx = kbd_held[128 + 0x4D] - kbd_held[128 + 0x4B], ky = kbd_held[128 + 0x50] - kbd_held[128 + 0x48];
    u32 now = timer_ticks();
    int dt = (int)(now - mk_last), held = (int)(now - mk_start);
    if ((!kx && !ky) || held < TIMER_HZ / 5) { mk_last = now; return; }     /* первые 0,2 с — ещё "короткое нажатие" */
    if (dt <= 0) return;
    if (dt > TIMER_HZ / 10) dt = TIMER_HZ / 10;         /* экран рисовался долго — не прыгать */
    int v = 100 + held * 400 / TIMER_HZ;                /* точек в секунду */
    if (v > 600) v = 600;
    int d = v * dt / TIMER_HZ;
    if (d < 1) return;                                  /* ещё не набралась целая точка */
    mk_last = now;
    irq_off();
    mx += kx * d; my += ky * d; rdx += kx * d; rdy += ky * d;
    clamp();
    moved = 1;
    irq_on();
}

/* Состояние мыши. Возвращает 1, если она двигалась с прошлого раза */
int mouse_get(int *x, int *y, int *b)
{
    mouse_keys_step();
    if (present && timer_ticks() != abs_tick) {     /* раз в тик спросить VirtualBox, где указатель */
        abs_tick = timer_ticks();
        int ax, ay;
        abs_mode = vmm_mouse(&ax, &ay);
        if (abs_mode) {
            int nx = (int)((u32)ax * SCREEN_W >> 16), ny = (int)((u32)ay * SCREEN_H >> 16);
            static int lx = -1, ly = -1;            /* сдвигаем, только когда сдвинули мышь на Mac (стрелки с клавиатуры не сбиваем) */
            if (lx < 0) { lx = nx; ly = ny; }       /* первый ответ (мышь Mac ещё не заходила в окно — там 0,0) — не прыгать */
            if (nx != lx || ny != ly) {
                rdx += (nx - lx) * 2; rdy += (ny - ly) * 2;
                lx = nx; ly = ny;
                irq_off();
                mx = nx; my = ny; clamp(); moved = 1;
                irq_on();
            }
        }
    }
    irq_off();
    { extern volatile u32 syn_tap_up; if (syn_tap_up && timer_ticks() >= syn_tap_up) { syn_tap_up = 0; buttons &= ~1; moved = 1; } }   /* (4.1) касание тачпада — отпустить "кнопку" */
    *x = mx; *y = my; *b = buttons;
    if (gfx_shift) *y = (my - gfx_shift + gfx_h) % gfx_h;    /* панель сверху: экран -> кадр (gfx.c) */
    if (gfx_xshift) *x = (mx - gfx_xshift + gfx_w) % gfx_w;  /* панель слева */
    int m = moved;
    moved = 0;
    mk_new = 0;                                              /* нажатие клавишей увидели */
    if (mk_up) { int u = mk_up; mk_up = 0; mk_release(u); }
    irq_on();
    return m;
}

/* Сдвинуть указатель с клавиатуры */
void mouse_move(int dx, int dy)
{
    irq_off();
    mx += dx; my += dy;
    clamp();
    moved = 1;
    irq_on();
}

void mouse_set_buttons(int b) { buttons = b; }

/* USB-мышь (usb.c): сдвиг и кнопки; abs — координаты 0..32767 (планшет VirtualBox) */
void mouse_usb(int dx, int dy, int b, int wheel, int abs, int ax, int ay)
{
    if (abs) { int nx = ax * SCREEN_W / 32768, ny = ay * SCREEN_H / 32768; rdx += (nx - mx) * 2; rdy += (ny - my) * 2; mx = nx; my = ny; }
    else { rdx += dx; rdy += dy; scaled_move(dx, dy); }
    clamp();
    buttons = (b & 3) | mk_buttons;
    moved = 1;
    if (wheel > 0) kbd_inject(KEY_WHEEL_UP);
    if (wheel < 0) kbd_inject(KEY_WHEEL_DOWN);
}

/* Для игр (Doom): сдвиг мыши с прошлого раза; возвращает кнопки */
int mouse_rel(int *dx, int *dy)
{
    int x, y, b;
    mouse_get(&x, &y, &b);                          /* (заодно спросить VirtualBox) */
    irq_off();
    *dx = rdx; *dy = rdy; rdx = rdy = 0;
    b = buttons;
    irq_on();
    return b;
}

/* ------------------------------------------------------------
   (4.1) Тачпад Synaptics ("touchpad on"). В обычном режиме тачпад
   притворяется мышью и прокрутки нет. В абсолютном он присылает,
   где палец (x 1472..5472, y 1408..4448, z — сила нажатия):
     палец двигается — указатель двигается;
     палец у правого края двигается вверх-вниз — прокрутка (колесо);
     короткое касание — щелчок левой кнопкой.
   Режим включается "байтом режима": E6, четыре E8 по 2 бита, F3 14.
   ------------------------------------------------------------ */
volatile u32 syn_tap_up;
static int px_ = -1, py_, xmin = 1472, xmax = 5472, edge, down_t, travel, scroll_acc, sx_, sy_;
static void syn_packet(void)
{
    const u8 *b = packet;
    int x = ((b[3] & 0x10) << 8) | ((b[1] & 0x0F) << 8) | b[4];
    int y = ((b[3] & 0x20) << 7) | ((b[1] & 0xF0) << 4) | b[5];
    int z = b[2];
    int btn = (b[0] & 1) | (b[0] & 2);
    if (z >= 30 && x > 0) {
        if (x < xmin && x > 900) xmin = x;
        if (x > xmax && x < 7000) xmax = x;
        if (px_ < 0) {                                   /* палец коснулся */
            px_ = x; py_ = y; down_t = timer_ticks(); travel = 0; scroll_acc = 0;
            edge = x > xmax - (xmax - xmin) / 12;        /* у правого края — полоса прокрутки */
            sx_ = sy_ = 0;
        } else {
            int dx = x - px_, dy = y - py_;
            px_ = x; py_ = y;
            travel += (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
            if (edge) {
                scroll_acc += dy;
                while (scroll_acc > 80) { kbd_inject(KEY_WHEEL_UP); scroll_acc -= 80; }
                while (scroll_acc < -80) { kbd_inject(KEY_WHEEL_DOWN); scroll_acc += 80; }
            } else {
                sx_ += dx; sy_ += dy;                    /* шаги тачпада -> шаги "мыши": примерно 1 к 4 */
                int mdx = sx_ / 4, mdy = sy_ / 4;
                sx_ -= mdx * 4; sy_ -= mdy * 4;
                if (mdx || mdy) { rdx += mdx; rdy -= mdy; scaled_move(mdx, -mdy); clamp(); }
            }
        }
    } else if (px_ >= 0) {                               /* палец убрали */
        if (!edge && !btn && (int)(timer_ticks() - down_t) < 20 && travel < 60) {   /* короткое касание — щелчок */
            buttons = 1; moved = 1;
            syn_tap_up = timer_ticks() + 8;
            px_ = -1;
            return;
        }
        px_ = -1;
    }
    if (!syn_tap_up) buttons = btn;
    moved = 1;
}
static void syn_mode(u8 m)                               /* байт режима: "E6, E8 x4 (по 2 бита), F3 14" */
{
    mouse_cmd(0xE6);
    for (int k = 3; k >= 0; k--) { mouse_cmd(0xE8); mouse_cmd((m >> (k * 2)) & 3); }
    mouse_cmd(0xF3); mouse_cmd(0x14);
}
int touchpad_is_synaptics(void) { return tp_id[0][1] == 0x47; }
static void touchpad_set(int on)
{
    if (!present || !touchpad_is_synaptics()) return;
    irq_off();
    mouse_cmd(0xF5);                                     /* пока молчать */
    syn_mode(on ? 0xC0 : 0x00);                          /* 0xC0: абсолютный, 80 пакетов в секунду */
    part = 0; px_ = -1; syn_abs = on;
    mouse_cmd(0xF4);
    irq_on();
}
void touchpad_switch(int on) { touchpad_set(on); fs_setting_set(SET_TOUCHPAD, on ? 1 : 2); }   /* (4.4) из Настроек */
void touchpad_boot(void) { if (fs_setting_get(SET_TOUCHPAD) != 2) touchpad_set(1); }   /* (4.4) включён сам; 2 — выключили командой */
void cmd_touchpad(char *arg)
{
    while (*arg == ' ') arg++;
    if (!touchpad_is_synaptics()) {
        kprintf(T("No Synaptics touchpad found (id %02x %02x %02x). The touchpad works as a plain mouse."), tp_id[0][0], tp_id[0][1], tp_id[0][2]); kprintf("\n");
        return;
    }
    if (!strcmp(arg, "on")) { touchpad_set(1); fs_setting_set(SET_TOUCHPAD, 1); }
    else if (!strcmp(arg, "off")) { touchpad_set(0); fs_setting_set(SET_TOUCHPAD, 2); }
    else if (arg[0]) { kprintf(T("Usage: touchpad on | touchpad off")); kprintf("\n"); return; }
    kprintf(T("Synaptics touchpad (version %d.%d): %s"), tp_id[0][2] & 15, tp_id[0][0], syn_abs ? T("ON - right edge scrolls, a short tap clicks") : T("plain mouse mode (touchpad on - scrolling and tap)")); kprintf("\n");
    if (syn_abs) kprintf("%s\n", T("If the pointer goes wrong: touchpad off"));
}
