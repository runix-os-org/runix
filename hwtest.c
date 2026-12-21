/* ============================================================
   hwtest.c — (4.1) "отчёт с настоящего компьютера".
   Команда hwtest: записывает на флешку всё, что нужно, чтобы
   сделать драйверы для ЭТОГО ноутбука: таблицы ACPI (там описаны
   батарея, крышка, клавиши Fn), память контроллера EC, тачпад,
   звуковой кодек. Потом просит нажать клавиши Fn, закрыть крышку
   и выдернуть зарядку — и записывает, что при этом происходит.
   Ничего не меняет в компьютере — только смотрит.
   ============================================================ */
#include "runix.h"

int acpi_table_count(void);
const u8 *acpi_table_get(int i);
const u8 *acpi_dsdt(void);
extern u16 acpi_gpe0; extern u8 acpi_gpe0_len;
extern u8 tp_id[4][3];
int hda_dump(char *o, int max);
extern void (*kbd_raw_hook)(u8 sc);

#define REP_MAX (192 * 1024)
#define rep ((char *)0x1B00000)            /* 27 МБ: свободное место за буфером файлов флешки (usbdisk.c: 12..27 МБ) */
static int rn;
#define AP(...) do { if (rn < REP_MAX - 300) { ksprintf_n(rep + rn, REP_MAX - rn, __VA_ARGS__); rn += strlen(rep + rn); } } while (0)

/* --- контроллер EC (порты 0x62 — данные, 0x66 — команды/состояние) --- */
static int ec_wait(int obf)
{
    for (int i = 0; i < 20000; i++) {
        u8 st = inb(0x66);
        if (obf ? (st & 1) : !(st & 2)) return 1;
        inb(0x80);
    }
    return 0;
}
static int ec_read(u8 a)
{
    if (!ec_wait(0)) return -1;
    outb(0x66, 0x80);
    if (!ec_wait(0)) return -1;
    outb(0x62, a);
    if (!ec_wait(1)) return -1;
    return inb(0x62);
}
static int ec_ok(void) { return inb(0x66) != 0xFF; }
static void ec_snap(u8 *m) { for (int i = 0; i < 256; i++) { int v = ec_read((u8)i); m[i] = v < 0 ? 0xEE : (u8)v; } }
static int ec_query(void)
{
    if (!(inb(0x66) & 0x20)) return -1;                    /* SCI_EVT: у EC есть событие */
    if (!ec_wait(0)) return -1;
    outb(0x66, 0x84);
    if (!ec_wait(1)) return -1;
    return inb(0x62);
}

static void dump_ec(const char *title, const u8 *m)
{
    AP("\n%s\n", title);
    for (int r = 0; r < 16; r++) {
        AP("  %02x:", r * 16);
        for (int c = 0; c < 16; c++) AP(" %02x", m[r * 16 + c]);
        AP("\n");
    }
}

/* --- коды клавиш во время проверки --- */
#define sc_ring ((volatile u8 *)0x1B40200)   /* (рабочая память hwtest: 27.25 МБ) */
static volatile int sc_head, sc_tail;
static void raw(u8 sc) { sc_ring[sc_head & 255] = sc; sc_head++; }

#define ec_prev ((u8 *)0x1B40000)
#define ec_now  ((u8 *)0x1B40100)
static u32 gpe_prev[4];
static u16 pm_prev;

static void watch(const char *step, const char *task, int secs)
{
    AP("\n=== %s ===\n", step);
    kprintf("\n%s\n", Tt(task));
    u32 t0 = timer_ticks();
    int last = -1, nch = 0;
    while ((int)(timer_ticks() - t0) < secs * 100) {
        int left = secs - (int)(timer_ticks() - t0) / 100;
        if (left != last) { kprintf("\r   %d %s   ", left, Tt("seconds left")); last = left; }
        u32 tt = (timer_ticks() - t0) / 10;                /* десятые доли секунды */
        while (sc_tail != sc_head) { AP("[%u.%u] key %02x\n", tt / 10, tt % 10, sc_ring[sc_tail & 255]); sc_tail++; }
        if (ec_ok()) {
            int q;
            for (int k = 0; k < 8 && (q = ec_query()) >= 0; k++) AP("[%u.%u] EC event _Q%02X\n", tt / 10, tt % 10, q);
            ec_snap(ec_now);
            for (int i = 0; i < 256; i++)
                if (ec_now[i] != ec_prev[i] && nch < 400) { AP("[%u.%u] EC[%02x] %02x -> %02x\n", tt / 10, tt % 10, i, ec_prev[i], ec_now[i]); nch++; }
            memcpy(ec_prev, ec_now, 256);
        }
        for (int g = 0; g < acpi_gpe0_len / 2 && g < 4; g++) {         /* половина блока — состояние, половина — "разрешено" */
            u32 v = inb((u16)(acpi_gpe0 + g));
            if (v && v != gpe_prev[g]) AP("[%u.%u] GPE0 status byte %d = %02x\n", tt / 10, tt % 10, g, v);
            if (v) outb((u16)(acpi_gpe0 + g), (u8)v);       /* сбросить, чтобы увидеть следующее */
            gpe_prev[g] = v;
        }
        sleep_ms(150);
    }
    kprintf("\r   %s                \n", Tt("done"));
    (void)pm_prev;
}

static const char *dir = "/usb";
static void save(const char *name, const void *d, int n)
{
    char p[40];
    ksprintf(p, "%s/%s", dir, name);
    if (fs_write_file(p, d, n)) kprintf("  %s (%d %s)\n", p, n, Tt("bytes"));
    else kprintf("  %s: %s\n", p, fs_error());
}

void cmd_hwtest(char *arg)
{
    while (*arg == ' ') arg++;
    int quick = !strcmp(arg, "quick");                       /* без вопросов (для проверки в VM) */
    u32 sz;
    dir = "/usb";
    if (fs_stat("/usb", &sz) != 2 && quick) dir = "";         /* проверка в виртуалке без флешки: только текст */
    else if (fs_stat("/usb", &sz) != 2) {
        kprintf("%s\n", Tt("hwtest: put in a FAT flash drive first (the Runix flash drive works too)."));
        return;
    }
    rn = 0;
    kprintf("%s\n", Tt("Hardware test: collecting information about this computer..."));
    AP("Runix %s (%s) hwtest\n\n", RUNIX_VERSION, RUNIX_BITS);
    {
        char *tmp = (char *)0x1B30000; enum { TMPN = 0x10000 };
        static char *cmds[] = { "hwinfo", "gma", "brightness", "battery", "acpi", "log" };
        for (unsigned c = 0; c < sizeof(cmds) / sizeof(cmds[0]); c++) {
            int n = shell_capture(cmds[c], tmp, TMPN - 1);
            AP("--- %s ---\n", cmds[c]);
            if (quick) kprintf("  %s: %d\n", cmds[c], n);
            if (rn + n < REP_MAX - 400) { memcpy(rep + rn, tmp, n); rn += n; }
            AP("\n");
        }
    }
    AP("--- ACPI tables ---\n");
    int nt = acpi_table_count();
    for (int i = 0; i < nt; i++) {
        const u8 *t = acpi_table_get(i);
        if (!t) { AP(" %d: (unreadable)\n", i); continue; }
        AP(" %c%c%c%c len %u oem %c%c%c%c%c%c\n", t[0], t[1], t[2], t[3], *(const u32 *)(t + 4), t[10], t[11], t[12], t[13], t[14], t[15]);
    }
    AP(" GPE0 block %x len %d\n", acpi_gpe0, acpi_gpe0_len);
    AP("\n--- touchpad (PS/2 identify) ---\n");
    AP(" synaptics id %02x %02x %02x  caps %02x %02x %02x\n", tp_id[0][0], tp_id[0][1], tp_id[0][2], tp_id[1][0], tp_id[1][1], tp_id[1][2]);
    AP(" alps E6 %02x %02x %02x  E7 %02x %02x %02x\n", tp_id[2][0], tp_id[2][1], tp_id[2][2], tp_id[3][0], tp_id[3][1], tp_id[3][2]);
    AP(" -> %s\n", tp_id[0][1] == 0x47 ? "Synaptics touchpad" : (tp_id[3][0] == 0x73 || tp_id[3][0] == 0x63) ? "ALPS touchpad" : "plain PS/2 mouse protocol");
    AP("\n--- sound ---\n");
    hda_init();
    rn += hda_dump(rep + rn, REP_MAX - rn);
    AP("\n--- EC ---\n status %02x\n", inb(0x66));
    if (ec_ok()) { ec_snap(ec_prev); dump_ec("EC memory at start:", ec_prev); }

    if (!quick) {
        kbd_raw_hook = raw; sc_head = sc_tail = 0;
        watch("STEP 1: Fn keys", "STEP 1 of 3: press Fn + brightness keys (several times), Fn + volume, and other Fn keys.", 25);
        watch("STEP 2: lid", "STEP 2 of 3: close the lid for 3 seconds, then open it again.", 20);
        watch("STEP 3: charger", "STEP 3 of 3: pull out the charger, wait 5 seconds, plug it back in.", 30);
        kbd_raw_hook = 0;
        while (key_ready()) getkey();
        if (ec_ok()) { ec_snap(ec_now); dump_ec("EC memory at the end:", ec_now); }
    }
    kprintf("%s\n", Tt("Saving to the flash drive:"));
    save("HWTEST.TXT", rep, rn);
    if (!*dir) return;
    for (int i = 0; i < nt; i++) {                            /* таблицы — как есть, их разберут на Mac (iasl) */
        const u8 *t = acpi_table_get(i);
        if (!t) continue;
        char nm[16]; ksprintf(nm, "%c%c%c%c%d.BIN", t[0], t[1], t[2], t[3], i);
        save(nm, t, (int)*(const u32 *)(t + 4));
    }
    const u8 *d = acpi_dsdt();
    if (d) save("DSDT.BIN", d, (int)*(const u32 *)(d + 4));
    kprintf("%s\n", Tt("Done. Bring the flash drive to the Mac and show the files to Claude."));
}
