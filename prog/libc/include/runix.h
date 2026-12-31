/* Особые возможности Runix для перенесённых программ */
#ifndef _RUNIX_PROG_H
#define _RUNIX_PROG_H
int rx_fb(const void *pix, int w, int h, const unsigned char *pal768);   /* кадр в окно: 8 бит + палитра */
int rx_key_held(int scancode);                                          /* держат ли клавишу (скан-код; стрелки: 128 + код) */
int rx_getkey_nowait(void);                                             /* буква, если нажали, иначе -1 */
unsigned rx_ms(void);                                                   /* миллисекунды с запуска Runix */
void rx_sleep(int ms);
int rx_in_window(void);
int rx_note(int freq, int ms);
int rx_pcm(const short *lr, int frames);                               /* звук 48 кГц стерео 16 бит; lr = 0 — сколько можно сейчас; -1 — нет HD Audio */
int rx_mouse(int *dx, int *dy);                                         /* мышь для игр: сдвиг; вернёт кнопки (1 левая, 2 правая); -1 — окно не сверху */
int rx_key_ready(void);                                                 /* нажата ли клавиша */
int rx_fetch(const char *url, void *buf, int max);                      /* скачать http/https адрес; длина или -1 */
int rx_mouse_at(int *x, int *y);                                        /* (4.3) мышь сейчас: кнопки | 8 (над кадром); -1 — окно не сверху */
int rx_click(int *x, int *y);                                           /* (4.3) щелчок: 0, 1 левой, 2 правой; x, y — в точках кадра */
int rx_lang_ru(void);
void rx_user(char *buf16);                                              /* (4.3) кто вошёл (до 15 букв) */                                                   /* (4.3) Runix по-русски? */
int rx_charmap(int code);                                               /* (4.3) наш код буквы -> Юникод (0x80000000|cp -> наш код) */
int rx_rec(short *lr, int max);                                        /* (4.4) микрофон: 48 кГц стерео; забрать до max кадров (звать чаще 0.3 с); lr = 0 — стоп; -1 — нет HD Audio */
int rx_chain(const char *run, const char *back);                        /* (4.3) после выхода: запустить run ("путь аргументы"), потом меня снова с back */
int rx_desk(int op, const char *s);                                      /* (4.7) 0 — уведомление на столе, 1 — открыть программу, файл, папку или сайт; 0 — вышло, 1 — сайт откроется после выхода, -1 — старый Runix, -2 — нет такого, -3 — нельзя, -4 — нет стола */
#endif
