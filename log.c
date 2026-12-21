/* ============================================================
   log.c — журнал системы: что происходило и когда.

   klog("текст") — запомнить событие (с временем от включения).
   Пишут: загрузка (каждая строка [ OK ] и [FAIL]), вход
   пользователей, уведомления стола, USB-устройства, ошибки.
   Команда log — показать; log save — записать в /var/log.txt;
   log clear — очистить. Хранится последние ~12 КБ.
   ============================================================ */
#include "runix.h"

#define LOG_SIZE 12288
static char logbuf[LOG_SIZE];
static int log_len, log_lost;

void (*klog_hook)(const char *text);
void klog(const char *text)
{
    char line[160];
    u32 t = timer_ticks() / TIMER_HZ;
    struct datetime d;
    rtc_read(&d);
    ksprintf(line, "%02d:%02d:%02d  +%u:%02u  %s\n", d.hour, d.min, d.sec, t / 60, t % 60, text);
    line[158] = '\n'; line[159] = 0;
    int n = strlen(line);
    unsigned long fl;                                   /* запомнить, были ли прерывания, и выключить */
    __asm__ volatile("pushf; pop %0; cli" : "=r"(fl) :: "memory");
    if (log_len + n > LOG_SIZE) {                       /* полон — выбрасываем старую половину */
        int cut = LOG_SIZE / 2;
        while (cut < log_len && logbuf[cut - 1] != '\n') cut++;
        memmove(logbuf, logbuf + cut, log_len - cut);
        log_len -= cut;
        log_lost = 1;
    }
    memcpy(logbuf + log_len, line, n);
    log_len += n;
    for (int i = 0; i < n; i++) {                       /* (4.4) копия в COM1: журнал виден снаружи (QEMU -serial file:...) */
        int w = 2000; while (!(inb(0x3FD) & 0x20) && --w) ;
        if (!w) break;
        outb(0x3F8, line[i]);
    }
    if (fl & 0x200) __asm__ volatile("sti");             /* включаем, только если были включены */
    if (klog_hook) klog_hook(text);                      /* (4.1) консоль разработчика в браузере */
}

void cmd_log(char *arg)
{
    if (!strcmp(arg, "clear")) { log_len = 0; log_lost = 0; kprintf("The log is empty now.\n"); return; }
    if (!strcmp(arg, "save")) {
        u32 sz;
        if (fs_stat("/var", &sz) != 2) fs_mkdir("/var");
        if (fs_write_file("/var/log.txt", logbuf, log_len)) kprintf("Saved to /var/log.txt (%d bytes)\n", log_len);
        else kprintf("log: %s\n", fs_error());
        return;
    }
    set_color(YELLOW, BLACK);
    kprintf("%s\n", Tt("System log (time, time since start, event):"));
    if (log_lost) kprintf("%s\n", Tt("(older events were dropped)"));
    shell_set_color(0);
    for (int i = 0; i < log_len; i++) putch(logbuf[i]);
    kprintf("%s\n", Tt("log save - to /var/log.txt, log clear - empty it"));
}
