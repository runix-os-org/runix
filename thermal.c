/* ============================================================
   thermal.c — (4.3) температура процессора: команда temp и
   цифра на панели стола.

   Intel (Core 2, Celeron M/Pentium M нового типа, Core i, Atom):
     CPUID 6, EAX бит 0 — есть свой датчик (DTS);
     MSR 0x19C (IA32_THERM_STATUS), биты 22..16 — на сколько
     градусов процессор холоднее предела TjMax;
     TjMax — из MSR 0x1A2 у Core i и новее, иначе 100 °C
     (у старых Atom — 90 °C).
   AMD семейств 10h..16h: PCI 0:18.3, регистр A4 — температура
     (биты 31..21, по 1/8 градуса).
   Виртуальные машины датчик обычно не показывают — тогда «нет».
   Читать регистр, которого нет, нельзя (процессор упадёт), поэтому
   MSR читаем только у тех моделей, где он точно есть.
   ============================================================ */
#include "runix.h"

static void cpuid(u32 leaf, u32 *a, u32 *b, u32 *c, u32 *d)
{
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(0));
}
static u32 rdmsr_lo(u32 m) { u32 lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(m)); return lo; }

static int kind = -1;               /* -1 ещё не смотрели, 0 нет датчика, 1 Intel, 2 AMD */
static int tjmax;
static u32 amd_cfg(int reg) { outl(0xCF8, 0x80000000u | (0x18u << 11) | (3u << 8) | (reg & 0xFC)); return inl(0xCFC); }   /* PCI 0:18.3 */
static int old_atom(int model) { return model == 0x1C || model == 0x26 || model == 0x27 || model == 0x35 || model == 0x36; }

static void detect(void)
{
    u32 a, b, c, d, fam, model;
    kind = 0;
    cpuid(0, &a, &b, &c, &d);
    u32 maxl = a;
    int intel = b == 0x756E6547 && d == 0x49656E69 && c == 0x6C65746E;   /* "GenuineIntel" */
    int amd = b == 0x68747541 && d == 0x69746E65 && c == 0x444D4163;     /* "AuthenticAMD" */
    if (maxl < 1) return;
    cpuid(1, &a, &b, &c, &d);
    fam = (a >> 8) & 15; model = (a >> 4) & 15;
    if (fam == 15) fam += (a >> 20) & 0xFF;
    if (fam == 6 || fam >= 15) model |= ((a >> 16) & 15) << 4;
    if (!(d & (1u << 5))) return;                        /* нет rdmsr вообще */
    if (c & (1u << 31)) return;                          /* виртуальная машина: датчика нет, а чтение регистра может уронить */
    if (intel && maxl >= 6 && fam == 6) {
        cpuid(6, &a, &b, &c, &d);
        if (!(a & 1)) return;                            /* датчика нет (часто — виртуальная машина) */
        tjmax = 100;
        if (old_atom(model)) tjmax = 90;
        else if (model >= 0x1A && model != 0x1D) { int t = (rdmsr_lo(0x1A2) >> 16) & 0xFF; if (t >= 60 && t <= 130) tjmax = t; }
        kind = 1;
        return;
    }
    if (amd && fam >= 0x10 && fam <= 0x16) {
        if ((amd_cfg(0) & 0xFFFF) != 0x1022) return;    /* там не AMD — датчика нет */
        kind = 2;
    }
}

/* температура процессора в °C или -1 (датчика нет) */
static int show_as;                                     /* temp show N: показать число N (проверка надписи там, где датчика нет) */
int cpu_temp(void)
{
    if (show_as) return show_as;
    if (kind < 0) detect();
    if (kind == 1) {
        u32 v = rdmsr_lo(0x19C);
        if (!(v & (1u << 31))) return -1;                /* показание ещё не готово */
        int t = tjmax - (int)((v >> 16) & 0x7F);
        return t > 0 && t < 150 ? t : -1;
    }
    if (kind == 2) {
        u32 v = amd_cfg(0xA4);
        int t = (int)((v >> 21) & 0x7FF) / 8;
        return t > 0 && t < 150 ? t : -1;
    }
    return -1;
}
int cpu_temp_max(void) { if (kind < 0) detect(); return kind == 1 ? tjmax : kind == 2 ? 90 : 0; }

/* команда temp: температура сейчас (и temp watch — каждую секунду, Esc — стоп) */
void cmd_temp(char *arg)
{
    if (arg && !strncmp(arg, "show ", 5)) { int ok; show_as = atoi(arg + 5, &ok); return; }
    int t = cpu_temp();
    if (t < 0) {
        kprintf("%s\n", T("This processor does not show its temperature. Maybe you are in a virtual machine."));
        return;
    }
    int watch = arg && !strcmp(arg, "watch");
    for (;;) {
        t = cpu_temp();
        int m = cpu_temp_max();
        shell_set_color(t >= m - 10 ? LIGHTRED : t >= 70 ? YELLOW : LIGHTGREEN);
        kprintf("%s: %d C", T("Processor"), t);
        shell_set_color(0);
        kprintf("   (%s %d C)  %s\n", T("limit"), m, t >= m - 10 ? T("hot!") : t >= 70 ? T("warm") : T("cool"));
        if (!watch) break;
        u32 until = timer_ticks() + TIMER_HZ;
        while (timer_ticks() < until) { if (key_ready() && getkey() == KEY_ESC) return; halt(); }
    }
}

/* (4.5) вентилятор (сама команда — в модуле, ext_api.c): fan | fan bios | fan acpi. Выбор хранится в /etc/fan.cfg и включается при входе на стол */
#define FAN_FILE "/etc/fan.cfg"
int fan_set;
static void fan_restore(void)
{
    char c = 0;
    if (fan_set++) return;
    if (fs_read_file(FAN_FILE, &c, 1) != 1) return;
    if (c == 'w') cmd_acpi("wake");
    if (c == 'b') klog(acpi_mode(0) == 0 ? "fan: controlled by the BIOS" : "fan: could not give the fan back to the BIOS");
}

/* (4.5) последняя защита: с 92 градусов процессор работает вполсилы (IA32_CLOCK_MODULATION), пока не остынет до 82 —
   иначе на 100 компьютер выключится сам */
static void cool_down(int t)
{
    static int slow;
    if (kind != 1 || t <= 0 || show_as) return;
    int want = slow ? t > tjmax - 18 : t >= tjmax - 8;
    if (want == slow) return;
    u32 a, b, c, d; cpuid(1, &a, &b, &c, &d);
    if (!(d & (1u << 22))) return;                          /* регистра нет */
    slow = want;
    __asm__ volatile("wrmsr" : : "c"(0x19A), "a"(slow ? 0x18 : 0), "d"(0));
    klog(slow ? "thermal: too hot, the processor works at half speed" : "thermal: cooled down, full speed again");
}

/* цифра на панели стола: «45°» (раз в 2 секунды; без датчика — ничего) */
static int shown = -2;
static u32 shown_at;
int cpu_temp_cached(void)
{
    if (shown == -2 || timer_ticks() - shown_at >= 2 * TIMER_HZ) { fan_restore(); shown = cpu_temp(); shown_at = timer_ticks(); cool_down(shown); }
    return shown;
}

/* ------------------------------------------------------------
   (4.3) «Датчики» (пакет Магазина): всё сразу одной просьбой.
   SYS_NET 26: b -> struct sensors (см. pkgs/sensors.c)
   ------------------------------------------------------------ */
#define BATI(i) (outl(0x4040, (i)), inl(0x4044))      /* батарея VirtualBox (как power.c) */

static void gpu_find(u32 *vd, char *name)
{
    *vd = 0; name[0] = 0;
    for (int bus = 0; bus < 8; bus++)
        for (int dev = 0; dev < 32; dev++) {
            u32 id = 0;
            outl(0xCF8, 0x80000000u | bus << 16 | dev << 11); id = inl(0xCFC);
            if ((id & 0xFFFF) == 0xFFFF) continue;
            outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | 8); u32 cls = inl(0xCFC) >> 16;
            if ((cls >> 8) != 0x03) continue;
            u16 v = id & 0xFFFF, d = id >> 16;
            *vd = id;
            const char *n = 0;
            if (v == 0x80EE) n = "VirtualBox VGA";
            else if (v == 0x1234 && d == 0x1111) n = "QEMU / Bochs VGA";
            else if (v == 0x15AD) n = "VMware SVGA";
            else if (v == 0x1AF4) n = "Virtio GPU";
            else if (v == 0x8086 && gma_name(d)) n = gma_name(d);
            if (n) ksprintf(name, "%s", n);
            else ksprintf(name, "%s %04x", v == 0x8086 ? "Intel" : v == 0x10DE ? "NVIDIA" : v == 0x1002 ? "AMD (ATI)" : v == 0x1022 ? "AMD" : "PCI", d);
            if (v == 0x10DE || v == 0x1002) return;          /* отдельная карта важнее встроенной */
        }
}

int sensors_get(u32 *o, char *cpu_name, char *gpu_name)
{
    for (int i = 0; i < 32; i++) o[i] = 0;
    o[0] = (u32)cpu_temp(); o[1] = (u32)cpu_temp_max();
    o[2] = task_idle_ticks(); o[3] = timer_ticks();
    o[4] = (u32)cpu_count();
    o[5] = mem_total_mb(); o[6] = (u32)prog_slots_used(); o[7] = task_count();
    int p = 0, c = 0;
    if (battery_read(&p, &c)) {
        o[8] = 1; o[9] = p; o[10] = c;
        o[11] = BATI(5); o[12] = BATI(6); o[13] = BATI(2); o[14] = BATI(1); o[15] = BATI(3); o[16] = BATI(4);   /* проект, полная, осталось, ток, напряжение, единицы (0 — мВт·ч) */
    }
    u32 a, b, cc, d;                                    /* название процессора (CPUID 0x80000002..4) */
    cpu_name[0] = 0;
    cpuid(0x80000000u, &a, &b, &cc, &d);
    if (a >= 0x80000004u) {
        u32 *q = (u32 *)cpu_name;
        for (u32 l = 0; l < 3; l++) { cpuid(0x80000002u + l, &a, &b, &cc, &d); q[l * 4] = a; q[l * 4 + 1] = b; q[l * 4 + 2] = cc; q[l * 4 + 3] = d; }
        cpu_name[47] = 0;
    }
    { u32 x1, x2, x3, x4; cpuid(1, &x1, &x2, &x3, &x4); o[19] = x3 >> 31; }   /* 1 — работаем внутри виртуальной машины */
    gpu_find(&o[17], gpu_name);
    u16 v = o[17] & 0xFFFF;
    if (v == 0x1234) { outw(0x1CE, 0x0A); o[18] = inw(0x1CF) * 64; }            /* видеопамять, КБ: Bochs/QEMU — в кусках по 64 КБ */
    if (v == 0x80EE) { outw(0x1CE, 0x0A); o[18] = inl(0x1CF) >> 10; }           /* VirtualBox — в байтах (так её спрашивает и Linux) */
    if (o[18] < 1024) o[18] = 0;
    return 1;
}
