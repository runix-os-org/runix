/* ============================================================
   power.c — перезагрузка и выключение.
   ============================================================ */
#include "runix.h"

/* Перезагрузка: контроллер клавиатуры умеет "дёрнуть" линию
   сброса процессора (команда 0xFE в порт 0x64) */
/* Правильное выключение: снять отметку "работаю" (recovery.c) */
static void mark_clean(void)
{
    if (fs_ready() && fs_setting_get(SET_DIRTY)) fs_setting_set(SET_DIRTY, 0);
}

/* (4.7) Сброс сразу, без диска: после паники файловая система может быть занята упавшей задачей */
void cpu_reset(void)
{
    irq_off();
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) ;     /* ждём, пока контроллер готов */
    outb(0x64, 0xFE);
    for (;;) halt();
}

/* Перезагрузка без снятия отметки: при запуске покажется меню */
void reboot_menu_keep(void)
{
    if (fs_ready()) fs_setting_set(SET_DIRTY, 1);
    cpu_reset();
}

static void save_live(void)          /* Runix на флешке: изменения — на флешку */
{
    if (!live_usb_active()) return;
    if (vga_is_graphics()) { notify("Saving changes to the flash drive..."); desk_flush(); }
    else kprintf("Saving changes to the flash drive...\n");
    live_save();
}

void reboot(void)
{
    desk_session_save();            /* открытые окна — до следующего раза */
    mark_clean();
    save_live();
    cpu_reset();
}

/* Выключение. По-честному нужно читать таблицы ACPI;
   а пока используем адреса, которые понимают виртуальные машины:
   VirtualBox (порт 0x4004), QEMU (0x604), Bochs (0xB004). */
static u16 pm1a_cnt, pm1b_cnt;         /* (с 3.1) порты PM1a/PM1b_CNT из FADT */
static u16 pm1a_sts;                   /* (4.1) PM1a_EVT: статус (бит 15 — WAK_STS) */
static int s5a = -1, s5b;              /* SLP_TYP для "выключено" (S5) из DSDT */
int acpi_s5_found(void) { return pm1a_cnt && s5a >= 0; }

static void io_wait_ms(int ms) { for (int i = 0; i < ms * 1000; i++) inb(0x80); }   /* ~1 мкс на чтение порта; прерывания уже выключены */

/* (4.1) записать "сон S5": как Linux — остальные биты (SCI_EN!) не трогать, сперва тип, потом SLP_EN */
static void slp(u16 port, int typ)
{
    u16 v = inw(port) & ~(7 << 10 | 1 << 13);
    outw(port, v | (u16)(typ << 10));
    outw(port, v | (u16)(typ << 10) | 1 << 13);
}

/* (4.1) запасной путь для чипсетов Intel (ICH/PCH): порты ACPI — из мостика LPC (00:1F.0, регистр 0x40),
   S5 там всегда 7. Так выключаются и ноутбуки, у которых Runix не нашёл _S5 в таблицах. */
static void intel_lpc_off(void)
{
    u32 id = pci_read(31, 0), cls = pci_read(31, 8);
    if ((id & 0xFFFF) != 0x8086 || (cls >> 16) != 0x0601) return;
    u16 base = (u16)(pci_read(31, 0x40) & 0xFF80);
    if (!base || base == 0xFF80) return;
    outw(base, 0x8000);                          /* сбросить WAK_STS */
    slp(base + 4, 7);
    io_wait_ms(500);
}

void shutdown(void)
{
    desk_session_save();
    mark_clean();
    save_live();
    irq_off();
    if (pm1a_cnt && s5a >= 0) {                 /* по-настоящему (ACPI): так выключаются и обычные компьютеры */
        if (pm1a_sts) outw(pm1a_sts, 0x8000);   /* сбросить WAK_STS (иначе некоторые чипсеты не засыпают) */
        slp(pm1a_cnt, s5a);
        if (pm1b_cnt) slp(pm1b_cnt, s5b);
        io_wait_ms(500);
    }
    intel_lpc_off();
    outw(0x4004, 0x3400);                       /* виртуальные машины: VirtualBox, QEMU, Bochs */
    outw(0x604, 0x2000);
    outw(0xB004, 0x2000);
    io_wait_ms(300);
    /* (4.1) не выключился сам — честно сказать: всё сохранено, можно держать кнопку питания */
    if (vga_is_graphics()) vga_text();
    putch_hook = 0; putch_capture = 0;          /* печать — на экран, а не в окно Терминала */
    set_color(YELLOW, BLACK);
    kprintf("\n\n   Runix has saved everything and stopped.\n");
    kprintf("   This computer did not switch off by itself - it is now safe to turn it off\n");
    kprintf("   with the power button (hold it for 4 seconds) or unplug it.\n");
    set_color(LIGHTGRAY, BLACK);
    for (;;) halt();
}

/* ------------------------------------------------------------
   Кнопка питания (ACPI). Таблицы ACPI лежат в памяти BIOS:
   "RSD PTR " (где-то в 0xE0000..0xFFFFF) -> RSDT (список таблиц)
   -> FADT ("FACP"): там номера портов "событий" PM1a и номер IRQ.
   Включаем событие "нажата кнопка питания" (бит 8); тогда при
   нажатии (в VirtualBox: Машина -> Завершить работу, или
   VBoxManage controlvm Runix acpipowerbutton) приходит IRQ 9,
   и Runix аккуратно выключается — без меню восстановления.
   ------------------------------------------------------------ */
static u16 pm1a_evt, pm1_len;
static u16 fan_smi; static u8 fan_on, fan_off;                /* (4.5) порт и команды BIOS: включить / выключить режим ACPI */
static volatile int power_pressed;

static int sum_ok(const u8 *p, u32 n) { u8 c = 0; for (u32 i = 0; i < n; i++) c += p[i]; return c == 0; }

static void acpi_irq(struct regs *r)
{
    (void)r;
    u16 st = inw(pm1a_evt);
    if (st & 0x100) power_pressed = 1;
    outw(pm1a_evt, st);                         /* записать единицы = сбросить эти события */
}

/* "_S5_" в DSDT: Name(_S5_, Package(){ a, b, ...}) -> SLP_TYPa, SLP_TYPb */
static void find_s5(const u8 *d, u32 len)
{
    for (u32 i = 0; i + 16 < len; i++) {
        if (memcmp(d + i, "_S5_", 4) || !(d[i - 1] == 0x08 || (d[i - 2] == 0x08 && d[i - 1] == '\\'))) continue;
        const u8 *p = d + i + 4;
        if (*p != 0x12) continue;                       /* PackageOp */
        p++;
        p += ((*p & 0xC0) >> 6) + 1;                    /* длина пакета */
        p++;                                            /* число элементов */
        int v[2];
        for (int k = 0; k < 2; k++) {
            if (*p == 0x0A) { v[k] = p[1]; p += 2; }    /* BytePrefix */
            else if (*p <= 1) { v[k] = *p; p++; }       /* Zero / One */
            else { v[k] = *p; p++; }
        }
        s5a = v[0] & 7; s5b = v[1] & 7;
        return;
    }
}

/* (4.1) таблицы ACPI на настоящем компьютере лежат в самом верху памяти — за тем, что Runix
   видит как "свою" память (раньше их не читали — и выключение не работало). Делаем их видимыми. */
static const u8 *acpi_at(u64 a, u32 len)
{
    if (!a || a >= 0x100000000ull || a + len > 0x100000000ull) return 0;
    if (a >= 0x400000) for (u32 x = (u32)a & ~0x3FFFFFu; x < (u32)a + len; x += 0x400000) paging_map_4mb(x);
    return (const u8 *)(unsigned long)a;
}
static const u8 *acpi_table(u64 a)                            /* таблица целиком (длина — в её заголовке) */
{
    const u8 *t = acpi_at(a, 36);
    if (!t) return 0;
    u32 len = *(const u32 *)(t + 4);
    if (len < 36 || len > 0x100000) return 0;
    return acpi_at(a, len);
}

/* (4.1) для hwtest: список таблиц ACPI, DSDT, блок GPE0 */
static const u8 *acpi_rt, *acpi_dsdt_p;
static int acpi_wide;
u16 acpi_gpe0; u8 acpi_gpe0_len;
int acpi_table_count(void) { return acpi_rt ? (int)((*(const u32 *)(acpi_rt + 4) - 36) / (acpi_wide ? 8 : 4)) : 0; }
const u8 *acpi_table_get(int i)
{
    if (i < 0 || i >= acpi_table_count()) return 0;
    return acpi_table(acpi_wide ? *(const u64 *)(acpi_rt + 36 + i * 8) : *(const u32 *)(acpi_rt + 36 + i * 4));
}
const u8 *acpi_dsdt(void) { return acpi_dsdt_p; }

void acpi_init(void)
{
    const u8 *rsdp = 0;
    if (boot_rsdp_saved) { const u8 *p = acpi_at(boot_rsdp_saved, 36); if (p && !memcmp(p, "RSD PTR ", 8)) rsdp = p; }   /* (с 3.1) UEFI сказал, где */
    { extern u32 boot_ebda_saved; u32 ebda = boot_ebda_saved;                   /* (4.1) и в первом КБ области EBDA, как велит стандарт */
      if (ebda >= 0x80000 && ebda < 0xA0000) for (u32 a = ebda; a < ebda + 1024 && !rsdp; a += 16)
          if (!memcmp((const void *)(unsigned long)a, "RSD PTR ", 8) && sum_ok((const u8 *)(unsigned long)a, 20)) rsdp = (const u8 *)(unsigned long)a; }
    for (u32 a = 0xE0000; a < 0x100000 && !rsdp; a += 16)
        if (!rsdp && !memcmp((const void *)(unsigned long)a, "RSD PTR ", 8) && sum_ok((const u8 *)(unsigned long)a, 20)) rsdp = (const u8 *)(unsigned long)a;
    if (!rsdp) { klog("ACPI: no RSDP"); return; }
    const u8 *rt = acpi_table(*(const u32 *)(rsdp + 16));
    int wide = 0;                                                 /* XSDT: адреса по 8 байт */
    if (rsdp[15] >= 2) { u64 x = *(const u64 *)(rsdp + 24); const u8 *xt = acpi_table(x); if (xt && !memcmp(xt, "XSDT", 4)) { rt = xt; wide = 1; } }
    if (!rt || (memcmp(rt, "RSDT", 4) && !wide)) { klog("ACPI: no RSDT"); return; }
    acpi_rt = rt; acpi_wide = wide;
    u32 n = (*(const u32 *)(rt + 4) - 36) / (wide ? 8 : 4);
    for (u32 i = 0; i < n && i < 64; i++) {
        u64 ta = wide ? *(const u64 *)(rt + 36 + i * 8) : *(const u32 *)(rt + 36 + i * 4);
        const u8 *t = acpi_table(ta);
        if (!t || memcmp(t, "FACP", 4)) continue;
        u16 sci = *(const u16 *)(t + 46);
        u32 smi = *(const u32 *)(t + 48);
        u8 en = t[52];
        u32 cnt = *(const u32 *)(t + 64);
        u32 flen = *(const u32 *)(t + 4);
        if (!cnt && flen >= 184) cnt = (u32)*(const u64 *)(t + 176);  /* (4.1) только "длинный" X_PM1a_CNT_BLK */
        pm1a_cnt = (u16)cnt; pm1b_cnt = (u16)*(const u32 *)(t + 68);
        pm1a_sts = (u16)*(const u32 *)(t + 56);
        {
            u64 da = *(const u32 *)(t + 40);
            if (!da && flen >= 148) da = *(const u64 *)(t + 140);    /* X_DSDT */
            const u8 *dsdt = acpi_table(da);
            if (dsdt && !memcmp(dsdt, "DSDT", 4)) { acpi_dsdt_p = dsdt; find_s5(dsdt, *(const u32 *)(dsdt + 4)); }
            acpi_gpe0 = (u16)*(const u32 *)(t + 80); acpi_gpe0_len = t[92];
            char l[64]; ksprintf(l, "ACPI: S5 sleep type %d/%d, PM1a_CNT %x", s5a, s5b, pm1a_cnt); klog(l);
        }
        pm1a_evt = (u16)*(const u32 *)(t + 56);
        pm1_len = t[88];
        fan_smi = (u16)smi; fan_on = en; fan_off = t[53];
        if (!pm1a_evt || pm1_len < 4 || sci > 15) { pm1a_evt = 0; return; }
        if (smi && en && cnt && !(inw((u16)cnt) & 1)) {             /* включить режим ACPI (SCI_EN) */
            outb((u16)smi, en);
            for (int k = 0; k < 100 && !(inw((u16)cnt) & 1); k++) sleep_ms(10);
        }
        outw(pm1a_evt, 0xFFFF);                                       /* сбросить старые события */
        irq_install(sci, acpi_irq);
        outw(pm1a_evt + pm1_len / 2, inw(pm1a_evt + pm1_len / 2) | 0x100);   /* разрешить: кнопка питания */
        { char l[64]; ksprintf(l, "ACPI: power button on, SCI IRQ %d, PM1a %x", sci, pm1a_evt); klog(l); }
        return;
    }
}

/* ------------------------------------------------------------
   (4.5) Кто управляет вентилятором. В режиме ACPI BIOS отдаёт
   охлаждение системе, но у многих ноутбуков (Acer 5315, 5720...)
   команды "включить вентилятор" в ACPI нет — и он стоит. Вернуть
   управление BIOS можно стандартной командой ACPI_DISABLE (FADT).
   Цена: кнопка питания снова выключает компьютер сразу.
   acpi_mode: 1 — режим ACPI, 0 — управляет BIOS, -1 — только узнать.
   Ответ: 1 / 0 — какой режим сейчас, -1 — переключить нельзя.
   ------------------------------------------------------------ */
int acpi_mode(int on)
{
    if (!pm1a_cnt || !fan_smi || !fan_on || !fan_off || !pm1a_evt) return -1;
    if (on >= 0 && (inw(pm1a_cnt) & 1) != on) {
        u16 en = pm1a_evt + pm1_len / 2;
        if (!on) outw(en, inw(en) & ~0x100);                 /* кнопка питания: больше не наша */
        outb(fan_smi, on ? fan_on : fan_off);
        for (int k = 0; k < 100 && (inw(pm1a_cnt) & 1) != on; k++) sleep_ms(10);
        if (inw(pm1a_cnt) & 1) { outw(pm1a_evt, 0xFFFF); outw(en, inw(en) | 0x100); }
    }
    return inw(pm1a_cnt) & 1;
}

/* Нажали кнопку питания? (один раз) */
int power_button(void)
{
    if (!power_pressed) return 0;
    power_pressed = 0;
    return 1;
}

/* ------------------------------------------------------------
   Батарея. В VirtualBox устройство ACPI показывает батарею
   компьютера-хозяина (ноутбук Mac) через порты 0x4040 (номер)
   и 0x4044 (значение) — так его спрашивает и Windows/Linux.
   battery_read: 1 — батарея есть; *pct — заряд, *charging — заряжается
   ------------------------------------------------------------ */
#define BAT_INDEX 0x4040
#define BAT_DATA  0x4044
static u32 bat_get(u32 i) { outl(BAT_INDEX, i); return inl(BAT_DATA); }

int battery_read(int *pct, int *charging)
{
    /* (4.4) порт 0x4040 — батарея ТОЛЬКО у VirtualBox (устройство 80EE:CAFE).
       На настоящем ноутбуке (Acer) по этому адресу может быть другое устройство
       чипсета — не трогаем: подозрение на kernel panic через несколько минут */
    static int aml_ok;
    if (aml_battery(pct, charging)) { aml_ok = 1; return 1; }   /* (4.4) как положено: программа ACPI (_BST) */
    if (aml_ok) return 0;                       /* ACPI уже работал: порт VirtualBox теперь ждёт другие номера */
    static int vbox = -1;
    if (vbox < 0) vbox = pci_find(0x80EE, 0xCAFE) >= 0;
    if (!vbox) return 0;
    bat_get(0); bat_get(4);                     /* VirtualBox обновляет состояние, когда спрашивают номер 0, а сведения — номер 4 */
    u32 dev = bat_get(13);                      /* состояние устройства: бит 4 — батарея вставлена */
    if (dev == 0xFFFFFFFFu || !(dev & 0x10)) return 0;
    u32 state = bat_get(0);                     /* бит 0 — разряжается, бит 1 — заряжается */
    u32 remain = bat_get(2), full = bat_get(6);
    if (!full || full == 0xFFFFFFFFu) return 0;
    int p = (int)(remain * 100 / full);
    *pct = p > 100 ? 100 : p;
    *charging = (state & 2) || !(state & 1);    /* не разряжается — значит от сети */
    return 1;
}

void cmd_battery(char *arg)
{
    int p, c;
    if (battery_read(&p, &c)) kprintf("Battery: %d%%, %s\n", p, c ? "charging / on the charger" : "on battery");
    else kprintf("No battery found (on a desktop computer or in a VM without a battery).\n");
    if (!strcmp(arg, "raw") && pci_find(0x80EE, 0xCAFE) >= 0) for (u32 i = 0; i < 15; i++) kprintf("  %u: %08x\n", i, bat_get(i));
}

/* ------------------------------------------------------------
   (с 3.1) Сон: экран гаснет, процессор отдыхает (hlt), всё остаётся
   в памяти. Проснуться — клавиша, мышь или кнопка питания. Если есть
   пароль — потом экран блокировки. (Настоящий ACPI S3 с выключением
   памяти — позже: после него нужно заново поднять все устройства.)
   ------------------------------------------------------------ */
void power_sleep(void)
{
    desk_session_save();
    gfx_blank();
    sleep_ms(300);
    while (key_ready()) getkey();
    int mx, my, b;
    mouse_get(&mx, &my, &b);
    int lid = aml_lid(); u32 lt = timer_ticks();         /* (4.4) уснули от крышки — проснуться, когда откроют */
    for (;;) {
        halt();
        if (key_ready() || power_button()) break;
        if (mouse_get(&mx, &my, &b) || b) break;        /* мышь двинули или нажали */
        if (lid == 0 && timer_ticks() - lt >= TIMER_HZ / 2) { lt = timer_ticks(); if (aml_lid() == 1) break; }
    }
    while (key_ready()) getkey();
    if (user_has_password()) lock_screen();
}

/* powerbutton sleep | powerbutton off — что делает кнопка питания */
void cmd_powerbutton(char *arg)
{
    while (*arg == ' ') arg++;
    if (!strcmp(arg, "sleep")) fs_setting_set(SET_PWR_SLEEP, 1);
    else if (!strcmp(arg, "off")) fs_setting_set(SET_PWR_SLEEP, 0);
    else if (arg[0]) { kprintf("Usage: powerbutton sleep | powerbutton off\n"); return; }
    kprintf("Power button: %s\n", fs_setting_get(SET_PWR_SLEEP) == 1 ? "sleep" : "shut down");
}
void power_sleep_cmd(char *a) { (void)a; power_sleep(); if (vga_is_graphics()) desk_redraw(); }
