/* ============================================================
   prog.c — программы с диска.

   Программа — файл в /bin. Он загружается по адресу 4 МБ
   (0x400000) и работает в кольце 3: в эту память (4..8 МБ)
   программе можно, а в память ядра — нельзя (paging.c).

   Формат файла: первые 4 байта "RUNX", дальше 4 байта — адрес
   входа, дальше код и данные (их собирает i386-elf-gcc,
   см. папку prog/).

   Всё, что программе нужно от ядра, она просит "системным
   вызовом": кладёт номер в EAX, параметры в EBX, ECX, EDX и
   делает int 0x80. Ответ ядро кладёт обратно в EAX.
   ============================================================ */
#include "runix.h"

#define PROG_BASE  0x400000
#define PROG_TOP   0x800000
#define PROG_ARGS  0x7FFF00         /* строка аргументов (256 байт) */
#define PROG_STACK 0x7FFEF0
/* (3.3) ASLR: стек программы — каждый раз на случайном месте (до 1 МБ ниже), чтобы взломщик
   не знал заранее, где лежат её данные и адреса возврата. Код программ собран под постоянный
   адрес (4 МБ), поэтому двигаем стек — то, что обычно и атакуют. */
static u32 aslr_seed;
static u32 aslr_rand(void)
{
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    u32 x = aslr_seed ^ lo ^ (hi << 13) ^ (u32)timer_ticks() * 2654435761u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    aslr_seed = x;
    return x;
}
static u32 rnd_stack(void) { return PROG_STACK - (aslr_rand() & 0xFFFF0); }        /* 0..1 МБ, кратно 16 */

int  enter_user(u32 entry, u32 stack, u32 *save);   /* entry.asm */
int  enter_user64(u32 entry, u32 stack, u32 *save); /* arch64/entry64.asm (только Runix 64) */
void leave_user(int code, u32 saved);

/* ------------------------------------------------------------
   Несколько программ сразу. У каждой — свой "слот" памяти:
     слот 0  — настоящие 4..8 МБ (как раньше),
     слоты 1..3 — 32..44 МБ (по 4 МБ).
   Программа всё равно видит себя по адресам 4..8 МБ (paging.c).
   ------------------------------------------------------------ */
#define SLOTS 16                     /* (4.3) 8..15 — в запасе верхней памяти (сервер со многими службами) */
static int slot_task[SLOTS] = { [0 ... SLOTS - 1] = -1 };   /* какая задача занимает */
static u8 slot_hold[SLOTS];
static int big64;                    /* (с 3.1) большая программа 64-битная ("RUB6") */          /* (с 3.0) слот программы-родителя, пока работает её дочерняя (SYS_SPAWN) */
static u32 kesp[TASK_ALL];          /* стек ядра каждой задачи, пока работает программа */
static volatile u8 stop_req[TASK_ALL];   /* Ctrl+C: завершиться на ближайшем системном вызове */
void prog_request_stop(int t)
{
    if (t <= 0 || t >= TASK_ALL) return;
#ifdef __x86_64__
    if (lx_on[t] == 2) { x2q(126, 6, 0, 0); return; }   /* (4.6) большая программа Linux: остановить все её потоки */
#endif
    stop_req[t] = 1;
}
static int running[TASK_ALL];       /* в задаче сейчас работает программа */
static int in_bg[TASK_ALL];         /* программа работает в фоне (без клавиатуры) */
static u8 is_svc[TASK_MAX];         /* (4.3) служба сервера (её запустил server) */
int prog_task_bg(void) { int t = task_current(); return t >= 0 && t < TASK_MAX && in_bg[t]; }
/* (4.5) номер задачи t начинают заново (task_create): права службы, клетка, "стоп" прошлой задачи — не ей */
static int spawn_depth[TASK_MAX];
void prog_task_fresh(int t)
{
    if (t < 0 || t >= TASK_MAX) return;
    is_svc[t] = 0; in_bg[t] = 0; running[t] = 0; stop_req[t] = 0; spawn_depth[t] = 0;
    CAGE[t].on = 0;
    user_task_as(t, 0);
    fs_task_fresh(t);
}
void prog_service(int t) { if (t >= 0 && t < TASK_MAX) is_svc[t] = 1; fs_system_task(t); }
static int win_of[TASK_MAX];        /* в окне RuniDesk: номер окна + 1 (0 — нет) */

/* (4.3) слоты 8..15: последние 32 МБ первого гигабайта (или всей памяти, если меньше) — запас,
   который JavaScript оставляет свободным (ext2/js.c: js_mem_plan), если памяти от 288 МБ */
static u32 slot_phys(int s)
{
    if (s >= 8) { u32 mb = 1 + BOOT_MEM_KB / 1024; if (mb > 1024) mb = 1024; return ((mb - 32) & ~3u) * 0x100000 + (u32)(s - 8) * 0x400000; }   /* ровно по 4 МБ: большие страницы */
    return s == 0 ? PROG_BASE : SLOT_PHYS_LO + (s - 1) * 0x400000;
}

static int slot_usable(int s)
{
    u32 ram = (1024 + BOOT_MEM_KB) * 1024;
    if (s >= 8 && 1 + BOOT_MEM_KB / 1024 < 288) return 0;             /* (4.3) запаса нет: память занята JavaScript */
    if (slot_phys(s) + 0x400000 > ram) return 0;                      /* столько памяти нет */
    if (slot_phys(s) == 0x3800000 && (ramdisk_active() || !himem_ok())) return 0;
    if (slot_phys(s) == KBUF) return 0;                               /* 52..56 МБ — большие буферы (runix.h KBUF) */   /* 56..60 МБ — RAM-диск (Live CD) или шрифты сайтов (если нет верхней памяти) */
    return 1;
}

/* ------------------------------------------------------------
   Подкачка (swap). Слотов памяти для программ — 7. Если нужен
   восьмой, а на жёстком диске есть раздел подкачки Runix, то
   фоновая программа целиком уезжает на диск ("выгружается"):
   её код и данные (первые 512 КБ) и стек (последние 64 КБ).
   Адреса 4..8 МБ у неё становятся "нет в памяти". Когда она
   снова пойдёт работать, процессор сразу споткнётся (ошибка
   страницы, page fault) — и Runix вернёт её с диска в свободный
   слот (выгрузив другую, если надо) и продолжит с той же команды.
   Слот 0 (настоящие 4..8 МБ) не выгружаем. Программы второго
   процессора — тоже.
   ------------------------------------------------------------ */
#define SWAP_SECS 1152                              /* 576 КБ на программу */
static int swapped[TASK_MAX], swap_busy, swap_outs, swap_ins;
static u32 swap_in_at[TASK_MAX];                    /* когда вернулась с диска: 2 секунды её не трогаем */
static u32 swap_lba0;
static int swap_n;                                  /* (4.3) скольким задачам хватает места на диске (раздел делали на 16) */
static int swap_on(void)
{
    u32 st, sz;
    if (!swap_partition(&st, &sz) || sz < 1 + 16 * SWAP_SECS) return 0;
    swap_lba0 = st + 1;
    swap_n = (sz - 1) / SWAP_SECS; if (swap_n > TASK_MAX) swap_n = TASK_MAX;
    return 1;
}
static int cpu2_id_of(int t);
static int owner(int t);
static int sys_thread(u32 entry, u32 stack);
static int sys_join(int k);
static int sys_spawn(const char *ucmd);
/* (4.3) SYS_SPAWN — на своём стеке ядра 32 КБ: служба (ssh, веб-консоль) запускает команду,
   а та — свои системные вызовы, файлы, сеть; 16 КБ стека задачи на всё это не хватало.
   16 стеков в верхней памяти (124 МБ + 3,5 МБ); нет памяти или все заняты — как раньше. */
#define SPSTK_N 8                                    /* (выше: 128 КБ — звук записи экрана, 128 КБ — история буфера обмена) */
#define SPSTK_SZ 0x8000
#define SPSTK_MEM (HI_TASK_MEM + 0x380000)
static u8 spstk_owner[SPSTK_N];                      /* задача + 1; 0 — свободен */
static void spawn_stk_free(int t) { for (int k = 0; k < SPSTK_N; k++) if (spstk_owner[k] == t + 1) spstk_owner[k] = 0; }
static __attribute__((noinline)) int run_on_stack(unsigned long top, int (*fn)(const char *), const char *arg)
{
    int ret;
#ifdef __x86_64__
    __asm__ volatile("mov %%rsp, %%r12\n mov %1, %%rsp\n mov %3, %%rdi\n call *%2\n mov %%r12, %%rsp"
        : "=a"(ret) : "r"(top), "r"(fn), "r"(arg)
        : "r12", "rdi", "rsi", "rdx", "rcx", "r8", "r9", "r10", "r11", "memory", "cc");
#else
    __asm__ volatile("mov %%esp, %%esi\n mov %1, %%esp\n sub $12, %%esp\n push %3\n call *%2\n mov %%esi, %%esp"
        : "=a"(ret) : "r"(top), "r"(fn), "r"(arg)
        : "esi", "ecx", "edx", "memory", "cc");
#endif
    return ret;
}
/* (4.5) выполнить fn на стеке 128 КБ (4 таких стека подряд): вёрстка страниц в браузере — вложенные вызовы, на сложной
   странице (Википедия) они съедали все 60 КБ стека ядра и портили переменные под ним (паника).
   big_stack_lo — ниже этого адреса спускаться нельзя (0 — не знаем): браузер проверяет сам и дальше не углубляется. */
unsigned long big_stack_lo;
int big_stack_run(int (*fn)(const char *), const char *arg)
{
    extern char __bss_end[];
    int t = task_current(), k = -1, r;
    unsigned long was = big_stack_lo, here = (unsigned long)&k;
    if (here >= SPSTK_MEM && here < SPSTK_MEM + SPSTK_N * SPSTK_SZ) return fn(arg);            /* уже на большом */
    if (t >= 0 && t < TASK_MAX && 1024 + BOOT_MEM_KB >= 128 * 1024) {
        unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f));
        for (int i = 0; i + 4 <= SPSTK_N && k < 0; i++)
            if (!spstk_owner[i] && !spstk_owner[i + 1] && !spstk_owner[i + 2] && !spstk_owner[i + 3]) { k = i; for (int j = 0; j < 4; j++) spstk_owner[i + j] = t + 1; }
        if (f & 0x200) irq_on();
    }
    if (k < 0) {
        big_stack_lo = here < 0x3FF000 && here > (unsigned long)__bss_end ? (unsigned long)__bss_end : 0;
        r = fn(arg);
    } else {
        big_stack_lo = SPSTK_MEM + (unsigned long)k * SPSTK_SZ;
        r = run_on_stack(SPSTK_MEM + (unsigned long)(k + 4) * SPSTK_SZ - 16, fn, arg);
        for (int j = 0; j < 4; j++) spstk_owner[k + j] = 0;
    }
    big_stack_lo = was;
    return r;
}
static int spawn_on_big_stack(const char *ucmd)
{
    int t = task_current();
    if (t < 0 || t >= TASK_MAX || spawn_depth[t] || 1024 + BOOT_MEM_KB < 128 * 1024) return sys_spawn(ucmd);
    int k = -1;
    unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f));
    for (int i = 0; i < SPSTK_N; i++) if (!spstk_owner[i]) { spstk_owner[i] = t + 1; k = i; break; }
    if (f & 0x200) irq_on();
    if (k < 0) return sys_spawn(ucmd);
    int r = run_on_stack(SPSTK_MEM + (unsigned long)(k + 1) * SPSTK_SZ - 16, sys_spawn, ucmd);
    spstk_owner[k] = 0;
    return r;
}
static int victim(void)                             /* какую программу выгрузить: не текущую, не со слота 0 */
{
    static int next = 1;
    for (int pass = 0; pass < 2; pass++)            /* сначала — спящие (ждут клавишу, таймер) */
        for (int n = 0; n < SLOTS - 1; n++) {
            int s = 1 + (next + n) % (SLOTS - 1);
            int t = slot_task[s];
            if (t < 0 || t >= swap_n || !task_alive(t) || t == task_current() || cpu2_id_of(t) >= 0 || slot_hold[s]) continue;
            if (timer_ticks() - swap_in_at[t] < 2 * TIMER_HZ) continue;
            if (pass == 0 && !task_waiting(t)) continue;
            next = s;
            return s;
        }
    return -1;
}
static int swap_io(int t, int s, int out)           /* слот s <-> место задачи t на диске */
{
    u8 *m = (u8 *)slot_phys(s);
    u32 lba = swap_lba0 + t * SWAP_SECS;
    for (int i = 0; i < SWAP_SECS; i++) {
        u8 *p = i < 1024 ? m + i * 512 : m + 0x3F0000 + (i - 1024) * 512;   /* 512 КБ снизу и 64 КБ сверху */
        if (!(out ? ata_write_fast(lba + i, p) : ata_read(lba + i, p))) return 0;
    }
    return 1;
}
static int swap_out_slot(int s)                     /* выгрузить программу из слота s: слот свободен */
{
    int t = slot_task[s];
    if (!swap_io(t, s, 1)) return 0;
    paging_slot_map(t, 0);                           /* 4..8 МБ у неё — "нет в памяти" */
    swapped[t] = 1;
    slot_task[s] = -1;
    swap_outs++;
    { char l[48]; ksprintf(l, "Swap: task %d moved to disk", t); klog(l); }
    return 1;
}

static int slot_take(void)
{
    irq_off();
    for (int s = 0; s < SLOTS; s++) {
        if ((slot_task[s] >= 0 && task_alive(slot_task[s])) || slot_hold[s]) continue;
        if (!slot_usable(s)) continue;
        slot_task[s] = task_current();
        irq_on();
        return s;
    }
    irq_on();
    if (!swap_on() || swap_busy) return -1;         /* все слоты заняты: выгрузить кого-нибудь на диск */
    swap_busy = task_current() + 1;
    int s = -1;
    for (int tries = 0; tries < 60 && (s = victim()) < 0; tries++) sleep_ms(50);   /* все только что вернулись — подождать */
    if (s >= 0 && swap_out_slot(s)) slot_task[s] = task_current(); else s = -1;
    swap_busy = 0;
    return s;
}

/* Ошибка страницы: если это программа, выгруженная на диск, — вернуть её */
int prog_swap_fault(struct regs *r)
{
    (void)r;
    int t = task_current();
    if (t < 0 || t >= TASK_MAX || !swapped[t]) return 0;
    u32 a = paging_fault_address();
    if (a < PROG_BASE || a >= PROG_TOP) return 0;
    irq_on();                                       /* диск — долгий, пусть другие задачи работают */
    while (swap_busy) sleep_ms(10);
    swap_busy = task_current() + 1;
    int s = -1;
    for (int k = 1; k < SLOTS && s < 0; k++)        /* свободный слот (кроме 0)? */
        if ((slot_task[k] < 0 || !task_alive(slot_task[k])) && slot_usable(k) && !slot_hold[k]) s = k;
    for (int tries = 0; s < 0 && tries < 600; tries++) {   /* выгрузить другую (подождав, если все только что вернулись) */
        s = victim();
        if (s >= 0 && !swap_out_slot(s)) s = -1;
        if (s < 0) sleep_ms(50);
    }
    int ok = s >= 0 && swap_io(t, s, 0);
    if (ok) {
        slot_task[s] = t;
        paging_slot_map(t, slot_phys(s));            /* 4 МБ, есть, запись, для программы */
        swapped[t] = 0;
        swap_ins++;
        swap_in_at[t] = timer_ticks();
        unsigned long cr3;
        __asm__ volatile("mov %%cr3, %0; mov %0, %%cr3" : "=r"(cr3) : : "memory");
    }
    swap_busy = 0;
    irq_off();
    return ok;                                      /* 0 — не вышло: пусть будет обычная ошибка */
}

void cmd_swap(char *arg)
{
    (void)arg;
    u32 st, sz;
    if (!swap_partition(&st, &sz)) { kprintf("No Runix swap partition (make it in install, M - manual).\n"); return; }
    kprintf("Swap partition: %u MB (sectors %u..%u)%s\n", sz / 2048, st, st + sz - 1, swap_on() ? "" : " - too small, needs 10 MB");
    int n = 0;
    for (int t = 0; t < TASK_MAX; t++) if (swapped[t] && task_alive(t)) n++;
    { int us = 1; for (int k = 1; k < SLOTS; k++) us += slot_usable(k); kprintf("Programs in memory: %d of %d slots, on disk now: %d\n", prog_slots_used(), us, n); }
    kprintf("Moved to disk %d times, back to memory %d times.\n", swap_outs, swap_ins);
}

/* ------------------------------------------------------------
   Сеть для программ (SYS_NET): одно TCP-соединение на систему.
   Кто его взял — запомнено; программа закончилась — закрываем.
   ------------------------------------------------------------ */
static int user_ok(u32 p, u32 len);
static int user_str_ok(u32 p);
static int upath(u32 p, char *full, int write);
static volatile int fetching = -1;              /* (4.3) общий буфер загрузки: программы — по очереди */
static int user_str_ok(u32 p);
static u8 chain_on[PWIN_COUNT];                 /* (4.3) SYS_CHAIN: что запустить после выхода программы (по окну) */
static char chain_run[200], chain_back[120];      /* одна общая ячейка: последний SYS_CHAIN */
static int udp_owner = -1;                      /* (3.4) у кого UDP-порт (чат в своей сети) */

static void net_release(int task)
{
    if (udp_owner == task) { net_app_bind(0); udp_owner = -1; }   /* (3.4) */
    if (task == task_current()) { tcp_finish(); tcp_unlisten(); }
}

static int sys_net(int op, u32 b, u32 c)
{
    int me = owner(task_current());
    if (CAGE[me].on && CAGE[me].net != 1 && op != 5) {   /* (4.5) клетка: в сеть — только с разрешения человека */
        if (!CAGE[me].net) { CAGE[me].net = 2; kprintf("\nRunix: %s is in the cage - no internet (you did not allow it)\n", CAGE[me].name); }
        return 0;
    }
    switch (op) {
    case 0: {                                   /* подключиться: b — адрес (строка), c — порт */
        if (!user_str_ok(b)) return 0;
        if (!net_up() && !net_init()) return 0;
        const char *h = (const char *)b;
        u32 ip = (!strcmp(h, "mac") || !strcmp(h, "host")) ? str_to_ip("10.0.2.2") :
                 (h[0] >= '0' && h[0] <= '9') ? str_to_ip(h) : dns_lookup(h);
        if (!ip || !tcp_connect(ip, (u16)c)) { tcp_close(); return 0; }
        return 1;
    }
    case 1:                                     /* ждать подключения: b — порт, c — сколько мс */
        if (!net_up() && !net_init()) return 0;
        if (b >> 16 ? tcp_accept2((u16)b, (u16)(b >> 16), c > 2000 ? 2000 : (int)c) : tcp_accept((u16)b, c > 2000 ? 2000 : (int)c))
            return b >> 16 ? (int)tcp_port_now() : 1;   /* (4.3) два порта: ответ — на какой позвонили */
        return 0;
    case 2: return user_ok(b, c) ? tcp_write((const void *)b, c) : -1;   /* отправить */
    case 3: return user_ok(b, c) ? tcp_read((u8 *)b, c, 0) : -1;           /* принять: сразу, не ждать */
    case 4: tcp_finish(); return 0;             /* закрыть (порт продолжаем слушать, если слушали) */
    case 5: return (int)net_my_ip();            /* мой адрес */
    case 6: {                                   /* DNS: b — имя; адрес (как в памяти: a.b.c.d) или 0 */
        if (!user_str_ok(b)) return 0;
        if (!net_up() && !net_init()) return 0;
        const char *h = (const char *)b;
        if (!strcmp(h, "mac") || !strcmp(h, "host")) return (int)str_to_ip("10.0.2.2");   /* (3.6) компьютер-хозяин, как в op 0 */
        return (int)((h[0] >= '0' && h[0] <= '9') ? str_to_ip(h) : dns_lookup(h));
    }
    case 7: return user_ok(b, c) ? tcp_read((u8 *)b, c, 200) : -1;      /* принять: подождать до 0,2 с */
    case 8: {                                   /* скачать адрес (http/https): b — адрес, c -> { буфер, размер } */
        if (!user_str_ok(b) || !user_ok(c, 8)) return -1;
        u32 *bm = (u32 *)c;
        u32 ub = bm[0], um = bm[1];
        if (!user_ok(ub, um)) return -1;
        if (!net_up() && !net_init()) return -1;
        for (;;) { irq_off(); if (fetching < 0 || !task_alive(fetching)) { fetching = task_current(); irq_on(); break; } irq_on(); sleep_ms(20); }
        u8 *data;
        int n = web_fetch_big((const char *)b, &data);
        if (n > 0 && (u32)n > um) n = um;
        if (n > 0) memcpy((void *)ub, data, n);
        fetching = -1;
        return n < 0 ? -1 : n;
    }
    /* (3.4) UDP — сообщения всем в своей сети или одному (чат сам находит друзей) */
    case 9:                                     /* занять порт: b — номер (0 — отпустить) */
        if (udp_owner >= 0 && udp_owner != me && task_alive(udp_owner)) return 0;
        if (!b) { if (udp_owner == me) { net_app_bind(0); udp_owner = -1; } return 1; }
        if (!net_local()) return 0;                 /* нет DHCP — локальный адрес 169.254.x.y */
        udp_owner = me; net_app_bind((u16)b); return 1;
    case 10: {                                  /* отправить: b -> { адрес, порт, данные... }, c — длина данных */
        if (c > 512 || !user_ok(b, 8 + c)) return 0;   /* (4.5) сначала — наш ли это адрес, потом читать по нему */
        if (udp_owner != me && udp_owner >= 0 && task_alive(udp_owner) && (u16)((u32 *)b)[1] == net_app_port()) return 0;   /* (4.3) слать можно и без своего порта (wake), но не на чужой занятый */
        u32 *h = (u32 *)b;
        return net_app_send(h[0], (u16)h[1], (const u8 *)b + 8, c);
    }
    case 12:                                    /* (4.3) пароль администратора: b — имя, c — пароль (для серверов из Магазина) */
        if (!user_str_ok(b) || !user_str_ok(c)) return 0;
        return users_net_check(tcp_peer_ip(), (const char *)b, (const char *)c, 1);
    case 22: {                                  /* (4.3) сырой HTTP(S): b -> { хост, порт, tls, запрос, длина, ответ, размер } */
        if (!user_ok(b, 28)) return -1;
        u32 a[7]; memcpy(a, (const void *)b, 28);   /* (4.5) копия: другой поток программы мог поменять числа после проверки */
        if (!user_str_ok(a[0]) || !user_ok(a[3], a[4]) || !user_ok(a[5], a[6]) || a[6] < 64) return -1;
        if (!net_up() && !net_init()) return -1;
        return http_raw((const char *)a[0], (u16)a[1], a[2], (const u8 *)a[3], a[4], (u8 *)a[5], a[6]);
    }
    case 24: {                                  /* (4.3) служба (ssh) работает дальше от имени вошедшего: b — имя, 0 — снова как служба */
        int t = task_current();
        if (!is_svc[t] || (b && !user_str_ok(b))) return 0;
        return user_task_as(t, b ? (const char *)b : 0);
    }
    case 23: return user_str_ok(b) && user_is_admin_name((const char *)b);   /* (4.3) ssh по ключу: администратор ли это */
    case 13: return (int)tcp_peer_ip();   /* (4.3) адрес гостя */
    case 14:                                    /* (4.3) пароль любого пользователя (почтовый сервер) */
        if (!user_str_ok(b) || !user_str_ok(c)) return 0;
        return users_net_check(tcp_peer_ip(), (const char *)b, (const char *)c, 0);
    case 15: return user_str_ok(b) && users_exists((const char *)b);   /* (4.3) есть ли такой пользователь */
    case 16:                                    /* (4.3) статистика: b -> 8 чисел: свободно ЦП (тики), всего тиков, КБ принято, КБ отправлено, диск свободно/всего КБ, память МБ, задач */
        if (!user_ok(b, 32)) return 0;
        { u32 *o = (u32 *)b; o[0] = task_idle_ticks(); o[1] = timer_ticks(); o[2] = net_rx_kb; o[3] = net_tx_kb;
          o[4] = fs_free_bytes() >> 10; o[5] = fs_total_bytes() >> 10; o[6] = mem_total_mb(); o[7] = task_count(); }
        return 1;
    case 26:                                    /* (4.3) «Датчики»: b -> 32 числа + имя процессора (48) + имя видеокарты (48) */
        if (!user_ok(b, 128 + 96)) return 0;
        return sensors_get((u32 *)b, (char *)b + 128, (char *)b + 176);
    case 19: {                                  /* (4.3) здоровье диска: b — 512 байт; 1 ATA SMART, 2 NVMe, 0 нет */
        if (!user_ok(b, 512)) return 0;
        u8 t[512];
        int k = disk_smart(t);
        if (k) memcpy((void *)(unsigned long)b, t, 512);
        return k;
    }
    case 20: return udp_owner == me ? net_app_last_sport() : 0;   /* (4.3) порт отправителя последнего UDP-пакета */
    case 21: {                                  /* (4.3) ответить: b -> { адрес, порт, данные... }, c — длина данных */
        if (udp_owner != me || c > 512 || !user_ok(b, c + 8)) return 0;
        u32 *h = (u32 *)b;
        return net_app_reply(h[0], (u16)h[1], (const u8 *)b + 8, c);
    }
    case 25: return in_bg[task_current()] && spawn_depth[task_current()] > 0;   /* (4.3) запущена из ssh/веб-консоли (want_stop: сразу «стоп») */
    case 18: return in_bg[task_current()] && !spawn_depth[task_current()];   /* (4.3) запущенная из ssh/веб-консоли — не служба: Esc её останавливает */      /* (4.3) я в фоне? (службы сервера молчат) */
    case 17: {                                  /* (4.3) дописать в конец файла (/data, /usb, /mac): b — путь, c -> { данные, длина, создать } */
        char p[FS_PATH_MAX];
        if (!user_ok(c, 12) || !upath(b, p, 1)) return 0;
        u32 h[3]; memcpy(h, (const void *)c, 12);
        if (h[1] > 0x7FFFFFFF || !user_ok(h[0], h[1])) return 0;
        return fs_append(p, (const void *)(unsigned long)h[0], (int)h[1], (int)h[2]);
    }
    case 11: {                                  /* принять: b -> { адрес отправителя, данные... }, c — сколько влезает (с адресом) */
        if (udp_owner != me || c < 8 || !user_ok(b, c)) return 0;
        u32 src;
        int n = net_app_recv(&src, (u8 *)b + 4, c - 4);
        if (n > 0) *(u32 *)b = src;
        return n;
    }
    }
    return -1;
}

static int cpu2_id[TASK_MAX] = { [0 ... TASK_MAX - 1] = -1 };   /* какая программа второго процессора у задачи-посредника */
static void prog_killed(int task);
void prog_forget(int task)
{
    if (task < 0 || task >= TASK_MAX) return;
    if (cpu2_id[task] >= 0) { smp_kill_user(cpu2_id[task]); cpu2_id[task] = -1; }   /* kill — снять и со второго процессора */
    net_release(task);
    kbd_op(KBD_TASKGONE, task, 0);
    prog_killed(task);                               /* (4.5) потоки, файлы, звук, большая память */
    if (fetching == task) fetching = -1;
    if (swap_busy == task + 1) swap_busy = 0;
    for (int s = 0; s < SLOTS; s++) if (slot_task[s] == task) { slot_task[s] = -1; slot_hold[s] = 0; }
    swapped[task] = 0;
    running[task] = in_bg[task] = win_of[task] = 0; is_svc[task] = 0; user_task_as(task, 0); spawn_stk_free(task);
}

/* Для диспетчера задач: задача t выполняет программу? (1 — да; *cpu2 — на втором процессоре) */
int prog_task_info(int t, int *cpu2)
{
    *cpu2 = t >= 0 && t < TASK_MAX && cpu2_id[t] >= 0;
    for (int s = 0; s < SLOTS; s++) if (slot_task[s] == t && t >= 0) return 1;
    return 0;
}

static int cpu2_id_of(int t) { return t >= 0 && t < TASK_MAX ? cpu2_id[t] : -1; }

int prog_slots_used(void)
{
    int n = 0;
    for (int s = 0; s < SLOTS; s++) if (slot_task[s] >= 0 && task_alive(slot_task[s])) n++;
    return n;
}

/* entry.asm: программа вот-вот начнётся. Прерывания из неё
   будут класть регистры на стек ядра этой задачи — чуть ниже */
void user_enter_hook(u32 esp) { task_set_esp0(esp); }

static const char *exception_name(int n)
{
    static const char *names[] = { "Division by zero", 0, 0, 0, 0, 0, "Invalid instruction",
        0, 0, 0, 0, 0, "Stack fault", "General protection fault", "Page fault" };
    return n < 15 && names[n] ? names[n] : "Exception";
}

/* ------------------------------------------------------------
   Большие программы (2.6): файл с подписью "RUNB" — для программ,
   перенесённых с Unix (Doom, Lua...). Живут по адресу 1 ГБ
   (BIGV), памяти — 11.5 МБ: на это время им отдаётся память
   браузера (64..76 МБ, как видео 720p). Последние 512 КБ —
   ядру: буфер файла, который программа пишет.
   Одна большая программа за раз.
   ------------------------------------------------------------ */
#define BIGV       0x40000000u
#define BIG_PHYS   0x4000000u
#define BIGP_SIZE   0xB80000u                 /* 11.5 МБ программе */
#define BIG_WBUF   ((u8 *)(BIG_PHYS + BIGP_SIZE))   /* 512 КБ: что программа пишет в файл (до close) */
#define BIG_WMAX   0x80000
int prog_big_active;                         /* память браузера сейчас у большой программы */
static int big_task = -1, big_who = -1;      /* (4.5) big_who — чья она, даже пока работает дочерняя */
int prog_big_busy(void)                      /* занята? (если программу убили — освободить) */
{
    if (prog_big_active && big_who >= 0 && !task_alive(big_who)) { prog_big_active = 0; big_task = big_who = -1; web_mem_lend(0); }
    return prog_big_active;
}
/* ---------- потоки (с 2.8): у "большой" программы может быть до 8 потоков ----------
   Поток — своя задача с той же памятью (CR3), что у программы. Два процессора —
   код потока идёт на втором (run_cpu2), системные вызовы — здесь, в задаче потока.
   Окно, файлы, сеть у потока — общие с программой (owner). */
#define NTHR 8
static struct { volatile int used, done, task, parent; int ret; } thr[NTHR];
static int thr_of[TASK_MAX] = { [0 ... TASK_MAX - 1] = -1 };   /* задача -> номер потока */
static u32 prog_dir[TASK_MAX];                                  /* таблица страниц программы задачи */
static int owner(int t) { int k = t >= 0 && t < TASK_MAX ? thr_of[t] : -1; return k >= 0 ? thr[k].parent : t; }
int prog_owner(int t) { return owner(t); }                      /* (keyboard.c: клавиши потоку — как его программе) */
static int is_big(int t) { return prog_big_active && big_task == owner(t); }
/* (с 3.1) память выше 4 ГБ (64 бита, UEFI): большой программе — ещё кусок сразу за её 12 МБ */
#define HI_V   (BIGV + 0xC00000u)
static u32 hi_bytes(void)
{
#ifdef __x86_64__
    u32 mb = himem_mb > 1012 ? 1012 : himem_mb & ~1u;           /* до 1 ГБ (адреса 1..2 ГБ) */
    return mb << 20;
#else
    return 0;
#endif
}

/* Указатель от программы: лежит ли [p, p+len) в памяти программы? */
static int user_ok(u32 p, u32 len)
{
    if (is_big(task_current()) && p >= BIGV && p + len <= BIGV + BIGP_SIZE && p + len >= p) return 1;
    if (is_big(task_current()) && hi_bytes() && p >= HI_V && p + len <= HI_V + hi_bytes() && p + len >= p) return 1;
    return p >= PROG_BASE && p + len <= PROG_TOP && p + len >= p;
}

static int user_str_ok(u32 p)
{
    u32 lo = PROG_BASE, hi = PROG_TOP;
    if (is_big(task_current()) && p >= BIGV) { lo = BIGV; hi = BIGV + BIGP_SIZE; }
    if (is_big(task_current()) && hi_bytes() && p >= HI_V) { lo = HI_V; hi = HI_V + hi_bytes(); }
    for (u32 a = p; a < hi; a++) {
        if (a < lo) return 0;
        if (*(char *)a == 0) return 1;
    }
    return 0;
}

/* ---------- файлы по номерам (open/read/write/lseek/close) — для библиотеки C ---------- */
#define NFD 8
struct fdesc { int used, task, wr, depth; u32 pos, size, flushed; char path[FS_PATH_MAX]; };   /* flushed — уже дописано на диск (большие файлы, с 2.8) */
static struct fdesc fds[NFD];
static volatile int wbuf_owner = -1;                  /* какой fd пишет в BIG_WBUF */
static int fd_get(int fd) { fd -= 3; return fd >= 0 && fd < NFD && fds[fd].used && fds[fd].task == owner(task_current()) ? fd : -1; }

/* (3.3) Системные файлы — не для программ. Даже если программу запустил администратор,
   она не может менять /sys (ядро, модуль, нейросеть), /etc (пароли), /bin (программы),
   списки Магазина и ключи Bluetooth — и не может читать пароли (/etc/shadow).
   Менять их могут только сама система (update, ruinst) и команды в терминале. */
int sys_path_protected(const char *path, int write)
{
    char full[FS_PATH_MAX * 3], parts[8][48];
    int n = 0, np = 0;
    if (strlen(path) + FS_PATH_MAX + 2 > sizeof(full)) return 1;   /* (4.5) раньше длинный хвост отрезали и проверяли не тот путь */
    if (path[0] != '/') { const char *c = fs_cwd(); while (*c && n < FS_PATH_MAX) full[n++] = *c++; full[n++] = '/'; }
    for (const char *p = path; *p && n < (int)sizeof(full) - 1; p++) full[n++] = *p;
    full[n] = 0;
    for (const char *p = full; *p; ) {                  /* разобрать на части, учесть . и .. */
        while (*p == '/') p++;
        const char *st = p;
        while (*p && *p != '/') p++;
        int l = p - st;
        if (!l || (l == 1 && st[0] == '.')) continue;
        if (l == 2 && st[0] == '.' && st[1] == '.') { if (np) np--; continue; }
        if (np >= 8) np++;                                  /* глубже восьмой папки имена не нужны, но ".." считать надо */
        else { int k = l < 47 ? l : 47; for (int i = 0; i < k; i++) parts[np][i] = st[i] >= 'A' && st[i] <= 'Z' ? st[i] + 32 : st[i]; parts[np][k] = 0; np++; }
    }
    if (!np) return write;                              /* сам корень */
    if (!write) return np >= 2 && !strcmp(parts[0], "etc") && !memcmp(parts[1], "shadow", 6);   /* shadow и shadow2 */
    if (!strcmp(parts[0], "sys") || !strcmp(parts[0], "etc") || !strcmp(parts[0], "bin") || !strcmp(parts[0], "boot")) return 1;
    if (!strcmp(parts[0], "var") && np == 1) return write > 1;   /* (4.5) переименовать или удалить всю /var — нельзя */
    if (!strcmp(parts[0], "var") && np >= 2 && (!strcmp(parts[1], "ruinst") || !strcmp(parts[1], "bt.dat") || !strcmp(parts[1], "log.txt"))) return 1;
    return 0;
}
static int blocked(const char *path, int write)         /* 1 — нельзя (и сказать один раз); write 2 — удалить, переименовать */
{
    static u8 told[TASK_MAX];
    int t = task_current(), o = owner(t);
    if (CAGE[o].on && kbd_op(KBD_CAGEOK, (long)path, (write != 0) | o << 1) != 1) {   /* (4.5) клетка */
        if (!told[t]) { told[t] = 1; kprintf("\nRunix: %s is in the cage - it may not touch %s\n", CAGE[o].name, path); }
        return 1;
    }
    if (!sys_path_protected(path, write)) return 0;
    if (!told[t]) { told[t] = 1; kprintf("\nRunix: blocked - may not %s %s\n", write ? "change" : "read", path); }
    char l[160]; ksprintf(l, "Security: a program tried to %s %s - blocked", write ? "change" : "read", path); klog(l);
    return 1;
}
/* (4.5) Путь от программы -> полный путь в памяти ядра (full — FS_PATH_MAX) и можно ли туда. Проверяем и открываем
   одну и ту же копию: длинный путь раньше проверяли целиком, а открывали обрезанным до 127 букв (так читался /etc/shadow),
   а другой поток программы мог подменить буквы между проверкой и открытием. 1 — можно */
static int upath(u32 p, char *full, int write)
{
    if (!user_str_ok(p)) return 0;
    char t[FS_PATH_MAX * 2];
    const volatile char *s = (const volatile char *)p;
    u32 n = 0;
    while (n < sizeof(t) - 1 && (t[n] = s[n])) n++;
    if (n == sizeof(t) - 1) return 0;
    t[n] = 0;
    return fs_abs(t, full) && !blocked(full, write);
}

static int sys_open(const char *path, int flags)
{
    int k = -1, me_ = owner(task_current()), wr = (flags & 3) != 0;
    if (wr && !is_big(task_current())) return -1;           /* писать файлы кусками — только большим программам */
    irq_off();                                              /* (4.5) место занять сразу: две программы могли получить одно и то же */
    for (int i = 0; i < NFD; i++) if (!fds[i].used) { k = i; break; }
    if (k < 0 || (wr && wbuf_owner >= 0)) { irq_on(); return -1; }
    struct fdesc *f = &fds[k];
    memset(f, 0, sizeof(*f));
    f->task = me_; f->depth = spawn_depth[me_]; f->wr = wr;
    f->used = 1;
    if (wr) wbuf_owner = k;
    irq_on();
    ksprintf(f->path, "%s", path);
    u32 sz = 0;
    int t = fs_stat(path, &sz), ok = wr ? t != 2 : t == 1;
    if (ok && !wr) f->size = sz;
    if (ok && (flags & 3) == 2 && t == 1) {                 /* 1 — записать заново, 2 — дописать в конец */
        if (sz <= BIG_WMAX) { int n = fs_read_file(path, BIG_WBUF, BIG_WMAX); if (n < 0) ok = 0; else f->pos = f->size = n; }
        else f->flushed = sz;                               /* (4.5) больше 512 КБ: старое остаётся на диске, новое — в конец (раньше старое пропадало) */
    }
    if (!ok) { if (wr) wbuf_owner = -1; f->used = 0; return -1; }
    return k + 3;                                           /* 0, 1, 2 — ввод, вывод, ошибки */
}
static int sys_close(int fd)
{
    int k = fd_get(fd);
    if (k < 0) return -1;
    int ok = 1;
    if (fds[k].wr) {
        if (fds[k].flushed) ok = !fds[k].size || fs_append(fds[k].path, BIG_WBUF, fds[k].size, 0);   /* хвост большого файла */
        else ok = fs_write_file(fds[k].path, BIG_WBUF, fds[k].size);
        wbuf_owner = -1;
    }
    fds[k].used = 0;
    return ok ? 0 : -1;
}
static void fd_close_all(int t) { for (int i = 0; i < NFD; i++) if (fds[i].used && fds[i].task == t && fds[i].depth >= spawn_depth[t]) sys_close(i + 3); }   /* файлы родителя (SYS_SPAWN) — не трогать */
static int sys_read(int fd, u8 *buf, u32 n)
{
    if (fd == 0) return getkey();            /* (ввод с клавиатуры — по букве; библиотека C сама собирает строку) */
    int k = fd_get(fd);
    if (k < 0) return -1;
    struct fdesc *f = &fds[k];
    if (f->wr) { if (f->pos >= f->size) return 0; if (n > f->size - f->pos) n = f->size - f->pos; memcpy(buf, BIG_WBUF + f->pos, n); f->pos += n; return n; }
    if (f->pos >= f->size) return 0;
    if (n > f->size - f->pos) n = f->size - f->pos;
    int got = fs_read_at(f->path, f->pos, buf, n);
    if (got > 0) f->pos += got;
    return got;
}
static int sys_write(int fd, const u8 *buf, u32 n, int w)
{
    if (fd == 1 || fd == 2) {                /* экран (или окно программы) */
        for (u32 i = 0; i < n; i++) { if (w) pwin_putc(w - 1, buf[i]); else putch(buf[i]); }
        return n;
    }
    int k = fd_get(fd);
    if (k < 0 || !fds[k].wr) return -1;
    struct fdesc *f = &fds[k];
    u32 done = 0;
    while (done < n) {
        if (f->pos >= BIG_WMAX) {                       /* буфер полон: пишут подряд — дописать на диск (/data, /usb, /mac) */
            if (f->pos != f->size || !fs_append(f->path, BIG_WBUF, f->size, f->flushed == 0)) return done ? (int)done : -1;
            f->flushed += f->size; f->pos = f->size = 0;
        }
        if (f->pos > f->size) memset(BIG_WBUF + f->size, 0, f->pos - f->size);   /* (4.5) пропуск (lseek вперёд) — нули, а не чужой прошлый файл */
        u32 k2 = n - done; if (k2 > BIG_WMAX - f->pos) k2 = BIG_WMAX - f->pos;
        memcpy(BIG_WBUF + f->pos, buf + done, k2);
        f->pos += k2; done += k2;
        if (f->pos > f->size) f->size = f->pos;
    }
    return n;
}
static int sys_lseek(int fd, int off, int whence)
{
    int k = fd_get(fd);
    if (k < 0) return -1;
    struct fdesc *f = &fds[k];
    long base = f->wr ? (long)f->flushed : 0;           /* (у большого записываемого файла начало уже на диске) */
    long np = whence == 0 ? off : whence == 1 ? base + (long)f->pos + off : base + (long)f->size + off;
    if (np < base) return -1;
    f->pos = np - base;
    return (int)np;
}
/* звук программы: кадры (левый, правый) 16 бит, 48 кГц — в поток HD Audio. buf 0 — сколько можно дописать.
   Держим впереди не больше ~0.12 с: звук не отстаёт от игры */
static int pcm_task = -1;
#define PCM_AHEAD 5760
static int sys_pcm(u32 buf, u32 frames)
{
    if (!hda_present()) return -1;
    int t = task_current();
    if (pcm_task != t) { pcm_task = t; hda_stream_start(); }
    int space = hda_stream_space();
    int queued = 16384 - 64 - space;                 /* кольцо карты — 16384 кадра (hda.c RING_F) */
    int allow = PCM_AHEAD - queued;
    if (allow < 0) allow = 0;
    if (!buf) return allow;
    if (frames > (u32)allow) frames = allow;
    if (!user_ok(buf, frames * 4)) return -1;
#ifdef PCM_DEBUG
    { static int peak; static u32 tot, last; const short *b = (const short *)buf;
      for (u32 i = 0; i < frames * 2; i++) { int v = b[i] < 0 ? -b[i] : b[i]; if (v > peak) peak = v; }
      tot += frames;
      if (timer_ticks() - last > 5 * TIMER_HZ) { char m[64]; ksprintf(m, "pcm: %u frames, peak %d", tot, peak); klog(m); peak = 0; last = timer_ticks(); } }
#endif
    hda_stream_write((const short *)buf, frames);
    return frames;
}
static int rec_task = -1;                            /* (4.4) кто записывает с микрофона */
static void pcm_release(int t) { if (pcm_task == t) { hda_stop(); pcm_task = -1; } if (rec_task == t) { hda_rec_stop(); rec_task = -1; } }
/* (4.4) SYS_REC: buf = 0 — остановить; иначе забрать до max кадров (звать чаще 0.3 с). -1 — нет HD Audio */
static int sys_rec(u32 buf, u32 max)
{
    int t = task_current();
    if (!buf) { if (rec_task == t) { hda_rec_stop(); rec_task = -1; } return 0; }
    if (!hda_present() && !hda_init()) return -1;
    if (max > 16384) max = 16384;
    if (!user_ok(buf, max * 4)) return -1;
    if (rec_task != t) { if (!hda_rec_start()) return -1; rec_task = t; }
    return hda_rec_read((short *)(unsigned long)buf, max);
}

/* список папки: имена через \n, папки — с "/" в конце */
static int sys_listdir(const char *path, char *out, u32 max)
{
    static struct fs_item it[64];
    static volatile int busy = -1;                       /* (4.5) список один на всех: программы — по очереди */
    for (;;) { irq_off(); if (busy < 0 || busy == task_current() || !task_alive(busy)) { busy = task_current(); irq_on(); break; } irq_on(); sleep_ms(2); }
    int n = fs_list(path, it, 64), o = 0;
    for (int i = 0; i < n; i++) {
        int l = strlen(it[i].name);
        if ((u32)(o + l + 3) > max) break;
        memcpy(out + o, it[i].name, l); o += l;
        if (it[i].is_dir) out[o++] = '/';
        out[o++] = '\n';
    }
    if (n >= 0 && (u32)o < max) out[o] = 0;
    busy = -1;
    return n < 0 ? -1 : o;
}

enum {
    SYS_EXIT = 1, SYS_PUTC, SYS_PUTS, SYS_GETKEY, SYS_KEY_READY, SYS_SLEEP,
    SYS_TICKS, SYS_COLOR, SYS_CLEAR, SYS_PUT_AT, SYS_BEEP, SYS_READ_FILE,
    SYS_WRITE_FILE, SYS_TIME,
    SYS_GFX_PIXEL, SYS_GFX_RECT, SYS_GFX_SIZE, SYS_MOUSE, SYS_GFX_TEXT,     /* 15..19: графика в окне */
    SYS_READ_STDIN,                                                       /* 20: вход из канала | */
    SYS_NOTE, SYS_MUSIC,                                                  /* 21, 22: музыка в фоне */
    SYS_USER,                                                             /* 23: имя пользователя */
    SYS_NET,                                                              /* 24: сеть (TCP) */
    SYS_KEY_HELD,                                                         /* 25: держат ли клавишу (окно) */
    /* 26..: для библиотеки C (программы с Unix) */
    SYS_OPEN, SYS_CLOSE, SYS_READ, SYS_WRITE, SYS_LSEEK,                  /* 26..30 */
    SYS_STAT, SYS_UNLINK, SYS_MKDIR, SYS_RENAME, SYS_MS,                  /* 31..35 */
    SYS_FB, SYS_MEMTOP, SYS_LISTDIR,                                      /* 36..38 */
    SYS_PCM,                                                              /* 39: звук: 48 кГц, 16 бит, стерео */
    SYS_MOUSEREL,                                                         /* 40: мышь для игр (сдвиг и кнопки) */
    SYS_THREAD, SYS_JOIN,                                                 /* 41, 42: потоки */
    SYS_DATE,                                                             /* 43: дата и время — секунды с 1970 (по часам компьютера) */
    SYS_TERMSIZE,                                                         /* 44: размер экрана для программы: столбцов | строк << 16 */
    SYS_SPAWN,                                                            /* 45: (с 3.0) выполнить команду и дождаться: код выхода */
    SYS_LANG,                                                             /* 46: (3.6) язык Runix (1 — русский) */
    SYS_CHARMAP,                                                          /* 47: (4.3) наш код буквы <-> Юникод (серверам: имена файлов в UTF-8) */
    SYS_CRYPTO,                                                           /* 48: (4.3) шифры ядра: SHA-256, HMAC, x25519, AES-GCM, ECDSA P-256 */
    SYS_CHAIN,                                                            /* 49: (4.3) после выхода запустить "ПРОГРАММА АРГУМЕНТЫ", потом меня снова с b */
    SYS_REC,                                                              /* 50: (4.4) микрофон: 48 кГц стерео 16 бит (Диктофон) */
    SYS_DESK                                                              /* 51: (4.7) стол: a = 0 — уведомление b; 1 — открыть b (программа, файл, папка, сайт) */
};

/* Программа в окне RuniDesk: всё — в окно */
static int win_syscall(int w, struct regs *r)
{
    u32 a = r->ebx, b = r->ecx, c = r->edx;
    switch (r->eax) {
    case SYS_PUTC:  pwin_putc(w, (char)a); return 1;
    case SYS_PUTS:  if (user_str_ok(a)) for (const char *p = (const char *)a; *p; p++) pwin_putc(w, *p); return 1;
    case SYS_GETKEY: r->eax = pwin_getkey(w); return 1;
    case SYS_KEY_READY: r->eax = pwin_key_ready(w); return 1;
    case SYS_COLOR: pwin_color(w, a & 15); return 1;
    case SYS_CLEAR: pwin_clear(w); return 1;
    case SYS_PUT_AT: pwin_put_at(w, a, b, c & 0xFF, c >> 8); return 1;
    case SYS_GFX_PIXEL: pwin_pixel(w, a, b, c); return 1;
    case SYS_GFX_RECT: pwin_rect(w, a & 0xFFFF, a >> 16, b & 0xFFFF, b >> 16, c); return 1;
    case SYS_GFX_SIZE: if (a == 1) pwin_big(w); r->eax = pwin_size(); return 1;   /* (3.3) 1 — окно в 2 раза больше */
    case SYS_KEY_HELD: r->eax = pwin_held(w, a); return 1;
    case SYS_MOUSE: r->eax = a == 1 ? pwin_mouse_abs(w) : pwin_mouse(w); return 1;   /* (4.3) 1 — где мышь сейчас */
    case SYS_MOUSEREL: r->eax = pwin_mouse_rel(w); return 1;
    case SYS_GFX_TEXT: if (user_str_ok(b)) pwin_text(w, a & 0xFFFF, a >> 16, (const char *)b, c); return 1;
    case SYS_FB: {                                   /* кадр: буфер (байт — номер цвета), w | h << 16, палитра RGB 768 байт или 0 */
        u32 fw = b & 0xFFFF, fh = b >> 16;
        if (!is_big(task_current()) || !fw || !fh || fw > 640 || fh > 480 || a < BIGV || a + fw * fh > BIGV + BIGP_SIZE || !user_ok(a, fw * fh) || (c && !user_ok(c, 768))) { r->eax = (u32)-1; return 1; }
        pwin_fb(w, BIG_PHYS + (a - BIGV), fw, fh, c ? (const u8 *)c : 0);
        r->eax = 0;
        return 1; }
    }
    return 0;
}

/* int 0x80 из программы */
static u32 syscall_in(struct regs *r);
u32 syscall(struct regs *r)
{
    u32 fpu[2];
    fpu_kernel(fpu);
    u32 ret = syscall_in(r);
    fpu_user(fpu);
    return ret;
}
static u32 syscall_in(struct regs *r)
{
    char p1[FS_PATH_MAX], p2[FS_PATH_MAX];  /* (4.5) пути — копиями в ядре (upath) */
    irq_on();                           /* пока ядро работает на программу, прерывания идут */
    if (stop_req[task_current()] && running[task_current()] && cpu2_id_of(task_current()) < 0) {   /* Ctrl+C в окне Terminal (посредника второго процессора останавливает run_cpu2) */
        int t = task_current();
        stop_req[t] = 0; running[t] = 0;
        leave_user(-5, kesp[t]);
    }
    u32 a = r->ebx, b = r->ecx, c = r->edx;
    int w = win_of[owner(task_current())];
    if (w && win_syscall(w - 1, r)) return (u32)r;
    switch (r->eax) {
    case SYS_GFX_PIXEL: case SYS_GFX_RECT: case SYS_GFX_TEXT: break;   /* не в окне — рисовать некуда */
    case SYS_GFX_SIZE: case SYS_MOUSE: case SYS_KEY_HELD: case SYS_MOUSEREL: r->eax = 0; break;
    case SYS_NOTE: r->eax = music_note(a, b); break;        /* нота в очередь: частота, мс */
    case SYS_MUSIC:                     /* 0 — сколько нот осталось, 1 — стоп */
        if (a == 1) music_stop();
        r->eax = music_pending();
        break;
    case SYS_NET: r->eax = (u32)sys_net(a, b, c); break;
    case SYS_USER:                      /* буфер (не меньше 16 байт): кто вошёл */
        if (user_ok(a, 16)) { const char *n = user_name(); ksprintf((char *)a, "%s", n[0] ? n : "admin"); }
        break;
    case SYS_READ_STDIN:                /* буфер, размер; -1 — канала нет */
        r->eax = (!in_bg[task_current()] && user_ok(a, b)) ? (u32)shell_stdin_read((char *)a, b) : (u32)-1;
        break;
    case SYS_EXIT:  running[task_current()] = 0; leave_user(a, kesp[task_current()]); break;
    case SYS_PUTC:  putch((char)a); break;
    case SYS_PUTS:  if (user_str_ok(a)) puts((const char *)a); break;
    case SYS_GETKEY:                    /* фоновой программе клавиатура не достаётся */
        if (in_bg[task_current()]) {     /* (4.3) запущенной из ssh/веб-консоли — Esc: игры и читалки сразу выходят, а не ждут вечно */
            sleep_ms(100);
            r->eax = spawn_depth[task_current()] > 0 ? 27 : 0;
        } else r->eax = getkey();
        break;
    case SYS_KEY_READY: r->eax = in_bg[task_current()] ? 0 : key_ready(); break;
    case SYS_SLEEP: sleep_ms(a); break;
    case SYS_TICKS: r->eax = timer_ticks(); break;
    case SYS_COLOR: set_color(a & 15, BLACK); break;
    case SYS_CLEAR: screen_clear(); break;
    case SYS_PUT_AT:                    /* x, y, буква | цвет << 8 */
        if (a < 80 && b < 25 && !vga_is_graphics()) screen_put(a, b, c & 0xFF, c >> 8);
        break;
    case SYS_BEEP:  sound_fx(a, b); break;
    case SYS_READ_FILE:                 /* путь, буфер, размер буфера */
        r->eax = (user_ok(b, c) && upath(a, p1, 0)) ? (u32)fs_read_file(p1, (void *)b, c) : (u32)-1;
        break;
    case SYS_WRITE_FILE:
        { u32 sz; if (user_str_ok(a) && !strncmp((const char *)a, "/var/", 5) && fs_stat("/var", &sz) != 2) fs_mkdir("/var"); }   /* на чистой системе её ещё нет: рекорды игр терялись */
        r->eax = (user_ok(b, c) && upath(a, p1, 1)) ? (u32)fs_write_file(p1, (void *)b, c) : 0;
        break;
    case SYS_TIME:                      /* часы, минуты, секунды в одном числе */
        { struct datetime t; rtc_read(&t); r->eax = t.hour * 10000 + t.min * 100 + t.sec; }
        break;
    case SYS_OPEN:   r->eax = upath(a, p1, (b & 3) != 0) ? (u32)sys_open(p1, b) : (u32)-1; break;
    case SYS_CLOSE:  r->eax = (u32)sys_close(a); break;
    case SYS_READ:   r->eax = a == 0 ? (in_bg[task_current()] ? (u32)-1 : (u32)getkey()) : user_ok(b, c) ? (u32)sys_read(a, (u8 *)b, c) : (u32)-1; break;   /* fd 0 — клавиатура, по букве */
    case SYS_WRITE:  r->eax = user_ok(b, c) ? (u32)sys_write(a, (const u8 *)b, c, win_of[owner(task_current())]) : (u32)-1; break;
    case SYS_LSEEK:  r->eax = (u32)sys_lseek(a, (int)b, c); break;
    case SYS_STAT:   { u32 sz = 0; int t = upath(a, p1, 0) ? fs_stat(p1, &sz) : 0; if (b && user_ok(b, 4)) *(u32 *)b = sz; r->eax = t; } break;   /* 0 нет, 1 файл, 2 папка */
    case SYS_UNLINK: r->eax = upath(a, p1, 2) && fs_remove(p1) ? 0 : (u32)-1; break;
    case SYS_MKDIR:  r->eax = upath(a, p1, 1) && fs_mkdir(p1) ? 0 : (u32)-1; break;
    case SYS_RENAME: r->eax = upath(a, p1, 2) && upath(b, p2, 1) && fs_rename(p1, p2) ? 0 : (u32)-1; break;
    case SYS_MS:     r->eax = timer_ticks() * (1000 / TIMER_HZ); break;
    case SYS_MEMTOP:                    /* a: 0 — верх памяти, 1/2 — начало/конец памяти выше 4 ГБ (с 3.1; 0 — нет) */
        if (a == 1 || a == 2) r->eax = is_big(task_current()) && hi_bytes() ? (a == 1 ? HI_V : HI_V + hi_bytes()) : 0;
        else r->eax = is_big(task_current()) ? BIGV + BIGP_SIZE : PROG_TOP;
        break;
    case SYS_LISTDIR: r->eax = user_ok(b, c) && upath(a, p1, 0) ? (u32)sys_listdir(p1, (char *)b, c) : (u32)-1; break;
    case SYS_FB:     r->eax = (u32)-1; break;   /* кадр — только в окне рабочего стола */
    case SYS_PCM:    r->eax = (u32)sys_pcm(a, b); break;
    case SYS_REC:    r->eax = (u32)sys_rec(a, b); break;
    case SYS_THREAD: r->eax = (u32)sys_thread(a, b); break;
    case SYS_JOIN:   r->eax = (u32)sys_join((int)a); break;
    case SYS_LANG:   r->eax = fs_setting_get(SET_LANG); break;
    case SYS_CRYPTO: {                  /* a — что, b -> 10 чисел: адреса (проверяем каждый) и длины */
        u32 A[10], ok = user_ok(b, 40);
        if (ok) memcpy(A, (const void *)(unsigned long)b, 40);   /* (4.5) копия: проверяем и берём одни и те же числа */
        if (ok) switch (a) {
        case 0: ok = A[1] <= 4096 && user_ok(A[0], A[1]); break;
        case 1: ok = user_ok(A[0], A[1]) && user_ok(A[2], 32); break;
        case 2: ok = A[1] <= 256 && user_ok(A[0], A[1]) && user_ok(A[2], A[3]) && user_ok(A[4], 32); break;
        case 3: ok = user_ok(A[0], 32) && user_ok(A[1], 32) && (!A[2] || user_ok(A[2], 32)); break;
        case 4: ok = user_ok(A[0], 16) && user_ok(A[1], 12) && user_ok(A[2], A[3]) && user_ok(A[4], A[6]) && user_ok(A[5], A[6]) && user_ok(A[7], 16); break;
        case 5: ok = user_ok(A[0], 32) && user_ok(A[1], 32) && user_ok(A[2], 32); break;
        case 6: ok = user_ok(A[0], 32) && user_ok(A[1], 32) && user_ok(A[2], 32) && user_ok(A[3], 32); break;
        case 7: ok = A[3] <= 33 && A[5] <= 33 && user_ok(A[0], 32) && user_ok(A[1], 32) && user_ok(A[2], A[3]) && user_ok(A[4], A[5]) && user_ok(A[6], 32); break;
        case 8: ok = A[1] <= 0x1000000 && A[3] <= 0x1000000 && user_ok(A[0], A[1]) && user_ok(A[2], A[3]); break;   /* (4.3) inflate: zip/EPUB/xlsx */
        default: ok = 0;
        }
        if (ok && a == 8) { r->eax = (u32)inflate((const u8 *)(unsigned long)A[0], A[1], (u8 *)(unsigned long)A[2], A[3]); break; }
        r->eax = ok ? (u32)crypto_op(a, A) : (u32)-1;
    } break;
    case SYS_CHAIN: {
        int wi = win_of[owner(task_current())] - 1;
        if (CAGE[owner(task_current())].on || !user_str_ok(a) || !user_str_ok(b) || wi < 0 || wi >= PWIN_COUNT || strlen((const char *)a) >= 200 || strlen((const char *)b) >= 120) { r->eax = (u32)-1; break; }
        memset(chain_on, 0, sizeof chain_on);
        memcpy(chain_run, (const char *)a, strlen((const char *)a) + 1);
        memcpy(chain_back, (const char *)b, strlen((const char *)b) + 1);
        chain_on[wi] = 1;
        r->eax = 0;
    } break;
    case SYS_DESK: {                    /* 0 — получилось, -1 — не бывает, -2 — нет такого, -3 — нельзя, -4 — стол закрыт */
        extern int desk_request(const char *what, const char *full);
        if (a == 3 && user_ok(b, 1000)) { r->eax = CAGE[owner(task_current())].on ? 0 : (u32)runi_reply(0, (char *)b, 1000); break; }   /* 2 — спросить Руни, 3 — её ответ */
        if (a == 4) { r->eax = (u32)desk_request(0, 0); break; }       /* (4.7) 4 — идёт праздник или видео: без заставки */
        if (a > 2 || !user_str_ok(b)) { r->eax = (u32)-1; break; }
        if (CAGE[owner(task_current())].on) { r->eax = (u32)-3; break; }
        if (!vga_is_graphics()) { r->eax = (u32)-4; break; }
        if (a == 0) { char t[60]; int n = 0; const char *s = (const char *)b; while (n < 59 && s[n]) { t[n] = (u8)s[n] < ' ' ? ' ' : s[n]; n++; } t[n] = 0; notify(t); r->eax = 0; break; }
        if (a == 2) { r->eax = (u32)desk_request((const char *)b, 0); break; }
        r->eax = (u32)desk_request((const char *)b, upath(b, p1, 0) ? p1 : "");
    } break;
    case SYS_CHARMAP: r->eax = a & 0x80000000u ? (u32)cp_to_code(a & 0xFFFF) : (u32)code_to_cp(a); break;
    case SYS_SPAWN:  r->eax = user_str_ok(a) && !CAGE[owner(task_current())].on ? (u32)spawn_on_big_stack((const char *)a) : (u32)-1; break;
    case SYS_TERMSIZE: r->eax = putch_hook ? (u32)term_size() : (79u | 25u << 16); break;
    case SYS_DATE:   { struct datetime t; rtc_read(&t);
                       int y = t.year, m = t.month, d = t.day;          /* дни с 1970 (формула "days from civil") */
                       if (m <= 2) y--;
                       int era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
                       int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
                       u32 days = (u32)(era * 146097 + doe - 719468);
                       r->eax = days * 86400u + t.hour * 3600 + t.min * 60 + t.sec; } break;
    default: r->eax = (u32)-1;
    }
    return (u32)r;
}

#ifdef __x86_64__
/* (4.5) программы Linux: команда syscall выключена (EFER.SCE = 0) — процессор даёт ошибку 6 "неизвестная команда".
   Это наш вход: linux.c выполняет просьбу программы, дальше — следующая команда */
u32 lx_stack;
u8 lx_on[TASK_ALL];
unsigned long lx_fs[TASK_ALL];
int linux_trap(struct regs *r)
{
    int t = task_current();
    if ((r->cs & 3) != 3 || !lx_on[t] || !running[t]) return 0;
    int big = lx_on[t] == 2;                         /* (4.6) большая программа: свои адреса (ext2/lxbig.c) */
    if ((!big && (r->eip < PROG_BASE || r->eip + 2 > PROG_TOP)) || *(u16 *)r->eip != 0x050F) return 0;
    irq_on();
    if (stop_req[t]) { stop_req[t] = 0; running[t] = 0; leave_user(-5, kesp[t]); }
    u32 fpu[2];
    fpu_kernel(fpu);
    if (big) x2q(121, 0, (char *)r, 0); else kbd_op(KBD_LXSYS, (long)r, 0);
    fpu_user(fpu);
    r->eip += 2;
    return 1;
}
/* (4.6) поток большой программы Linux: войти в её код; вернуться, когда он закончится */
int lx_thread_enter(u32 tramp, u32 sp) { int t = task_current(); running[t] = 1; stop_req[t] = 0; int c = enter_user64(tramp, sp, &kesp[t]); running[t] = 0; return c; }
void lx_thread_ready(int on) { int t = task_current(); if (!on) running[t] = 0; in_bg[t] = on; }
void lx_stop(int t) { stop_req[t] = 1; task_wake(t); }
void prog_leave(int code) { int t = task_current(); running[t] = 0; leave_user(code, kesp[t]); }
#endif

/* Ошибка процессора в программе: останавливаем только её */
int prog_fault(struct regs *r)
{
    int t = task_current();
    if ((r->cs & 3) != 3 || !running[t]) return 0; /* это ошибка ядра */
    { u32 fpu[2]; fpu_kernel(fpu); }
    set_color(LIGHTRED, BLACK);
#ifdef __x86_64__
    if (lx_on[t] == 2) { irq_on(); x2q(123, 0, (char *)r, 0); set_color(LIGHTGRAY, BLACK); running[t] = 0; leave_user(139, kesp[t]); }
#endif
    kprintf("\nProgram crashed: %s at %08x", exception_name(r->int_no), r->eip);
    if (r->int_no == 14) {
        u32 addr = paging_fault_address();
        kprintf(", address %08x%s", addr, addr < PROG_BASE || addr >= PROG_TOP ?
                " (outside the program's memory)" : "");
    }
    kprintf(".\nRunix stopped the program; the kernel is fine.\n");
    set_color(LIGHTGRAY, BLACK);
    running[t] = 0;
    leave_user(-1, kesp[t]);
    return 1;
}

/* ------------------------------------------------------------
   cpu2 ПРОГРАММА: код программы выполняет второй процессор, а эта
   задача — его "посредник": выполняет системные вызовы программы
   (smp.c кладёт их в ap_mail) и уступает время другим задачам.
   ------------------------------------------------------------ */
int prog_cpu2;                                   /* следующий prog_run — на втором процессоре */
int prog_cpu2_next;                              /* следующий prog_start — тоже (cpu2 ... & и cpu2 win) */
static int want_cpu2[TASK_MAX];

static int run_cpu2_ex(u32 dir, u32 entry, u32 stack)
{
    int t = task_current();
    int id = smp_add_user(dir, entry, stack);
    if (id < 0) return enter_user(entry, stack, &kesp[t]);   /* второй занят (4 программы) — на первом */
    cpu2_id[t] = id;
    struct apmail *m = &cpu2p[id].mail;
    int code = 0, idle = 0;
    for (;;) {
        if (m->pending == 1) {
            struct regs r;
            memset(&r, 0, sizeof(r));
            r.eax = m->eax; r.ebx = m->ebx; r.ecx = m->ecx; r.edx = m->edx;
            r.cs = 0x1B;
            if (r.eax == SYS_EXIT) { code = (int)r.ebx; m->pending = 2; break; }
            syscall(&r);
            m->eax = r.eax;
            __asm__ volatile("" ::: "memory");
            m->pending = 0;
            idle = 0;
            continue;
        }
        if (stop_req[t]) { stop_req[t] = 0; smp_kill_user(id); code = -5; break; }   /* Ctrl+C / программа закончилась */
        if (!smp_user_alive(id)) {
            code = -1;
            if (smp_user_fault(id)) {
                set_color(LIGHTRED, BLACK);
                kprintf("\nProgram crashed on CPU 2 and was stopped; the kernel is fine.\n");
            }
            break;
        }
        if (++idle > 2000) { sleep_ms(1); idle = 2000; }   /* просьб нет — пусть работают другие */
        else __asm__ volatile("pause");
    }
    for (int i = 0; i < 300 && smp_user_alive(id); i++) sleep_ms(1);   /* второй процессор её отпустил */
    cpu2_id[t] = -1;
    return code;
}
static int run_cpu2(u32 dir, u32 entry) { return run_cpu2_ex(dir, entry, rnd_stack()); }

/* поток: SYS_THREAD (41) — a: начало, b: верх стека; номер потока или -1.
   SYS_JOIN (42) — a: номер; ждать конца, вернуть код. */
static struct { volatile int busy; u32 entry, stack; int k; } thr_new;
static void thread_main(void)
{
    int t = task_current();
    int k = thr_new.k; u32 e = thr_new.entry, st = thr_new.stack;
    thr_new.busy = 0;
    thr_of[t] = k; thr[k].task = t;
    int p = thr[k].parent;
    if (!task_alive(p) || !running[p] || !is_big(t)) { thr_of[t] = -1; thr[k].ret = -1; thr[k].done = 1; return; }   /* (4.5) программу уже убили */
    task_set_cr3(prog_dir[p]);
    running[t] = 1; stop_req[t] = 0;
    int code;
#ifdef __x86_64__
    if (big64) code = enter_user64(e, st, &kesp[t]);    /* (с 3.1) поток 64-битной программы — здесь, на этом процессоре */
    else
#endif
    code = cpu_count() > 1 ? run_cpu2_ex(prog_dir[p], e, st) : enter_user(e, st, &kesp[t]);
    running[t] = 0;
    task_set_cr3(0);
    thr_of[t] = -1;
    thr[k].ret = code;
    thr[k].done = 1;
}
static int sys_thread(u32 entry, u32 stack)
{
    int p = owner(task_current());
    if (!is_big(p) || !user_ok(stack - 16, 16) || entry < BIGV || entry >= BIGV + BIGP_SIZE) return -1;
    for (;;) { irq_off(); if (!thr_new.busy) { thr_new.busy = 1; irq_on(); break; } irq_on(); sleep_ms(1); }   /* (4.5) два потока сразу — по очереди */
    int k = -1;
    for (int i = 0; i < NTHR; i++) if (!thr[i].used) { k = i; break; }
    if (k < 0) { thr_new.busy = 0; return -1; }
    thr[k].used = 1; thr[k].done = 0; thr[k].parent = p; thr[k].task = -1; thr[k].ret = 0;
    thr_new.entry = entry; thr_new.stack = stack; thr_new.k = k;
    if (task_create("thread", thread_main) < 0) { thr_new.busy = 0; thr[k].used = 0; return -1; }
    return k;
}
static int sys_join(int k)
{
    int p = owner(task_current());
    if (k < 0 || k >= NTHR || !thr[k].used || thr[k].parent != p) return -1;
    while (!thr[k].done) sleep_ms(1);
    int r = thr[k].ret;
    thr[k].used = 0;
    return r;
}
/* (4.5) задачу убили (kill): её потоки, открытые файлы, звук и большая память — свободны */
static void prog_killed(int task)
{
    int k = thr_of[task];
    if (k >= 0) { thr_of[task] = -1; thr[k].ret = -1; thr[k].done = 1; }   /* это был поток: кто его ждёт — дождался */
    for (int i = 0; i < NTHR; i++) {
        if (!thr[i].used || thr[i].parent != task) continue;
        int tk = thr[i].task;
        if (!thr[i].done && tk >= 0 && tk != task) task_kill(tk);
        thr[i].used = 0;
    }
    for (int i = 0; i < NFD; i++) if (fds[i].used && fds[i].task == task) { if (wbuf_owner == i) wbuf_owner = -1; fds[i].used = 0; }
    pcm_release(task);
    if (prog_big_active && big_who == task) { prog_big_active = 0; big_task = big_who = -1; web_mem_lend(0); }
}
/* программа закончилась — её потоки тоже */
static void threads_stop(int p)
{
    for (int k = 0; k < NTHR; k++) {
        if (!thr[k].used || thr[k].parent != p) continue;
        for (int i = 0; i < 100 && thr[k].task < 0 && !thr[k].done; i++) sleep_ms(1);
        if (!thr[k].done && thr[k].task >= 0) {
            stop_req[thr[k].task] = 1;
            for (int i = 0; i < 1000 && !thr[k].done; i++) sleep_ms(1);
            if (!thr[k].done) { task_kill(thr[k].task); thr_of[thr[k].task] = -1; }
        }
        thr[k].used = 0;
    }
}

/* (4.5) Файл .rux — программа Runix (как .exe): заголовок 260 байт (tools/mkrux.py), дальше код, сжатый или нет */
const char *rux_path(const char *path, char *buf)  /* "/bin/chess" -> "/bin/chess.rux", если без .rux файла нет */
{
    u32 s;
    if (fs_stat(path, &s) == 1) return path;
    ksprintf(buf, "%s.rux", path);
    return fs_stat(buf, &s) == 1 ? buf : path;
}
int rux_head(const char *path, u8 *h)              /* 1 — это .rux (заголовок в h, до 260 байт) */
{
    return fs_read_at(path, 0, h, 260) >= 84 && !memcmp(h, "RUX1", 4);
}
static int rux_open(u8 *b, int n)                  /* заголовок снять, код распаковать на место; размер кода или -1 */
{
    u32 zs, raw, sum, h = 2166136261u, hs = b[4] | b[5] << 8;
    memcpy(&zs, b + 8, 4); memcpy(&raw, b + 12, 4); memcpy(&sum, b + 16, 4);
    if (hs < 84 || hs > 260 || hs > (u32)n || zs > (u32)n - hs || raw > 0x80000) goto bad;
    b += hs;
    for (u32 i = 0; i < zs; i++) h = (h ^ b[i]) * 16777619u;
    b -= hs;
    if (h != sum) goto bad;
    if (b[6] & 4) {
        u8 *z = (u8 *)(PROG_BASE + 0x200000);
        memcpy(z, b + hs, zs);
        memset(b, 0, 0x80000);
        int r = inflate(z, zs, b, 0x80000) == (int)raw;
        memset(z, 0, zs);
        if (!r) goto bad;
        return raw;
    }
    memmove(b, b + hs, zs);
    return zs;
bad:
    kprintf("The program file (.rux) is damaged.\n");
    return -1;
}

/* Загрузить и запустить программу. Код выхода или -1 */
static int prog_run_big(const char *path, const char *args, u32 size);
/* (4.5) клетка для этого запуска. Доверяем: .rux из подписанного списка Runix и старым программам в /bin
   (их ставит только система и Магазин). Остальное (чужой .rux, программа Linux, программа не из /bin) — в клетке.
   Программа в клетке, запущенная из клетки, остаётся в той же клетке (с теми же файлами). 1 — уже была клетка */
int exe_name(const char *n)                        /* (4.6) имя кончается на .exe (.EXE) */
{
    int l = strlen(n);
    return l > 4 && n[l - 4] == '.' && (n[l - 3] | 32) == 'e' && (n[l - 2] | 32) == 'x' && (n[l - 1] | 32) == 'e';
}
static int cage_setup(int t, const char *path, const char *args, int elf, int rux)
{
    struct cage *c = &CAGE[t];
    if (c->on && running[t]) return 1;
    int sig = elf || !rux ? 0 : (int)kbd_op(KBD_RUXOK, (long)path, 0);   /* 0x100 | права — встроенная программа */
    int trusted = (sig & CR_ALL) || (!elf && !rux && !strncmp(path, "/bin/", 5));   /* старые программы в /bin ставит только Магазин */
    int rg = (int)kbd_op(KBD_RIGHT, (long)path, t), rn = rg & 3, rf = rg >> 2 & 3;   /* (4.6) что выбрал человек в окне "Права программ" (rights.c): 1 можно, 2 нельзя */
    int limited = trusted && (rn == 2 || rf == 2);
    memset(c, 0, sizeof(*c));
    if (!trusted || limited) {
        const char *nm = path;
        for (const char *p = path; *p; p++) if (*p == '/') nm = p + 1;
        int l = strlen(nm);
        if (l > 4 && (!strcmp(nm + l - 4, ".rux") || exe_name(nm))) l -= 4;
        if (l > 28) l = 28;
        memcpy(c->name, nm, l);
        l = strlen(args); if (l > 219) l = 219;
        memcpy(c->args, args, l);
        c->rights = sig & 0xFF;
        if (limited) c->rights = CR_ALL;
        if (rf == 1) c->rights |= CR_FILES;
        if (rf == 2) c->rights &= ~(CR_ALL | CR_FILES);
        c->net = limited || (sig & CR_NET) || (!strcmp(CAGE_ASK, path) && CAGE_ASK[200] == 1);
        if (rn) c->net = rn == 1 ? 1 : elf ? 2 : 0;
        memcpy(CAGE_CWD(t), fs_cwd(), FS_PATH_MAX);
        c->on = 1;
        if (!sig || rf == 2) kbd_op(KBD_CAGEDIR, 0, t);        /* своя папка — у программ неизвестного автора (встроенным хватает их прав) */
    }
    CAGE_ASK[0] = 0;
    return 0;
}

static int rux_ask(const char *q, const char *shortq, const char *yes)   /* на столе — окном, в консоли и Терминале — y/n */
{
    if (vga_is_graphics() && !putch_hook) return desk_ask(Tt("Unknown author"), shortq, yes, Tt("Cancel"), 1);
    set_color(YELLOW, BLACK); kprintf("%s", q); set_color(LIGHTGRAY, BLACK); kprintf(" (y/n) ");
    int k;
    do k = getkey(); while (k != 'y' && k != 'Y' && k != 'n' && k != 'N' && k != '\n' && k != KEY_ESC);
    kprintf("%s\n", k == 'y' || k == 'Y' ? "yes" : "no");
    return k == 'y' || k == 'Y';
}

#ifdef __x86_64__
void prog_die(void) { int t = task_current(); lx_on[t] = 0; prog_forget(t); task_exit(); }   /* (4.6) большая программа убрала за собой */
#endif
/* (4.6) большая программа Linux: пустить её в интернет? Ответ — в её клетку */
int cage_net_ask(int t)
{
    struct cage *c = &CAGE[t];
    if (!c->on || c->net == 1) return 1;
    if (c->net == 2) return 0;                       /* уже спросили: нет */
    char q[160], sq[100];
    ksprintf(q, Tt("%s wants to use the internet. Allow it?"), c->name); ksprintf(sq, "%s", q);
    c->net = rux_ask(q, sq, Tt("Allow")) ? 1 : 2;
    kbd_op(KBD_RIGHTSET, 0, c->net | t << 8);        /* (4.6) запомнить: больше не спрашивать (меняется в "Правах программ") */
    return c->net == 1;
}
/* (4.5) перед запуском .rux неизвестного автора: предупредить и спросить. 0 — человек отказался */
int rux_warn(const char *path)
{
    char rp[FS_PATH_MAX + 4];
    u8 h[264];
    path = rux_path(path, rp);
    if (!strcmp(CAGE_ASK, path)) return 1;          /* только что спросили (консоль -> окно) */
    CAGE_ASK[0] = 0;
    char q[240], sq[120], nm[25];
    if (fs_read_at(path, 0, h, 2) == 2 && h[0] == 'M' && h[1] == 'Z') {   /* (4.6) программа Windows: автора не знаем никогда */
        const char *b = path;
        for (const char *p = path; *p; p++) if (*p == '/') b = p + 1;
        ksprintf_n(nm, sizeof(nm), "%s", b); h[6] = 0;
    } else {
        if (!rux_head(path, h) || kbd_op(KBD_RUXOK, (long)path, 0)) return 1;   /* встроенная (подписанная) — без вопросов */
        memcpy(nm, h + 20, 24); nm[24] = 0;
    }
    int kn = (int)kbd_op(KBD_RIGHT, (long)path, -1);    /* (4.6) про эту самую программу уже отвечали */
    int net = 0, l = strlen(path);
    if (kn) { net = (kn & 3) == 1; goto known; }
    ksprintf(q, Tt("%s is not signed by Runix: unknown author. It will run in a cage: it sees only its own folder and the files you name. Run it?"), nm);
    ksprintf(sq, Tt("%s: not signed by Runix. Run in a cage?"), nm);
    if (!rux_ask(q, sq, Tt("Run"))) return 0;
    if (h[6] & 8) { ksprintf(q, Tt("%s wants to use the internet. Allow it?"), nm); net = rux_ask(q, q, Tt("Allow")); }
    kbd_op(KBD_RIGHTSET, (long)path, net ? 1 : h[6] & 8 ? 2 : 0);
known:
    if (l > 190) l = 190;
    memcpy(CAGE_ASK, path, l); CAGE_ASK[l] = 0;
    CAGE_ASK[200] = (char)net;
    return 1;
}

int prog_run(const char *path, const char *args)
{
    u32 size;
    char rp[FS_PATH_MAX + 4];
    path = rux_path(path, rp);
    if (fs_stat(path, &size) != 1) return -2;
    char head[8];
    int hn = fs_read_at(path, 0, head, 8);
    if (hn == 8 && (!memcmp(head, "RUNB", 4) || !memcmp(head, "RXZB", 4))) { big64 = 0; return prog_run_big(path, args, size); }
    if (hn == 8 && !memcmp(head, "RUB6", 4)) {           /* (с 3.1) 64-битная программа с Unix */
#ifdef __x86_64__
        big64 = 1; return prog_run_big(path, args, size);
#else
        kprintf("This is a 64-bit program: it needs Runix 64-bit.\n"); return 1;
#endif
    }
    int elf = hn == 8 && !memcmp(head, "\x7f" "ELF", 4);   /* (4.5) программа Linux (linux.c) */
#ifndef __x86_64__
    if (elf) { kprintf("This is a Linux program: it needs Runix 64-bit.\n"); return 1; }
#endif
    int exe = hn == 8 && head[0] == 'M' && head[1] == 'Z';   /* (4.6) программа Windows: её запускает /bin/exe.rux */
    char eargs[256];
    const char *load = path;
    if (exe) {
        ksprintf_n(eargs, sizeof(eargs), "\"%s\" %s", path, args);
        args = eargs; load = "/bin/exe.rux";
        if (fs_stat(load, &size) != 1) { kprintf("/bin/exe.rux is missing: it runs Windows programs.\n"); return 1; }
    }
    if (size > 0x80000 && !elf) return -3;
    int slot = slot_take();
    if (slot < 0) return -4;                         /* все слоты заняты */
    int t = task_current();
    int caged_before = cage_setup(t, path, args, elf || exe, hn == 8 && !memcmp(head, "RUX1", 4));   /* (4.5) */
    int cpu2 = (prog_cpu2 || want_cpu2[t]) && cpu_count() > 1 && !exe;
    prog_cpu2 = 0; want_cpu2[t] = 0;
    u32 dir = paging_slot_dir(t, slot_phys(slot));
    task_set_cr3(dir);                               /* теперь 4..8 МБ — память слота */
    memset((void *)PROG_BASE, 0, PROG_TOP - PROG_BASE);   /* (4.3) все 4 МБ: переменные выше 512 КБ тоже с нуля (раньше там был мусор прошлой программы) */
    int n = elf ? 0 : fs_read_file(load, (void *)PROG_BASE, 0x80000);
    if (n >= 12 && !memcmp((void *)PROG_BASE, "RXZ1", 4)) {      /* (4.1) сжатая программа (пакет Магазина): распаковать на место */
        u8 *z = (u8 *)(PROG_BASE + 0x200000);
        u32 raw; memcpy(&raw, (void *)(PROG_BASE + 4), 4);
        memcpy(z, (void *)PROG_BASE, n);
        memset((void *)PROG_BASE, 0, 0x80000);
        n = raw <= 0x80000 && inflate(z + 10, n - 10, (u8 *)PROG_BASE, 0x80000) == (int)raw ? (int)raw : -1;
        memset(z, 0, 0x80000);
    }
    if (n >= 84 && !memcmp((void *)PROG_BASE, "RUX1", 4)) n = rux_open((u8 *)PROG_BASE, n);
    int code = -3;
#ifdef __x86_64__
    if (elf) {                                       /* linux.c разложит программу по памяти и соберёт стек (lx_stack) */
        char cwd[FS_PATH_MAX];                       /* программа может сделать cd — консоли вернём её папку */
        memcpy(cwd, fs_cwd(), FS_PATH_MAX); cwd[FS_PATH_MAX - 1] = 0;
        long e = kbd_op(KBD_LXLOAD, (long)path, (long)args);
        code = 1;
        if (e == -2) code = x2(120, 0, (char *)args, path);   /* (4.6) с библиотеками */
        if (e > 0) {
            lx_on[t] = 1; running[t] = 1; stop_req[t] = 0;
            code = enter_user64((u32)e, lx_stack, &kesp[t]);
            running[t] = 0;
        }
        fs_chdir(cwd);
        lx_on[t] = 0; lx_fs[t] = 0;
    }
#endif
    int is64 = n >= 8 && memcmp((void *)PROG_BASE, "RUN6", 4) == 0;      /* (с 3.0) 64-битная программа */
#ifndef __x86_64__
    if (is64) { kprintf("This is a 64-bit program: it needs Runix 64-bit.\n"); code = 1; }
#else
    if (is64) {
        u32 entry;
        memcpy(&entry, (void *)(PROG_BASE + 4), 4);
        int alen = strlen(args);
        if (alen > 255) alen = 255;
        memcpy((void *)PROG_ARGS, args, alen);
        *(char *)(PROG_ARGS + alen) = 0;
        running[t] = 1; stop_req[t] = 0;
        code = enter_user64(entry, rnd_stack(), &kesp[t]);   /* на первом процессоре */
        running[t] = 0;
    }
#endif
    if (n >= 8 && memcmp((void *)PROG_BASE, "RUNX", 4) == 0) {
        u32 entry;
        memcpy(&entry, (void *)(PROG_BASE + 4), 4);
        int alen = strlen(args);
        if (alen > 255) alen = 255;
        memcpy((void *)PROG_ARGS, args, alen);      /* аргументы — программе */
        *(char *)(PROG_ARGS + alen) = 0;
        running[t] = 1; stop_req[t] = 0;
#ifdef __x86_64__
        if (exe) lx_fs[t] = 0x77F000;                /* fs .exe: переживает переключение задач (task.c) */
#endif
        code = cpu2 ? run_cpu2(dir, entry) : enter_user(entry, rnd_stack(), &kesp[t]);
        running[t] = 0;
#ifdef __x86_64__
        lx_fs[t] = 0;
#endif
    }
    task_set_cr3(0);                                 /* обратно — память ядра */
    for (int s = 0; s < SLOTS; s++) if (slot_task[s] == t && !slot_hold[s]) slot_task[s] = -1;   /* слот мог смениться (подкачка); слот родителя — не трогать */
    swapped[t] = 0;
    if (!in_bg[t]) set_color(LIGHTGRAY, BLACK);
    if (!caged_before) CAGE[t].on = 0;
    fd_close_all(t);                                 /* (4.5) незакрытые файлы: мест всего 8 на всех */
    pcm_release(t);
    return code;
}

/* большая программа: память браузера, адреса с 1 ГБ (paging_big_map) */
static int prog_run_big(const char *path, const char *args, u32 size)
{
    int t = task_current();
    if (!himem_ok()) { kprintf("This program needs 128 MB of memory or more.\n"); return -5; }
    if (prog_big_busy() || web_mem_lent_get()) { kprintf("Memory is busy (big program or 720p video).\n"); if (vga_is_graphics()) notify(T("Close the other big program first")); return -5; }   /* (4.7) из окна надпись не видна */
    if (size > BIGP_SIZE - 0x100000) return -3;
    web_mem_lend(1);                                 /* браузер отдаёт свою память (потом загрузит страницу заново) */
    prog_big_active = 1; big_task = big_who = t;
    int slot = slot_take();
    if (slot < 0) { prog_big_active = 0; big_task = big_who = -1; web_mem_lend(0); return -4; }
    u32 dir = paging_slot_dir(t, slot_phys(slot));
    paging_big_map(t, BIG_PHYS, BIGP_SIZE + BIG_WMAX);
#ifdef __x86_64__
    if (hi_bytes()) paging_big_hi(0xC00000 >> 20, himem_start_mb, hi_bytes() >> 20);   /* (с 3.1) и память выше 4 ГБ */
#endif
    task_set_cr3(dir);
    memset((void *)BIG_PHYS, 0, BIGP_SIZE);           /* код, данные, нули для переменных */
    int n = fs_read_file(path, (void *)BIG_PHYS, BIGP_SIZE - 0x100000);
    if (n >= 12 && !memcmp((void *)BIG_PHYS, "RXZB", 4)) {      /* (4.3) сжатая большая программа (пакет Магазина) */
        u32 raw; memcpy(&raw, (void *)(BIG_PHYS + 4), 4);
        u32 zat = (BIGP_SIZE - 0x100000 - (u32)n) & ~0xFFFu;        /* сжатое — наверх, распаковываем вниз */
        if (zat < 0x1000 || raw > zat - 0x1000) n = -1;          /* (4.5) raw от 0xFFFFF000 "переворачивался" через ноль и проходил */
        else {
            memmove((void *)(BIG_PHYS + zat), (void *)BIG_PHYS, n);
            memset((void *)BIG_PHYS, 0, zat);
            int got = inflate((u8 *)(BIG_PHYS + zat + 10), n - 10, (u8 *)BIG_PHYS, raw);
            memset((void *)(BIG_PHYS + zat), 0, n);
            n = got == (int)raw ? (int)raw : -1;
        }
    }
    int code = -3;
    if (n >= 8) {
        u32 entry;
        memcpy(&entry, (void *)(BIG_PHYS + 4), 4);
        u32 args_at = BIGV + BIGP_SIZE - 256;          /* строка аргументов — наверху, ниже — стек */
        int alen = strlen(args);
        if (alen > 255) alen = 255;
        memcpy((void *)(BIG_PHYS + BIGP_SIZE - 256), args, alen);
        *(char *)(BIG_PHYS + BIGP_SIZE - 256 + alen) = 0;
        running[t] = 1; stop_req[t] = 0;
        prog_dir[t] = dir;
        u32 big_sp = args_at - 16 - (aslr_rand() & 0xFFF0);          /* (3.3) ASLR: 0..64 КБ ниже */
        memmove((void *)(BIG_PHYS + (big_sp + 16 - BIGV)), (void *)(BIG_PHYS + BIGP_SIZE - 256), alen + 1);   /* (3.6) crt0 ищет аргументы
                                                       сразу над стеком (sp + 16): с ASLR они терялись (argc = 1) */
#ifdef __x86_64__
        if (big64) code = enter_user64(entry, big_sp, &kesp[t]);      /* (с 3.1) 64-битная */
        else
#endif
        code = enter_user(entry, big_sp, &kesp[t]);
        running[t] = 0;
    }
    threads_stop(t);
    fd_close_all(t);
    pcm_release(t);
    task_set_cr3(0);
    paging_big_map(t, 0, 0);
    for (int s = 0; s < SLOTS; s++) if (slot_task[s] == t) slot_task[s] = -1;
    prog_big_active = 0; big_task = big_who = -1;
    web_mem_lend(0);                                 /* память — снова браузеру */
    if (!in_bg[t]) set_color(LIGHTGRAY, BLACK);
    return code;
}

/* ------------------------------------------------------------
   Программа в фоне: "rain &". Для неё — новая задача.
   ------------------------------------------------------------ */
static char pend_path[FS_PATH_MAX], pend_args[256];
static volatile int pend, pend_win, pend_cpu2;

static void bg_entry(void)
{
    char path[FS_PATH_MAX], args[256];
    memcpy(path, pend_path, sizeof(path));
    memcpy(args, pend_args, sizeof(args));
    int t = task_current();
    int win = pend_win;
    want_cpu2[t] = pend_cpu2;                        /* cpu2 ... & — на второй процессор */
    in_bg[t] = 1;                                    /* общей клавиатуры — не трогать */
    win_of[t] = win + 1;
    pend = 0;                                        /* данные забрали */
    int code = prog_run(path, args);
    while (win >= 0 && chain_on[win]) {               /* (4.3) "собери и запусти": программа (IDE) попросила запустить другую, потом — её снова */
        char cp[200], back[120];
        memcpy(cp, chain_run, sizeof chain_run); memcpy(back, chain_back, sizeof chain_back);
        chain_on[win] = 0;
        pwin_text_mode(win);
        char *ca = cp; while (*ca && *ca != ' ') ca++;
        if (*ca) *ca++ = 0;
        int c2 = prog_run(cp, ca);
        pwin_text_mode_keep(win);
        const char *m = c2 == -1 ? "\n[crashed - press a key]" : "\n[done - press a key]";
        for (const char *q = m; *q; q++) pwin_putc(win, *q);
        while (task_alive(t)) { int k = pwin_getkey(win); if (k) break; }
        code = prog_run(path, back);
    }
    if (win >= 0) chain_on[win] = 0;
    in_bg[t] = 0;
    win_of[t] = 0;
    if (win >= 0) { pwin_finished(win, code); return; }
    const char *name = path;
    for (const char *p = path; *p; p++) if (*p == '/') name = p + 1;
    if (code == -4) kprintf("\n[%d] %s: no free memory slot\n", t, name);
    else kprintf("\n[%d] %s finished (code %d)\n", t, name, code);
}

int prog_start(const char *path, const char *args, int win)
{
    u32 size;
    char rp[FS_PATH_MAX + 4];
    path = rux_path(path, rp);
    if (fs_stat(path, &size) != 1) return -2;
    { int us = 0; for (int k = 1; k < SLOTS; k++) us += slot_usable(k); if (prog_slots_used() >= us && !swap_on()) return -4; }   /* один слот — для обычного запуска (с подкачкой — можно больше) */
    while (pend) sleep_ms(10);
    int l = strlen(path); if (l >= FS_PATH_MAX) l = FS_PATH_MAX - 1;
    memcpy(pend_path, path, l); pend_path[l] = 0;
    l = strlen(args); if (l > 255) l = 255;
    memcpy(pend_args, args, l); pend_args[l] = 0;
    pend_win = win;
    pend_cpu2 = prog_cpu2_next; prog_cpu2_next = 0;
    if (win >= 0 && cpu_count() > 1 && prog_slots_used() > 0 && !smp_user_count()) pend_cpu2 = 1;   /* (4.5) первый процессор уже занят программой — эта сама идёт на второй */
    pend = 1;
    const char *name = path;
    for (const char *p = path; *p; p++) if (*p == '/') name = p + 1;
    int id = task_create(name, bg_entry);
    if (id < 0) { pend = 0; return -5; }
    while (pend && task_alive(id)) sleep_ms(10);     /* ждём, пока задача заберёт путь */
    pend = 0;
    return id;
}

/* ------------------------------------------------------------
   (с 3.0) SYS_SPAWN: программа запускает команду (другую программу
   или команду оболочки) и ждёт её. На этом стоят system(),
   posix_spawn и fork+exec+wait в библиотеке C.
   Дочерняя работает в той же задаче (тот же терминал или окно,
   та же клавиатура), но в своём слоте памяти; слот родителя на
   это время "держим", потом возвращаем ему его память.
   ------------------------------------------------------------ */
int prog_in_spawn(void) { int t = task_current(); return t >= 0 && t < TASK_MAX && spawn_depth[t] > 0; }
static int sys_spawn(const char *ucmd)
{
    int t = task_current();
    if (spawn_depth[t] >= 3) return -1;
    int big = is_big(t);                          /* большая (порт с Unix): дочерняя — только обычная */
    char cmd[256];
    int l = strlen(ucmd); if (l > 255) l = 255;
    memcpy(cmd, ucmd, l); cmd[l] = 0;             /* память родителя сейчас пропадёт — копия */
    u32 save_kesp = kesp[t], save_dir = prog_dir[t], save_esp0 = task_get_esp0();
    int save_run = running[t], phys = -1;
    for (int s = 0; s < SLOTS; s++) if (slot_task[s] == t) { slot_hold[s] = 1; phys = s; }
    if (phys < 0) return -1;
    spawn_depth[t]++;
    if (big) big_task = -2;                       /* пока работает дочерняя, большая память — "занята", но не её */
    task_set_cr3(0);
    shell_status = 0;
    shell_exec(cmd);
    int code = shell_status;
    tcp_aux_release();                            /* (4.3) загрузки дочерней шли мимо гостя родителя */
    spawn_depth[t]--;
    int stop = stop_req[t];
    for (int s = 0; s < SLOTS; s++) if (slot_hold[s] && slot_task[s] == t) slot_hold[s] = 0;
    for (int s = 0; s < SLOTS; s++) if (slot_task[s] == t && s != phys) slot_task[s] = -1;
    slot_task[phys] = t;
    u32 dir = paging_slot_dir_of(t);
    paging_slot_map(t, slot_phys(phys));          /* память родителя — на место */
    if (big) {
        big_task = t; paging_big_map(t, BIG_PHYS, BIGP_SIZE + BIG_WMAX);
#ifdef __x86_64__
        if (hi_bytes()) paging_big_hi(0xC00000 >> 20, himem_start_mb, hi_bytes() >> 20);
#endif
    }
    task_set_cr3(dir);
    kesp[t] = save_kesp; prog_dir[t] = save_dir; running[t] = save_run;
    if (save_esp0) task_set_esp0(save_esp0);      /* (4.3) иначе следующие вызовы родителя — глубже (или на чужом стеке spawn) */
    stop_req[t] = stop;                           /* Ctrl+C в дочерней — остановить и родителя */
#ifdef __x86_64__
    /* leave_user дочерней поставил DS/ES ядра; в 64 битах iretq их не восстанавливает,
       и 32-битный родитель получил бы пустой DS (General protection fault) */
    __asm__ volatile("mov $0x23, %%ax\n mov %%ax, %%ds\n mov %%ax, %%es" ::: "ax");
#endif
    return code;
}
