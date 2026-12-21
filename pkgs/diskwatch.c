/* ruinst: 1.2 | Disk health: warns in advance that the disk may soon break (SMART, NVMe health, read errors) */
/* rxz */
/* ============================================================
   diskwatch — (4.3) сторож диска. Пакет Магазина.

     diskwatch          показать здоровье диска сейчас
     diskwatch watch    следить (раз в час); для сервера —
                        server service add diskwatch watch

   Смотрит SMART (IDE и SATA) или «здоровье» NVMe:
     - переназначенные, ждущие и нечитаемые секторы (5, 197, 198,
       187) — признак, что диск начинает сыпаться;
     - температуру, часы работы;
     - NVMe: критические предупреждения, запас, износ, ошибки;
     - журнал Runix: ошибки чтения и записи диска.
   Стало хуже — запись в /var/diskwatch.log и сигнал.
   ============================================================ */
#include "srv.h"

static u8 sm[512];
static char rep[1500];
static int rk;
static void R(const char *s) { int l = slen(s); if (rk + l < (int)sizeof rep - 1) { memcpy(rep + rk, s, l); rk += l; rep[rk] = 0; } }

/* ATA: значение атрибута id (сырое, младшие 4 байта); -1 — нет */
static long attr(int id, int *norm)
{
    for (int i = 0; i < 30; i++) {
        u8 *a = sm + 2 + i * 12;
        if (a[0] == id) { if (norm) *norm = a[3]; return (long)(a[5] | a[6] << 8 | a[7] << 16 | (u32)a[8] << 24); }
    }
    return -1;
}
/* 0 — хорошо, 1 — внимание, 2 — плохо, -1 — не видно */
static int check(void)
{
    char t[200];
    rk = 0; rep[0] = 0;
    int k = disk_smart(sm), level = 0;
    if (!k) { R(T("Здоровье диска не видно (диск не отвечает на SMART; бывает в VirtualBox и у флешек).\n", "Disk health is not available (the disk does not answer SMART; happens in VirtualBox and with USB sticks).\n")); return -1; }
    if (k == 1) {
        int n;
        long realloc = attr(5, &n), pend = attr(197, 0), unc = attr(198, 0), rep_unc = attr(187, 0), temp = attr(194, 0), hours = attr(9, 0);
        fmt(t, sizeof t, "%s SMART (ATA)\n", T("Диск:", "Disk:")); R(t);
        if (hours >= 0) { fmt(t, sizeof t, "  %s %u\n", T("часов работы:", "power-on hours:"), (u32)hours); R(t); }
        if (temp >= 0) { fmt(t, sizeof t, "  %s %u C\n", T("температура:", "temperature:"), (u32)(temp & 0xFF)); R(t); if ((temp & 0xFF) > 55 && level < 1) level = 1; }
        long v[4] = { realloc, pend, unc, rep_unc };
        const char *nm[4] = { T("переназначенных секторов (5)", "reallocated sectors (5)"), T("ждущих секторов (197)", "pending sectors (197)"),
                              T("нечитаемых секторов (198)", "uncorrectable sectors (198)"), T("ошибок чтения (187)", "reported uncorrectable (187)") };
        for (int i = 0; i < 4; i++) if (v[i] >= 0) {
            fmt(t, sizeof t, "  %s: %u\n", nm[i], (u32)v[i]); R(t);
            if (v[i] > 0) { int l = (i == 0 && v[i] < 10) ? 1 : 2; if (l > level) level = l; }
        }
        if (realloc < 0 && pend < 0 && unc < 0) R(T("  (диск не сообщает важных счётчиков)\n", "  (the disk does not report the key counters)\n"));
    } else {
        u32 crit = sm[0], temp = (sm[1] | sm[2] << 8), spare = sm[3], used = sm[5];
        u32 hours = sm[128] | sm[129] << 8 | sm[130] << 16 | (u32)sm[131] << 24;
        u32 merr = sm[160] | sm[161] << 8 | sm[162] << 16 | (u32)sm[163] << 24;
        R(T("Диск: NVMe\n", "Disk: NVMe\n"));
        fmt(t, sizeof t, "  %s %u\n  %s %d C\n  %s %u%%\n  %s %u%%\n  %s %u\n", T("часов работы:", "power-on hours:"), hours,
            T("температура:", "temperature:"), temp > 273 ? (int)(temp - 273) : 0, T("запас:", "spare:"), spare,
            T("износ:", "wear:"), used, T("ошибок данных:", "media errors:"), merr); R(t);
        if (crit) { fmt(t, sizeof t, "  %s 0x%x\n", T("КРИТИЧЕСКОЕ ПРЕДУПРЕЖДЕНИЕ:", "CRITICAL WARNING:"), crit); R(t); level = 2; }
        if (merr && level < 2) level = 2;
        if ((used >= 90 || spare < 10) && level < 1) level = 1;
        if (temp > 273 + 70 && level < 1) level = 1;
    }
    /* журнал ядра: ошибки диска */
    static char out[8000];
    f_unlink("/tmp/.dw.out");
    spawn("log > /tmp/.dw.out");
    int n = read_file("/tmp/.dw.out", out, sizeof out - 1);
    f_unlink("/tmp/.dw.out");
    int errs = 0;
    if (n > 0) {
        out[n] = 0;
        for (char *p = out; *p; p++) if ((p == out || p[-1] == '\n') ) {
            char *e = p; while (*e && *e != '\n') e++;
            int disk = 0, bad = 0;
            for (char *q = p; q < e; q++) { if (!sncase(q, "ata", 3) || !sncase(q, "ahci", 4) || !sncase(q, "nvme", 4) || !sncase(q, "disk", 4)) disk = 1; if (!sncase(q, "error", 5) || !sncase(q, "timeout", 7)) bad = 1; }
            if (disk && bad) errs++;
        }
    }
    if (errs) { fmt(t, sizeof t, "  %s %d\n", T("ошибок диска в журнале Runix:", "disk errors in the Runix log:"), errs); R(t); if (level < 1) level = 1; }
    R(level == 0 ? T("Итог: диск здоров.\n", "Verdict: the disk is healthy.\n") :
      level == 1 ? T("Итог: ВНИМАНИЕ — стоит сделать копию и присматривать за диском.\n", "Verdict: WARNING - make a backup and keep an eye on the disk.\n") :
                   T("Итог: ПЛОХО — диск начинает портиться. Сделайте копию и замените диск.\n", "Verdict: BAD - the disk is starting to fail. Make a backup and replace the disk.\n"));
    return level;
}
static void log_line(const char *s)
{
    static char b[6000];
    int n = read_file("/var/diskwatch.log", b, sizeof b - 300);
    if (n < 0) n = 0;
    if (n > 5000) { int cut = n - 3000; while (cut < n && b[cut] != '\n') cut++; memmove(b, b + cut + 1, n - cut - 1); n -= cut + 1; }
    char st[24]; log_stamp(st);
    n += fmt(b + n, 300, "%s %s\n", st, s);
    write_file("/var/diskwatch.log", b, n);
}

int main(const char *args)
{
    char w[20];
    next_word(args, w, sizeof w);
    if (sncmp(w, "watch", 6)) { check(); puts(rep); return 0; }
    int was = -2;
    u32 last = 0;
    status_draw(T("Сторож диска", "Disk guard"), T("Проверяю раз в час.", "Checking once an hour."));
    for (;;) {
        if (want_stop()) break;
        if (last && (u32)ticks() - last < 360000) { sleep_ms(500); continue; }
        last = (u32)ticks();
        int l = check();
        if (l != was) {
            const char *v = l < 0 ? "health not available" : l == 0 ? "disk healthy" : l == 1 ? "disk WARNING" : "disk BAD - replace it";
            char m[120]; fmt(m, sizeof m, "diskwatch: %s", v);
            log_line(m);
            if (was != -2 && l > was) { beep(660, 300); }
            status_add(v);
            status_draw(T("Сторож диска", "Disk guard"), T("Проверяю раз в час.", "Checking once an hour."));
            was = l;
        }
    }
    return 0;
}
