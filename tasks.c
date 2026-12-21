/* ============================================================
   tasks.c — диспетчер задач (окно Tasks): какие задачи сейчас
   работают, сколько процессора каждая берёт, и кнопка End task.

   Загрузку считаем раз в секунду: сколько тиков таймера задача
   получила за секунду — столько процентов (100 тиков = 100%).
   Задачи 0 (ядро и консоль) и 1 (idle — "ничего не делать")
   завершить нельзя.
   ============================================================ */
#include "runix.h"

static u32 prev[TASK_MAX], last_time;
static int cpu[TASK_MAX], sel = -1;

static void sample(void)
{
    u32 now = timer_ticks();
    if (last_time && now - last_time < TIMER_HZ) return;
    u32 dt = last_time ? now - last_time : TIMER_HZ;
    for (int i = 0; i < TASK_MAX; i++) {
        char name[16];
        u32 t;
        if (!task_get(i, name, &t)) { prev[i] = 0; cpu[i] = 0; continue; }
        cpu[i] = !last_time ? 0 : t >= prev[i] ? (int)((t - prev[i]) * 100 / dt) : 0;   /* первый раз — ещё не с чем сравнить */
        if (cpu[i] > 100) cpu[i] = 100;
        prev[i] = t;
    }
    last_time = now;
}

#define ROWS 16                                 /* (4.3) задач может быть 32, а строк в окне — 16 */
void tasks_draw(int x, int y, int w, int h)
{
    sample();
    gfx_text(x + 4, y + 3, T("ID  Name             CPU          Memory  Where"), BLACK);
    gfx_rect(x + 2, y + 13, w - 4, ROWS * 10 + 2, WHITE);
    int row = 0, total = 0;
    for (int i = 0; i < TASK_MAX; i++) {
        char name[16];
        u32 t;
        if (!task_get(i, name, &t)) continue;
        if (i != 1) total += cpu[i];
        if (row >= ROWS) continue;                    /* idle — это свободное время, не нагрузка */
        int ry = y + 14 + row * 10;
        if (i == sel) gfx_rect(x + 3, ry, w - 6, 10, LIGHTCYAN);
        char s[40];
        ksprintf(s, "%2d  %s", i, name);
        gfx_text(x + 5, ry + 1, s, i == 1 ? DARKGRAY : BLACK);
        gfx_rect(x + 140, ry + 2, 60, 6, LIGHTGRAY);
        gfx_rect(x + 140, ry + 2, cpu[i] * 60 / 100, 6, i == 1 ? LIGHTBLUE : cpu[i] > 60 ? RED : GREEN);
        ksprintf(s, "%3d%%", cpu[i]);
        gfx_text(x + 204, ry + 1, s, BLACK);
        int on2, prog = prog_task_info(i, &on2);    /* память: стек задачи 16 КБ, у программы ещё её 4 МБ */
        ksprintf(s, prog ? "4 MB" : "16 KB");
        gfx_text(x + 252, ry + 1, s, prog ? BLUE : DARKGRAY);
        gfx_text(x + 316, ry + 1, on2 ? "CPU 2" : "CPU 1", on2 ? RED : DARKGRAY);
        row++;
    }
    int by = y + 16 + ROWS * 10;
    int can = sel > 1;
    gfx_rect(x + 4, by, 76, 13, can ? RED : DARKGRAY);
    gfx_text(x + 8, by + 3, T("End task"), WHITE);
    char s[40];
    ksprintf(s, "%s %d%%  %s %d", T("CPU 1 busy:"), total > 100 ? 100 : total, T("Tasks:"), task_count());
    gfx_text(x + 90, by + 3, s, BLACK);
    gfx_text(x + 4, by + 17, T("Click a task (or Up/Down), then End task (Del)."), DARKGRAY);
    (void)h;
}

static void end_selected(void)
{
    if (sel > 1 && task_kill(sel)) sound_fx(660, 40);
    else sound_fx(200, 100);
    sel = -1;
}

void tasks_click(int x, int y)
{
    (void)x;
    int by = 16 + ROWS * 10;
    if (y >= by && y < by + 13 && x >= 4 && x < 80) { end_selected(); desk_redraw(); return; }
    if (y >= 14 && y < 14 + ROWS * 10) {
        int row = (y - 14) / 10, k = 0;
        sel = -1;
        for (int i = 0; i < TASK_MAX; i++) {
            char name[16];
            u32 t;
            if (!task_get(i, name, &t)) continue;
            if (k++ == row) { sel = i; break; }
        }
    }
    desk_redraw();
}

int tasks_key(int k)
{
    if (k == KEY_DELETE) { end_selected(); desk_redraw(); return 1; }
    if (k == KEY_DOWN || k == KEY_UP) {                 /* стрелки выбирают задачу */
        int dir = k == KEY_DOWN ? 1 : -1, i = sel < 0 ? (dir > 0 ? -1 : TASK_MAX) : sel;
        for (int n = 0; n < TASK_MAX; n++) {
            i += dir;
            char name[16];
            u32 t;
            if (i < 0 || i >= TASK_MAX) break;
            if (task_get(i, name, &t)) { sel = i; break; }
        }
        desk_redraw();
        return 1;
    }
    return 0;
}
