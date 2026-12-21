/* ============================================================
   keyboard.c — драйвер клавиатуры.

   При каждом нажатии и отпускании клавиши клавиатура присылает
   IRQ 1, а в порту 0x60 лежит "scan-код" — номер физической
   кнопки. Отпускание = тот же номер + 0x80. Некоторые клавиши
   (стрелки, Delete...) начинаются с приставки 0xE0.

   Мы переводим scan-код в букву по таблице (раскладка US),
   учитываем Shift, Caps Lock и Ctrl и кладём результат
   в кольцевой буфер. getkey() берёт из него.
   ============================================================ */
#include "runix.h"

/* scan-код -> буква (без Shift и с Shift) */
static const char normal[128] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0, 'a','s','d','f','g','h','j','k','l',';','\'','`',
    0, '\\','z','x','c','v','b','n','m',',','.','/', 0,
    '*', 0, ' ',
    [0x47] = '7', '8', '9', '-', '4', '5', '6', '+', '1', '2', '3', '0', '.'     /* (4.4) цифровой блок справа */
};
static const char shifted[128] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',
    0, 'A','S','D','F','G','H','J','K','L',':','"','~',
    0, '|','Z','X','C','V','B','N','M','<','>','?', 0,
    '*', 0, ' ',
    [0x47] = '7', '8', '9', '-', '4', '5', '6', '+', '1', '2', '3', '0', '.'
};

#define BUF_SIZE 64
static volatile u8 buf[BUF_SIZE];
static volatile int head, tail;     /* кладём в head, берём из tail */
static int shift, ctrl, caps, extended, russian, alt;
static int win, win_used;                     /* (с 3.1) клавиша Win держится; с ней уже нажали что-то */
volatile u8 kbd_held[256];          /* скан-код (серые клавиши: 128 + код) -> 1, пока клавиша нажата */

/* Русская раскладка ЙЦУКЕН: код сканирования -> номер буквы 1..33 (по cyr.c, А = 1); 0 — не буква */
static const signed char ru_map[0x35] = {
    [0x10] = 11, [0x11] = 24, [0x12] = 21, [0x13] = 12, [0x14] = 6, [0x15] = 15, [0x16] = 4, [0x17] = 26,
    [0x18] = 27, [0x19] = 9, [0x1A] = 23, [0x1B] = 28, [0x1E] = 22, [0x1F] = 29, [0x20] = 3, [0x21] = 1,
    [0x22] = 17, [0x23] = 18, [0x24] = 16, [0x25] = 13, [0x26] = 5, [0x27] = 8, [0x28] = 31, [0x29] = 7,
    [0x2C] = 33, [0x2D] = 25, [0x2E] = 19, [0x2F] = 14, [0x30] = 10, [0x31] = 20, [0x32] = 30, [0x33] = 2,
    [0x34] = 32,
};

int kbd_russian(void) { return russian; }
void kbd_set_russian(int on) { russian = on; }

void kbd_inject(u8 k);
static void put_key(u8 k)
{
    int next = (head + 1) % BUF_SIZE;
    if (next != tail) {             /* буфер полон — клавишу теряем */
        buf[head] = k;
        head = next;
    }
}

static void keyboard_irq(struct regs *r)
{
    (void)r;
    kbd_scancode(inb(0x60));
}

/* Один байт "скан-кода" (как от клавиатуры PS/2). Сюда же
   USB-клавиатура (usb.c) присылает свои клавиши, переведённые в эти коды */
void (*kbd_raw_hook)(u8 sc);                /* (4.1) hwtest: видеть все коды */
void kbd_scancode(u8 sc)
{
    if (kbd_raw_hook) kbd_raw_hook(sc);

    if (sc == 0xE0) { extended = 1; return; }
    int released = sc & 0x80;
    sc &= 0x7F;
    int again = !released && kbd_held[(extended ? 128 : 0) + sc];   /* автоповтор */
    kbd_held[(extended ? 128 : 0) + sc] = !released;   /* что держат нажатым (для игр) */
    if (mouse_key(sc, extended, released, again)) { extended = 0; return; }   /* (4.4) правый Alt + стрелки — мышь */

    if (extended) {                 /* стрелки и другие "серые" клавиши */
        extended = 0;
        if (sc == 0x5B || sc == 0x5C) {             /* (с 3.1) клавиша Win: одна — меню "Пуск" */
            if (!released) { if (!win) win_used = 0; win = 1; }
            else { if (win && !win_used) put_key(18); win = 0; }
            return;
        }
        if (win && !released) {                     /* Win+стрелки — окна, как в Windows */
            win_used = 1;
            if (sc == 0x4B) { put_key(shift ? KEY_WS5 : KEY_SNAP_L); return; }
            if (sc == 0x4D) { put_key(shift ? KEY_WS5 : KEY_SNAP_R); return; }
            if (sc == 0x48) { put_key(KEY_MAXIMIZE); return; }
            if (sc == 0x50) { put_key(KEY_SNAP_D); return; }
        }
        if (sc == 0x1D) { ctrl = !released; return; } /* правый Ctrl */
        if (sc == 0x38) { if (released && alt) put_key(KEY_ALT_UP); alt = !released; return; }   /* правый Alt */
        if (released) return;
        int s = shift ? KEY_SHIFT : 0;  /* Shift+стрелка — "выделять" (редактор) */
        if (ctrl && !shift) {           /* Ctrl+стрелка — окна на столе */
            if (sc == 0x4B) { put_key(KEY_SNAP_L); return; }
            if (sc == 0x4D) { put_key(KEY_SNAP_R); return; }
            if (sc == 0x48) { put_key(KEY_MAXIMIZE); return; }
            if (sc == 0x50) { put_key(KEY_SNAP_D); return; }
        }
        switch (sc) {
        case 0x20: sound_vol_key(0); break;        /* (4.1) клавиши ноутбука: без звука, тише, громче */
        case 0x2E: sound_vol_key(-1); break;
        case 0x30: sound_vol_key(1); break;
        case 0x35: put_key('/'); break;            /* (4.4) цифровой блок: / и Enter */
        case 0x1C: put_key('\n'); break;
        case 0x37: put_key(KEY_PRTSC); break;      /* PrintScreen (E0 2A E0 37) */
        case 0x48: put_key(KEY_UP | s); break;
        case 0x50: put_key(KEY_DOWN | s); break;
        case 0x4B: put_key(KEY_LEFT | s); break;
        case 0x4D: put_key(KEY_RIGHT | s); break;
        case 0x47: put_key(KEY_HOME | s); break;
        case 0x4F: put_key(KEY_END | s); break;
        case 0x53: put_key(KEY_DELETE); break;
        case 0x49: put_key(KEY_PGUP); break;
        case 0x5D: put_key(KEY_MENU); break;     /* клавиша "меню" */
        case 0x51: put_key(KEY_PGDN); break;
        }
        return;
    }

    if (sc == 0x2A || sc == 0x36) { shift = !released; return; } /* Shift */
    if (sc == 0x1D) { ctrl = !released; return; }                 /* Ctrl */
    if (sc == 0x38) {                                             /* Alt */
        if (released && alt) put_key(KEY_ALT_UP);
        alt = !released;
        return;
    }
    if (released) return;
    if (win) {                                      /* Win+1..4 — рабочий стол, Win+D — тоже меню */
        win_used = 1;
        if (sc >= 0x02 && sc <= 0x05) { put_key(KEY_WS1 + (sc - 0x02)); return; }
        if (sc == 0x2F) { put_key(KEY_CLIPHIST); return; }   /* (4.3) Win+V — история буфера обмена */
    }
    if (sc == 0x0F && alt) { put_key(KEY_ALTTAB); return; }        /* Alt+Tab — переключить окно */
    if (sc == 0x3A) { caps = !caps; return; }                     /* Caps Lock */
    if (sc == 0x39 && ctrl) { russian = !russian; put_key(KEY_LANG); return; }   /* Ctrl+Пробел: EN <-> RU */
    if (sc == 0x44) { put_key(KEY_MENU); return; }
    if (sc == 0x57) { put_key(KEY_MAXIMIZE); return; }
    if (sc == 0x58) { put_key(KEY_NOTES); return; }                  /* F12 — уведомления */
    if (sc == 0x42) { put_key(KEY_F8); return; }
    if (sc == 0x41) { put_key(KEY_SAY); return; }                   /* (3.6) F7 — прочитать вслух */
    if (sc == 0x40) { put_key(KEY_VOICE); return; }                 /* (3.4) F6 — голосовая команда */
    if (sc == 0x43) { put_key(shift ? KEY_REC_GIF : KEY_REC); return; }                    /* F9 — запись экрана в GIF */                     /* F8 — меню восстановления при загрузке */              /* F11 — развернуть окно */                /* F10 — как правая кнопка мыши */
    if (sc >= 0x3B && sc <= 0x3F) { put_key(KEY_WS1 + (sc - 0x3B)); return; }   /* F1..F5 */

    if (russian && !ctrl && sc < 0x35 && ru_map[sc]) {          /* буква русской раскладки */
        int small = !(shift ^ caps);             /* без Shift (и без Caps Lock) — строчная */
        put_key((u8)cyr_code(ru_map[sc] - 1 + (small ? 33 : 0)));
        return;
    }
    char c = shift ? shifted[sc] : normal[sc];
    if (!c) return;
    if (caps && c >= 'a' && c <= 'z') c -= 32;          /* Caps Lock: */
    else if (caps && c >= 'A' && c <= 'Z') c += 32;     /* меняем регистр */
    if (ctrl && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')))
        c &= 0x1F;                  /* Ctrl+буква: Ctrl+A = 1 ... Ctrl+Z = 26 */
    put_key((u8)c);
}

void keyboard_init(void)
{
    for (int i = 0; i < 64 && (inb(0x64) & 1); i++) inb(0x60);   /* выбрасываем старые нажатия */
    irq_install(1, keyboard_irq);
}

/* есть ли клавиша для задачи id (планировщик: будить ли её) */
int key_ready_for(int id)
{
    if (textwin_task && id == textwin_task) return textwin_key_ready();
    if (term_task() && prog_owner(id) == term_task()) return term_key_ready();
    return head != tail;
}
int in_panic;                                   /* (4.3) идёт экран KERNEL PANIC */
int prog_in_spawn(void);
int key_ready(void)
{
    if (textwin_task && task_current() == textwin_task) return textwin_key_ready();
    if (term_task() && prog_owner(task_current()) == term_task()) return term_key_ready();   /* команда из окна Terminal (и её потоки) */
    return head != tail;
}

/* Перед тем как заснуть в ожидании клавиши, можно что-то
   сделать — RuniDesk тут показывает окно Terminal */
void (*getkey_wait_hook)(void);

int getkey(void)
{
    if (textwin_task && task_current() == textwin_task) return textwin_getkey();   /* игра в окне: свои клавиши */
    if (term_task() && prog_owner(task_current()) == term_task()) return term_getkey();   /* команда из окна Terminal (и её потоки) */
    if (prog_task_bg() && !in_panic) { sleep_ms(20); return KEY_ESC; }   /* (4.3) служба (ssh, веб): клавиатуры консоли нет — «отмена» */
    if (head == tail && getkey_wait_hook) getkey_wait_hook();
    while (head == tail) task_wait_key(); /* ждём, отдав процессор другим */
    u8 k = buf[tail];
    tail = (tail + 1) % BUF_SIZE;
    return k;
}

/* Положить "клавишу" в очередь из другого драйвера (колесо мыши) */
void kbd_inject(u8 k) { put_key(k); }
