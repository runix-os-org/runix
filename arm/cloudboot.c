/* ============================================================
   arm/cloudboot.c — BOOTAA64.EFI: загрузчик Runix для облачных
   машин ARM (Oracle Ampere A1 и похожие, QEMU virt).

   Прошивка UEFI запускает его как программу. Он:
     1. берёт большой сплошной кусок памяти: для ядра это адреса с нуля;
     2. читает таблицы ACPI: где порт, контроллер прерываний, шина PCI;
     3. кладёт туда ядро и запасной образ системы;
     4. прощается с прошивкой и прыгает в ядро (cloudasm.S).
   ============================================================ */
#include "cloud.h"
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef u64 (*fn)();
struct guid { u32 a; u16 b, c; u8 d[8]; };
extern u8 cloud_jump[], cloud_jump_end[], cloud_kernel[], cloud_kernel_end[];
static u8 *ST, *BS;
#define BSF(i) (*(fn *)(BS + 24 + (i) * 8))
#define P64(p) (*(u64 *)(p))
static u16 r16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 r32(const u8 *p) { return r16(p) | (u32)r16(p + 2) << 16; }
static u64 r64(const u8 *p) { return r32(p) | (u64)r32(p + 4) << 32; }
void *memcpy(void *d, const void *s, u64 n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, u64 n) { u8 *a = d; while (n--) *a++ = c; return d; }
static int same(const void *a, const void *b, int n) { const u8 *x = a, *y = b; while (n--) if (*x++ != *y++) return 0; return 1; }
static void say(const char *s)
{
    u16 b[128]; int n = 0;
    u8 *out = (u8 *)P64(ST + 64);
    if (!out) return;
    for (; *s && n < 125; s++) { if (*s == '\n') b[n++] = '\r'; b[n++] = *s; }
    b[n] = 0;
    (*(fn *)(out + 8))(out, b);
}
static void say_num(const char *t, u64 v)
{
    char b[24]; int i = 23; b[i] = 0;
    do b[--i] = '0' + v % 10; while (v /= 10);
    say(t); say(b + i);
}
static u64 clock_now(void) { u64 v; __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(v)); return v; }

static u8 *table(u8 *xsdt, const char *sig)
{
    int n = (r32(xsdt + 4) - 36) / 8;
    for (int i = 0; i < n; i++) { u8 *t = (u8 *)r64(xsdt + 36 + i * 8); if (t && same(t, sig, 4)) return t; }
    return 0;
}
static void read_acpi(struct cloud_info *c)
{
    static const struct guid acpi2 = { 0x8868e871, 0xe4f1, 0x11d3, { 0xbc, 0x22, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81 } };
    u64 n = P64(ST + 104); u8 *e = (u8 *)P64(ST + 112), *rsdp = 0;
    for (u64 i = 0; i < n; i++, e += 24) if (same(e, &acpi2, 16)) rsdp = (u8 *)P64(e + 16);
    if (!rsdp || !r64(rsdp + 24)) { say("Runix: no ACPI tables\n"); return; }
    u8 *x = (u8 *)r64(rsdp + 24), *t;
    if ((t = table(x, "APIC"))) {                          /* контроллер прерываний */
        u32 len = r32(t + 4);
        for (u32 o = 44; o + 2 <= len && t[o + 1]; o += t[o + 1]) {
            u8 *m = t + o;
            if (m[0] == 0xC) { c->gicd = r64(m + 8); c->gic_ver = m[20]; }
            if (m[0] == 0xB) {
                c->cpus++;
                if (!c->gicc) c->gicc = r64(m + 32);
                if (!c->gicr && m[1] >= 68 && r64(m + 60)) { c->gicr = r64(m + 60); c->gicr_len = 0x20000; }
            }
        }
        for (u32 o = 44; o + 2 <= len && t[o + 1]; o += t[o + 1]) if (t[o] == 0xE) { c->gicr = r64(t + o + 4); c->gicr_len = r32(t + o + 12); break; }
        if (!c->gic_ver) c->gic_ver = c->gicr ? 3 : 2;
    }
    if ((t = table(x, "MCFG")) && r32(t + 4) >= 60) { c->ecam = r64(t + 44); c->bus0 = t[54]; c->bus1 = t[55]; }
    if ((t = table(x, "SPCR"))) {                          /* последовательный порт — консоль облака */
        u8 k = t[36];
        c->uart = r64(t + 44); c->uart_kind = !(k == 3 || k == 0xD || k == 0xE);
        c->uart_step = t[41] >= 32 || t[43] == 3 ? 4 : 1;
    }
    if ((t = table(x, "FACP")) && r32(t + 4) >= 131) c->psci_hvc = r16(t + 129) >> 1 & 1;
    if ((t = table(x, "GTDT")) && r32(t + 4) >= 72) c->timer_irq = r32(t + 64);
}
static void seed(struct cloud_info *c)
{
    static const struct guid rng = { 0x3152bca5, 0xeade, 0x433d, { 0x86, 0x2e, 0xc0, 0x1c, 0xdc, 0x29, 0x1f, 0x44 } };
    u8 *p = 0;
    if (!BSF(37)(&rng, 0, &p) && p) (*(fn *)(p + 8))(p, 0, 64ULL, c->seed);
    for (int i = 0; i < 512; i++) {                        /* и сколько времени отвечает прошивка: каждый раз чуть по-разному */
        u64 a = clock_now(); BSF(28)(1ULL); a ^= clock_now() << 17;
        u64 *s = &c->seed[i & 7]; *s = (*s << 9 | *s >> 55) * 0x9E3779B97F4A7C15ULL ^ a;
    }
}
static u64 epoch(void)
{
    u8 t[16] = { 0 };
    if ((*(fn *)(P64(ST + 88) + 24))(t, 0)) return 0;
    int y = r16(t), m = t[2], d = t[3];
    if (y < 2024 || y > 2100 || !m || m > 12) return 0;
    y -= m <= 2;                                           /* дни от 1970 года */
    u32 yoe = y % 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    u64 days = (u64)(y / 400) * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return days * 86400 + t[4] * 3600 + t[5] * 60 + t[6];
}

u64 efi_main(void *image, u8 *st)
{
    ST = st; BS = (u8 *)P64(st + 96);
    say("\nRunix: starting on a 64-bit ARM machine\n");
    BSF(29)(0ULL, 0ULL, 0ULL, 0);                          /* сторожевой таймер прошивки */
    u64 el, par;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(el));
    if ((el >> 2 & 3) != 1) { say("Runix: this is not a virtual machine (EL2) - not supported\n"); return 3; }
    __asm__ volatile("mrs %0, id_aa64mmfr0_el1" : "=r"(par));
    par &= 15; if (par > 5) par = 5;

    static const u32 sizes[] = { 944, 736, 480, 352 };     /* МБ одним куском */
    u64 base = 0; u32 mb = 0;
    for (int i = 0; i < 4 && !base; i++) { u64 a = 0; if (!BSF(2)(0, 2, (u64)(sizes[i] + 2) * 256, &a)) { base = (a + 0x1FFFFF) & ~0x1FFFFFULL; mb = sizes[i]; } }
    if (!base) { say("Runix: not enough memory\n"); return 9; }
    u8 *mem = (u8 *)base;
    u64 top = ((u64)mb << 20) - CLOUD_TOP;
    struct cloud_info *c = (void *)(mem + top);
    memset(c, 0, sizeof(*c));
    c->magic = CLOUD_MAGIC; c->base = base; c->mem_mb = mb - (CLOUD_TOP >> 20); c->timer_irq = 27;
    read_acpi(c); seed(c); c->epoch = epoch();

    static const struct guid gop = { 0x9042a9de, 0x23dc, 0x4a38, { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a } };
    u8 *g = 0;
    if (!BSF(37)(&gop, 0, &g) && g) {                      /* экран: только прямой и с обычным порядком цветов */
        u8 *m = (u8 *)P64(g + 24), *f = (u8 *)P64(m + 8);
        if (r32(f + 12) == 1 && P64(m + 24)) { c->fb = P64(m + 24); c->fb_w = r32(f + 4); c->fb_h = r32(f + 8); c->fb_pitch = r32(f + 32) * 4; }
    }
    say_num("Runix: memory ", mb); say_num(" MB, processors ", c->cpus); say_num(", GIC version ", c->gic_ver);
    say(c->ecam ? ", PCI yes" : ", PCI no"); say(c->uart ? ", console yes\n" : ", console no\n");

    /* файл: ядро (кратно 16) + образ системы 1.44 МБ */
    u64 total = cloud_kernel_end - cloud_kernel, kn = total - 1474560;
    memcpy(mem + 0x100000, cloud_kernel, kn);
    memcpy(mem + 0x3800000, cloud_kernel + kn, 1474560);

    /* временные страницы: первый 1 ГБ — наш кусок, и гигабайт, где этот код */
    u64 *l1 = (u64 *)(mem + top + 0x10000), *l2 = l1 + 512, tr = (u64)cloud_jump;
    memset(l1, 0, 8192);
    for (u32 k = 0; k < mb / 2; k++) l2[k] = (base + ((u64)k << 21)) | 1 | 1 << 2 | 1 << 10 | 3 << 8;
    l1[0] = (u64)l2 | 3;
    if (tr < 1ULL << 30 || tr >> 39) { say("Runix: unexpected memory layout\n"); return 3; }
    l1[tr >> 30] = (tr >> 30 << 30) | 1 | 1 << 2 | 1 << 10 | 3 << 8;

    static u8 map[65536];
    u64 msz, key = 0, dsz; u32 ver; int ok = 0;
    for (int i = 0; i < 4 && !ok; i++) {
        msz = sizeof(map);
        if (BSF(4)(&msz, map, &key, &dsz, &ver)) break;
        if (i == 0) for (u64 o = 0; o < msz; o += dsz) { u32 ty = r32(map + o); if (ty >= 1 && ty <= 7) c->ram_mb += (u32)(r64(map + o + 24) >> 8); }
        ok = !BSF(26)(image, key);
    }
    if (!ok) { say("Runix: the firmware does not let go\n"); return 3; }

    for (u64 a = base + 0x100000; a < base + 0x100000 + kn; a += 64) __asm__ volatile("dc civac, %0" : : "r"(a));
    for (u64 a = (u64)l1; a < (u64)l1 + 8192; a += 64) __asm__ volatile("dc civac, %0" : : "r"(a));
    for (u64 a = (u64)cloud_jump; a < (u64)cloud_jump_end; a += 64) __asm__ volatile("dc civac, %0" : : "r"(a));
    __asm__ volatile("dsb sy; ic iallu; dsb sy; isb");
    u64 tcr = 25 | 1 << 8 | 1 << 10 | 3 << 12 | 1 << 23 | par << 32;
    ((void (*)(u64, u64, u64, u64))cloud_jump)((u64)l1, tcr, 0x100000, top);
    return 0;
}
